#!/usr/bin/env python3
"""A2UI 1.0 agent. JSONL on stdio or a serial port; model access stays on the host."""
import argparse
import json
import os
from pathlib import Path
import sys
import time
import urllib.request

CATALOG = "urn:lvglplus:a2ui:mcu:1"
CARD_CATALOG = "urn:lvglplus:a2ui:mcu:2"
SURFACE = "controls"


def envelope(operation, **body):
    return {"version": "1.0", operation: {"surfaceId": SURFACE, **body}}


def initial(catalog_id=CATALOG):
    return [envelope("createSurface", catalogId=catalog_id, sendDataModel=True,
                     dataModel={"level": 40, "status": "Choose a level"},
                     components=[
                         {"id": "root", "component": "Column", "children": ["status", "level", "apply"]},
                         {"id": "status", "component": "Text", "text": {"@path": "/status"}},
                         {"id": "level", "component": "Slider", "value": {"@path": "/level"}},
                         {"id": "apply", "component": "Button", "child": "caption",
                          "action": {"event": {"name": "applyLevel", "context": {"level": {"@path": "/level"}}}}},
                         {"id": "caption", "component": "Text", "text": "Apply"},
                     ])]


def respond(packet):
    action = packet["message"]["action"]
    if action["surfaceId"] != SURFACE or action["name"] != "applyLevel":
        raise ValueError("Unexpected action")
    level = action["context"]["level"]
    if type(level) not in (int, float) or not 0 <= level <= 100:
        raise ValueError("Invalid level")
    return [envelope("updateDataModel", path="/status", value=f"Applied level {level:g}")]


class ModelAgent:
    """Use a configured chat-completions endpoint to generate UI and subsequent updates."""
    def __init__(self, endpoint, model, catalog_id=CATALOG):
        self.endpoint, self.model = endpoint, model
        filename = "catalog-cards.json" if catalog_id == CARD_CATALOG else "catalog.json"
        catalog = Path(__file__).with_name(filename).read_text()
        self.history = [{"role": "system", "content": (
            "Generate A2UI 1.0 for one MCU display. Respond with one JSON object containing a "
            "'messages' array of envelopes only. Use createSurface with catalogId "
            f"{catalog_id}, surfaceId controls, a root component named root, optional dataModel. "
            "Use updateComponents to upsert whole components and updateDataModel for changes. "
            "Buttons emit event.name and resolved event.context. Respond to taps with UI updates. "
            "Use only the supplied catalog. Use style and asset names only when the host supplies them. No functions. "
            "Never claim to control physical equipment. Catalog: " + catalog)}]

    def turn(self, content):
        messages = self.history + [{"role": "user", "content": content}]
        payload = json.dumps({"model": self.model, "messages": messages,
                              "response_format": {"type": "json_object"}}).encode()
        headers = {"Content-Type": "application/json"}
        if os.getenv("A2UI_API_KEY"):
            headers["Authorization"] = "Bearer " + os.environ["A2UI_API_KEY"]
        req = urllib.request.Request(self.endpoint, data=payload, headers=headers)
        with urllib.request.urlopen(req, timeout=60) as response:
            reply = json.load(response)["choices"][0]["message"]["content"]
        frames = json.loads(reply)["messages"]
        if not isinstance(frames, list) or not 1 <= len(frames) <= 16:
            raise ValueError("Expected 1..16 A2UI messages")
        self.history = [messages[0], *messages[1:3], *messages[3:][-12:], {"role": "assistant", "content": reply}]
        return frames


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", help="ESP-IDF console port (requires pyserial)")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--prompt", help="Generate the UI using A2UI_ENDPOINT and A2UI_MODEL")
    parser.add_argument("--catalog", choices=["base", "cards"],
                        help="Select a catalog explicitly. Default: negotiate on serial, base on stdio.")
    args = parser.parse_args()
    requested = {"base": CATALOG, "cards": CARD_CATALOG}.get(args.catalog)
    catalog_id = requested or CATALOG
    port = None
    if args.serial:
        import serial
        port = serial.Serial(args.serial, args.baud, timeout=1)
    reader = port or sys.stdin.buffer
    writer = port or sys.stdout.buffer

    def send(frames):
        wires = [json.dumps(frame, separators=(",", ":"), ensure_ascii=False).encode() for frame in frames]
        if any(len(wire) > 16384 for wire in wires):
            raise ValueError("Message exceeds 16 KiB")
        for wire in wires:
            writer.write(wire + b"\n")
            writer.flush()

    try:
        if port:
            deadline = time.monotonic() + 30
            while time.monotonic() < deadline:
                port.write(b"?a2ui\n")
                try:
                    ready = json.loads(port.readline())
                except (ValueError, UnicodeError):
                    continue
                if isinstance(ready, dict) and ready.get("ready"):
                    supported = ready["metadata"]["a2uiRendererCapabilities"]["1.0"]["supportedCatalogIds"]
                    if requested:
                        if requested not in supported:
                            raise RuntimeError("Device does not support the requested catalog")
                        catalog_id = requested
                    elif CARD_CATALOG in supported:
                        catalog_id = CARD_CATALOG
                    elif CATALOG in supported:
                        catalog_id = CATALOG
                    else:
                        continue
                    break
            else:
                raise RuntimeError("Device did not advertise the MCU catalog")
        agent = ModelAgent(os.environ["A2UI_ENDPOINT"], os.environ["A2UI_MODEL"], catalog_id) if args.prompt else None
        repairs = 0
        send(agent.turn(args.prompt) if agent else initial(catalog_id))
        while True:
            line = reader.readline()
            if not line:
                if port:
                    continue
                break
            try:
                packet = json.loads(line)
            except (UnicodeError, ValueError):
                if port:
                    print(line.decode(errors="replace").rstrip(), file=sys.stderr)
                    continue
                raise
            if not isinstance(packet, dict):
                continue
            if "error" in packet.get("message", {}):
                if not agent or repairs >= 3:
                    raise ValueError(packet["message"]["error"])
                repairs += 1
                send(agent.turn(json.dumps(packet)))
            elif "action" in packet.get("message", {}):
                repairs = 0
                send(agent.turn(json.dumps(packet, ensure_ascii=False)) if agent else respond(packet))
    finally:
        if port:
            port.close()


if __name__ == "__main__":
    main()
