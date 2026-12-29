import test from "node:test";
import assert from "node:assert/strict";
import { mask, step } from "../src/lens.mjs";
test("lens", () => {
  assert.equal(mask(0, 0), 0);
  assert.equal(mask(0, 1), 1);
  assert.equal(mask(0.5, 1), 0.75 ** 3.1);
  assert.equal(mask(1, 1) + mask(2, 1), 0);
  for (let i = 1; i <= 100; i++)
    assert(mask(i / 100, 1) < mask((i - 1) / 100, 1));
  assert(Math.abs(1 - step(32) - (1 - step(16)) ** 2) < 1e-8);
});
