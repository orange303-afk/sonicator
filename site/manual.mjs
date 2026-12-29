import fs from "node:fs";
import { execFileSync } from "node:child_process";
import { load } from "cheerio";
const read = (f) => fs.readFileSync(f, "utf8"),
  root = "../docs/manual/";
const slugs =
  "what-it-is installing workspace folders table search tags autotag metadata preview selection editor split-extract cloud rex-sf2 instruments trackers legacy disc dragging batch plugin settings hotkeys troubleshooting shortcuts search-syntax formats files glossary".split(
    " ",
  );
const source = read(root + "manual.typ");
export const version = source.match(/#let version = "([^"]+)/)[1],
  book = [];
let part;
for (const [, group, file] of source.matchAll(
  /^#part\(\d+, "([^"]+)"|^#include "([^"]+)"/gm,
)) {
  if (group) {
    part = group;
    continue;
  }
  const slug = file
    .split("/")[1]
    .slice(file.startsWith("chapters") ? 3 : 2, -4);
  const key = file.startsWith("appendices/B-") ? "search-syntax" : slug;
  if (!slugs.includes(key) || book.some((b) => b.key === key))
    throw Error(file);
  book.push({
    file,
    key,
    part: file.startsWith("appendices") ? "Reference" : part,
    url: "/manual/" + (key === slugs[0] ? "" : key + "/"),
  });
}
if (book.length !== slugs.length) throw Error("Missing manual entry");
export function anchor(title, ids) {
  const base = title
    .toLowerCase()
    .replace(/[^a-z0-9]+/g, "-")
    .replace(/^-|-$/g, "");
  let id = base,
    n = 1;
  while (ids.has(id)) id = base + "-" + ++n;
  ids.add(id);
  return id;
}
export function compile(entry, extra = "") {
  try {
    const input =
      read(root + entry.file).replace(
        '#import "../style.typ": *',
        read("adapter.typ"),
      ) +
      "\n" +
      extra;
    const html = execFileSync(
      "typst",
      ["compile", "--features", "html", "--format", "html", "-", "-"],
      { input, encoding: "utf8", stdio: "pipe" },
    );
    const $ = load(
        html.replace(/(<\/?h)([23])\b/g, (_, tag, num) => tag + (num - 1)),
      ),
      ids = new Set();
    entry.title = $("h1").text();
    if ($("h1").length !== 1 || !entry.title) throw Error("Missing title");
    $("h2,h3").each((i, h) => $(h).attr("id", anchor($(h).text(), ids)));
    $("img").each((i, h) => {
      const src = $(h).attr("src");
      if (
        !/^\/docs\/manual\/assets\/[\w-]+\.png$/.test(src) ||
        !fs.existsSync(".." + src)
      )
        throw Error(src);
    });
    return $("body").html();
  } catch (e) {
    throw Error(entry.file + " " + (e.stderr || e.message));
  }
}
