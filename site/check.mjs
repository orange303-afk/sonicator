import { comparisonPages } from "./comparisons.mjs";
import { guides } from "./guides.mjs";
import assert from "node:assert/strict";
import fs from "node:fs";
import http from "node:http";
import { once } from "node:events";
import { spawn } from "node:child_process";
import { book, version } from "./manual.mjs";

const live = process.argv.includes("--live");
const release = "https://github.com/orange303-afk/sonicator/releases/";
const types = {
  html: "text/html", css: "text/css", mjs: "text/javascript", json: "application/json",
  woff2: "font/woff2", webp: "image/webp", txt: "text/plain", xml: "application/xml",
};
const files = new Map();
for (const name of fs.readdirSync("dist", { recursive: true })) {
  const file = "dist/" + name;
  if (!fs.statSync(file).isFile()) continue;
  const url = "/" + name.replaceAll("\\", "/").replace(/index\.html$/, "");
  files.set(url, file);
}
assert.equal(book.length, 30);
for (const { url } of [{url: "/"}, ...book, ...guides, ...comparisonPages]) {
  const html = fs.readFileSync(files.get(url), "utf8");
  assert(html.includes(release + "tag/v" + version), url);
  if (url.startsWith("/manual/")) {
    assert(html.includes("Manual / " + version), url);
    assert(html.includes(release + "download/v" + version + "/sonicator-manual.pdf"), url);
  } else if (url === "/") assert(html.includes("What’s new in " + version));
  else if (url.startsWith("/compare/")) assert(html.includes(
    url === "/compare/" ? 'class="compare-index"' : 'class="comparison"'), url);
  else assert(html.includes('class="guide"'), url);
}

const server = http.createServer((req, res) => {
  const file = files.get(new URL(req.url, "http://localhost").pathname);
  if (!file) return res.writeHead(404).end();
  res.setHeader("Content-Type", types[file.split(".").pop()]);
  fs.createReadStream(file).pipe(res);
});
if (!live) {
  server.listen(0, "127.0.0.1");
  await once(server, "listening");
}
const origin = live ? "https://sonicator.app" : "http://127.0.0.1:" + server.address().port;
try {
  if (live) {
    const pages = ["/", "/sitemap.xml", ...[...book, ...guides, ...comparisonPages].map(b => b.url)];
    // Cloudflare may prepend managed comments to robots.txt.
    const robots = await fetch(origin + "/robots.txt", { signal: AbortSignal.timeout(30000) });
    assert.equal(robots.status, 200);
    assert((await robots.text()).includes(fs.readFileSync(files.get("/robots.txt"), "utf8")));
    for (const host of ["http://sonicator.app", "https://www.sonicator.app", "http://www.sonicator.app"]) {
      const path = "/manual/?source=check";
      const r = await fetch(host + path, { redirect: "manual", signal: AbortSignal.timeout(15000) });
      assert.equal(r.status, 301);
      assert.equal(r.headers.get("location"), origin + path);
    }
    await Promise.all(Array.from({ length: 4 }, async () => {
      while (pages.length) {
        const path = pages.shift();
        const response = await fetch(origin + path, { signal: AbortSignal.timeout(30000) });
        assert.equal(response.status, 200, path);
        assert.equal(response.url, origin + path);
        const html = await response.text();
        assert(html === fs.readFileSync(files.get(path), "utf8"), "Unexpected live content at " + path);
      }
    }));
  }
  const test = spawn(process.execPath, ["tests/browser.mjs"], {
    stdio: "inherit", env: { ...process.env, SONICATOR_SITE_URL: origin }
  });
  const [code] = await once(test, "exit");
  assert.equal(code, 0);
  console.log(origin, version, "homepage, comparisons, guides and manual checked");
} finally {
  if (!live) server.close();
}
