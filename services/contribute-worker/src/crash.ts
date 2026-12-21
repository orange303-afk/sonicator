export interface CrashEnv {
  CRASHES: R2Bucket;
  CRASH_QUEUE_KEY?: string;
}

const reply = (status: number) => new Response(null, { status });
const keyPattern = /^\d{1,4}\.\d{1,4}\.\d{1,4}\/(Windows|macOS|Linux)\/\d{1,10}\/[0-9a-f]{16}$/;
const once = { onlyIf: { etagDoesNotMatch: "*" } };

async function queue(request: Request, env: CrashEnv, url: URL) {
  const given = new TextEncoder().encode(request.headers.get("authorization") || "");
  const expected = new TextEncoder().encode("Bearer " + env.CRASH_QUEUE_KEY);
  if (given.length !== expected.length || !crypto.subtle.timingSafeEqual(given, expected))
    return reply(403);
  const bucket = env.CRASHES;
  if (request.method === "GET") {
    const pending = await bucket.list({ prefix:"pending/", limit:20 });
    const jobs = await Promise.all(pending.objects.map(async item => {
      const key = item.key.slice("pending/".length);
      const issue = await bucket.get("issues/" + key);
      return { key, number: issue ? await issue.text() : null, day: item.uploaded.toISOString().slice(0,10) };
    }));
    return Response.json(jobs, {headers: {"Cache-Control": "no-store"}});
  }
  if (request.method !== "POST") return reply(405);
  const key = url.searchParams.get("key") ?? "";
  const number = url.searchParams.get("number") ?? "";
  if (!keyPattern.test(key) || !/^[1-9]\d{0,9}$/.test(number)) return reply(400);
  const job = await bucket.head("pending/" + key);
  if (!job) return reply(404);
  await bucket.put("issues/" + key, number);
  await bucket.delete("pending/" + key);
  return reply(204);
}

const hits = new Map<string, number>();
async function receiveCrash(request: Request, env: CrashEnv): Promise<Response> {
  if (request.method !== "POST") return reply(405);
  const ip = request.headers.get("cf-connecting-ip") || "unknown";
  const now = Date.now();
  if (hits.size > 4096) hits.clear();
  if ((hits.get(ip) ?? 0) > now) return reply(429);
  hits.set(ip, now + 30000);
  const bytes = Number(request.headers.get("content-length"));
  if (bytes > 512 || !request.body) return reply(413);
  const reader = request.body.getReader();
  const buffer = new Uint8Array(512);
  let length = 0;
  while (true) {
    const { done, value } = await reader.read();
    if (done) break;
    if (length + value.length > buffer.length) {
      await reader.cancel();
      return reply(413);
    }
    buffer.set(value, length);
    length += value.length;
  }
  let data: Record<string, unknown>;
  try { data = JSON.parse(new TextDecoder().decode(buffer.subarray(0, length))); }
  catch { return reply(400); }
  if (!data || typeof data !== "object" || Object.keys(data).length !== 4) return reply(400);
  const { version, os, code, fingerprint } = data;
  if (typeof version !== "string" || !/^\d{1,4}\.\d{1,4}\.\d{1,4}$/.test(version)
      || typeof os !== "string" || !["macOS","Windows","Linux"].includes(os)
      || typeof code !== "string" || !/^\d{1,10}$/.test(code)
      || typeof fingerprint !== "string" || !/^[0-9a-f]{16}$/.test(fingerprint)) return reply(400);

  const bucket = env.CRASHES;
  const key = [version, os, code, fingerprint].join("/");
  if (!keyPattern.test(key)) return reply(400);
  const day = new Date().toISOString().slice(0,10);
  if (await bucket.head("pending/" + key)) return reply(204);
  const issue = await bucket.head("issues/" + key);
  if (issue && issue.uploaded.toISOString().startsWith(day)) return reply(204);
  // Separate daily quotas. Repeated crashes do not consume new-issue slots.
  const prefix = "quota/" + day + (issue ? "/repeat/" : "/new/");
  const cap = issue ? 30 : 10;
  const slots = await bucket.list({prefix, limit:cap});
  if (slots.objects.length >= cap) return reply(429);
  if (!await bucket.put(prefix + slots.objects.length, key, once)) return reply(429);
  await bucket.put("pending/" + key, "", once);
  return reply(204);
}

export default {
  async fetch(request: Request, env: CrashEnv): Promise<Response> {
    const url = new URL(request.url);
    if (!env.CRASH_QUEUE_KEY) return reply(503);
    if (url.pathname === "/v1/crash/queue") return queue(request, env, url);
    if (url.pathname === "/v1/crash") return receiveCrash(request, env);
    return reply(404);
  },
};
