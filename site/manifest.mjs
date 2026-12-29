import fs from "node:fs";
import { createHash } from "node:crypto";
import { version } from "./manual.mjs";

const manifest = {};
for (const name of fs.readdirSync("dist", { recursive: true }).sort()) {
  const file = "dist/" + name;
  const stat = fs.lstatSync(file);
  if (stat.isDirectory()) continue;
  if (!stat.isFile()) throw Error("Unexpected asset " + name);
  const bytes = fs.readFileSync(file);
  const hash = createHash("sha256").update(bytes).digest("hex").slice(0, 32);
  manifest["/" + name.replaceAll("\\", "/")] = { hash, size: bytes.length };
}
const dir = "../outputs/site-" + version;
fs.mkdirSync(dir, { recursive: true });
fs.writeFileSync(dir + "/manifest.json", JSON.stringify({ manifest }, null, 2));
console.log("Cloudflare asset manifest", dir, Object.keys(manifest).length, "files");
