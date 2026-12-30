import { guides } from "../guides.mjs";
import { guideIndex, chapterGuides, renderGuide } from "../guide-layout.mjs";
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { load } from "cheerio";
import { book, version } from "../manual.mjs";
import { head, sitemap } from "../seo.mjs";

const pages = [{ key: "home", url: "/" }, ...book, ...guides];
const origin = "https://sonicator.app";
const repo = "https://github.com/orange303-afk/sonicator";

test("the sitemap contains each public page once", () => {
  const xml = load(sitemap(pages), { xml: true });
  assert.equal(xml("urlset").attr("xmlns"), "http://www.sitemaps.org/schemas/sitemap/0.9");
  assert.deepEqual(xml("url > loc").toArray().map(el => xml(el).text()),
    pages.map(p => origin + p.url));
});

test("unique metadata and consistent social previews for all pages", () => {
  const titles = new Set(), descriptions = new Set();
  for (const page of pages) {
    const $ = load(head(page, version, repo));
    const title = $("title").text();
    const description = $('meta[name="description"]').attr("content");
    assert(title.includes("SONICATOR") && description, page.key);
    titles.add(title);
    descriptions.add(description);
    const canonical = origin + page.url;
    assert.equal($('link[rel="canonical"]').attr("href"), canonical);
    for (const [field, value] of Object.entries({ title, description, url: canonical, image: origin + "/" + (page.image ?? "library") + ".webp" })) {
      assert.equal($('meta[property="og:' + field + '"]').attr("content"), value);
    }
    const schema = JSON.parse($('script[type="application/ld+json"]').text());
    assert.equal(schema.url, canonical);
    assert.equal(schema.description, description);
    const image = page.image ?? "library";
    assert(fs.existsSync("media/" + image + ".webp") ||
      fs.existsSync("../docs/manual/assets/" + image + ".png"));
    if (page.key === "home") {
      assert.equal(schema["@type"], "SoftwareApplication");
      assert.equal(schema.downloadUrl, repo + "/releases/tag/v" + version);
      assert.equal(schema.softwareVersion, version);
      assert.equal(schema.offers.price, 0);
    } else assert.equal(schema["@type"], "TechArticle");
  }
  assert.equal(titles.size, pages.length);
  assert.equal(descriptions.size, pages.length);
});

test("each guide is reachable from home and its chapter and links to related tasks", () => {
  const index = load(guideIndex());
  const urls = new Set(guides.map(g => g.url));
  assert.equal(urls.size, guides.length);
  assert.equal(index("a").length, guides.length);
  for (const guide of guides) {
    const selector = 'a[href="' + guide.url + '"]';
    assert.equal(index(selector).length, 1);
    const chapter = "/manual/" + guide.manual.split("#")[0];
    assert(book.some(b => b.url === chapter));
    assert.equal(load(chapterGuides(chapter))(selector).length, 1);
    const $ = load(renderGuide(guide, () => "", repo, version));
    assert.equal($("h1").text(), guide.title);
    assert($("ol li").length >= 3);
    assert($('a[href="/manual/' + guide.manual + '"]').length);
    assert.equal(new Set(guide.related).size, 2);
    for (const key of guide.related) {
      assert(key !== guide.key && urls.has("/" + key + "/"));
      assert.equal($('footer a[href="/' + key + '/"]').length, 1);
    }
    if (guide.key === "linux") {
      assert.equal($(".guide-downloads a").length, 2);
      assert($(".install").text().includes(version));
    }
  }
});
