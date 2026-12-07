"""Validate decoded asynchronous GPU/CPU input without displaying the clips."""
import argparse
import statistics
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("--ffmpeg", required=True)
parser.add_argument("clips", nargs="+")
args = parser.parse_args()
for path in args.clips:
    result = subprocess.run(
        [args.ffmpeg, "-v", "error", "-i", path, "-vf", "scale=16:16,format=gray", "-f", "rawvideo", "-"],
        capture_output=True, check=True,
    )
    assert len(result.stdout) == 120 * 256, f"{path}: expected exactly 120 decoded frames"
    means = [statistics.mean(result.stdout[start:start + 256]) for start in range(0, len(result.stdout), 256)]
    error = max(abs(value - (255 if (index // 10) & 1 else 0)) for index, value in enumerate(means))
    assert error <= 3, f"{path}: stale, overwritten or reordered input texture (maximum luma error {error})"
    print(f"PASS: {path}: 120 decoded frames, all 12 black/white sections aligned, maximum luma error {error}")
