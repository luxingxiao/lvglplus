import type { ProjectIR, ReplayRecord, ValueType } from "./types.js";

export function validateValue(
  type: ValueType,
  value: unknown,
  choices?: string[],
): boolean {
  if (type === "string")
    return (
      typeof value === "string" && new TextEncoder().encode(value).length <= 255
    );
  if (type === "boolean")
    return typeof value === "boolean" || value === 0 || value === 1;
  if (typeof value !== "number" || !Number.isFinite(value)) return false;
  if (type === "integer" || type === "enum") {
    if (!Number.isInteger(value) || Math.abs(value) > 2147483647) return false;
  }
  return type !== "enum" || (value >= 0 && value < (choices?.length ?? 0));
}
export function parseReplay(text: string, ir: ProjectIR): ReplayRecord[] {
  const rows = text
    .split(/\r?\n/)
    .filter((l) => l.trim())
    .map((line, index) => {
      const row = JSON.parse(line) as ReplayRecord;
      if (
        !Number.isFinite(row.atMs) ||
        row.atMs < 0 ||
        !row.values ||
        typeof row.values !== "object" ||
        Array.isArray(row.values)
      )
        throw new Error(`Invalid replay record at line ${index + 1}`);
      for (const [name, value] of Object.entries(row.values)) {
        const signal = ir.signals.find((s) => s.name === name);
        if (
          !signal ||
          signal.derived ||
          !validateValue(signal.type, value, signal.choices)
        )
          throw new Error(`Invalid replay signal ${name} at line ${index + 1}`);
      }
      for (const [name, q] of Object.entries(row.qualities ?? {}))
        if (
          !(name in row.values) ||
          !["valid", "stale", "invalid", "disconnected"].includes(q)
        )
          throw new Error("Invalid replay quality");
      for (const [name, t] of Object.entries(row.timestamps ?? {}))
        if (
          !(name in row.values) ||
          !Number.isFinite(t) ||
          t < 0 ||
          t > row.atMs
        )
          throw new Error("Invalid replay timestamp");
      return row;
    });
  for (let i = 1; i < rows.length; i++)
    if (rows[i].atMs < rows[i - 1].atMs)
      throw new Error("Replay timestamps must be nondecreasing");
  return rows;
}
