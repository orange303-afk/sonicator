import { compareHome } from "./compare-layout.mjs";
import { guideIndex } from "./guide-layout.mjs";
const zones = [
  [
    0,
    7,
    18,
    66,
    "Folders and collections",
    "Save a filtered library as a collection to recall it later.",
    "workspace/#collections",
    "collections",
  ],
  [
    19,
    0,
    65,
    16,
    "Search and filters",
    "Combine a tag with a tempo range to narrow the list.",
    "search/#tags-stars-and-numbers",
    "search",
  ],
  [
    19,
    16,
    65,
    56,
    "File list",
    "Sort by length to compare short hits with longer takes.",
    "table/#sorting-and-paging",
    "table",
  ],
  [
    84,
    7,
    16,
    66,
    "Sample analysis",
    "Check the measured key and tempo before dragging a loop.",
    "workspace/#analysis-panel",
    "analysis-card",
  ],
  [
    0,
    78,
    82,
    20,
    "Preview a region",
    "Loop a selection, then drag just that part into your DAW.",
    "selection/#selecting-a-range",
    "selection",
  ],
];
const modes = {
  Library: [],
  Tags: [
    ["tags", "Assign tags", "Group sounds across folders.", "tags/#assigning"],
    [
      "round-tag-menu",
      "Round menu",
      "Pick a frequent tag near the pointer.",
      "tags/#round-tag-menu",
    ],
    [
      "autotag",
      "AutoTag",
      "Review suggestions before applying them.",
      "autotag/#reviewing-and-applying",
    ],
  ],
  Cloud: [],
  Spectrum: [
    [
      "spectrum",
      "Spectral selection",
      "Draw around a sound with the lasso, audition those frequencies and drag the selection into your DAW.",
      "editor/#selecting-inside-the-spectrum",
    ],
  ],
  Edit: [
    [
      "quick",
      "Quick edit",
      "Trim, fade or normalize. Save a copy to preserve the original, or overwrite it.",
      "editor/#saving",
    ],
    [
      "split",
      "Split",
      "Separate hits at silent gaps.",
      "split-extract/#split-by-silence",
    ],
    [
      "extract",
      "Extract",
      "Write individual samples from a supported container.",
      "split-extract/#extract-samples",
    ],
  ],
  Batch: [
    [
      "batch",
      "Batch processing",
      "Chain operations and preview the result before processing.",
      "batch/#preview",
    ],
  ],
  DAW: [
    [
      "play",
      "SONICATOR Play",
      "Load a sample from the catalog, slice it and play it over MIDI.",
      "plugin/#sonicator-play",
    ],
    [
      "reaper",
      "ReaSonicator",
      "Dock the browser inside REAPER.",
      "plugin/#reasonicator-for-reaper",
    ],
  ],
};
export function home(img, repo, version) {
  const manual = (path) => `<a href="/manual/${path}">Read in Manual</a>`;
  const library = `<div class="stage">${img("library", "Drumloop 19 selected in the library with its orange stereo waveform", false)}
<div class="zones">${zones
    .map(([x, y, w, h, title], i) => {
      if (x < 0 || y < 0 || x + w > 100 || y + h > 100) throw Error(title);
      return `<button aria-label="${title}" style="left:${x}%;top:${y}%;width:${w}%;height:${h}%"><span>${title}</span></button>`;
    })
    .join("")}</div>
<div id="hint" hidden><button aria-label="Close explanation">×</button><div></div></div></div>
<div class="fallback">${zones.map(([, , , , title, text, path, n]) => `<div><strong>${title}</strong><p>${text}</p>${img(n, title)}${manual(path)}</div>`).join("")}</div>`;
  const cloud = `<div class="map">${img("cloud", "Cloud map of tagged sounds")}<canvas hidden aria-label="Move or tap to magnify nearby points"></canvas></div><p class="caption">Each point is a tagged sound. Move or tap to magnify a cluster of related sounds. <a href="/manual/cloud/#hover">Cloud controls</a></p>`;
  return `<main><section class="hero"><h1>Find the right<br>sound.</h1><div>A free, open-source audio sample manager and browser.<small>Find similar sounds, detect BPM and key, and drag samples into your DAW.</small><small>Windows / macOS / Linux</small><small><a href="${repo}/releases/tag/v${version}">What’s new in ${version}</a></small></div></section>
<section id="explore"><div class="strip">${Object.keys(modes)
    .map(
      (m) =>
        `<button aria-pressed="${m === "Library"}" aria-controls="view-${m}">${m}</button>`,
    )
    .join("")}</div>
${Object.entries(modes)
  .map(
    ([m, list]) =>
      `<div id="view-${m}" data-mode="${m}">${m === "Cloud" ? cloud : m === "Library" ? library : list.map(([n, t, d, path]) => `<figure><figcaption><strong>${t}</strong> ${d} ${manual(path)}</figcaption>${img(n, t)}</figure>`).join("")}</div>`,
  )
  .join("")}</section>
<section class="band feature"><div><h2>Find hidden gems.</h2><p>Browse a list when you know the name. Switch to Cloud when you know the sound.</p><a href="/manual/cloud/">Cloud in the manual</a></div>
<div class="copy">
<h3>Start with a sound</h3><p>Drop a reference file into SONICATOR to find similar sounds across your archive. Compare spectrograms, sort by key, tempo or duration and play a candidate on your MIDI keyboard.</p>
<h3>Search across folders</h3><p>Try <code>kick bpm:120-130 -live</code> to narrow the results by tempo and exclude “live”. Save the search as a collection or filter by tags, favorites and file format.</p>
<h3>Teach the browser your tags</h3><p>AutoTag uses audio analysis and metadata to suggest labels you can review. Your corrections help local models adapt.</p>
<h3>Organize sound effects</h3><p>Rescan to read embedded Universal Category System (UCS) tags. Enable Sound Design to filter by category, edit the catalog and write or remove tags in selected files. <a href="/manual/settings/#plugins">Edit UCS tags</a></p>
</div></section>
<section class="band feature"><div><h2>From file<br>to track.</h2><p>Drag files or just the region you need into a DAW, another plug-in, Finder or Explorer.</p><a href="/manual/selection/#selecting-a-range">Select a region</a></div>
<div class="copy"><h3>Edit in the preview</h3><p>Trim silence, apply fades, remove DC offset or normalize a hit. Save a copy or overwrite the original. For a whole folder, chain operations, audition the result and convert the batch.</p>${img("selection", "A loop selected for export in the waveform editor")}
<h3>Play the library</h3><p>SONICATOR Play loads samples and instruments directly from the catalog, including SF2, SFZ, EXS24 and Kurzweil banks. Slice loops, shape envelopes, modulate filters and finish with EQ and a soft-clipping output limiter.</p>
<h3>Stay in your DAW</h3><p>Dock ReaSonicator inside REAPER or open the VST3 or AU browser on a track. Match a loop to your project’s tempo and key before dragging it into the arrangement.</p></div></section>
<section id="formats" class="band"><div><h2>Formats</h2><p>Preview and analyze M4A files with Apple Lossless or AAC-LC audio and standalone AAC-LC files. Open vintage sampler libraries, disc images and tracker modules. Split sample CDs at silent gaps, extract hits and convert them to audio files.</p><a href="/manual/formats/">Read format limits</a></div><div class="formats"><p><b>Akai</b>Browse S1000/S3000 sample records as metadata.</p><p><b>E-mu</b>Drag EBL samples out as WAV files.</p><p><b>Kurzweil</b>Preview KRZ, K25 and K26 banks.</p><p><b>Hosts</b>Standalone on Windows, macOS and Linux. VST3 and REAPER on Windows and macOS. AU on macOS.</p></div></section>
<section class="band feature"><div><h2>Keep it local.</h2><p>Free and open source. No account, subscription, paid add-ons or cloud storage required.</p><a href="${repo}/releases">Release history</a> / <a href="${repo}/issues">Support</a></div>
<div class="copy"><h3>Scan on your schedule</h3><p>Search and preview files as they appear. Scans with more than four workers start gradually and take short breaks to reduce CPU load. Switch to Eco or Balanced while recording. Unlimited can use every logical processor and asks for confirmation before you enable it. <a href="/manual/folders/#the-first-scan-and-its-controls">Scan controls</a></p>
<h3>Clean up an archive</h3><p>Review duplicates, silent files and unwanted takes before deleting them. Replace identical copies with symbolic links or pair left and right channels in the browser without changing the source files.</p>
<h3>Recover and relocate</h3><p>SONICATOR reads file headers to identify supported audio with missing or damaged extensions. Move a catalog to another computer, reconnect its folders and keep the analysis. The database is backed up automatically before relocation.</p></div></section>
${guideIndex()}
${compareHome()}
<section id="about" class="band"><div class="portrait">${img("ilya", "Ilya Orange")}</div><div class="bio"><h2>Ilya Orange</h2><p>Ilya Orange created SONICATOR. He is a sound designer and producer with a background in music and game development. He writes music and designs sounds for video games and advertising. He also releases music as Naukograd and Legobyte.</p>
<h3>Listen on Bandcamp</h3><p><a href="https://ilyaorange.bandcamp.com/">Ilya Orange</a> / <a href="https://naukograd.bandcamp.com/">Naukograd</a> / <a href="https://legobyte.bandcamp.com/">Legobyte</a></p>
<p>You’ll also find his music on Spotify, Apple Music, Deezer, Tidal and Yandex Music.</p>
<h3>Other projects</h3><p><a href="https://github.com/orange303-afk/">GitHub</a> / <a href="https://ilyaorange.gumroad.com/">Gumroad</a></p></div></section></main>
<footer><div>AGPL-3.0-or-later <a href="${repo}">Source</a> <a href="/manual/">Manual</a></div><div>Support the music and development <a href="https://ko-fi.com/ilyaorange">Ko-fi</a> <a href="https://www.paypal.com/paypalme/ilyaorange303">PayPal</a> <a href="https://boosty.to/ilyaorange">Boosty</a></div></footer>`;
}
