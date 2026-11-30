import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";

const runner = process.argv[2];
const tmp = mkdtempSync(path.join(tmpdir(), "lvp-source-"));
function render(example, args) {
  const dir = path.isAbsolute(example) ? example : "examples/" + example;
  return execFileSync(
    runner,
    [
      "--manifest",
      dir + "/plus.project.json",
      "--model",
      dir + "/model.xml",
      "--ui",
      dir + "/dashboard.xml",
      "--out",
      tmp + "/out.ppm",
      ...args,
    ],
    { encoding: "utf8", stdio: ["ignore", "pipe", "pipe"] },
  );
}
try {
  const drive = ["--replay", "examples/vehicle/drive.jsonl", "--at"];
  assert.match(render("vehicle", [...drive, "0"]), /^vehicle.speed\t0\t0/m);
  const parked = readFileSync(tmp + "/out.ppm");
  assert.match(render("vehicle", [...drive, "3000"]), /^vehicle.speed\t75\t0/m);
  assert.ok(!parked.equals(readFileSync(tmp + "/out.ppm")));
  const replay = tmp + "/data.jsonl";
  if (process.argv[3] === "native") {
    assert.throws(
      () => render("energy-console", []),
      /unsupported native model element/,
    );
    writeFileSync(
      tmp + "/plus.project.json",
      readFileSync("examples/vehicle/plus.project.json"),
    );
    const page =
      '<dashboard version="1"><page id="sample"><text id="label" text="Test &amp; 界面"/></page></dashboard>';
    writeFileSync(tmp + "/dashboard.xml", page);
    writeFileSync(
      tmp + "/model.xml",
      '<model version="1"><computed name="lazy" expression="false &amp;&amp; 1/0"/><signal name="test" type="integer"/></model>',
    );
    writeFileSync(
      replay,
      Array.from({ length: 500 }, (_, i) =>
        JSON.stringify({ atMs: i, values: { test: i } }),
      ).join("\n"),
    );
    const observed = render(tmp, ["--replay", replay, "--at", "325"]);
    assert.match(observed, /^test\t325\t0/m);
    assert.match(observed, /^lazy\t0\t0/m);
    assert.ok(!parked.equals(readFileSync(tmp + "/out.ppm")));
    for (const [xml, reason] of [
      [page.replace('id="label"', 'id="sample"'), /duplicate node id/],
      ["<!DOCTYPE dashboard>" + page, /DOCTYPE/],
      [page.replace("</page>", ""), /mismatched tag/],
      [
        page.replace('text="Test', 'width="99999999" text="Test'),
        /invalid widget size/,
      ],
    ]) {
      writeFileSync(tmp + "/dashboard.xml", xml);
      assert.throws(() => render(tmp, []), reason);
    }
  } else {
    writeFileSync(replay, '{"atMs":0,"values":{"stress":true}}\n');
    assert.match(
      render("energy-console", ["--replay", replay]),
      /^stress\t1\t0/m,
    );
    assert.ok(!parked.equals(readFileSync(tmp + "/out.ppm")));
  }
  writeFileSync(replay, '{"atMs":0,"values":{"missing":123}}\n');
  assert.throws(
    () => render("vehicle", ["--replay", replay]),
    /Invalid replay signal/,
  );
} finally {
  rmSync(tmp, { recursive: true, force: true });
}
