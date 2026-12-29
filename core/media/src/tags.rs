use id3::{Tag, TagLike, Version};
use lofty::{
    config::{ParseOptions, WriteOptions},
    file::AudioFile,
    flac::FlacFile,
    mp4::{Atom, AtomData, AtomIdent, Mp4File},
    ogg::VorbisFile,
    tag::TagExt,
};
use std::{
    ffi::{c_char, CStr},
    fs::{self, File},
    io::Read,
    panic::catch_unwind,
};

const KEYS: [&str; 4] = ["CATID", "CATEGORY", "SUBCATEGORY", "CATEGORYFULL"];
fn ident(key: &'static str) -> AtomIdent<'static> {
    AtomIdent::Freeform {
        mean: "com.apple.iTunes".into(),
        name: key.into(),
    }
}
fn options() -> ParseOptions {
    ParseOptions::new().read_properties(false)
}
// Lofty skips eight bytes too far for an extended mdat. Inspect top-level
// headers only. A free box plus a short mdat keeps every chunk offset intact.
fn extended_mdat(f: &mut File) -> Option<Option<(u64, u32)>> {
    use std::io::{Seek, SeekFrom};
    let len = f.metadata().ok()?.len();
    let mut pos = 0;
    for _ in 0..8192 {
        if pos == len {
            break;
        }
        f.seek(SeekFrom::Start(pos)).ok()?;
        let mut h = [0; 8];
        f.read_exact(&mut h).ok()?;
        let mut size = u32::from_be_bytes(h[..4].try_into().ok()?) as u64;
        if size == 0 {
            break;
        }
        if size == 1 {
            let mut b = [0; 8];
            f.read_exact(&mut b).ok()?;
            size = u64::from_be_bytes(b);
            if size < 16 || size > len - pos {
                return None;
            }
            if &h[4..] == b"mdat" && size <= u32::MAX as u64 {
                return Some(Some((pos, size as u32)));
            }
        }
        if size < 8 || size > len - pos {
            return None;
        }
        if &h[4..] == b"moov" {
            break;
        }
        pos += size;
    }
    f.rewind().ok()?;
    Some(None)
}
fn short_header(size: u32) -> [u8; 16] {
    let mut header = *b"\x00\x00\x00\x08free\x00\x00\x00\x00mdat";
    header[8..12].copy_from_slice(&(size - 8).to_be_bytes());
    header
}
// Read-only view for scanning. Do not copy the audio payload into memory.
struct View(File, u64, [u8; 16]);
impl std::io::Seek for View {
    fn seek(&mut self, from: std::io::SeekFrom) -> std::io::Result<u64> {
        self.0.seek(from)
    }
}
impl Read for View {
    fn read(&mut self, b: &mut [u8]) -> std::io::Result<usize> {
        use std::io::Seek;
        let pos = self.0.stream_position()?;
        let n = self.0.read(b)?;
        for offset in pos.max(self.1)..(pos + n as u64).min(self.1 + 16) {
            b[(offset - pos) as usize] = self.2[(offset - self.1) as usize];
        }
        Ok(n)
    }
}
pub(super) fn cat(path: &str) -> Option<String> {
    use std::io::Seek;
    let mut file = File::open(path).ok()?;
    let f = if let Some((pos, size)) = extended_mdat(&mut file)? {
        file.rewind().ok()?;
        Mp4File::read_from(&mut View(file, pos, short_header(size)), options()).ok()?
    } else {
        Mp4File::read_from(&mut file, options()).ok()?
    };
    let Some(a) = f.ilst().and_then(|l| l.get(&ident("CATID"))) else {
        return Some(String::new());
    };
    let v = a.data().next()?;
    match v {
        AtomData::UTF8(s) | AtomData::UTF16(s) => Some(s.clone()),
        AtomData::Unknown { data, .. } => String::from_utf8(data.clone()).ok(),
        _ => None,
    }
}

unsafe fn string<'a>(s: *const c_char) -> Option<&'a str> {
    CStr::from_ptr(s).to_str().ok()
}
#[no_mangle]
pub unsafe extern "C" fn son_mp4_cat(path: *const c_char, out: *mut u8) -> bool {
    catch_unwind(|| {
        let v = cat(string(path)?)?;
        if v.len() > 63 {
            return None;
        }
        std::ptr::copy_nonoverlapping(v.as_ptr(), out, v.len());
        *out.add(v.len()) = 0;
        Some(())
    })
    .ok()
    .flatten()
    .is_some()
}

fn id3_edit(path: &str, aiff: bool, values: &[&str]) -> Option<()> {
    let mut f = File::open(path).ok()?;
    let mut header = [0u8; 10];
    f.read_exact(&mut header).ok()?;
    let has_id3 = &header[..3] == b"ID3";
    let mut t = if aiff {
        match Tag::read_from_path(path) {
            Ok(tag) => tag,
            Err(e) if matches!(e.kind, id3::ErrorKind::NoTag) => Tag::new(),
            _ => return None,
        }
    } else if has_id3 {
        Tag::read_from_path(path).ok()?
    } else {
        Tag::new()
    };
    let names: Vec<_> = t
        .extended_texts()
        .filter(|v| KEYS.iter().any(|k| k.eq_ignore_ascii_case(&v.description)))
        .map(|v| v.description.clone())
        .collect();
    for name in names {
        t.remove_extended_text(Some(&name), None)
    }
    for (k, v) in KEYS.iter().zip(values) {
        if !v.is_empty() {
            t.add_frame(id3::frame::ExtendedText {
                description: k.to_string(),
                value: v.to_string(),
            });
        }
    }
    let version = if t.version() == Version::Id3v23 {
        Version::Id3v23
    } else {
        Version::Id3v24
    };
    drop(f);
    if aiff {
        return t.write_to_path(path, version).ok();
    }
    let offset = if has_id3 {
        if !matches!(header[3], 3 | 4)
            || header[5] & 16 != 0
            || header[6..].iter().any(|v| *v >= 128)
        {
            return None;
        }
        10 + header[6..]
            .iter()
            .fold(0usize, |n, v| n * 128 + *v as usize)
    } else {
        0
    };
    let data = fs::read(path).ok()?;
    let audio = data.get(offset..)?;
    let mut out = File::create(path).ok()?;
    t.write_to(&mut out, version).ok()?;
    std::io::Write::write_all(&mut out, audio).ok()?;
    out.sync_all().ok()
}
fn edit(path: &str, values: &[&str]) -> Option<()> {
    let ext = path.rsplit('.').next()?.to_ascii_lowercase();
    let mut f = File::open(path).ok()?;
    match ext.as_str() {
        "m4a" => {
            use std::io::{Seek, SeekFrom, Write};
            if let Some((pos, size)) = extended_mdat(&mut f)? {
                let mut copy = File::options().write(true).open(path).ok()?;
                copy.seek(SeekFrom::Start(pos)).ok()?;
                copy.write_all(&short_header(size)).ok()?;
                f.rewind().ok()?;
            }
            let mp4 = Mp4File::read_from(&mut f, options()).ok()?;
            let mut list = mp4.ilst().cloned().unwrap_or_default();
            list.retain(|a| !KEYS.iter().any(|k| a.ident() == &ident(k)));
            for (&key, &value) in KEYS.iter().zip(values) {
                if !value.is_empty() {
                    list.insert(Atom::new(ident(key), AtomData::UTF8(value.into())))
                }
            }
            list.save_to_path(path, WriteOptions::default()).ok()
        }
        "flac" | "ogg" => {
            let mut flac = if ext == "flac" {
                Some(FlacFile::read_from(&mut f, options()).ok()?)
            } else {
                None
            };
            let mut comments = if let Some(ref track) = flac {
                track.vorbis_comments().cloned().unwrap_or_default()
            } else {
                VorbisFile::read_from(&mut f, options())
                    .ok()?
                    .vorbis_comments()
                    .clone()
            };
            for (&key, &value) in KEYS.iter().zip(values) {
                drop(comments.remove(key));
                if !value.is_empty() {
                    comments.insert(key.into(), value.into())
                }
            }
            if let Some(ref mut track) = flac {
                track.set_vorbis_comments(comments);
                track.save_to_path(path, WriteOptions::default()).ok()
            } else {
                comments.save_to_path(path, WriteOptions::default()).ok()
            }
        }
        "aiff" | "aif" | "mp3" | "aac" => id3_edit(path, ext == "aiff" || ext == "aif", values),
        _ => None,
    }
}
// Only called for the private staging file. C++ verifies audio and tags before replacement.
#[no_mangle]
pub unsafe extern "C" fn son_edit_tags(
    path: *const c_char,
    id: *const c_char,
    category: *const c_char,
    sub: *const c_char,
    full: *const c_char,
) -> bool {
    catch_unwind(|| {
        edit(
            string(path)?,
            &[string(id)?, string(category)?, string(sub)?, string(full)?],
        )
    })
    .ok()
    .flatten()
    .is_some()
}
