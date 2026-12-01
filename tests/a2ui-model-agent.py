"""Verify the hosted-model adapter and a follow-up turn with a local HTTP fixture."""
import json
import os
from http.server import BaseHTTPRequestHandler, HTTPServer
import subprocess
import sys
import threading

runner = sys.argv[1]
request_payloads = []


class Model(BaseHTTPRequestHandler):
    def do_POST(self):
        req = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        request_payloads.append(req)
        if len(request_payloads) == 1:
            body = {"createSurface": {
                "surfaceId": "generated", "catalogId": "urn:lvglplus:a2ui:mcu:1",
                "components": [
                    {"id": "root", "component": "Button", "child": "caption",
                     "action": {"event": {"name": "ack"}}},
                    {"id": "caption", "component": "Text", "text": "Acknowledge"}]}}
        else:
            body = {"updateComponents": {"surfaceId": "generated",
                    "components": [{"id": "caption", "component": "Text", "text": "Acknowledged"}]}}
        reply = json.dumps({"messages": [{"version": "1.0", **body}]})
        payload = json.dumps({"choices": [{"message": {"content": reply}}]}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def log_message(self, *_args):
        pass


with HTTPServer(("127.0.0.1", 0), Model) as server:
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    env = dict(os.environ, A2UI_MODEL="fixture", A2UI_ENDPOINT=f"http://127.0.0.1:{server.server_port}/chat/completions",
               A2UI_API_KEY="", no_proxy="127.0.0.1", NO_PROXY="127.0.0.1")
    try:
        with subprocess.Popen([sys.executable, "examples/a2ui/agent.py", "--prompt", "Build an acknowledge button"],
                              stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env) as agent:
            initial = agent.stdout.readline()
            event = subprocess.check_output([runner, "--tap", "root"], input=initial, timeout=5)
            output, _ = agent.communicate(event, timeout=5)
            assert agent.returncode == 0
            assert json.loads(output)["updateComponents"]["components"][0]["text"] == "Acknowledged"
            subprocess.run([runner], input=initial+output, check=True, timeout=5)
        assert len(request_payloads) == 2
        assert request_payloads[0]["messages"][-1]["content"] == "Build an acknowledge button"
        assert json.loads(request_payloads[1]["messages"][-1]["content"])["message"]["action"]["name"] == "ack"
    finally:
        server.shutdown()
        thread.join()
