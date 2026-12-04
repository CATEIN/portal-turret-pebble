#!/usr/bin/env python3
"""Build a compact wireframe-only mesh for the black and white watchface.

Reads a TRT1 turret model (resources/turret.bin), applies its mirror (FLAG_MIRROR)
so both halves are present, and writes a non-mirrored mesh with no colours, no
normals and no panels: vertices (int16 * 3, scaled by `vscale`) + triangles
(uint16 * 3). Lives in flash; the app streams it, holding ~no model RAM.

usage: make_bw_model.py resources/turret.bin resources/turret_bw.bin
"""
import struct
import sys


def main():
    src, dst = sys.argv[1], sys.argv[2]
    d = open(src, "rb").read()
    magic, nverts, ntris, ngroups, npal, flags = struct.unpack("<4sHHBBH", d[0:12])
    assert magic == b"TRT1", magic
    vscale = struct.unpack("<f", d[12:16])[0]
    center = struct.unpack("<3f", d[16:28])
    height, width = struct.unpack("<ff", d[28:36])
    eye = struct.unpack("<3f", d[36:48])
    eye_r = struct.unpack("<f", d[48:52])[0]

    off = 164
    nh = nvt = 0
    if flags & 2:
        nh, nvt = struct.unpack("<HH", d[off:off + 4])
        off += 4

    nv_st = nverts - nh
    nt_st = ntris - nvt
    sv = [struct.unpack("<3h", d[off + i * 6:off + i * 6 + 6]) for i in range(nv_st)]
    off += nv_st * 6
    toff = off
    tris = [struct.unpack("<3H", d[toff + i * 8:toff + i * 8 + 6]) for i in range(nt_st)]
    # tri layout in TRT1 is uint16 v[3], uint8 col, uint8 flags

    v = list(sv)
    f = list(tris)
    # append the mirrored half, exactly as src/c/main.c ensure_model does
    base = len(v)
    for i in range(nh):
        x, y, z = sv[i]
        v.append((-x, y, z))
    for i in range(nvt):
        a, b, c = tris[i]
        f.append((base + a, base + c, base + b))

    out = bytearray()
    out += struct.pack("<4sHHf", b"TBW1", len(v), len(f), vscale)
    out += struct.pack("<3f", *center)
    out += struct.pack("<ff", height, width)
    out += struct.pack("<3f", *eye)
    out += struct.pack("<f", eye_r)
    for x, y, z in v:
        out += struct.pack("<3h", x, y, z)
    for a, b, c in f:
        out += struct.pack("<3H", a, b, c)

    open(dst, "wb").write(out)
    print(f"{len(v)} verts, {len(f)} tris, {len(out)} bytes -> {dst}")


if __name__ == "__main__":
    main()
