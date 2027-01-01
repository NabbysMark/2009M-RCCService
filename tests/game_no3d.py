"""Run with Python + psutil and a disposable, loopback-configured client.
Starts a temporary game server on a UDP port that may bind all interfaces.
"""
import base64
import http.client
import json
import os
from pathlib import Path
import secrets
import socket
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

import psutil


def main():
    exe = Path(sys.argv[1]).resolve(strict=True)
    origin = ET.parse(exe.with_name("AppSettings.xml")).findtext("BaseUrl")
    if origin != "http://127.0.0.1:1":
        raise ValueError("Use an isolated client with BaseUrl http://127.0.0.1:1")
    token = secrets.token_hex(24)
    env = {k: v for k, v in os.environ.items() if not k.startswith("RCC_")}
    env.update(RCC_TOKEN=token, RCC_TEST_CLIENT="1", RCC_HEADLESS="1")

    def api(op, body=None):
        c = http.client.HTTPConnection("127.0.0.1", 64990, timeout=15)
        try:
            c.request("POST" if body else "GET", "/" + op,
                      json.dumps(body) if body else None,
                      {"Authorization": "Bearer " + token, "Content-Type": "application/json"})
            r = c.getresponse()
            data = r.read()
            if r.status not in (200, 202):
                raise RuntimeError(r.status, data[:150])
            return data
        finally:
            c.close()

    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as sock:
        sock.bind(("0.0.0.0", 0))
        port = sock.getsockname()[1]
    job = {"jobId": "graphics-" + secrets.token_hex(4)}
    parent = subprocess.Popen([str(exe)], cwd=exe.parent, env=env)
    try:
        for _ in range(100):
            if parent.poll() is not None:
                raise RuntimeError("Renderer exited")
            try:
                api("ready")
                break
            except (RuntimeError, ConnectionError):
                time.sleep(0.5)
        else:
            raise TimeoutError("Renderer unavailable")
        api("OpenJob", dict(job, jobType="gameserver", port=port, expirationInSeconds=60))
        for _ in range(95):
            time.sleep(0.5)
            state = json.loads(api("GetJob", job))
            if state["status"] != "starting":
                break
        assert state["status"] == "running", state["status"]
        worker = psutil.Process(state["pid"])
        assert worker.ppid() == parent.pid
        assert "-No3D" in worker.cmdline()
        assert "RunService started" in state["output"]
        assert any(c.laddr.port == port for c in worker.net_connections(kind="udp"))
        renewed = json.loads(api("RenewJob", dict(job, expirationInSeconds=35)))
        assert renewed["status"] == "running"
        png = base64.b64decode(api("OpenJob", dict(jobType="render", renderType="avatar",
                                                 width=400, height=400, hideSky=True)))
        assert png[:8] == bytes.fromhex("89504e470d0a1a0a")
        assert png[16:24] == (400).to_bytes(4, "big") * 2
        plugins = {Path(m.path).name.lower() for m in worker.memory_maps()}
        assert not plugins.intersection({"rgdx.dll", "rggl.dll"})
        closed = json.loads(api("CloseJob", job))
        assert closed["status"] == "closed"
        worker.wait(5)
        print("No3D worker, UDP, renewal, concurrent avatar PNG and close passed")
    finally:
        if parent.poll() is None:
            parent.terminate()
        parent.wait(10)


if __name__ == "__main__":
    main()
