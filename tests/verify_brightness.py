"""Check real decoded HEVC values across four live brightness changes."""
import argparse
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("clip")
parser.add_argument("--ffmpeg", required=True)
args = parser.parse_args()
decoded = subprocess.run(
    [args.ffmpeg, "-v", "error", "-i", args.clip, "-vf",
     "crop=32:32:(iw-32)/2:(ih-32)/2,scale=1:1:flags=area", "-pix_fmt", "rgb24",
     "-f", "rawvideo", "-"], check=True, stdout=subprocess.PIPE).stdout
if len(decoded) != 240 * 3:
    raise SystemExit(f"Expected 240 decoded frames, got {len(decoded) / 3}")
for phase, expected in enumerate((128, 64, 192, 128)):
    samples = decoded[phase * 60 * 3:(phase + 1) * 60 * 3]
    maximum_error = max(abs(value - expected) for value in samples)
    if maximum_error > 8:
        raise SystemExit(f"Phase {phase}: expected RGB {expected}, max error {maximum_error}")
    print(f"PASS: decoded phase {phase}, expected {expected}, range {min(samples)}..{max(samples)}")
