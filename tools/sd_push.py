#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 JJ Hartnett <jj.hartnett777@gmail.com>
# SPDX-License-Identifier: BSL-1.0
"""The Stack-chan's microSD card over Wi-Fi (/api/<tier>/sd), no card pulling.

    tools/sd_push.py push LOCAL [SD_DIR]       copy a folder or one file up, skipping files already
                                               there. Without SD_DIR it goes where it belongs:
                                               songs to /sd/music/<folder's name>, videos to
                                               /sd/videos, and a folder laid out like the card
                                               (music/, videos/, photos/ inside) to the card as is
    tools/sd_push.py convert LOCAL [OUT_DIR]   only make the robot's video files, to copy with a
                                               card reader (long films: Wi-Fi is slow)
    tools/sd_push.py ls [SD_DIR]               list a folder (default /sd/music)
    tools/sd_push.py pull SD_DIR LOCAL_DIR     copy the files of a folder down (e.g. /sd/photos)
    tools/sd_push.py rm SD_PATH                delete a file or folder

Environment:
    STACKCHAN_HOST   the robot's address (required; Settings shows it, e.g. stackchan-xxxxxx.local)
    STACKCHAN_TIER   gemini / roombot / serverbot (default: ask the robot which one it runs)
    STACKCHAN_TOKEN  the remote token, if the firmware has one (CONFIG_STACKCHAN_REMOTE_TOKEN)

Examples:
    tools/sd_push.py push ~/Music/"Abbey Road"
    tools/sd_push.py push ~/Videos/holiday.mp4
    tools/sd_push.py push sdcard               (a firmware repo's starter card)
    tools/sd_push.py push ~/Pictures/stickers "/sd/photos/sticker packs"
    tools/sd_push.py pull /sd/photos ~/Pictures/stack-chan

Copying with a card reader works just as well: songs go anywhere under music/
on the card (FAT32, 32 GB or less). One catch: an M4A whose index sits at the
end of the file won't play; push it with this script, which moves the index
to the front with ffmpeg (no re-encoding).

Videos: any video ffmpeg reads (MP4, MKV, MOV, WebM...) is converted on the
way up to what the robot plays: an AVI of 320 x 240 Motion-JPEG at 10 frames
a second with PCM sound, about 10 MB a minute. Needs ffmpeg.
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


VIDEO_EXT = {".mp4", ".m4v", ".mkv", ".mov", ".webm", ".avi", ".mpg", ".mpeg", ".wmv", ".flv", ".ts", ".ogv", ".gif"}
CARD_DIRS = ("music", "videos", "photos")
# What the robot plays (components/stackchan_media/sd_avi.hpp).
VIDEO_W, VIDEO_H, VIDEO_FPS, VIDEO_Q, VIDEO_RATE = 320, 240, 10, 6, 24000


def streams(path):
    """ffprobe's streams of a file ([] if it can't be read); None without ffprobe."""
    if shutil.which("ffprobe") is None:
        return None
    r = subprocess.run(["ffprobe", "-v", "error", "-show_streams", "-of", "json", str(path)],
                       capture_output=True, text=True)
    try:
        return json.loads(r.stdout).get("streams", [])
    except ValueError:
        return []


def video_kind(path):
    """'ready' = a video the robot plays as it is, 'convert' = a video that
    needs converting, '' = not a video (a song, a picture...)."""
    if path.suffix.lower() not in VIDEO_EXT:
        return ""
    st = streams(path)
    if st is None:  # no ffprobe: an AVI may be fine as it is; the rest can't be made
        return "ready" if path.suffix.lower() == ".avi" else "convert"
    video = [s for s in st if s.get("codec_type") == "video" and not s.get("disposition", {}).get("attached_pic")]
    audio = [s for s in st if s.get("codec_type") == "audio"]
    if not video:
        return ""  # an .mp4 with only sound: a song
    v = video[0]
    fits = (path.suffix.lower() == ".avi" and v.get("codec_name") == "mjpeg" and v.get("pix_fmt") in ("yuvj420p", "yuvj422p")
            and int(v.get("width", 0)) <= VIDEO_W and int(v.get("height", 0)) <= VIDEO_H
            and len(audio) >= 1 and audio[0].get("codec_name") in ("pcm_s16le", "pcm_u8"))
    return "ready" if fits else "convert"


def convert_video(path, out):
    """Any video -> the robot's AVI. False if ffmpeg isn't there or can't read it."""
    if shutil.which("ffmpeg") is None:
        return False
    st = streams(path) or []
    silent = not any(s.get("codec_type") == "audio" for s in st)
    cmd = ["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", "-i", str(path)]
    if silent:  # the robot's clock is the sound: give it a silent track
        cmd += ["-f", "lavfi", "-i", f"anullsrc=r={VIDEO_RATE}:cl=mono", "-shortest"]
    cmd += ["-map", "0:v:0", "-map", "1:a:0" if silent else "0:a:0",
            "-vf", f"fps={VIDEO_FPS},scale={VIDEO_W}:{VIDEO_H}:force_original_aspect_ratio=decrease:force_divisible_by=2",
            "-c:v", "mjpeg", "-q:v", str(VIDEO_Q), "-pix_fmt", "yuvj420p",
            "-c:a", "pcm_s16le", "-ar", str(VIDEO_RATE), "-ac", "1", str(out)]
    return subprocess.run(cmd).returncode == 0 and out.exists()


def local_files(local):
    """(file, path relative to what was named) for a folder or a single file."""
    if local.is_file():
        return [(local, local.name)]
    if not local.is_dir():
        sys.exit(f"{local} is not a file or folder")
    return [(p, p.relative_to(local).as_posix()) for p in sorted(local.rglob("*"))
            if p.is_file() and not p.name.startswith(".")]


def convert(local, out_dir):
    local = Path(local).expanduser()
    out_dir = Path(out_dir).expanduser() if out_dir else (local if local.is_dir() else local.parent) / "for-robot"
    made = 0
    for p, rel in local_files(local):
        if out_dir in p.parents or video_kind(p) != "convert":
            continue
        out = (out_dir / rel).with_suffix(".avi")
        out.parent.mkdir(parents=True, exist_ok=True)
        print(f"  {rel}: converting...")
        if convert_video(p, out):
            made += 1
            print(f"  -> {out}  {out.stat().st_size / 1e6:.1f} MB")
        else:
            print(f"  {rel}: ffmpeg is missing or can't read it")
    print(f"{made} made in {out_dir}: copy them into videos/ on the card")


def push(local, sd_dir):
    local = Path(local).expanduser()
    files = local_files(local)
    # A folder laid out like the card goes up as it is (only its card folders).
    card = not sd_dir and local.is_dir() and any((local / d).is_dir() for d in CARD_DIRS)
    if card:
        files = [(p, rel) for p, rel in files if rel.split("/", 1)[0] in CARD_DIRS and "/" in rel]
    seen = {}
    sent = skipped = 0
    total = sum(p.stat().st_size for p, _ in files)
    done = 0
    tmp = tempfile.TemporaryDirectory()
    where = set()
    for p, rel in files:
        kind = video_kind(p)
        if card:
            dest = f"/sd/{rel}"
        elif sd_dir:
            dest = f"{sd_dir}/{rel}"
        elif kind:
            dest = f"/sd/videos/{rel}"
        else:
            dest = f"/sd/music/{local.name}/{rel}" if local.is_dir() else f"/sd/music/{rel}"
        if kind == "convert":
            dest = dest.rsplit(".", 1)[0] + ".avi"
        folder, name = dest.rsplit("/", 1)
        where.add(folder)
        if folder not in seen:
            seen[folder] = listing(folder)
        src = p
        if kind == "convert":
            done += p.stat().st_size
            if name in seen[folder]:  # converted and sent before
                skipped += 1
                continue
            print(f"  {rel}: converting for the robot...")
            src = Path(tmp.name) / f"{len(seen)}-{sent}-{name}"
            if not convert_video(p, src):
                print(f"  {rel}: needs ffmpeg to convert it (or ffmpeg can't read it); skipped")
                continue
            done -= p.stat().st_size
        elif m4a_needs_index_first(p):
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
            # Big files take a while over Wi-Fi.
            call("POST", dest, f, length=size, timeout=max(60, size // 50_000))
        dt = max(0.001, time.monotonic() - t0)
        sent += 1
        print(f"[{done * 100 // max(1, total):3d}%] {rel}  {size / 1e6:.1f} MB  {size / dt / 1e6:.2f} MB/s")
    print(f"{sent} sent, {skipped} already there -> {', '.join(sorted(where)) or 'nothing to send'}")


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
    cmd = args[0]
    if cmd == "convert" and len(args) in (2, 3):
        return convert(args[1], args[2] if len(args) > 2 else "")
    if not HOST:
        sys.exit("set STACKCHAN_HOST to the robot's address")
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
