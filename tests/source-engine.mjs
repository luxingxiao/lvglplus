import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";

const runner = process.argv[2];
const tmp = mkdtempSync(path.join(tmpdir(), "lvp-source-"));
function render(example, args) {
  const dir = "examples/" + example;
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
  writeFileSync(replay, '{"atMs":0,"values":{"stress":true}}\n');
  assert.match(
    render("energy-console", ["--replay", replay]),
    /^stress\t1\t0/m,
  );
  assert.ok(!parked.equals(readFileSync(tmp + "/out.ppm")));
  writeFileSync(replay, '{"atMs":0,"values":{"missing":123}}\n');
  assert.throws(
    () => render("vehicle", ["--replay", replay]),
    /Invalid replay signal/,
  );
} finally {
  rmSync(tmp, { recursive: true, force: true });
}
