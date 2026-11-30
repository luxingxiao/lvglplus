// Bundle the shared compiler once per firmware build, independent of the UI.
import { build } from "esbuild";
import { writeFileSync } from "node:fs";
const result = await build({
  entryPoints: ["sdk/source/engine.js"],
  bundle: true,
  format: "iife",
  minify: true,
  write: false,
  legalComments: "inline",
});
const chunks = result.outputFiles[0].contents;
const lines = [];
for (let i = 0; i < chunks.length; i += 32)
  lines.push(chunks.slice(i, i + 32).join(",") + ",");
writeFileSync(process.argv[2], lines.join("\n") + "\n0\n");
