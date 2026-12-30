import { comparisonPages } from "../comparisons.mjs";
import { guides } from "../guides.mjs";
import fs from "node:fs";
fs.mkdirSync("../outputs/site-review", { recursive: true });
import { chromium } from "playwright";
import assert from "node:assert/strict";
import { book } from "../manual.mjs";
const browser = await chromium.launch({ channel: "chrome" });
const baseURL = process.env.SONICATOR_SITE_URL || "http://127.0.0.1:4183";
const page = await browser.newPage({
  baseURL,
  viewport: { width: 1280, height: 800 },
});
page.setDefaultTimeout(3000);
const snap = async (name) =>
  page.screenshot({ path: "../outputs/site-review/" + name + ".png" });
await page.goto("/");
await page.evaluate(() => document.fonts.ready);
await snap("home");
const wave = page.getByRole("button", { name: "Preview a region" });
for (const zone of await page.locator(".zones button").all()) {
  await zone.hover();
  assert(
    await zone.evaluate((el) => {
      const r = el.getBoundingClientRect();
      return (
        document
          .elementFromPoint(r.x + r.width / 2, r.y + r.height / 2)
          .closest("button") === el
      );
    }),
  );
}
await wave.focus();
await page.keyboard.press("Enter");
await page.setViewportSize({ width: 980, height: 800 });
await page.setViewportSize({ width: 1280, height: 800 });
assert(await page.locator("#hint a").isVisible());
await page.keyboard.press("Escape");
assert(await page.locator("#hint").isHidden());
await wave.click();
await page.getByRole("button", { name: "Tags", exact: true }).click();
assert(await page.locator("#hint").isHidden());

const tab = (name) => page.getByRole("button", { name, exact: true });
await tab("Library").click();
await wave.click();
await page.locator("#hint a").click();
assert(page.url().endsWith("/manual/selection/#selecting-a-range"));
await page.goBack();
await page.goto("/#explore");
const before = await page.evaluate(() => scrollY);
await tab("Cloud").click();
assert.equal(await page.evaluate(() => scrollY), before);
assert(page.url().endsWith("#explore"));
assert.equal(
  await page.locator(".stage > img").getAttribute("src"),
  "/library.webp",
);
assert.equal(await page.locator('[data-mode="Spectrum"] img').count(), 1);
assert.deepEqual(
  await page
    .locator('[data-mode="DAW"] img')
    .evaluateAll((imgs) => imgs.map((img) => img.alt)),
  ["SONICATOR Play", "ReaSonicator"],
);
const canvas = page.locator("canvas");
await canvas.scrollIntoViewIfNeeded();
await canvas.hover({ position: { x: 180, y: 170 } });
await page.waitForTimeout(600);
await snap("cloud");
console.log(
  "Cloud frame ms",
  await page.evaluate(async () => {
    let times = [];
    for (let i = 0; i < 32; i++) {
      document.querySelector("canvas").dispatchEvent(
        new PointerEvent("pointermove", {
          pointerType: "mouse",
          clientX: 550 + i * 8,
          clientY: 480,
        }),
      );
      times.push(await new Promise(requestAnimationFrame));
    }
    return (times.at(-1) - times[0]) / 31;
  }),
);
page.on("pageerror", console.error);
await page.emulateMedia({ reducedMotion: "reduce" });
console.log(
  "reduced",
  await page.evaluate(
    () => matchMedia("(prefers-reduced-motion: reduce)").matches,
  ),
);
await page.waitForSelector("canvas", { state: "hidden" });
await page.goto("/manual/selection/#selecting-a-range");
await page.evaluate(() => document.fonts.ready);
await page.mouse.click(313, 320);
await snap("manual");
await page.locator("figure a").first().click();
assert(await page.locator("dialog").isVisible());
await page.keyboard.press("Escape");
assert(await page.locator("dialog").isHidden());
for (const width of [360, 390, 640, 768, 1280, 1920]) {
  await page.setViewportSize({ width, height: 800 });
  await page.goto("/");
  for (const mode of [
    "Tags",
    "Cloud",
    "Spectrum",
    "Edit",
    "Batch",
    "DAW",
    "Library",
  ]) {
    await tab(mode).click();
    assert(await page.locator('[data-mode="' + mode + '"]').isVisible());
    assert(
      await page.evaluate(() => document.body.scrollWidth <= innerWidth),
      width + " " + mode,
    );
  }
  if (width === 390) {
    await page.evaluate(() => scrollTo(0, 0));
    await snap("mobile");
  }
  for (const entry of comparisonPages) {
    await page.goto(entry.url);
    await page.evaluate(() => document.fonts.ready);
    assert(await page.evaluate(() =>
      document.body.scrollWidth <= innerWidth &&
      [...document.querySelectorAll(".compare-grid td, .compare-grid th, header nav")].every(el =>
        el.scrollWidth <= el.clientWidth + 1 && el.getBoundingClientRect().right <= innerWidth + 1)
    ), width + " " + entry.key);
    if ([360, 1280].includes(width) && ["compare", "adsr-sample-manager", "sononym"].includes(entry.key))
      await snap(entry.key + "-" + width);
  }
  for (const entry of guides) {
    await page.goto(entry.url);
    await page.evaluate(() => document.fonts.ready);
    assert(await page.evaluate(() =>
      document.body.scrollWidth <= innerWidth &&
      document.querySelector(".guide-visual img").naturalWidth > 0 &&
      document.querySelector("header nav").getBoundingClientRect().right <= innerWidth
    ), width + " " + entry.key);
    if ([390, 1280].includes(width) && ["reaper", "linux", "sample-manager"].includes(entry.key))
      await snap(entry.key + "-" + width);
  }
  for (const entry of book) {
    await page.goto(entry.url);
    assert(
      await page.evaluate(
        () =>
          document.body.scrollWidth <= innerWidth &&
          document.querySelector("article").scrollWidth <=
            document.querySelector("article").clientWidth + 1,
      ),
      width + " " + entry.key,
    );
    assert.equal(await page.locator("[aria-current=page]").count(), 1);
  }
  console.log(width, "passed");
}
const touch = await browser.newPage({
  baseURL,
  hasTouch: true,
  viewport: { width: 390, height: 820 },
});
await touch.goto("/");
await touch.getByRole("button", { name: "Preview a region" }).tap();
await touch.locator("#hint a").tap();
await touch.locator(".toc>summary").tap();
await touch.locator('.toc a[href="#selecting-a-range"]').tap();
assert(!(await touch.locator(".toc").evaluate((e) => e.open)));
const plain = await browser.newPage({
  baseURL,
  javaScriptEnabled: false,
  viewport: { width: 360, height: 800 },
});
await plain.goto("/");
assert(await plain.locator(".fallback").isVisible());
await plain.locator('header a[href="/#guides"]').click();
await plain.locator('#guides a[href="/reaper/"]').click();
await plain.locator('.guide-body a[href="/manual/plugin/#reasonicator-for-reaper"]').click();
assert(plain.url().endsWith("/manual/plugin/#reasonicator-for-reaper"));
await plain.locator('header a[href="/compare/"]').click();
await plain.locator('main a[href="/compare/sononym/"]').click();
assert.equal(await plain.locator(".compare-grid tbody tr").count(), 6);
await plain.locator('a[href="#sources"]').click();
assert(plain.url().endsWith("/compare/sononym/#sources"));
await plain.goto("/manual/selection/#selecting-a-range");
assert(
  await plain
    .locator("#selecting-a-range")
    .evaluate((h) => h.getBoundingClientRect().top < 200),
);
assert(
  await plain.locator("#selecting-a-range").evaluate((h) => {
    let r = h.getBoundingClientRect();
    return document.elementFromPoint(r.x + 5, r.y + 5) === h;
  }),
);
await browser.close();
