"""Exercise two independent processes over a bidirectional JSONL transport."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

runner = sys.argv[1]
agent_cmd = [sys.executable, "examples/a2ui/agent.py"]
with tempfile.TemporaryDirectory() as tmp:
    first, final = Path(tmp) / "first.ppm", Path(tmp) / "final.ppm"
    with subprocess.Popen(agent_cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as agent:
        initial = agent.stdout.readline()
        subprocess.run([runner, "--tap", "level", "--out", first], input=initial, check=True)
        with subprocess.Popen([runner, "--tap", "level", "--tap", "apply", "--out", final],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE) as device:
            device.stdin.write(initial)
            device.stdin.flush()
            event = device.stdout.readline()
            packet = json.loads(event)
            assert packet["message"]["action"]["context"] == {"level": 50}
            assert packet["metadata"]["a2uiRendererDataModel"]["surfaces"]["controls"]["level"] == 50
            agent.stdin.write(event)
            agent.stdin.flush()
            update = agent.stdout.readline()
            assert json.loads(update)["updateDataModel"]["value"] == "Applied level 50"
            device.communicate(update, timeout=5)
            assert device.returncode == 0
        agent.communicate(timeout=5)
        assert agent.returncode == 0
    assert first.read_bytes() != final.read_bytes()
