#!/usr/bin/env python3
"""Stands in for Ray where the command line starts it, and connects it with Ray's
pane in the navigator's window. RAY_PANE names the socket of that pane."""
import json, os, socket, sys, threading, time

scene = sys.argv[sys.argv.index("--scene") + 1]
pane = socket.socket(socket.AF_UNIX)
for _ in range(100):
    try:
        pane.connect(os.environ["RAY_PANE"])
        break
    except OSError:
        time.sleep(.1)
else:
    sys.exit("The navigator has no pane for Ray.")
pane.sendall(json.dumps(["scene", scene]).encode() + b"\n")


def back():
    while data := pane.recv(65536):
        os.write(1, data)
    os._exit(0)


threading.Thread(target=back, daemon=True).start()
while data := os.read(0, 65536):
    pane.sendall(data)
