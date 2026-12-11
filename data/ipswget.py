#!/usr/bin/env python3
# Fetch named members of a remote IPSW (zip) by HTTP range, resumable, CRC-checked.
#   ipswget.py URL OUTDIR MEMBER...   (stored members land under their base name)
import os, struct, sys, urllib.request, zlib

url, out, names = sys.argv[1], sys.argv[2], sys.argv[3:]

def get(a, b):
    r = urllib.request.Request(url, headers={"Range": f"bytes={a}-{b}"})
    return urllib.request.urlopen(r, timeout=60)

def rng(a, n):
    return get(a, a + n - 1).read()

size = int(urllib.request.urlopen(urllib.request.Request(url, method="HEAD")).headers["Content-Length"])
tail = rng(size - 65536, 65536)
e = tail.rfind(b"PK\x05\x06")
cd_size, cd_off = struct.unpack("<II", tail[e + 12:e + 20])
l = tail.rfind(b"PK\x06\x07")  # zip64 locator
if l >= 0:
    z64 = struct.unpack("<Q", tail[l + 8:l + 16])[0]
    rec = rng(z64, 56)
    cd_size, cd_off = struct.unpack("<QQ", rec[40:56])
cd = rng(cd_off, cd_size)
members, p = {}, 0
while p < len(cd) and cd[p:p + 4] == b"PK\x01\x02":
    method, = struct.unpack("<H", cd[p + 10:p + 12])
    crc, csize, usize = struct.unpack("<III", cd[p + 16:p + 28])
    nl, xl, cl = struct.unpack("<HHH", cd[p + 28:p + 34])
    hdr, = struct.unpack("<I", cd[p + 42:p + 46])
    name = cd[p + 46:p + 46 + nl].decode()
    x = cd[p + 46 + nl:p + 46 + nl + xl]
    q = 0
    while q < len(x):
        tag, ln = struct.unpack("<HH", x[q:q + 4])
        if tag == 1:
            v, k = x[q + 4:q + 4 + ln], 0
            if usize == 0xFFFFFFFF: usize, = struct.unpack("<Q", v[k:k + 8]); k += 8
            if csize == 0xFFFFFFFF: csize, = struct.unpack("<Q", v[k:k + 8]); k += 8
            if hdr == 0xFFFFFFFF: hdr, = struct.unpack("<Q", v[k:k + 8]); k += 8
        q += 4 + ln
    members[name] = (method, crc, csize, usize, hdr)
    p += 46 + nl + xl + cl

for name in names:
    method, crc, csize, usize, hdr = members[name]
    lh = rng(hdr, 30)
    nl, xl = struct.unpack("<HH", lh[26:30])
    data = hdr + 30 + nl + xl
    dst = os.path.join(out, os.path.basename(name))
    part = dst + ".part"
    if os.path.exists(dst) and os.path.getsize(dst) == usize:
        print(name, "already here"); continue
    have = os.path.getsize(part) if os.path.exists(part) else 0
    while have < csize:
        try:
            with get(data + have, data + csize - 1) as r, open(part, "ab") as f:
                while True:
                    b = r.read(1 << 20)
                    if not b: break
                    f.write(b); have += len(b)
                    if have % (256 << 20) < (1 << 20):
                        print(f"{name}: {have >> 20}/{csize >> 20} MiB", flush=True)
        except Exception as ex:
            print("retry:", ex, flush=True)
            have = os.path.getsize(part)
    c = 0
    with open(part, "rb") as f:
        for b in iter(lambda: f.read(1 << 24), b""): c = zlib.crc32(b, c)
    if method == 8:
        with open(part, "rb") as f: raw = zlib.decompress(f.read(), -15)
        if zlib.crc32(raw) != crc: sys.exit(f"{name}: CRC mismatch")
        open(dst, "wb").write(raw); os.remove(part)
    else:
        if c != crc: sys.exit(f"{name}: CRC mismatch")
        os.rename(part, dst)
    print(name, "ok", flush=True)
