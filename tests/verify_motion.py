"""Verify decoded image changes; container FPS alone cannot detect stale capture.

Run DesktopMotion.exe output.mp4, then this script with --mode barcode.
Run MotionTest.exe output.mp4, then this script with --mode alternating.
Run GameCaptureTest.exe fixture-pid output.mp4, then this script with --mode game.
The visible barcode fixture paints independently of capture/encoding. Its GDI
paint count is not a guarantee of how many frames DWM actually presented.
"""
import argparse
import subprocess

parser = argparse.ArgumentParser()
parser.add_argument("clip")
parser.add_argument("--ffmpeg", required=True)
parser.add_argument("--mode", choices=("barcode", "game", "alternating"), default="barcode")
parser.add_argument("--min-changes", type=int, default=180)
parser.add_argument("--max-hold-frames", type=int, default=8)
args = parser.parse_args()
vf = {"barcode": "crop=320:160:20:20,format=gray", "game": "crop=320:160:0:0,format=gray",
      "alternating": "scale=1:1,format=gray"}[args.mode]
raw = subprocess.run([args.ffmpeg, "-v", "error", "-i", args.clip, "-vf", vf,
                      "-fps_mode", "passthrough", "-f", "rawvideo", "pipe:1"],
                     check=True, stdout=subprocess.PIPE).stdout
if args.mode == "alternating":
    assert len(raw) == 120, f"Expected 120 frames, got {len(raw)}"
    errors = [i for i, pixel in enumerate(raw) if (pixel > 128) != bool(i & 1)]
    assert not errors, f"Repeated/wrong pictures at frames {errors[:20]}"
    print("PASS: all 120 decoded pictures alternate correctly")
else:
    stride = 320 * 160
    assert raw and len(raw) % stride == 0, "Incomplete decoded frames"
    counters = [sum((raw[o + 40 * 320 + 16 + 18 * bit] > 128) << bit
                    for bit in range(16)) for o in range(0, len(raw), stride)]
    longest = run = 1
    for previous, current in zip(counters, counters[1:]):
        run = run + 1 if current == previous else 1
        longest = max(longest, run)
    unique = len(set(counters))
    print(f"Decoded {len(counters)} frames; {unique} distinct scene counters; longest hold {longest} frames")
    print(f"Source counter first={counters[0]}, last={counters[-1]}, span={counters[-1] - counters[0] + 1}; "
          f"unrepresented counters within span={counters[-1] - counters[0] + 1 - unique}")
    if len(counters) > 2:
        steady = counters[2:]
        print(f"After first two frames: first={steady[0]}, last={steady[-1]}, span={steady[-1] - steady[0] + 1}, "
              f"distinct={len(set(steady))}, unrepresented={steady[-1] - steady[0] + 1 - len(set(steady))}")
    if len(counters) > 30:
        warm = counters[30:]
        print(f"After 30-frame startup: source span={warm[-1] - warm[0] + 1}, distinct={len(set(warm))}, "
              f"unrepresented={warm[-1] - warm[0] + 1 - len(set(warm))}")
    assert unique >= args.min_changes, "Too few fresh images despite encoded frame count"
    assert longest <= args.max_hold_frames, "Visible freeze in independently moving fixture"
    assert all(b >= a for a, b in zip(counters, counters[1:])), "Scene timestamps moved backwards"
    print("PASS: recorded scene changes meet the requested motion limits")
