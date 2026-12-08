#!/usr/bin/env python3
"""C6 Desk online catalog: keys, publishing and verification (format 1).

A catalog directory served over HTTP contains:
  catalog.json      {"format":1,"name":..,"seq":N,"apps":[{id,name,version,api,category,
                     size,sha256,url,desc}]}   (<= 16 KB, <= 32 apps)
  catalog.json.sig  DER ECDSA P-256 signature over SHA-256(catalog.json bytes)
  pkgs/<id>-<version>.mapk
`url` is relative to the catalog directory. The device trusts a catalog only
when the signature verifies with the public key in its settings, and refuses a
`seq` lower than the highest it has accepted for that key (rollback).

  python Desk/tools/catalog.py keygen --key build/catalog_key.pem
  python Desk/tools/catalog.py publish --key build/catalog_key.pem --out build/catalog --seq 1 Desk/apps/dino ...
  python Desk/tools/catalog.py verify build/catalog --pub <130 hex chars>

The private key stays on the computer (build/ is git-ignored); only the public
key (hex, uncompressed point) goes into the device settings.
"""
import argparse
import hashlib
import json
import os
import sys

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.exceptions import InvalidSignature

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mapk  # noqa: E402

CATALOG_MAX = 16 * 1024
APPS_MAX = 32


class CatalogError(Exception):
    pass


def load_key(path):
    with open(path, "rb") as f:
        return serialization.load_pem_private_key(f.read(), password=None)


def pub_hex(key):
    pub = key.public_key() if hasattr(key, "public_key") else key
    return pub.public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint).hex()


def pub_from_hex(h):
    if len(h) != 130 or not h.startswith("04"):
        raise CatalogError("public key must be 130 hex chars (uncompressed P-256 point)")
    return ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), bytes.fromhex(h))


def sign(key, data):
    return key.sign(data, ec.ECDSA(hashes.SHA256()))


def check_catalog(obj, raw_len):
    """The same rules the device applies (core/catalog.h)."""
    if raw_len > CATALOG_MAX:
        raise CatalogError("catalog larger than %d bytes" % CATALOG_MAX)
    if not isinstance(obj, dict) or obj.get("format") != 1:
        raise CatalogError("format must be 1")
    seq = obj.get("seq")
    if not isinstance(seq, int) or isinstance(seq, bool) or not 0 <= seq <= 0x7FFFFFFF:
        raise CatalogError("seq must be a non-negative 31-bit integer")
    apps = obj.get("apps")
    if not isinstance(apps, list) or len(apps) > APPS_MAX:
        raise CatalogError("apps must be a list of at most %d entries" % APPS_MAX)
    seen = set()
    for a in apps:
        if not isinstance(a, dict):
            raise CatalogError("app entry is not an object")
        aid = a.get("id", "")
        if not mapk.ID_RE.match(aid) or aid in seen:
            raise CatalogError("bad or duplicate id %r" % aid)
        seen.add(aid)
        if not mapk.VER_RE.match(a.get("version", "")):
            raise CatalogError("%s: bad version" % aid)
        size = a.get("size")
        if not isinstance(size, int) or not 0 < size <= mapk.PKG_MAX:
            raise CatalogError("%s: bad size" % aid)
        sha = a.get("sha256", "")
        if len(sha) != 64 or any(c not in "0123456789abcdef" for c in sha):
            raise CatalogError("%s: sha256 must be 64 lower-case hex chars" % aid)
        url = a.get("url", "")
        if not url or len(url) > 96 or url.startswith("/") or ".." in url or "\\" in url or "://" in url \
                or any(not (c.isalnum() or c in "._-/") for c in url):
            raise CatalogError("%s: url must be a relative path inside the catalog" % aid)
        if not isinstance(a.get("api"), int):
            raise CatalogError("%s: api must be an integer" % aid)
    return obj


def publish(key, out, seq, sources, name="C6 Desk LAN catalog"):
    os.makedirs(os.path.join(out, "pkgs"), exist_ok=True)
    apps = []
    for src in sources:
        data = open(src, "rb").read() if src.endswith(".mapk") else mapk.build(src)
        m, _ = mapk.parse(data)
        rel = "pkgs/%s-%s.mapk" % (m["id"], m["version"])
        with open(os.path.join(out, rel), "wb") as f:
            f.write(data)
        apps.append({"id": m["id"], "name": m["name"], "version": m["version"], "api": m["api"],
                     "category": m.get("category", "tool"), "size": len(data),
                     "sha256": hashlib.sha256(data).hexdigest(), "url": rel, "desc": m.get("desc", "")})
    cat = {"format": 1, "name": name, "seq": seq, "apps": apps}
    raw = json.dumps(cat, separators=(",", ":"), sort_keys=True).encode()
    check_catalog(cat, len(raw))
    with open(os.path.join(out, "catalog.json"), "wb") as f:
        f.write(raw)
    with open(os.path.join(out, "catalog.json.sig"), "wb") as f:
        f.write(sign(key, raw))
    return cat


def verify_dir(d, pub_hex_str, min_seq=0):
    raw = open(os.path.join(d, "catalog.json"), "rb").read()
    sig = open(os.path.join(d, "catalog.json.sig"), "rb").read()
    try:
        pub_from_hex(pub_hex_str).verify(sig, raw, ec.ECDSA(hashes.SHA256()))
    except InvalidSignature:
        raise CatalogError("signature does not verify with this key")
    cat = check_catalog(json.loads(raw), len(raw))
    if cat["seq"] < min_seq:
        raise CatalogError("catalog seq %d is older than %d (rollback)" % (cat["seq"], min_seq))
    for a in cat["apps"]:
        data = open(os.path.join(d, a["url"]), "rb").read()
        if len(data) != a["size"] or hashlib.sha256(data).hexdigest() != a["sha256"]:
            raise CatalogError("%s: package does not match the signed entry" % a["id"])
        mapk.parse(data)
    return cat


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    k = sub.add_parser("keygen")
    k.add_argument("--key", required=True)
    p = sub.add_parser("publish")
    p.add_argument("--key", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--seq", type=int, required=True)
    p.add_argument("--name", default="C6 Desk LAN catalog")
    p.add_argument("sources", nargs="+", help="app source dirs or .mapk files")
    v = sub.add_parser("verify")
    v.add_argument("dir")
    v.add_argument("--pub", required=True)
    v.add_argument("--min-seq", type=int, default=0)
    args = ap.parse_args()
    try:
        if args.cmd == "keygen":
            if os.path.exists(args.key):
                raise CatalogError("%s exists; refusing to overwrite a signing key" % args.key)
            key = ec.generate_private_key(ec.SECP256R1())
            os.makedirs(os.path.dirname(os.path.abspath(args.key)), exist_ok=True)
            fd = os.open(args.key, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
            with os.fdopen(fd, "wb") as f:
                f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                          serialization.NoEncryption()))
            print(pub_hex(key))
        elif args.cmd == "publish":
            cat = publish(load_key(args.key), args.out, args.seq, args.sources, args.name)
            print("catalog seq %d: %s" % (cat["seq"], ", ".join("%s %s" % (a["id"], a["version"]) for a in cat["apps"])))
            print("public key: " + pub_hex(load_key(args.key)))
        else:
            cat = verify_dir(args.dir, args.pub, args.min_seq)
            print("OK seq %d, %d apps" % (cat["seq"], len(cat["apps"])))
    except (CatalogError, mapk.PkgError) as e:
        print("error: %s" % e, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
