import { comparisonPages, comparisonIndex, comparisons, reviewed } from "../comparisons.mjs";
import { compareHome, renderIndex, renderComparison } from "../compare-layout.mjs";
import { guides } from "../guides.mjs";
import { guideIndex, chapterGuides, renderGuide } from "../guide-layout.mjs";
import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { load } from "cheerio";
import { book, version } from "../manual.mjs";
import { head, sitemap } from "../seo.mjs";

const pages = [{ key: "home", url: "/" }, ...book, ...guides, ...comparisonPages];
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
    } else if (page === comparisonIndex) {
      assert.equal(schema["@type"], "CollectionPage");
      assert.deepEqual(schema.mainEntity.itemListElement.map(i => i.url),
        comparisons.map(c => origin + c.url));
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
    for (const c of comparisons) {
      assert.equal($('aside a[href="' + c.url + '"]').length, Number(c.guides.includes(guide.key)));
    }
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

test("comparison pages have consistent prices, sources, navigation and structured data", () => {
  const home = load(compareHome());
  const index = load(renderIndex());
  assert.equal(comparisons.length, 6);
  assert.equal(new Set(pages.map(page => page.url)).size, pages.length);
  assert.equal(home('a[href="/compare/"]').length, 1);
  for (const c of comparisons) {
    for (const $ of [home, index]) assert.equal($('a[href="' + c.url + '"]').length, 1);
    assert(index('a[href="' + c.url + '"]').text().includes(c.decision));
    const $ = load(renderComparison(c, () => ""));
    assert.equal($("h1").text(), c.title);
    assert.equal($("thead th").last().text(), c.name);
    assert.equal($("tbody tr").length, c.rows.length);
    assert.equal($("tbody th").last().text(), "Price");
    assert.equal($("tbody td").length, 2 * c.rows.length);
    assert.equal($("time").first().attr("datetime"), reviewed);
    assert.equal($(".compare-example a[href$='/']").length, 2);
    assert.equal($("#sources a[href^='/manual/']").length, 1);
    const external = $("#sources a[href^='https://']").toArray().map(a => a.attribs.href);
    const data = JSON.parse(load(head(c, version, repo))("script").text());
    assert(external.length > 0);
    assert.deepEqual(external, data.citation);
    assert.equal(data.mentions.name, c.name);
    assert.equal($("footer a").length, comparisons.length);
    assert.equal($('footer a[href="' + c.url + '"]').length, 0);
  }
});
