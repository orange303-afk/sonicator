import test from "node:test";
import assert from "node:assert/strict";
import fs from "node:fs";
import { load } from "cheerio";
import { book, compile } from "../manual.mjs";
test("source parity", () => {
  assert.equal(new Set(book.map((b) => b.part)).size, 7);
  for (const entry of book) {
    const input = fs.readFileSync("../docs/manual/" + entry.file, "utf8");
    const $ = load(compile(entry));
    for (const [macro, selector] of Object.entries({
      section: "h2",
      "data-table": "table",
      warning: ".Warning",
      note: ".Note",
      tip: ".Tip",
      keys: "kbd",
      "(?:shot|plate|image)": "img",
    })) {
      assert.equal(
        $(selector).length,
        input.match(new RegExp("#" + macro + "\\b", "g"))?.length || 0,
        entry.file + " " + selector,
      );
    }
    if (entry.file.startsWith("chapters"))
      assert($(".lead").text().length > 0, entry.file);
  }
});
