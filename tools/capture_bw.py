#!/usr/bin/env python3
"""Capture an animated GIF of the Portal Turret B&W watchface (aplite emulator).

Builds/installs nothing itself; run `pebble build && pebble install --emulator aplite`
in bw/ first. Needs the Pebble SDK + Pillow. Writes bw/screenshots/aplite-bw-flick.gif."""
import subprocess

from pathlib import Path
from PIL import Image

BW = Path(__file__).resolve().parent.parent / "bw"
SHOTS = BW / "screenshots"
FRAME_MS = 100

def run(*cmd, timeout=120):
    return subprocess.run(cmd, cwd=BW, check=True, capture_output=True, text=True, timeout=timeout)

def main():
    SHOTS.mkdir(parents=True, exist_ok=True)
    tmp = SHOTS / ".bw-frame.png"
    frames = []
    # capture ~one full slow rotation
    n_target = 40
    for _ in range(n_target):
        run("pebble", "screenshot", "--emulator", "aplite", "--no-correction",
            "--no-open", str(tmp), timeout=120)
        img = Image.open(tmp).convert("RGB")
        if not frames or img.tobytes() != frames[-1].tobytes():
            frames.append(img)
    tmp.unlink(missing_ok=True)
    if not frames:
        raise SystemExit("no frames captured")
    path = SHOTS / "aplite-bw-flick.gif"
    frames[0].save(path, save_all=True, append_images=frames[1:], duration=FRAME_MS,
                   loop=0, optimize=False, disposal=0)
    print(f"captured {len(frames)} frames, unique={len(set(f.tobytes() for f in frames))} -> {path}")

if __name__ == "__main__":
    main()
