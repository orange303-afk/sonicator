import test from "node:test";
import assert from "node:assert/strict";
import { book, compile, anchor } from "../manual.mjs";
test("book", () => {
  assert.equal(book.length, 30);
  for (const [i, needle] of [
    [10, "selecting-a-range"],
    [2, "analysis-card"],
    [27, "<td>"],
    [11, "<kbd>"],
  ])
    assert.ok(compile(book[i]).includes(needle), book[i].file);
  for (const bad of ["#unknown()", '#shot("/missing.png",[x])'])
    assert.throws(() => compile(book[10], bad), /11-selection/);
  const ids = new Set();
  assert.equal(anchor("Example", ids), "example");
  assert.equal(anchor("Example", ids), "example-2");
});
