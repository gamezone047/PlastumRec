"""Verify live Engine brightness changes are present in retained replay images."""
import argparse
import statistics
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("first")
parser.add_argument("second", nargs="?")
parser.add_argument("--ffmpeg", required=True)
args = parser.parse_args()


def white_levels(path):
    raw = subprocess.run(
        [args.ffmpeg, "-v", "error", "-i", path, "-vf", "crop=320:80:0:8",
         "-pix_fmt", "rgb24", "-f", "rawvideo", "-"],
        check=True, stdout=subprocess.PIPE).stdout
    stride = 320 * 80 * 3
    if len(raw) % stride:
        raise SystemExit("Decoded replay ends inside a frame")
    return [max(raw[offset:offset + stride]) for offset in range(0, len(raw), stride)]


first = white_levels(args.first)
if args.second is None:
    before, dimmed = statistics.median(first[:30]), statistics.median(first[-30:])
    if len(first) < 300 or before < 240 or not 120 <= dimmed <= 136:
        raise SystemExit(f"Incorrect continuous manual brightness: frames={len(first)}, values={before}, {dimmed}")
    print(f"PASS: one manual recording spans original/dimmed pixels {before}->{dimmed}; {len(first)} decoded frames")
    raise SystemExit(0)
second = white_levels(args.second)
if len(first) < 300 or len(second) < 120:
    raise SystemExit("Replay history is too short to span the live changes")
before = statistics.median(first[:30])
dimmed = statistics.median(first[-30:])
brightened = statistics.median(second[-30:])
if before < 240 or not 120 <= dimmed <= 136 or brightened < 240:
    raise SystemExit(f"Incorrect replay brightness: {before}, {dimmed}, {brightened}")
print(f"PASS: retained replay spans original/dimmed pixels {before}->{dimmed}; next replay brightened to {brightened}")
print(f"Decoded replay frame counts: {len(first)}, {len(second)}")
