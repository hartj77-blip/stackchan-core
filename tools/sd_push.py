#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""The Stack-chan's microSD card over Wi-Fi (/api/<tier>/sd), no card pulling.

    tools/sd_push.py push LOCAL_DIR [SD_DIR]   copy a folder up, skipping files already there
                                               (default SD_DIR: /sd/music/<LOCAL_DIR's name>)
    tools/sd_push.py ls [SD_DIR]               list a folder (default /sd/music)
    tools/sd_push.py pull SD_DIR LOCAL_DIR     copy the files of a folder down (e.g. /sd/photos)
    tools/sd_push.py rm SD_PATH                delete a file or folder

Environment:
    STACKCHAN_HOST   the robot's address (required; Settings shows it, e.g. stackchan-xxxxxx.local)
    STACKCHAN_TIER   gemini / roombot / serverbot (default: ask the robot which one it runs)
    STACKCHAN_TOKEN  the remote token, if the firmware has one (CONFIG_STACKCHAN_REMOTE_TOKEN)

Examples:
    tools/sd_push.py push ~/Music/"Abbey Road"
    tools/sd_push.py push ~/Pictures/stickers "/sd/photos/sticker packs"
    tools/sd_push.py pull /sd/photos ~/Pictures/stack-chan

Copying with a card reader works just as well: songs go anywhere under music/
on the card (FAT32, 32 GB or less). One catch: an M4A whose index sits at the
end of the file won't play; push it with this script, which moves the index
to the front with ffmpeg (no re-encoding).
"""

import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

HOST = os.environ.get("STACKCHAN_HOST", os.environ.get("ROOMBOT_HOST", ""))
TOKEN = os.environ.get("STACKCHAN_TOKEN", "")
TIERS = ("gemini", "roombot", "serverbot")
_tier = os.environ.get("STACKCHAN_TIER", "")


def headers(extra=None):
    h = dict(extra or {})
    if TOKEN:
        h["Authorization"] = f"Bearer {TOKEN}"
    return h


def tier():
    """The firmware running now: the one whose /diag answers (with or without a token)."""
    global _tier
    if _tier:
        return _tier
    for t in TIERS:
        try:
            req = urllib.request.Request(f"http://{HOST}/api/{t}/diag", headers=headers())
            with urllib.request.urlopen(req, timeout=5):
                _tier = t
                return t
        except urllib.error.HTTPError as e:
            if e.code in (401, 403):  # it's this one, but it wants a token
                sys.exit(f"{HOST} runs {t} and wants a token: set STACKCHAN_TOKEN")
        except OSError:
            pass
    sys.exit(f"no Stack-chan answering at {HOST} (set STACKCHAN_HOST)")


def url(path):
    return f"http://{HOST}/api/{tier()}/sd?path={urllib.parse.quote(path)}"


def call(method, path, data=None, length=None, timeout=60):
    extra = {}
    if data is not None:
        extra["Content-Type"] = "application/octet-stream"
        if length is not None:
            extra["Content-Length"] = str(length)
    req = urllib.request.Request(url(path), data=data, method=method, headers=headers(extra))
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def listing(sd_dir):
    """{name: size} of a folder's files; {} if it doesn't exist yet."""
    try:
        info = json.loads(call("GET", sd_dir))
    except urllib.error.HTTPError as e:
        if e.code in (400, 404):
            return {}
        raise
    return {e["name"]: e["size"] for e in info.get("entries", []) if not e["dir"]}


def m4a_needs_index_first(path):
    """An MP4 / M4A whose index ('moov') comes after the audio ('mdat'):
    the robot's decoder can only stream index-first files."""
    if path.suffix.lower() not in (".m4a", ".m4b", ".mp4"):
        return False
    order = []
    with path.open("rb") as f:
        size = path.stat().st_size
        pos = 0
        while pos + 8 <= size and len(order) < 32:
            f.seek(pos)
            head = f.read(16)
            n, kind = struct.unpack(">I4s", head[:8])
            if n == 1:
                n = struct.unpack(">Q", head[8:16])[0]
            elif n == 0:
                n = size - pos
            if n < 8:
                break
            order.append(kind)
            pos += n
    return b"mdat" in order and b"moov" in order and order.index(b"mdat") < order.index(b"moov")


def index_first(path, tmpdir):
    """A copy with the index moved to the front (ffmpeg -movflags +faststart,
    no re-encoding), or None if ffmpeg isn't there."""
    if shutil.which("ffmpeg") is None:
        return None
    out = Path(tmpdir) / path.name
    subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", str(path), "-map", "0",
                    "-c", "copy", "-movflags", "+faststart", str(out)], check=True)
    return out


def push(local, sd_dir):
    local = Path(local).expanduser()
    if not local.is_dir():
        sys.exit(f"{local} is not a folder")
    sd_dir = sd_dir or f"/sd/music/{local.name}"
    files = sorted(p for p in local.rglob("*") if p.is_file() and not p.name.startswith("."))
    seen = {}
    sent = skipped = 0
    total = sum(p.stat().st_size for p in files)
    done = 0
    tmp = tempfile.TemporaryDirectory()
    for p in files:
        rel = p.relative_to(local).as_posix()
        dest = f"{sd_dir}/{rel}"
        folder, name = dest.rsplit("/", 1)
        if folder not in seen:
            seen[folder] = listing(folder)
        src = p
        if m4a_needs_index_first(p):
            fixed = index_first(p, tmp.name)
            if fixed is None:
                print(f"  {rel}: its index is at the end and ffmpeg isn't installed; the robot can't play it")
            else:
                print(f"  {rel}: moved its index to the front (no re-encode)")
                src = fixed
        size = src.stat().st_size
        done += p.stat().st_size
        if seen[folder].get(name) == size:
            skipped += 1
            continue
        t0 = time.monotonic()
        with src.open("rb") as f:
            # Big songs take a while over Wi-Fi: about 1 MB/s.
            call("POST", dest, f, length=size, timeout=max(60, size // 200_000))
        dt = max(0.001, time.monotonic() - t0)
        sent += 1
        print(f"[{done * 100 // max(1, total):3d}%] {rel}  {size / 1e6:.1f} MB  {size / dt / 1e6:.2f} MB/s")
    print(f"{sent} sent, {skipped} already there -> {sd_dir}")


def ls(sd_dir):
    info = json.loads(call("GET", sd_dir))
    print(f"{info['path']}  ({info['card']})")
    for e in info["entries"]:
        print(f"  {e['name']}/" if e["dir"] else f"  {e['name']}  {e['size'] // 1024} KB")


def pull(sd_dir, local):
    local = Path(local).expanduser()
    local.mkdir(parents=True, exist_ok=True)
    info = json.loads(call("GET", sd_dir))
    for e in info["entries"]:
        if e["dir"]:
            continue
        out = local / e["name"]
        if out.exists() and out.stat().st_size == e["size"]:
            continue
        out.write_bytes(call("GET", f"{sd_dir}/{e['name']}", timeout=300))
        print(f"{sd_dir}/{e['name']} -> {out}")


def main():
    args = sys.argv[1:]
    if not args:
        sys.exit(__doc__)
    if not HOST:
        sys.exit("set STACKCHAN_HOST to the robot's address")
    cmd = args[0]
    if cmd == "push" and len(args) >= 2:
        push(args[1], args[2] if len(args) > 2 else "")
    elif cmd == "ls":
        ls(args[1] if len(args) > 1 else "/sd/music")
    elif cmd == "pull" and len(args) == 3:
        pull(args[1], args[2])
    elif cmd == "rm" and len(args) == 2:
        call("DELETE", args[1])
        print(f"removed {args[1]}")
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
