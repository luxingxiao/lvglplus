"""Validate real MCU messages against the upstream A2UI v1.0 JSON schemas."""
import argparse
import json
import subprocess
import sys
from pathlib import Path

from jsonschema import Draft202012Validator
from referencing import Registry, Resource
from referencing.jsonschema import DRAFT202012


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("schemas", type=Path)
    parser.add_argument("renderer")
    args = parser.parse_args()
    schemas = {path.stem: json.loads(path.read_text()) for path in args.schemas.glob("*.json")}
    catalog = json.loads(Path("examples/a2ui/catalog-cards.json").read_text())
    registry = Registry()
    for schema in schemas.values():
        if "$id" in schema:
            resource = Resource.from_contents(schema, default_specification=DRAFT202012)
            registry = registry.with_resource(schema["$id"], resource)
    # The upstream envelope resolves this conventional filename against its base URI.
    alias = "https://a2ui.org/specification/v1_0/catalog.json"
    registry = registry.with_resource(alias, Resource.from_contents({**catalog, "$id": alias}))

    def check(name, instance):
        Draft202012Validator(schemas[name], registry=registry).validate(instance)

    agent = [sys.executable, "examples/a2ui/agent.py", "--catalog", "cards"]
    initial = subprocess.check_output(agent, input=b"")
    packet = json.loads(subprocess.check_output([args.renderer, "--tap", "apply"], input=initial))
    reply = subprocess.check_output(agent, input=json.dumps(packet).encode() + b"\n").splitlines()[-1]
    check("catalog_definition", json.loads(Path("examples/a2ui/catalog.json").read_text()))
    check("catalog_definition", catalog)
    check("agent_to_renderer", {"version": "1.0", "createSurface": {
        "surfaceId": "weather", "catalogId": catalog["catalogId"], "components": [
            {"id": "root", "component": "Column", "style": "body", "children": ["icon", "level"]},
            {"id": "icon", "component": "Image", "asset": "sun"},
            {"id": "level", "component": "Slider", "min": 10, "max": 90, "value": {"@path": "/n"}}
        ]}})
    check("agent_to_renderer", json.loads(initial))
    check("agent_to_renderer", json.loads(reply))
    check("renderer_to_agent", packet["message"])
    check("renderer_capabilities", packet["metadata"]["a2uiRendererCapabilities"])
    check("renderer_data_model", packet["metadata"]["a2uiRendererDataModel"])
    print("A2UI 1.0 catalog, create, update, action, capabilities and data model passed.")


if __name__ == "__main__":
    main()
