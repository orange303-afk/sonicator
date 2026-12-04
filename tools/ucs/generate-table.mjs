// Regenerates core/ucs/UcsTable.inc from resources/ucs/ucs_v8.2.1.tsv.
//
// The TSV is the published UCS v8.2.1 list reduced to the four columns the application reads:
// Category, SubCategory, CatID, CatShort. Keep the published spelling of every CatID: it is the
// identity a catalog stores and a file name carries.
//
//   node tools/ucs/generate-table.mjs
import { readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const root = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const source = join(root, "resources", "ucs", "ucs_v8.2.1.tsv");
const target = join(root, "core", "ucs", "UcsTable.inc");

const rows = readFileSync(source, "utf8")
    .split(/\r?\n/)
    .filter(line => line.trim() !== "" && !line.startsWith("#"))
    .map((line, index) => {
        const fields = line.split("\t");
        if (fields.length !== 4) throw new Error(`line ${index + 1}: expected 4 columns`);
        if (fields.some(field => field.includes('"'))) throw new Error(`line ${index + 1}: quote in a field`);
        return fields;
    });

const seen = new Set();
for (const [, , catId] of rows)
{
    if (seen.has(catId)) throw new Error(`duplicate CatID ${catId}`);
    seen.add(catId);
}

const body = rows.map(fields => `    { "${fields[0]}", "${fields[1]}", "${fields[2]}", "${fields[3]}" },`)
                 .join("\n");
const text = [
    "// Generated from resources/ucs/ucs_v8.2.1.tsv: Category, SubCategory, CatID, CatShort.",
    "// Universal Category System 8.2.1, public domain (universalcategorysystem.com).",
    body,
    ""
].join("\n");

writeFileSync(target, text, "utf8");
console.log(`${rows.length} CatIDs written to ${target}`);
