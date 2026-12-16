#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 TheKit <thekit@disroot.org>
"""Plays the guest's side of ikcamerad's link, as iDroid's spikes/camera/test-stream.py does
for its app: previews and stills from each stream; --dump DIR keeps the last of each as NV12."""
import argparse
import os
import socket
import struct
import time


def read(s, n):
    buf = bytearray()
    while len(buf) < n:
        chunk = s.recv(n - len(buf))
        if not chunk:
            raise EOFError("link closed")
        buf += chunk
    return bytes(buf)


def check_stream(path, name, mode, shots, dump):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(15)
    s.connect(path)
    try:
        s.sendall(bytes([mode]))
        pw, ph, sw, sh = struct.unpack("<4I", read(s, 16))
        previews, previous, stills, start = 0, None, 0, time.monotonic()
        for _ in range(200):
            kind, timestamp = struct.unpack("<BQ", read(s, 9))
            if kind not in (0, 1):
                raise ValueError(f"{name}: unknown frame kind {kind}")
            w, h = (sw, sh) if kind else (pw, ph)
            frame = read(s, w * h * 3 // 2)
            if kind:
                stills += 1
                if previews < 6 or stills > shots:
                    raise RuntimeError(f"{name}: unrequested still")
            else:
                if previous is not None and timestamp <= previous:
                    raise ValueError(f"{name}: preview timestamp did not advance")
                previous = timestamp
                previews += 1
                if previews == 6:
                    s.sendall(b"\x01" * shots)
            if dump:
                with open(os.path.join(dump, f"{mode}-{'still' if kind else 'preview'}-{w}x{h}.nv12"), "wb") as f:
                    f.write(frame)
            if stills == shots and previews >= 30:
                fps = (previews - 1) / (time.monotonic() - start)
                print(f"{name}: {previews} previews at {pw}x{ph} (~{fps:.0f} fps), {stills} still(s) at {sw}x{sh}")
                return
        raise RuntimeError(f"{name}: {stills}/{shots} stills and {previews} previews")
    finally:
        s.close()


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("socket")
parser.add_argument("--burst", action="store_true", help="two stills in one write")
parser.add_argument("--dump", help="directory for the last frames")
args = parser.parse_args()
lenses = [("Back Camera", 5), ("Back Ultra Wide Camera", 6), ("Front Camera", 7)]
for name, mode in [*lenses, lenses[0]]:
    check_stream(args.socket, name, mode, 2 if args.burst else 1, args.dump)
