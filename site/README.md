# SONICATOR website and interactive manual

Use Node 26, npm, Typst 0.15.1 with HTML export, Python 3 and installed Google Chrome. From the repository root:

    npm --prefix site ci
    npm --prefix site run check
    npm --prefix site run preview

Open http://127.0.0.1:4183/ and run `npm --prefix site run test:e2e` in another shell. The browser test writes local screenshots to outputs/site-review. Only site/dist is web content. The build rejects extra output files. Use an empty dist directory after renaming assets. The check command starts its own loopback server and also prepares a Cloudflare asset manifest outside the public directory.

## Release checklist

Every stable release includes the homepage and interactive manual. Follow
[Publishing](../docs/RELEASE_INSTALLERS.md#publishing). Set `RELEASE_TAG` to the intended
tag, run the check command above and keep the resulting build together with
`outputs/site-<version>/manifest.json`. The build compares the version in the Typst
manual with CMake and the release tag. Only deploy the contents of `site/dist/`.

Use the connected Cloudflare Workers API for the existing production service.
Resolve the custom domain first. Save the active deployment ID and traffic split
outside the repository for rollback. Upload the manifest to the script's
`assets-upload-session` endpoint. For each requested bucket send the matching
base64-encoded files to Workers asset upload with their MIME types and the session
JWT. Keep upload credentials in memory. Create a static-only Worker version with
the completion JWT and the current asset routing and compatibility date. Check
that bindings and routing are unchanged and production still serves the recorded
version. Deploy the new version at 100 percent. Do not change DNS.

Run `npm --prefix site run verify:live` from the same build. This compares the
54 public HTML responses with local output and runs the Chrome checks on production.
Allow caches to settle and retry on mismatches. If a broken deployment persists,
restore the recorded version split and fix the build before publishing again.
The GitHub workflow **Verify release website** independently checks the public
release links, manual version on every page and availability of the PDF. Rerun it
with the tag if a delayed rollout exceeded its polling window.

## Search and link previews

`seo.mjs` defines the public origin, titles and descriptions by chapter key.
When adding a chapter, update both its slug and its metadata. The build uses
the same list for navigation, canonical URLs and `sitemap.xml`. It also emits
`robots.txt`, Open Graph tags and JSON-LD. The homepage software version and
download link follow the release tag. The site has no tracking requirement.

Keep the Cloudflare redirect rule for the apex over HTTP and for www over
both protocols. It preserves paths and query strings. The live check verifies
these redirects, the sitemap and the crawl policy alongside the HTML pages.
Keep the search consoles' DNS verification records across website deployments.

## Practical guides

The homepage directory, guide pages and links from relevant manual chapters use
`guides.mjs` and `guide-layout.mjs`. Each guide has a stable key for its public URL,
an existing screenshot, a chapter link with an optional anchor and two related guides.
Use the release version when generating filenames and commands. The Linux guide
links directly to the AppImage and Debian package. Keep these links in sync with
the release assets. All 16 guides are static HTML and work with JavaScript disabled.

## Product comparisons

`comparisons.mjs` defines the six comparisons and the directory at `/compare/`.
`compare-layout.mjs` renders the tables, examples and vendor references as static
HTML. Each comparison links to two guides and a manual section. The same guide
keys supply the return links. Keep published URL keys stable.

Review all six vendors' product pages, license terms and prices before changing
the shared review date. Link to the original source for each offer. Where the
vendor lists no single price, describe the available plans and link to the current
terms. An application release alone does not change the review date.

## Sources

The include order, parts and version come from docs/manual/manual.typ. An HTML adapter replaces the print style in memory. Typst compiles each chapter, then Cheerio adds links, heading IDs and navigation. The first chapter lives at /manual/. Keep the explicit slug list in manual.mjs in sync with future chapters. PDF sources stay unchanged.

The manual images use docs/manual/assets, with provenance in SOURCES.md. The homepage Library (local paths masked), Spectrum, editor, ReaSonicator and Play images are individual optimized crops from the owner's product board. The portrait uses an optimized square crop and CSS duotone and screen texture. Barlow Condensed and IBM Plex Sans are self-hosted Latin subsets with their OFL notices.

The Cloud demo uses the owner's map screenshot, without sample data. From the 1170 by 574 map area, keep pixels with peak RGB above 104 and channel spread above 32. Sample in row order with seed 7, multiplying by 16807 modulo 2147483647 at each pixel and accepting residues below 17 modulo 101. The tuples hold x, y, color and radius in map units. Rendering normalizes brightness and scales the 220-unit native lens with the map. This approximates neighborhoods, not the original catalog. Ambient sway is omitted. Hover is silent.

## Local review

- [x] Typst adapter and pilot chapters
- [x] Home, formats, author and external destinations
- [x] Screenshot tour with five Library targets
- [x] Canvas lens and static fallback
- [x] Six parts and five appendices
- [x] Local build, unit and Chrome checks

Chrome uses desktop widths, a 640 CSS pixel layout equivalent to a 1280px window at 200%, and emulated touch. Physical devices and browser UI zoom require separate verification. The supplied Ko-fi URL returned HTTP 403 to the automated check.
