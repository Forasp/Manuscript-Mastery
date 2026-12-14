#!/usr/bin/env python3
"""The dev server takes a burst of connections (python tests/serve_backlog_test.py).

Four browsers booting a large game open dozens of connections at once. With socketserver's
default listen backlog (5) the OS refuses the overflow (net::ERR_CONNECTION_REFUSED in the
pages: the co-op soak, 2026-11-28). This starts server/serve.py on 127.0.0.1 (a spare port, this
test's own process), opens BURST connections at the same moment while the server is busy, and
counts the refused ones: none may be.
"""
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
BURST = 300


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def main():
    web = tempfile.mkdtemp(prefix="bliss-backlog-")
    with open(os.path.join(web, "index.html"), "w") as f:
        f.write("ok")
    port = free_port()
    srv = subprocess.Popen([sys.executable, os.path.join(ROOT, "server", "serve.py"), "--root", web,
                            "--port", str(port), "--bind", "127.0.0.1"],
                           stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", port), timeout=0.5).close()
                break
            except OSError:
                time.sleep(0.1)
        refused, opened, socks = [0], [0], []
        lock = threading.Lock()
        go = threading.Event()

        def one():
            go.wait()
            s = socket.socket()
            s.settimeout(5)
            try:
                s.connect(("127.0.0.1", port))
                with lock:
                    opened[0] += 1
                    socks.append(s)
            except ConnectionRefusedError:
                with lock:
                    refused[0] += 1
            except OSError:
                with lock:
                    refused[0] += 1

        ts = [threading.Thread(target=one) for _ in range(BURST)]
        for t in ts:
            t.start()
        go.set()
        for t in ts:
            t.join()
        for s in socks:
            s.close()
        print("  %d connections at once: %d opened, %d refused" % (BURST, opened[0], refused[0]))
        ok = refused[0] == 0
        print("SERVE BACKLOG: " + ("ALL PASS" if ok else "FAILED (the listen backlog refused connections)"))
        return 0 if ok else 1
    finally:
        srv.kill()


if __name__ == "__main__":
    sys.exit(main())
