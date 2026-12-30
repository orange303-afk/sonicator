import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { load } from "cheerio";
import { book, version } from "../manual.mjs";
import { head, sitemap } from "../seo.mjs";

const pages = [{ key: "home", url: "/" }, ...book];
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
    for (const [field, value] of Object.entries({ title, description, url: canonical, image: origin + "/library.webp" })) {
      assert.equal($('meta[property="og:' + field + '"]').attr("content"), value);
    }
    const schema = JSON.parse($('script[type="application/ld+json"]').text());
    assert.equal(schema.url, canonical);
    assert.equal(schema.description, description);
    assert(fs.existsSync("media/" + schema.image.split("/").pop()));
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
