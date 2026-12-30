import { comparisons, comparisonIndex } from "./comparisons.mjs";
export const origin = "https://sonicator.app";
const metadata = {
  home: [
    "SONICATOR — Free Audio Sample Manager & Sample Browser",
    "Organize and preview your samples, find similar sounds, detect BPM and key, and drag audio into your DAW. Free and open source for Windows, macOS and Linux.",
  ],
  "what-it-is": [
    "SONICATOR User Manual | Audio Sample Manager",
    "Learn how SONICATOR catalogs your local sample folders, which jobs run in the standalone app and how the browser fits into your DAW.",
  ],
  installing: [
    "Install SONICATOR on Windows, macOS or Linux",
    "Choose a download, install the app and optional DAW components, then set up audio playback and add your first sample folder.",
  ],
  workspace: [
    "Sample Browser Workspace and Smart Collections",
    "Navigate the folder tree, inspect sample analysis, preview audio and save frequently used filters as smart collections.",
  ],
  folders: [
    "Scan and Organize Sample Folders",
    "Add library roots, choose a scan mode and update the catalog as your sample folders change. Learn how to pause work and resume analysis.",
  ],
  table: [
    "Browse and Sort Your Sample Library",
    "Read the columns in the sample list, sort sounds by length or other properties, select multiple rows and navigate large result sets.",
  ],
  search: [
    "Search Audio Samples by BPM, Key and Tags",
    "Combine text searches with filters and favorites to narrow down a sample library. Drop a reference sound to find similar audio.",
  ],
  tags: [
    "Tag Samples and Save Favorites",
    "Assign tags to one sound or a group of files, use the round tag menu and mark favorite samples for quick access.",
  ],
  autotag: [
    "Automatic Audio Sample Tagging with AutoTag",
    "Generate tag suggestions for audio samples, audition the proposed matches and review which tags to apply to your library.",
  ],
  metadata: [
    "Sample Metadata, BPM and Key Detection",
    "Understand how SONICATOR reads and analyzes your files, correct tempo and key estimates and manage manual overrides.",
  ],
  preview: [
    "Preview Samples with Waveforms and Spectrograms",
    "Audition audio, inspect the waveform or spectrum, zoom into transients and loop a region before using a sample.",
  ],
  selection: [
    "Select and Drag Audio Regions into Your DAW",
    "Set precise range boundaries, audition a loop and drag just the selected part of a recording into another application.",
  ],
  editor: [
    "Waveform Editing and Spectral Selection",
    "Edit a recording in the preview, apply fades and isolate sounds with spectral selection tools. Learn how to save the edited audio.",
  ],
  "split-extract": [
    "Split Recordings and Extract Audio Samples",
    "Split recordings at silence, extract samples from instruments, disc images and tracker modules, or normalize a group of files.",
  ],
  cloud: [
    "Explore Samples on a Visual Tag Map",
    "Browse tagged sounds as a cloud of points, zoom into a group, hover to audition samples and drag a sound out of the map.",
  ],
  "rex-sf2": [
    "Open REX2 Loops and SF2 SoundFonts",
    "Play slices from RX2 loops, export a selection as WAV and explore presets and samples inside SoundFont 2 banks.",
  ],
  instruments: [
    "Browse Sampler Instruments and Libraries",
    "Explore instrument mappings, find referenced samples and check the playback limits of supported sampler formats.",
  ],
  trackers: [
    "Browse Tracker Modules and XI Instruments",
    "Find individual samples inside tracker modules and FastTracker II instruments. Learn which parts of each file SONICATOR can read.",
  ],
  legacy: [
    "Browse Akai, E-mu and Kurzweil Sample Libraries",
    "Open legacy Akai volumes, E-mu Emulator X banks, Kurzweil instruments and Creative VOC files and check which audio can be recovered.",
  ],
  disc: [
    "Browse Audio Samples Inside Disc Images",
    "Index supported CD images and Akai volumes without unpacking them. Preview individual entries and manage changes to the source image.",
  ],
  dragging: [
    "Drag and Export Samples as Audio Files",
    "Learn when SONICATOR drags an original file, when it renders audio and where to keep exported WAV files used by DAW projects.",
  ],
  batch: [
    "Batch Audio Conversion and Processing",
    "Convert a folder of samples, set sample rate and channels, preview a processing chain and choose how to name the output files.",
  ],
  plugin: [
    "Sample Browser for REAPER, VST3 and AU",
    "Dock ReaSonicator in REAPER, match loops to project tempo and key with the VST3 or AU browser, or play samples with SONICATOR Play.",
  ],
  settings: [
    "Audio, Library and Sound Design Settings",
    "Configure audio and MIDI devices, set library preferences, enable Sound Design and manage UCS categories for sound effects.",
  ],
  hotkeys: [
    "Customize Keyboard Shortcuts and Layout",
    "Assign shortcuts to common actions, resolve key conflicts and adjust the workspace layout to suit your sample browsing workflow.",
  ],
  troubleshooting: [
    "Troubleshoot Scanning and Audio Playback",
    "Check common causes of missing samples, silent previews and scanning problems. Find diagnostic information for a bug report.",
  ],
  shortcuts: [
    "Keyboard Shortcuts Reference",
    "Look up default keyboard shortcuts for library navigation, transport, selection and editing while working with samples.",
  ],
  "search-syntax": [
    "Sample Search Syntax and Filter Examples",
    "Look up search operators for exact phrases, exclusions, file formats, tempo ranges, duration and other sample properties.",
  ],
  formats: [
    "Supported Audio, Sampler and Disc Image Formats",
    "Check supported file extensions and capabilities for audio recordings, loops, sampler banks, tracker modules and disc images.",
  ],
  files: [
    "Catalog, Cache and Export File Locations",
    "Locate the sample database, settings, caches and exported audio. Identify files that your DAW projects may still use.",
  ],
  glossary: [
    "Audio Sample Management Glossary",
    "Look up the terms used throughout the SONICATOR manual, from library organization and audio analysis to sample playback.",
  ],
};

const escape = (text) => text.replaceAll("&", "&amp;").replaceAll('"', "&quot;").replaceAll("<", "&lt;");

export function head(entry, version, repo) {
  const { key, url } = entry;
  const [label, summary] = entry.summary
    ? [entry.seoTitle ?? entry.title, entry.summary]
    : metadata[key];
  const home = key === "home";
  const index = key === comparisonIndex.key;
  const title = escape(label + (label.includes("SONICATOR") ? "" : " | SONICATOR"));
  const description = escape(summary);
  const canonical = origin + url;
  const image = origin + "/" + (entry.image ?? "library") + ".webp";
  const alt = escape(entry.alt ?? "SONICATOR sample library, analysis panel and waveform preview");
  const schema = {
    "@context": "https://schema.org",
    "@type": home ? "SoftwareApplication" : index ? "CollectionPage" : "TechArticle",
    name: home ? "SONICATOR" : label,
    description: summary,
    url: canonical,
    image,
    inLanguage: "en",
    ...(home ? {
      applicationCategory: "MultimediaApplication",
      operatingSystem: ["Windows", "macOS", "Linux"],
      softwareVersion: version,
      license: "https://www.gnu.org/licenses/agpl-3.0.html",
      downloadUrl: repo + "/releases/tag/v" + version,
      offers: { "@type": "Offer", price: 0, priceCurrency: "USD" },
    } : index ? {
      mainEntity: {
        "@type": "ItemList",
        itemListElement: comparisons.map((item, i) => ({
          "@type": "ListItem", position: i + 1, name: item.title, url: origin + item.url,
        })),
      },
    } : {
      headline: label,
      about: { "@type": "SoftwareApplication", name: "SONICATOR", url: origin + "/" },
    }),
    ...(entry.sources ? {
      author: { "@type": "Organization", name: "SONICATOR", url: origin + "/" },
      citation: entry.sources.map(([, url]) => url),
      mentions: { "@type": "SoftwareApplication", name: entry.name, url: entry.sources[0][1] },
    } : {}),
  };
  return `<title>${title}</title>
<meta name="description" content="${description}">
<link rel="canonical" href="${canonical}">
<meta property="og:type" content="${home || index ? "website" : "article"}">
<meta property="og:site_name" content="SONICATOR">
<meta property="og:title" content="${title}">
<meta property="og:description" content="${description}">
<meta property="og:url" content="${canonical}">
<meta property="og:image" content="${image}">
<meta property="og:image:alt" content="${alt}">
<meta name="twitter:card" content="summary_large_image">
<script type="application/ld+json">${JSON.stringify(schema).replaceAll("<", "\\u003c")}</script>`;
}

export function sitemap(pages) {
  return `<?xml version="1.0" encoding="UTF-8"?>
<urlset xmlns="http://www.sitemaps.org/schemas/sitemap/0.9">
${pages.map(({ url }) => "  <url><loc>" + origin + url + "</loc></url>").join("\n")}
</urlset>
`;
}
