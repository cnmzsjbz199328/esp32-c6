#!/usr/bin/env python3
"""Build, verify and inspect MAPK v1 mini-app packages for C6 Desk.

App source layout:
    myapp/app.json     manifest fields except "files" (id, name, version, api, ...)
    myapp/main.lua     entry script (and any other .lua / .r565 / data files)

Commands:
    mapk.py build myapp -o myapp.mapk     package a directory
    mapk.py verify myapp.mapk             check a package like the device does
    mapk.py info myapp.mapk               print the manifest and file list
    mapk.py r565 icon.png -o icon.r565    convert a PNG (8-bit RGB/RGBA) to R565

The rules mirror DeskOS/src/core/pkg.cpp and paths.h; keep them in sync.
"""
import argparse
import hashlib
import json
import os
import re
import struct
import sys
import zlib

PKG_MAX = 256 * 1024
MANIFEST_MAX = 4096
FILES_MAX = 16
FILE_MAX = 128 * 1024
HOST_API = 2
KNOWN_CAPS = {"led"}
SEG_RE = re.compile(r"^[a-z0-9_][a-z0-9_.-]{0,31}$")
ID_RE = re.compile(r"^[a-z][a-z0-9_.-]{2,39}$")
VER_RE = re.compile(r"^(\d{1,3})\.(\d{1,3})\.(\d{1,3})$")


class PkgError(Exception):
    pass


def valid_rel_path(p):
    if not isinstance(p, str) or not p or len(p) > 64:
        return False
    segs = p.split("/")
    if len(segs) > 2:
        return False
    return all(SEG_RE.match(s) for s in segs)


def valid_app_id(i):
    return isinstance(i, str) and bool(ID_RE.match(i)) and ".." not in i and not i.endswith(".")


def printable(s, maxlen, allow_empty):
    return isinstance(s, str) and (allow_empty or s) and len(s) <= maxlen and all(32 <= ord(c) <= 126 for c in s)


def check_manifest(m, manifest_len):
    """Validate a manifest dict; raise PkgError like the device would."""
    if not isinstance(m, dict):
        raise PkgError("manifest is not a JSON object")
    if not valid_app_id(m.get("id")):
        raise PkgError("invalid or missing id")
    if not printable(m.get("name"), 16, False):
        raise PkgError("invalid or missing name (1-16 printable ASCII)")
    if not isinstance(m.get("version"), str) or not VER_RE.match(m["version"]):
        raise PkgError("invalid or missing version (MAJOR.MINOR.PATCH)")
    api = m.get("api")
    if not isinstance(api, int) or isinstance(api, bool) or not 1 <= api <= 1000:
        raise PkgError("invalid or missing api")
    entry = m.get("entry", "main.lua")
    if not valid_rel_path(entry) or not entry.endswith(".lua") or len(entry) < 5:
        raise PkgError("entry must be a .lua file path")
    if m.get("category", "tool") not in ("game", "tool"):
        raise PkgError('category must be "game" or "tool"')
    caps = m.get("caps", [])
    if not isinstance(caps, list) or any(not isinstance(c, str) for c in caps):
        raise PkgError("caps must be an array of strings")
    for c in caps:
        if c not in KNOWN_CAPS:
            raise PkgError("unsupported capability '%s' (API %d)" % (c, HOST_API))
    if "mem_kb" in m and not (isinstance(m["mem_kb"], (int, float)) and 24 <= m["mem_kb"] <= 128):
        raise PkgError("mem_kb must be 24-128")
    if "storage_kb" in m and not (isinstance(m["storage_kb"], (int, float)) and 0 <= m["storage_kb"] <= 32):
        raise PkgError("storage_kb must be 0-32")
    if "color" in m and not (isinstance(m["color"], str) and re.match(r"^#[0-9a-fA-F]{6}$", m["color"])):
        raise PkgError('color must be "#RRGGBB"')
    if "desc" in m and not printable(m["desc"], 80, True):
        raise PkgError("desc must be printable ASCII, max 80")
    if "author" in m and not printable(m["author"], 32, True):
        raise PkgError("author must be printable ASCII, max 32")
    files = m.get("files")
    if not isinstance(files, list) or not 1 <= len(files) <= FILES_MAX:
        raise PkgError("package must contain 1-%d files" % FILES_MAX)
    icon = m.get("icon")
    if icon is not None and not valid_rel_path(icon):
        raise PkgError("invalid icon path")
    seen = []
    total = 0
    for i, f in enumerate(files):
        if not isinstance(f, dict) or not valid_rel_path(f.get("path")):
            raise PkgError("files[%d]: illegal path" % i)
        size = f.get("size")
        if not isinstance(size, int) or isinstance(size, bool) or not 0 <= size <= FILE_MAX:
            raise PkgError("files[%d]: size out of range (max %d)" % (i, FILE_MAX))
        h = f.get("sha256")
        if not isinstance(h, str) or not re.match(r"^[0-9a-fA-F]{64}$", h):
            raise PkgError("files[%d]: bad sha256" % i)
        p = f["path"]
        if p in seen:
            raise PkgError("duplicate file path '%s'" % p)
        for q in seen:
            lo, hi = (q, p) if len(q) < len(p) else (p, q)
            if len(lo) != len(hi) and hi.startswith(lo + "/"):
                raise PkgError("path '%s' conflicts with a directory" % lo)
        seen.append(p)
        if icon is not None and p == icon and size != 8 + 32 * 32 * 2:
            raise PkgError("icon must be a 32x32 R565 image")
        total += size
    if entry not in seen:
        raise PkgError("entry '%s' is not in files" % entry)
    if icon is not None and icon not in seen:
        raise PkgError("icon '%s' is not in files" % icon)
    if total + 12 + manifest_len + 32 > PKG_MAX:
        raise PkgError("package larger than %d bytes" % PKG_MAX)
    return total


def assemble(manifest, payloads):
    """manifest: dict with files; payloads: list of bytes in files order."""
    mj = json.dumps(manifest, separators=(",", ":"), sort_keys=True).encode()
    body = b"MAPK" + struct.pack("<HHI", 1, 0, len(mj)) + mj + b"".join(payloads)
    return body + hashlib.sha256(body).digest()


def build(src_dir):
    with open(os.path.join(src_dir, "app.json"), "rb") as f:
        meta = json.load(f)
    if "files" in meta:
        raise PkgError("app.json must not list files; they are collected from the directory")
    exclude = set(meta.pop("exclude", []))
    rels = []
    for dirpath, dirnames, filenames in os.walk(src_dir):
        dirnames[:] = sorted(d for d in dirnames if not d.startswith("."))
        for fn in sorted(filenames):
            if fn.startswith(".") or fn == "app.json":
                continue
            rel = os.path.relpath(os.path.join(dirpath, fn), src_dir).replace(os.sep, "/")
            if rel in exclude:
                continue
            rels.append(rel)
    entry = meta.get("entry", "main.lua")
    rels.sort(key=lambda r: (r != entry, r))  # entry first, then alphabetical
    files, payloads = [], []
    for rel in rels:
        if not valid_rel_path(rel):
            raise PkgError("illegal file name in app directory: %s" % rel)
        with open(os.path.join(src_dir, rel), "rb") as f:
            data = f.read()
        files.append({"path": rel, "size": len(data), "sha256": hashlib.sha256(data).hexdigest()})
        payloads.append(data)
    manifest = dict(meta)
    manifest["files"] = files
    mlen = len(json.dumps(manifest, separators=(",", ":"), sort_keys=True).encode())
    if mlen > MANIFEST_MAX:
        raise PkgError("manifest is %d bytes (max %d)" % (mlen, MANIFEST_MAX))
    check_manifest(manifest, mlen)
    return assemble(manifest, payloads)


def parse(data):
    """Verify a package byte string; return (manifest, {path: bytes})."""
    if len(data) > PKG_MAX:
        raise PkgError("package larger than %d bytes" % PKG_MAX)
    if len(data) < 12 or data[:4] != b"MAPK":
        raise PkgError("not a MAPK package (bad magic)")
    fmt, _flags, mlen = struct.unpack("<HHI", data[4:12])
    if fmt != 1:
        raise PkgError("unsupported package format %d" % fmt)
    if not 1 <= mlen <= MANIFEST_MAX:
        raise PkgError("manifest size out of range")
    try:
        m = json.loads(data[12:12 + mlen].decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError):
        raise PkgError("manifest is not a JSON object")
    payload = check_manifest(m, mlen)
    total = 12 + mlen + payload + 32
    if len(data) < total:
        raise PkgError("package truncated (%d of %d bytes)" % (len(data), total))
    if len(data) > total:
        raise PkgError("more data than the manifest declares")
    if hashlib.sha256(data[:-32]).digest() != data[-32:]:
        raise PkgError("package checksum mismatch")
    out, off = {}, 12 + mlen
    for f in m["files"]:
        blob = data[off:off + f["size"]]
        off += f["size"]
        if hashlib.sha256(blob).hexdigest() != f["sha256"].lower():
            raise PkgError("checksum mismatch in %s" % f["path"])
        out[f["path"]] = blob
    if m["api"] > HOST_API:
        raise PkgError("needs API %d, this tool targets API %d" % (m["api"], HOST_API))
    return m, out


# ---- minimal PNG reader (8-bit RGB / RGBA, non-interlaced) for r565 ----

def read_png(path):
    with open(path, "rb") as f:
        data = f.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise PkgError("not a PNG file")
    pos, idat, w = 8, b"", None
    while pos < len(data):
        n, typ = struct.unpack(">I4s", data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + n]
        pos += 12 + n
        if typ == b"IHDR":
            w, h, depth, ctype, _c, _f, interlace = struct.unpack(">IIBBBBB", chunk)
            if depth != 8 or ctype not in (2, 6) or interlace:
                raise PkgError("only 8-bit RGB/RGBA non-interlaced PNGs are supported")
            bpp = 3 if ctype == 2 else 4
        elif typ == b"IDAT":
            idat += chunk
        elif typ == b"IEND":
            break
    raw = zlib.decompress(idat)
    stride = w * bpp
    rows, prev, i = [], bytearray(stride), 0
    for _ in range(h):
        ft = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if ft == 1:
                line[x] = (line[x] + a) & 255
            elif ft == 2:
                line[x] = (line[x] + b) & 255
            elif ft == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif ft == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        rows.append(line)
        prev = line
    return w, h, bpp, rows


def to_r565(path, key=None):
    w, h, bpp, rows = read_png(path)
    out = bytearray(b"R565" + struct.pack("<HH", w, h))
    for row in rows:
        for x in range(w):
            r, g, b = row[x * bpp], row[x * bpp + 1], row[x * bpp + 2]
            if bpp == 4 and row[x * bpp + 3] < 128 and key is not None:
                v = key
            else:
                v = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
            out += struct.pack("<H", v)
    return bytes(out)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)
    b = sub.add_parser("build")
    b.add_argument("src")
    b.add_argument("-o", "--out", required=True)
    v = sub.add_parser("verify")
    v.add_argument("pkg")
    i = sub.add_parser("info")
    i.add_argument("pkg")
    r = sub.add_parser("r565")
    r.add_argument("png")
    r.add_argument("-o", "--out", required=True)
    r.add_argument("--key", type=lambda s: int(s, 0), help="RGB565 value for transparent pixels")
    a = ap.parse_args()
    try:
        if a.cmd == "build":
            data = build(a.src)
            with open(a.out, "wb") as f:
                f.write(data)
            print("%s: %d bytes, sha256 %s" % (a.out, len(data), hashlib.sha256(data).hexdigest()))
        elif a.cmd in ("verify", "info"):
            with open(a.pkg, "rb") as f:
                data = f.read()
            m, files = parse(data)
            if a.cmd == "info":
                shown = {k: v for k, v in m.items() if k != "files"}
                print(json.dumps(shown, indent=2, sort_keys=True))
                for fe in m["files"]:
                    print("  %-32s %7d  %s" % (fe["path"], fe["size"], fe["sha256"][:16]))
            print("OK %s %s (%d bytes, %d files, sha256 %s)" % (m["id"], m["version"], len(data), len(files),
                                                              hashlib.sha256(data).hexdigest()))
        elif a.cmd == "r565":
            data = to_r565(a.png, a.key)
            with open(a.out, "wb") as f:
                f.write(data)
            print("%s: %d bytes" % (a.out, len(data)))
    except (PkgError, OSError, ValueError) as e:
        print("ERROR: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
