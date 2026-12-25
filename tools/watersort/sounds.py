#!/usr/bin/env python3
"""Cut Water Sort's effects from CC0 Freesound recordings (needs ffmpeg).

Usage: python3 -I tools/watersort/sounds.py RECORDINGS_DIR
RECORDINGS_DIR holds <freesound id>.mp3 files; see assets/CREDITS.md.
"""
import array
import math
import pathlib
import subprocess
import sys
import wave

RATE = 48000
SOURCES = pathlib.Path(sys.argv[1])
OUT = pathlib.Path(__file__).resolve().parents[2] / "games/watersort/assets"


def load(ident, start, end, extra=""):
    chain = "highpass=f=120" + ("," + extra if extra else "")
    raw = subprocess.run(
        ["ffmpeg", "-loglevel", "error", "-i", str(SOURCES / f"{ident}.mp3"),
         "-af", chain, "-f", "f32le", "-ac", "1", "-ar", str(RATE), "-"],
        capture_output=True, check=True).stdout
    samples = array.array("f", raw)
    return list(samples[int(start * RATE):int(end * RATE)])


def onset(x, lead=0.002):
    """Drop the silence before the first hit."""
    threshold = max(map(abs, x)) * 0.12
    first = next(i for i, v in enumerate(x) if abs(v) >= threshold)
    return x[max(0, first - int(lead * RATE)):]


def speed(x, rate, rate_end=None, seconds=None):
    """Play x like tape at a rate that may glide; higher is higher pitched."""
    rate_end = rate if rate_end is None else rate_end
    length = int(seconds * RATE) if seconds else int(len(x) / max(rate, rate_end))
    out, at = [], 0.0
    for i in range(length):
        j = int(at)
        if j + 1 >= len(x):
            break
        out.append(x[j] + (x[j + 1] - x[j]) * (at - j))
        at += rate + (rate_end - rate) * i / length
    return out


def fade(x, fade_in=0.001, fade_out=0.02):
    x = list(x)
    a, b = min(len(x), int(fade_in * RATE)), min(len(x), int(fade_out * RATE))
    for i in range(a):
        x[i] *= i / a
    for i in range(b):
        x[-1 - i] *= i / b
    return x


def damp(x, seconds):
    """Shorten a ring, as a hand on the glass would."""
    return [v * math.exp(-i / (seconds * RATE)) for i, v in enumerate(x)]


def peak(x, level):
    k = level / max(map(abs, x))
    return [v * k for v in x]


def loud(x, rms, ceiling=0.85):
    """Match steady sounds by energy rather than by their tallest spike."""
    k = rms / math.sqrt(sum(v * v for v in x) / len(x))
    return [ceiling * math.tanh(v * k / ceiling) for v in x]


def mix(*layers):
    """Each layer is (start seconds, samples)."""
    out = [0.0] * max(int(at * RATE) + len(x) for at, x in layers)
    for at, x in layers:
        for i, v in enumerate(x):
            out[int(at * RATE) + i] += v
    top = max(map(abs, out))
    return [v * min(1.0, 0.9 / top) for v in out]


def save(name, x):
    end = next(i for i in range(len(x), 0, -1) if abs(x[i - 1]) > 0.002)
    x = x[:end]
    data = array.array("h", (int(max(-1.0, min(1.0, v)) * 32767) for v in x))
    with wave.open(str(OUT / f"{name}.wav"), "wb") as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes(data.tobytes())


OUT.mkdir(parents=True, exist_ok=True)

ding = fade(onset(load(189318, 23.40, 24.40)), 0.001, 0.15)
clink = onset(load(560267, 0.90, 1.60))
drop = fade(onset(load(792931, 0.0, 0.2)), 0.001, 0.03)
cork = fade(onset(load(882264, 0.0, 0.4)), 0.001, 0.05)
splash = fade(onset(load(451126, 0.0, 1.1)), 0.002, 0.2)
# Water filling a glass: its pitch already climbs through this stretch.
stream = load(330025, 0.55, 1.75)



def chime(steps, seconds=0.6):
    """The recorded ding retuned by a number of semitones."""
    return damp(speed(ding, 2 ** (steps / 12)), seconds)


for i, rate in enumerate((1.12, 1.0, 0.84)):
    save(f"select{i + 1}", peak(damp(speed(ding, rate), 0.12), 0.5))

save("deselect", peak(fade(damp(speed(clink, 0.78), 0.05), 0.001, 0.05), 0.35))

# One clip per (water already there, units poured). Silence covers the tilt.
for level in range(4):
    for amount in range(1, 5 - level):
        water = speed(stream, 0.72 + 0.13 * level, 0.72 + 0.13 * (level + amount),
                      0.32 + 0.07 * amount)
        save(f"pour{level}{amount}", [0.0] * int(0.12 * RATE) + loud(fade(water, 0.035, 0.11), 0.16))

save("done", peak(drop, 0.55))
save("tube", mix((0.0, peak(cork, 0.6)), (0.09, peak(chime(0), 0.35)),
                 (0.18, peak(chime(7), 0.28))))

knock = peak(fade(damp(speed(clink, 0.6), 0.03), 0.001, 0.03), 0.45)
save("invalid", mix((0.0, knock), (0.11, knock)))

back = speed(stream, 1.25, 0.75, 0.28)
save("undo", mix((0.0, loud(fade(back, 0.09, 0.03), 0.13)), (0.25, peak(drop, 0.45))))

save("restart", mix((0.0, peak(splash, 0.6)), (0.22, peak(speed(drop, 0.85), 0.3))))
save("pause", peak(speed(drop, 0.75), 0.35))
save("resume", peak(speed(drop, 1.2), 0.35))

# A major arpeggio up from seven semitones below the recording, then its chord.
win = [(0.1 + 0.11 * i, peak(chime(step - 7), 0.3)) for i, step in enumerate((0, 4, 7, 12, 16, 19))]
win += [(0.85, peak(chime(step - 7, 0.9), 0.22)) for step in (0, 4, 7, 12)]
win += [(0.0, peak(splash, 0.3))]
save("won", mix(*win))
