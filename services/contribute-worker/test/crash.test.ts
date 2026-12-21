import { env } from "cloudflare:test";
import { expect, it } from "vitest";
import worker from "../src/crash";
import type { Env } from "../src/index";

const bindings = { CRASHES: (env as unknown as Env).CONTRIBUTE, CRASH_QUEUE_KEY: "test" };
const endpoint = "https://example.test/v1/crash";
let address = 0;
function request(extra = {}) {
  const body = JSON.stringify({ version: "0.8.1", os: "Windows", code: "11", fingerprint: "1234567890abcdef", ...extra });
  return new Request(endpoint, { method:"POST", body, headers: {"cf-connecting-ip": String(++address)} });
}
const headers = {authorization: "Bearer test"};
const list = () => worker.fetch(new Request(endpoint + "/queue", {headers}), bindings).then(r => r.json<{key:string}[]>());
it("rejects raw data and fails closed without queue credentials", async () => {
  expect((await worker.fetch(request(), {CRASHES: bindings.CRASHES})).status).toBe(503);
  expect((await worker.fetch(request({path: "private"}), bindings)).status).toBe(400);
  expect((await worker.fetch(request({version: "@mention"}), bindings)).status).toBe(400);
  expect((await worker.fetch(new Request(endpoint + "/queue"), bindings)).status).toBe(403);
});
it("groups repeats, acknowledges the issue and coalesces same-day duplicates", async () => {
  for (let i=0; i<3; ++i) expect((await worker.fetch(request(), bindings)).status).toBe(204);
  const jobs = await list();
  expect(jobs).toHaveLength(1);
  const ack = new Request(endpoint + "/queue?number=42&key=" + jobs[0].key, {headers, method:"POST"});
  expect((await worker.fetch(ack, bindings)).status).toBe(204);
  expect((await worker.fetch(request(), bindings)).status).toBe(204);
  expect(await list()).toHaveLength(0);
  expect(await (await bindings.CRASHES.get("issues/" + jobs[0].key))?.text()).toBe("42");
});
