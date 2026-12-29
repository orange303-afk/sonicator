use std::{
    io::{self, BufReader, Read, Seek, SeekFrom},
    panic::{catch_unwind, AssertUnwindSafe},
    ptr,
};
use symphonia::core::{
    audio::{Channels, SampleBuffer},
    codecs::{CodecParameters, Decoder, CODEC_TYPE_AAC, CODEC_TYPE_ALAC},
    formats::{FormatReader, Packet, SeekMode, SeekTo},
    io::{MediaSource, MediaSourceStream},
    probe::Hint,
};
use symphonia::default::{get_codecs, get_probe};

type ReadAt = extern "C" fn(usize, u64, *mut u8, i32) -> i32;
// The JUCE reader owns this stream for the lifetime of the decoder. No background I/O.
struct Stream {
    ctx: usize,
    len: u64,
    pos: u64,
    read: ReadAt,
}
impl Read for Stream {
    fn read(&mut self, b: &mut [u8]) -> io::Result<usize> {
        let n = (self.len.saturating_sub(self.pos))
            .min(b.len() as u64)
            .min(i32::MAX as u64) as i32;
        if n == 0 {
            return Ok(0);
        }
        let got = (self.read)(self.ctx, self.pos, b.as_mut_ptr(), n);
        if got < 0 || got > n {
            return Err(io::Error::other("stream read"));
        }
        self.pos += got as u64;
        Ok(got as usize)
    }
}
impl Seek for Stream {
    fn seek(&mut self, from: SeekFrom) -> io::Result<u64> {
        let p = match from {
            SeekFrom::Start(v) => v as i128,
            SeekFrom::End(v) => self.len as i128 + v as i128,
            SeekFrom::Current(v) => self.pos as i128 + v as i128,
        };
        self.pos = p
            .try_into()
            .map_err(|_| io::Error::other("stream position"))?;
        Ok(self.pos)
    }
}
impl MediaSource for Stream {
    fn is_seekable(&self) -> bool {
        true
    }
    fn byte_len(&self) -> Option<u64> {
        Some(self.len)
    }
}

#[repr(C)]
pub struct Info {
    frames: u64,
    rate: u32,
    channels: u32,
    bits: u32,
}
enum Source {
    Mp4(Box<dyn FormatReader>, u32),
    Adts(BufReader<Stream>, Vec<(u64, u16)>, usize),
}
// Index frame boundaries because a bitrate estimate can truncate variable-rate ADTS.
// Both MPEG-2 and MPEG-4 AAC LC use the same raw data blocks.
fn adts(s: Stream, mut pos: u64) -> Option<(Source, CodecParameters)> {
    let len = s.len;
    let mut r = BufReader::with_capacity(65536, s);
    let mut offsets = Vec::new();
    let mut params = CodecParameters::new();
    while pos < len {
        let delta = pos as i64 - r.stream_position().ok()? as i64;
        r.seek_relative(delta).ok()?;
        let mut h = [0; 7];
        r.read_exact(&mut h).ok()?;
        if len - pos == 128 && &h[..3] == b"TAG" {
            break;
        }
        if h[0] != 255 || h[1] & 0xf6 != 0xf0 || h[2] >> 6 != 1 || h[6] & 3 != 0 {
            return None;
        }
        let rate = *[
            96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350,
        ]
        .get(((h[2] >> 2) & 15) as usize)?;
        let channels = match (h[2] & 1) * 4 + (h[3] >> 6) {
            1 => Channels::FRONT_LEFT,
            2 => Channels::FRONT_LEFT | Channels::FRONT_RIGHT,
            _ => return None,
        };
        if offsets.is_empty() {
            params
                .for_codec(CODEC_TYPE_AAC)
                .with_sample_rate(rate)
                .with_channels(channels);
        }
        if params.channels != Some(channels) || params.sample_rate != Some(rate) {
            return None;
        }
        let size = (u16::from_be_bytes([h[3] & 3, h[4]]) << 3) | (h[5] >> 5) as u16;
        let header = if h[1] & 1 == 0 { 9 } else { 7 };
        if size <= header || pos + size as u64 > len || offsets.len() >= 8_000_000 {
            return None;
        }
        // Some recorders wrap the two-byte AudioSpecificConfig in a leading ADTS frame.
        if offsets.is_empty() && size - header == 2 {
            let mut asc = [0; 2];
            r.read_exact(&mut asc).ok()?;
            if asc
                == [
                    0x10 | ((h[2] >> 3) & 7),
                    ((h[2] & 4) << 5) | ((channels.count() as u8) << 3),
                ]
            {
                pos += size as u64;
                continue;
            }
        }
        offsets.push((pos + header as u64, size - header));
        pos += size as u64;
    }
    params.with_n_frames(offsets.len() as u64 * 1024);
    Some((Source::Adts(r, offsets, 0), params))
}
pub struct Audio {
    source: Source,
    codec: Box<dyn Decoder>,
    params: CodecParameters,
    start: u64,
    pcm: Vec<f32>,
    channels: usize,
}
impl Audio {
    fn packet(&mut self) -> Option<Packet> {
        match &mut self.source {
            Source::Mp4(f, id) => loop {
                let p = f.next_packet().ok()?;
                if p.track_id() == *id {
                    return Some(p);
                }
            },
            Source::Adts(r, index, i) => {
                let &(pos, len) = index.get(*i)?;
                let delta = pos as i64 - r.stream_position().ok()? as i64;
                r.seek_relative(delta).ok()?;
                let mut b = vec![0; len as usize];
                r.read_exact(&mut b).ok()?;
                let p =
                    Packet::new_from_boxed_slice(0, *i as u64 * 1024, 1024, b.into_boxed_slice());
                *i += 1;
                Some(p)
            }
        }
    }
    fn next(&mut self) -> Option<()> {
        let p = self.packet()?;
        let buf = self.codec.decode(&p).ok()?;
        if buf.frames() == 0
            || buf.frames() > 65536
            || !(1..=2).contains(&buf.spec().channels.count())
            || (self.channels != 0 && buf.spec().channels.count() != self.channels)
            || Some(buf.spec().rate) != self.params.sample_rate
        {
            return None;
        }
        self.channels = buf.spec().channels.count();
        let mut tmp = SampleBuffer::<f32>::new(buf.frames() as u64, *buf.spec());
        tmp.copy_interleaved_ref(buf);
        self.pcm.clear();
        self.pcm.extend_from_slice(tmp.samples());
        self.start = p.ts();
        Some(())
    }
    fn end(&self) -> u64 {
        self.start + (self.pcm.len() / self.channels) as u64
    }
    fn fill(&mut self, mut pos: u64, mut out: &mut [f32]) -> Option<()> {
        if pos < self.start || pos > self.end() + 8192 {
            let ts = pos.saturating_sub(4096);
            match &mut self.source {
                Source::Mp4(f, id) => {
                    f.seek(SeekMode::Accurate, SeekTo::TimeStamp { ts, track_id: *id })
                        .ok()?;
                }
                Source::Adts(_, _, i) => *i = (ts / 1024) as usize,
            }
            self.codec = get_codecs().make(&self.params, &Default::default()).ok()?;
            self.next()?;
        }
        while !out.is_empty() {
            while pos >= self.end() {
                let prev = self.end();
                self.next()?;
                if self.end() <= prev {
                    return None;
                }
            }
            let src = self
                .pcm
                .get(pos.checked_sub(self.start)? as usize * self.channels..)?;
            let n = out.len().min(src.len());
            out[..n].copy_from_slice(&src[..n]);
            out = &mut out[n..];
            pos += (n / self.channels) as u64;
        }
        Some(())
    }
}
fn open(mut s: Stream, info: &mut Info) -> Option<Audio> {
    let mut h = [0; 10];
    s.read_exact(&mut h).ok()?;
    s.pos = 0;
    let (source, params) = if &h[4..8] == b"ftyp" {
        let m = MediaSourceStream::new(Box::new(s), Default::default());
        let f = get_probe()
            .format(
                Hint::new().with_extension("m4a"),
                m,
                &Default::default(),
                &Default::default(),
            )
            .ok()?
            .format;
        let t = f
            .tracks()
            .iter()
            .find(|t| matches!(t.codec_params.codec, CODEC_TYPE_AAC | CODEC_TYPE_ALAC))?;
        let id = t.id;
        let p = t.codec_params.clone();
        (Source::Mp4(f, id), p)
    } else {
        let offset = if &h[..3] == b"ID3" {
            10 + h[6..10]
                .iter()
                .fold(0u64, |n, v| n * 128 + (v & 127) as u64)
                + if h[3] == 4 && h[5] & 16 != 0 { 10 } else { 0 }
        } else {
            0
        };
        // A shared manager may probe unrelated streams. Reject those before
        // allocating an ADTS buffer or reading ahead into their payload.
        let mut sync = [h[0], h[1]];
        if offset != 0 {
            s.pos = offset;
            s.read_exact(&mut sync).ok()?;
        }
        if sync[0] != 0xff || sync[1] & 0xf6 != 0xf0 {
            return None;
        }
        adts(s, offset)?
    };
    let channels = 0;
    *info = Info {
        frames: params.n_frames?,
        rate: params.sample_rate?,
        channels: channels as u32,
        bits: params.bits_per_sample.unwrap_or(32),
    };
    let codec = get_codecs().make(&params, &Default::default()).ok()?;
    let mut audio = Audio {
        source,
        params,
        codec,
        channels,
        pcm: vec![],
        start: 0,
    };
    audio.next()?;
    info.channels = audio.channels as u32;
    Some(audio)
}
#[no_mangle]
pub unsafe extern "C" fn son_media_open(
    ctx: usize,
    len: u64,
    read: ReadAt,
    info: *mut Info,
) -> *mut Audio {
    catch_unwind(AssertUnwindSafe(|| {
        open(
            Stream {
                ctx,
                len,
                pos: 0,
                read,
            },
            &mut *info,
        )
    }))
    .ok()
    .flatten()
    .map_or(ptr::null_mut(), |a| Box::into_raw(Box::new(a)))
}
#[no_mangle]
pub unsafe extern "C" fn son_media_read(a: *mut Audio, start: u64, out: *mut f32, n: u32) -> bool {
    catch_unwind(AssertUnwindSafe(|| {
        let a = &mut *a;
        a.fill(
            start,
            std::slice::from_raw_parts_mut(out, n as usize * a.channels),
        )
        .is_some()
    }))
    .unwrap_or(false)
}
#[no_mangle]
pub unsafe extern "C" fn son_media_close(a: *mut Audio) {
    if !a.is_null() {
        drop(Box::from_raw(a))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    extern "C" fn read(ctx: usize, pos: u64, b: *mut u8, n: i32) -> i32 {
        unsafe {
            let data = &*(ctx as *const Vec<u8>);
            let n = n.min((data.len() - pos as usize) as i32);
            ptr::copy_nonoverlapping(data.as_ptr().add(pos as usize), b, n as usize);
            n
        }
    }
    #[test]
    #[ignore = "Set SONICATOR_MEDIA_LIST to a UTF-8 manifest of path TAB CatID"]
    fn library() {
        let mut failures = 0;
        let list = std::fs::read_to_string(std::env::var("SONICATOR_MEDIA_LIST").unwrap()).unwrap();
        for line in list.lines() {
            let (path, code) = line.split_once('\t').unwrap();
            if path.to_lowercase().ends_with(".m4a") {
                let v = tags::cat(path);
                if v.as_deref() != Some(code) {
                    println!("tag {:?} {path}", v);
                    failures += 1
                }
            }
            let data = std::fs::read(path).unwrap();
            let mut i = Info {
                frames: 0,
                channels: 0,
                rate: 0,
                bits: 0,
            };
            let Some(mut a) = open(
                Stream {
                    ctx: &data as *const _ as usize,
                    pos: 0,
                    len: data.len() as u64,
                    read,
                },
                &mut i,
            ) else {
                println!("open {path}");
                failures += 1;
                continue;
            };
            let mut out = vec![0.; i.frames as usize * a.channels];
            if a.fill(0, &mut out).is_none() {
                println!("read {path} {} {}", i.frames, a.end());
                failures += 1;
                continue;
            }
            for pos in [i.frames / 2, 0, i.frames.saturating_sub(4096)] {
                let mut block = vec![0.; 4096.min((i.frames - pos) as usize) * a.channels];
                if a.fill(pos, &mut block).is_none()
                    || block
                        .iter()
                        .zip(&out[pos as usize * a.channels..])
                        .any(|(x, y)| !x.is_finite() || (x - y).abs() > 0.002)
                {
                    println!("seek {pos} {path}");
                    failures += 1;
                    break;
                }
            }
        }
        println!("{} files, {failures} failures", list.lines().count());
        assert_eq!(failures, 0)
    }
}
mod tags;
