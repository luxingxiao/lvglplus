import { compile } from "../../packages/compiler/src/compiler.ts";
import { encodePackage } from "../../packages/compiler/src/generate.ts";
import { parseReplay } from "../../packages/compiler/src/replay.ts";

// QuickJS provides ECMAScript but does not require browser encoding APIs.
globalThis.TextEncoder ??= class {
  encode(text) {
    const bytes = [];
    for (const char of text) {
      const cp = char.codePointAt(0);
      if (cp < 128) bytes.push(cp);
      else if (cp < 2048) bytes.push(192 | (cp >> 6), 128 | (cp & 63));
      else if (cp < 65536) {
        const n = cp >= 0xd800 && cp <= 0xdfff ? 0xfffd : cp;
        bytes.push(224 | (n >> 12), 128 | ((n >> 6) & 63), 128 | (n & 63));
      } else
        bytes.push(
          240 | (cp >> 18),
          128 | ((cp >> 12) & 63),
          128 | ((cp >> 6) & 63),
          128 | (cp & 63),
        );
    }
    return Uint8Array.from(bytes);
  }
};
let frames, cursor;
globalThis.loadSource = (manifestText, ui, model, replay) => {
  const { ir, diagnostics } = compile({
    manifest: JSON.parse(manifestText),
    ui,
    model,
  });
  if (!ir) throw Error(diagnostics.map((d) => d.message).join("\n"));
  const quality = ["valid", "stale", "invalid", "disconnected"];
  frames = parseReplay(replay, ir).map((row) => {
    if (!Number.isSafeInteger(row.atMs)) throw Error("Invalid frame time");
    const updates = Object.entries(row.values).map(([name, value]) => {
      const time = row.timestamps?.[name] ?? row.atMs;
      if (
        !Number.isSafeInteger(time) ||
        (typeof value === "string" && value.includes("\0"))
      )
        throw Error("Invalid replay value or timestamp");
      return [
        ir.signals.findIndex((s) => s.name === name),
        value,
        time,
        quality.indexOf(row.qualities?.[name] ?? "valid"),
      ];
    });
    return { at: row.atMs, updates };
  });
  cursor = 0;
  return encodePackage(ir).buffer;
};
globalThis.advanceReplay = (now) => {
  while (cursor < frames.length && frames[cursor].at <= now) {
    const frame = frames[cursor++];
    beginFrame();
    for (const update of frame.updates) writeSignal(...update);
    finishFrame(frame.at);
  }
};
