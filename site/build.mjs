import { comparisonIndex, comparisons, comparisonPages } from "./comparisons.mjs";
import { renderIndex, renderComparison } from "./compare-layout.mjs";
import { guides } from "./guides.mjs";
import { chapterGuides, renderGuide } from "./guide-layout.mjs";
import { head, origin, sitemap } from "./seo.mjs";
import fs from "node:fs";
import sharp from "sharp";
import { load } from "cheerio";
import { book, compile, version } from "./manual.mjs";
import { home } from "./home.mjs";
const appVersion = fs.readFileSync("../CMakeLists.txt", "utf8")
  .match(/project\(Sonicator VERSION ([\d.]+)/)?.[1];
if (appVersion !== version || (process.env.RELEASE_TAG && process.env.RELEASE_TAG !== "v" + version))
  throw Error("Manual, release tag and application versions must agree");
const allowed = new Set();
function output(name) {
  allowed.add(name);
  return "dist/" + name;
}
const out = "dist/",
  copy = (src, name) => fs.copyFileSync(src, output(name));
fs.mkdirSync(out, { recursive: true });
for (const f of [
  "tokens.css",
  "base.css",
  "src/site.css",
  "src/cloud.mjs",
  "src/lens.mjs",
  "src/ui.mjs",
  "media/points.json",
])
  copy(f, f.split("/").pop());
for (const [name, w] of [
  ["ibm-plex-sans", 400],
  ["ibm-plex-sans", 600],
  ["barlow-condensed", 800],
]) {
  const dir = "node_modules/@fontsource/" + name + "/";
  copy(dir + "files/" + name + "-latin-" + w + "-normal.woff2", w + ".woff2");
  copy(dir + "LICENSE", name + "-license.txt");
}
const images = {};
for (const b of book) {
  const $ = load(compile(b), null, false);
  $("div:has(> img)").each((_, e) => {
    $(e).children("p").wrapInner("<figcaption/>").children().unwrap();
    $(e).wrapInner("<figure/>").children().unwrap();
  });
  $("img").each((_, e) => {
    let name = $(e).attr("src").split("/").pop().slice(0, -4);
    images[name] = "../docs/manual/assets/" + name + ".png";
    $(e).attr("data-name", name);
  });
  b.$ = $;
}
for (const n of ["library", "spectrum", "quick", "play", "reaper", "ilya"])
  images[n] = "media/" + n + ".webp";
images.logo = "../resources/branding/logo-silver.png";
const dims = {};
for (const [n, file] of Object.entries(images)) {
  let target = output(n + ".webp");
  if (file.endsWith("webp")) copy(file, n + ".webp");
  else
    await sharp(file)
      .resize({ width: n === "logo" ? 720 : 2800, withoutEnlargement: true })
      .webp({ quality: 91 })
      .toFile(target);
  let { width, height } = await sharp(target).metadata();
  dims[n] = `width="${width}" height="${height}"`;
  if (width > 900) {
    await sharp(target)
      .resize(900)
      .webp({ quality: 89 })
      .toFile(output(n + "-sm.webp"));
    dims[n] +=
      ` srcset="/${n}-sm.webp 900w, /${n}.webp ${width}w" sizes="(max-width: 900px) 94vw, ${["library", "spectrum", "workspace"].includes(n) ? "1350" : "910"}px"`;
  }
}
function img(n, alt, lazy = true) {
  if (!dims[n]) throw Error(n);
  return `<img src="/${n}.webp" ${dims[n]} alt="${alt}" ${lazy ? 'loading="lazy"' : ""}>`;
}
const repo = "https://github.com/orange303-afk/sonicator";
function page(entry, body) {
  const { url } = entry;
  const dir = "dist" + url;
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(
    output(url.slice(1) + "index.html"),
    `<!doctype html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">${head(entry, version, repo)}<link rel="stylesheet" href="/site.css"><script type="module" src="/ui.mjs"></script></head><body class="container"><header><a href="/">${img("logo", "SONICATOR home", false)}</a><nav><a href="/#explore">Explore</a><a href="/#formats">Formats</a><a href="/#guides">Guides</a><a href="/compare/">Compare</a><a href="/manual/">Manual</a><a href="/#about">About</a></nav><a class="cta" href="${repo}/releases/tag/v${version}">Download for free <svg width="16" height="16" viewBox="0 0 16 16" aria-hidden="true"><path d="M2 14L14 2M3 2H14V13" fill="none" stroke="currentColor" stroke-width="2"/></svg></a></header>${body}</body></html>`,
  );
}
const homepage = { key: "home", url: "/" };
const pages = [homepage, ...book, ...guides, ...comparisonPages];
fs.writeFileSync(output("sitemap.xml"), sitemap(pages));
fs.writeFileSync(output("robots.txt"), "User-agent: *\nAllow: /\n\nSitemap: " + origin + "/sitemap.xml\n");
page(homepage, home(img, repo, version));
page(comparisonIndex, renderIndex());
for (const item of comparisons) page(item, renderComparison(item, img));
for (const guide of guides) page(guide, renderGuide(guide, img, repo, version));

for (const [i, b] of book.entries()) {
  const $ = b.$;
  $("img").each((_, e) => {
    const n = $(e).attr("data-name");
    if (!$(e).closest("figure").find("figcaption").text())
      throw Error(b.file + " missing caption " + n);
    $(e).replaceWith(
      `<a href="/${n}.webp" aria-label="Enlarge ${n}">${img(n, n.replaceAll("-", " "))}</a>`,
    );
  });
  $("table").wrap('<div class="scroll" tabindex="0"/>');
  $("h2").attr("tabindex", "-1");
  $("p,li,aside,td")
    .contents()
    .each((_, e) => {
      if (e.type !== "text") return;
      const html = $.html(e)
        .replace(
          /chapters (\d+)(\s+and\s+|–)(\d+)/gi,
          (label, first, sep, last) =>
            label.slice(0, 9) +
            [first, last]
              .map((n) => `<a href="${book[n - 1].url}">${n}</a>`)
              .join(sep),
        )
        .replace(/\b(chapter|appendix) (\d+|[A-E])\b/gi, (label, kind, num) => {
          const ref =
            book[
              kind.toLowerCase() === "chapter"
                ? Number(num) - 1
                : 25 + num.charCodeAt(0) - 65
            ];
          if (!ref) throw Error(b.file + " " + label);
          return `<a href="${ref.url}">${label}</a>`;
        });
      $(e).replaceWith(html);
    });
  const index = Object.entries(Object.groupBy(book, (item) => item.part))
    .map(
      ([part, entries]) =>
        `<details ${part === b.part ? "open" : ""}><summary>${part}</summary>${entries
          .map(
            (item) =>
              `<a href="${item.url}" ${item === b ? 'aria-current="page"' : ""}>${item.title}</a>` +
              (item === b
                ? $("h2")
                    .toArray()
                    .map((h) => `<a href="#${h.attribs.id}">${$(h).html()}</a>`)
                    .join("")
                : ""),
          )
          .join("")}</details>`,
    )
    .join("");
  const adjacent = (item, rel) =>
    item
      ? `<a rel="${rel}" href="${item.url}">${rel === "prev" ? "Previous" : "Next"} / ${item.title}</a>`
      : "";
  page(
    b,
    `<main class="book"><details class="toc" open><summary>Contents</summary><strong>Manual / ${version}</strong><a href="${repo}/releases/download/v${version}/sonicator-manual.pdf">Download PDF</a>${index}</details><article>${$.html()}${chapterGuides(b.url)}<footer>${adjacent(book[i - 1], "prev")}${adjacent(book[i + 1], "next")}</footer></article></main><dialog aria-label="Enlarged screenshot"><button>Close</button><img alt=""></dialog>`,
  );
}
for (const { url } of pages) {
  const $ = load(fs.readFileSync("dist" + url + "index.html"));
  $("a, img[src], link, script[src]").each((_, el) => {
    const href = el.attribs.href || el.attribs.src;
    if (href.startsWith("https://")) return;
    const { pathname, hash } = new URL(href, "http://localhost" + url);
    const file =
      "dist" + pathname + (pathname.endsWith("/") ? "index.html" : "");
    if (
      !fs.existsSync(file) ||
      (hash &&
        !fs.readFileSync(file, "utf8").includes('id="' + hash.slice(1) + '"'))
    )
      throw Error(url + " " + href);
  });
}
console.log(pages.length, "pages, including", guides.length, "guides, local links checked");

for (const path of fs.readdirSync(out, { recursive: true })) {
  const stat = fs.lstatSync(out + path);
  if (
    stat.isSymbolicLink() ||
    (!stat.isDirectory() && !allowed.has(path.replaceAll("\\", "/")))
  )
    throw Error("Unexpected public file: " + path);
}
