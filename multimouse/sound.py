"""Click sounds: short sounds made by the program, or a WAV file, played with
paplay / pw-play / aplay (whichever is installed)."""

import math
import os
import random
import shutil
import struct
import subprocess
import wave

RATE = 22050


def _samples(kind):
    out = []
    if kind == "click":
        rng = random.Random(7)
        n = int(RATE * 0.012)
        for i in range(n):
            env = math.exp(-i / (RATE * 0.002))
            out.append((rng.random() * 2 - 1) * env * 0.9)
    elif kind == "tick":
        n = int(RATE * 0.018)
        for i in range(n):
            env = math.exp(-i / (RATE * 0.004))
            out.append(math.sin(2 * math.pi * 1800 * i / RATE) * env * 0.8)
    elif kind == "pop":
        n = int(RATE * 0.05)
        phase = 0.0
        for i in range(n):
            f = 700 - 500 * i / n
            phase += 2 * math.pi * f / RATE
            env = math.sin(math.pi * i / n)
            out.append(math.sin(phase) * env * 0.8)
    elif kind == "bell":
        n = int(RATE * 0.35)
        for i in range(n):
            env = math.exp(-i / (RATE * 0.08))
            t = i / RATE
            out.append((math.sin(2 * math.pi * 880 * t) * 0.6 + math.sin(2 * math.pi * 1760 * t) * 0.25) * env)
    return out


def wav_path(kind, volume):
    """The WAV file of a built-in sound at a volume (made once, kept in the cache)."""
    base = os.environ.get("XDG_CACHE_HOME") or os.path.join(os.path.expanduser("~"), ".cache")
    folder = os.path.join(base, "multimouse", "sounds")
    path = os.path.join(folder, "%s-%d.wav" % (kind, volume))
    if os.path.exists(path):
        return path
    os.makedirs(folder, exist_ok=True)
    gain = max(0, min(100, volume)) / 100.0
    data = b"".join(struct.pack("<h", int(max(-1.0, min(1.0, s * gain)) * 32767)) for s in _samples(kind))
    tmp = path + ".tmp"
    with wave.open(tmp, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes(data)
    os.replace(tmp, path)
    return path


def player():
    for p in ("paplay", "pw-play", "aplay"):
        if shutil.which(p):
            return p
    return ""


_running = []


def play(p):
    """Plays the click sound of pointer settings p (nothing when off or no player)."""
    a = p["assist"]
    kind = a["sound"]
    if kind == "off":
        return
    prog = player()
    if not prog:
        return
    vol = a["soundVolume"]
    if kind == "file":
        path = a["soundFile"]
        if not path or not os.path.isfile(path):
            return
        if prog == "paplay":
            cmd = [prog, "--volume=%d" % int(65536 * vol / 100), path]
        elif prog == "pw-play":
            cmd = [prog, "--volume=%.2f" % (vol / 100), path]
        else:
            cmd = [prog, "-q", path]
    else:
        path = wav_path(kind, vol)
        cmd = [prog, "-q", path] if prog == "aplay" else [prog, path]
    # at most a few sounds at once; finished players are collected here
    _running[:] = [r for r in _running if r.poll() is None]
    if len(_running) >= 4:
        return
    try:
        _running.append(subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                                         stdin=subprocess.DEVNULL))
    except OSError:
        pass

