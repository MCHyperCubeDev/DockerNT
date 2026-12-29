#!/usr/bin/env python3
"""Checks that anybody may have the container image: nothing of Windows, no password and no token is in any of its layers.

    docker save webnt | check_image.py [APP]

APP is the package's folder app/. With it, what the image has in /opt/webnt must be exactly that.
"""
import hashlib
import io
import json
import pathlib
import re
import sys
import tarfile

HOME = "opt/webnt/"
# The programs for Windows we make ourselves. Any other one does not belong here, wherever it is.
OURS = {HOME + name for name in ("pntshell.exe", "pntaudio.dll", "pntd3d.dll", "pntsxs.dll", "pntui.dll", "pntaudio32.dll", "pntd3d32.dll", "pntsxs32.dll", "pntui32.dll")}
MAGIC = {b"MSWIM\0\0\0": "a Windows image", b"WLPWM\0\0\0": "a Windows image", b"regf": "a registry hive", b"MSCF": "a cabinet",
         b"\xd0\xcf\x11\xe0": "an MSI or Office file"}
SECRET = re.compile(rb"gh[pousr]_[A-Za-z0-9]{36}|github_pat_[A-Za-z0-9_]{40}|AKIA[0-9A-Z]{16}|npm_[A-Za-z0-9]{36}"
                    rb"|-----BEGIN [A-Z ]*PRIVATE KEY-----\s+[A-Za-z0-9+/]{40}")
MICROSOFT = "Microsoft Corporation".encode("utf-16-le")
PRIVATE = re.compile(r"(data|root|home/[^/]+)/(?!\.bashrc$|\.profile$|\.bash_logout$).+|.*/\.(docker|netrc|git-credentials|npmrc|ssh)(/.*)?$")

bad, files, mine = [], 0, {}


def is_program(head, data):
    """A PE file, not just two letters that look like one."""
    at = int.from_bytes(head[60:64], "little")
    return head[:2] == b"MZ" and data[at:at + 4] == b"PE\0\0"


image = tarfile.open(fileobj=io.BytesIO(sys.stdin.buffer.read()))
manifest = json.load(image.extractfile("manifest.json"))[0]
config = image.extractfile(manifest["Config"]).read()
if SECRET.search(config):
    bad.append("the image's settings have a token")
settings = json.loads(config)["config"]
bad += [f"the image sets {e.split('=')[0]}" for e in settings.get("Env") or [] if re.search("pass|token|secret|proxy", e.split("=")[0], re.I)]

for number, layer in enumerate(manifest["Layers"]):
    with tarfile.open(fileobj=image.extractfile(layer)) as tar:
        for entry in tar:
            name = entry.name.removeprefix("./")
            if not entry.isfile():
                continue
            files += 1
            data = tar.extractfile(entry).read()
            where = f"layer {number}: {name}"
            bad += [f"{where} is {what}" for magic, what in MAGIC.items() if data.startswith(magic)]
            if is_program(data[:64], data):
                if name not in OURS:
                    bad.append(f"{where} is a Windows program")
                elif MICROSOFT in data:
                    bad.append(f"{where} says it is Microsoft's")
            if number and SECRET.search(data):  # not in Ubuntu's own layer, whose libgnutls has keys to test itself with
                bad.append(f"{where} has a key or a token")
            if PRIVATE.fullmatch(name):
                bad.append(f"{where} should not be there")
            if name.startswith(HOME):
                mine[name.removeprefix(HOME)] = hashlib.sha256(data).digest()

if not mine:
    bad.append(f"nothing is in /{HOME}")
if len(sys.argv) > 1:
    app = pathlib.Path(sys.argv[1])
    package = {str(p.relative_to(app)): hashlib.sha256(p.read_bytes()).digest() for p in app.rglob("*") if p.is_file()}
    bad += [f"{name} is not the package's" for name in sorted(mine.keys() | package.keys()) if mine.get(name) != package.get(name)]
    labels = settings.get("Labels") or {}
    bad += [f"the image has no label {n}" for n in ("source", "revision", "licenses") if not labels.get("org.opencontainers.image." + n)]
    if "LICENSE" not in mine:
        bad.append("the license is missing")
print("\n".join(bad))
print(f"[image] {len(manifest['Layers'])} layers, {files} files, {len(mine)} of them ours, {len(bad)} problems")
sys.exit(bool(bad))
