import { comparisonPages } from "./comparisons.mjs";
import { guides } from "./guides.mjs";
import assert from "node:assert/strict";
import { setTimeout as sleep } from "node:timers/promises";

const tag = process.argv[2];
assert.match(tag ?? "", /^v\d+\.\d+\.\d+$/);
const version = tag.slice(1);
const origin = "https://sonicator.app";
const repo = "https://github.com/orange303-afk/sonicator/releases";
const pdf = repo + "/download/" + tag + "/sonicator-manual.pdf";

async function read(path) {
  const url = origin + path;
  const response = await fetch(url, { signal: AbortSignal.timeout(20000), redirect: "error" });
  assert.equal(response.status, 200, path);
  const html = await response.text();
  assert(html.includes('href="' + repo + '/tag/' + tag + '"'), path + " release link");
  assert(html.includes('rel="canonical" href="' + url + '"'), path + " canonical");
  assert(html.includes('property="og:url" content="' + url + '"'), path + " Open Graph URL");
  if (path === "/") {
    assert(html.includes('"softwareVersion":"' + version + '"'), "application metadata");
    assert(html.includes("What’s new in " + version), "homepage version");
    assert(html.includes('href="/manual/"'), "manual link");
  } else if (path.startsWith("/compare/")) {
    if (path === "/compare/") assert(html.includes('class="compare-index"'), path);
    else {
      assert(html.includes('class="compare-grid"'), path + " table");
      assert(html.includes('id="sources"'), path + " references");
    }
  } else if (!path.startsWith("/manual/")) {
    assert(html.includes('class="guide"'), path + " guide");
    assert(html.includes('href="/manual/'), path + " reference");
  } else {
    assert(html.includes("Manual / " + version + "<"), path + " version");
    assert(html.includes('href="' + pdf + '"'), path + " PDF link");
  }
  return html;
}

async function verify() {
  const home = await read("/");
  const toc = await read("/manual/");
  const pages = [...new Set([...toc.matchAll(/href="(\/manual\/[a-z0-9-]+\/)"/g)].map(m => m[1]))];
  assert.equal(pages.length, 29, "manual navigation");
  for (const { url } of [...guides, ...comparisonPages]) {
    assert(home.includes('href="' + url + '"'), url + " homepage link");
    pages.push(url);
  }
  const [map, robots] = await Promise.all(["/sitemap.xml", "/robots.txt"].map(async path => {
    const response = await fetch(origin + path, { signal: AbortSignal.timeout(20000), redirect: "error" });
    assert.equal(response.status, 200, path);
    return response.text();
  }));
  assert(robots.includes("Sitemap: " + origin + "/sitemap.xml"), "sitemap discovery");
  const locations = [...map.matchAll(/<loc>([^<]+)<\/loc>/g)].map(m => m[1]);
  assert.deepEqual(locations.sort(), ["/", "/manual/", ...pages].map(p => origin + p).sort());
  await Promise.all(Array.from({ length: 4 }, async () => {
    while (pages.length) await read(pages.shift());
  }));
  const r = await fetch(pdf, { method: "HEAD", signal: AbortSignal.timeout(30000) });
  assert.equal(r.status, 200, "release PDF");
  console.log("Verified", tag, "on the homepage, all comparisons, guides, 30 manual pages and the PDF download");
}

// The release event also starts Gumroad publication. Allow the website rollout
// and edge caches to catch up while the release operator runs the live checks.
const attempts = process.env.GITHUB_ACTIONS ? 40 : 1;
for (let i = 1; i <= attempts; ++i) {
  try {
    await verify();
    break;
  } catch (error) {
    if (i === attempts) throw error;
    console.log("Waiting for", tag, error.message);
    await sleep(30000);
  }
}
