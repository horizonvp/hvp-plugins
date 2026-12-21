"""Measures how far a take's sound is from its picture, from an HVPRecord.SyncTest take.

    python measure_sync.py <take.mp4> [--ffmpeg <ffmpeg.exe>]

The sync test flashes the whole view white and starts a 1 kHz beep in the same frame, every second. This finds
each flash's first frame and each beep's first sample, pairs them, and prints the offsets (positive: the sound
is late). A take in sync is within about 6 ms: the mixer works in 256-sample buffers (5.3 ms at 48 kHz),
and a frame at 30 fps is 33 ms. Python 3 and ffmpeg only.
"""
import argparse, array, math, re, shutil, subprocess, sys

RATE = 48000
CYCLE = 48  # samples in one 1 kHz cycle, 1 ms
SIN = [math.sin(2 * math.pi * i / CYCLE) for i in range(CYCLE)]
COS = [math.cos(2 * math.pi * i / CYCLE) for i in range(CYCLE)]


def run(cmd):
    return subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)


def flashes(ffmpeg, take):
    """(frame time, mean luma) per frame, then the times of the frames where a flash starts."""
    out = run([ffmpeg, "-hide_banner", "-i", take, "-an", "-vf",
               "scale=32:18,signalstats,metadata=print:key=lavfi.signalstats.YAVG:file=-", "-f", "null", "-"]).stdout.decode()
    times, lumas = [], []
    for m in re.finditer(r"pts_time:([0-9.]+)\s+lavfi\.signalstats\.YAVG=([0-9.]+)", out):
        times.append(float(m.group(1)))
        lumas.append(float(m.group(2)))
    if not lumas:
        sys.exit("no video frames found")
    ordered = sorted(lumas)
    threshold = (ordered[len(ordered) // 2] + ordered[-1]) / 2
    onsets = [times[i] for i in range(1, len(lumas)) if lumas[i] >= threshold > lumas[i - 1]]
    return times, onsets


def tone(samples, start, length):
    """The 1 kHz amplitude of samples[start:start+length] (a whole number of 1 ms cycles)."""
    s = c = 0.0
    for i in range(length):
        x = samples[start + i]
        s += x * SIN[i % CYCLE]
        c += x * COS[i % CYCLE]
    return math.sqrt(s * s + c * c) * 2 / length


def beeps(ffmpeg, take):
    """The times of each beep's first sample, and the sound's length."""
    raw = run([ffmpeg, "-hide_banner", "-i", take, "-vn", "-ac", "1", "-ar", str(RATE), "-f", "f32le", "-"]).stdout
    samples = array.array("f")
    samples.frombytes(raw[: len(raw) // 4 * 4])
    # Find them: 1 kHz amplitude over 5 ms windows (a 200 Hz wide band), every millisecond.
    win = 5 * CYCLE
    amp = [tone(samples, b * CYCLE, win) for b in range((len(samples) - win) // CYCLE)]
    if not amp or max(amp) <= 0:
        return [], len(samples) / RATE
    threshold = max(amp) * 0.3
    onsets, quiet = [], 300
    for b, a in enumerate(amp):
        if a >= threshold and quiet >= 300:
            # Pin it to the sample: a one-cycle window starting n samples before the tone's first sample overlaps it
            # by CYCLE - n, so its amplitude ramps up over one cycle and is at half where n = CYCLE / 2.
            lo, hi = max(0, (b - 10) * CYCLE), min(len(samples) - CYCLE, (b + 10) * CYCLE)
            env = [(n, tone(samples, n, CYCLE)) for n in range(lo, hi)]
            peak = max(e for _, e in env)
            half = next(n for n, e in env if e >= peak / 2)
            onsets.append((half + CYCLE / 2) / RATE)
        quiet = 0 if a >= threshold else quiet + 1
    return onsets, len(samples) / RATE


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("take")
    ap.add_argument("--ffmpeg", default=shutil.which("ffmpeg") or "ffmpeg")
    a = ap.parse_args()

    times, flash = flashes(a.ffmpeg, a.take)
    beep, sound_len = beeps(a.ffmpeg, a.take)
    fps = (len(times) - 1) / (times[-1] - times[0]) if len(times) > 1 else 0
    print("video: %d frames, %.3f s (%.2f fps); sound: %.3f s" % (len(times), len(times) / fps if fps else 0, fps, sound_len))
    print("%d flashes, %d beeps" % (len(flash), len(beep)))
    pairs = []
    for f in flash:
        near = min(beep, key=lambda b: abs(b - f), default=None)
        if near is not None and abs(near - f) < 0.4:
            pairs.append((f, (near - f) * 1000))
    if not pairs:
        sys.exit("no flash and beep pairs found")
    for f, off in pairs:
        print("  flash at %7.3f s: sound %+6.1f ms" % (f, off))
    offs = [o for _, o in pairs]
    print("offset: mean %+.1f ms, min %+.1f, max %+.1f, spread %.1f ms" % (sum(offs) / len(offs), min(offs), max(offs), max(offs) - min(offs)))
    if len(pairs) > 2:
        n = len(pairs)
        mx = sum(f for f, _ in pairs) / n
        my = sum(offs) / n
        slope = sum((f - mx) * (o - my) for f, o in pairs) / max(1e-9, sum((f - mx) ** 2 for f, _ in pairs))
        print("drift: %+.2f ms per minute" % (slope * 60))


if __name__ == "__main__":
    main()
