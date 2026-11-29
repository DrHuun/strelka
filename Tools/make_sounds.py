# Synthesizes the fight sounds (no recordings, nothing downloaded): python Tools/make_sounds.py [out_dir]
# Each sound is a low "thump" (a sine sliding down in pitch), shaped noise for the slap, and a short click.
import os
import sys
import wave

import numpy as np

RATE = 44100
OUT = sys.argv[1] if len(sys.argv) > 1 else 'Downloads/built/sounds'
rng = np.random.default_rng(1990)


def t(seconds):
    return np.arange(int(RATE * seconds)) / RATE


def band(noise, low, high):
    """Keep only the frequencies between low and high (soft edges)."""
    spectrum = np.fft.rfft(noise)
    freq = np.fft.rfftfreq(len(noise), 1.0 / RATE)
    gain = 1.0 / (1.0 + (low / np.maximum(freq, 1.0)) ** 6) / (1.0 + (freq / high) ** 6)
    return np.fft.irfft(spectrum * gain, len(noise))


def noise(seconds, low, high, decay):
    x = t(seconds)
    n = band(rng.standard_normal(len(x)), low, high)
    return n / (np.abs(n).max() + 1e-9) * np.exp(-x / decay)


def thump(seconds, f0, f1, decay, slide=0.04):
    x = t(seconds)
    freq = f1 + (f0 - f1) * np.exp(-x / slide)
    return np.sin(2 * np.pi * np.cumsum(freq) / RATE) * np.exp(-x / decay)


def mix(seconds, *parts):
    out = np.zeros(int(RATE * seconds))
    for gain, start, part in parts:
        i = int(RATE * start)
        part = part[:len(out) - i]
        out[i:i + len(part)] += gain * part
    return out


def finish(x, drive=1.6, peak=0.9):
    x = np.tanh(x * drive)                                     # soft clipping: a fuller, "punchier" sound
    fade = int(RATE * 0.004)
    x[:16] *= np.linspace(0, 1, 16)
    x[-fade:] *= np.linspace(1, 0, fade)
    return x / (np.abs(x).max() + 1e-9) * peak


def whoosh(seconds, low, high, peak_at=0.45):
    x = t(seconds)
    n = rng.standard_normal(len(x))
    parts = np.zeros(len(x))
    steps = 12                                                 # the band slides up and back down: air being cut
    for k in range(steps):
        a, b = len(x) * k // steps, len(x) * (k + 1) // steps
        pos = (k + 0.5) / steps
        centre = low + (high - low) * np.exp(-((pos - peak_at) / 0.28) ** 2)
        parts[a:b] = band(n, centre * 0.6, centre * 1.5)[a:b]
    env = np.sin(np.pi * np.clip(x / seconds, 0, 1)) ** 2
    return parts / (np.abs(parts).max() + 1e-9) * env


SOUNDS = {
    'hit_light': lambda: finish(mix(0.20,
        (1.0, 0.0, thump(0.20, 190, 70, 0.045)),
        (0.8, 0.0, noise(0.20, 300, 2200, 0.022)),
        (0.5, 0.0, noise(0.03, 2500, 7000, 0.004)))),
    'hit_mid': lambda: finish(mix(0.26,
        (1.1, 0.0, thump(0.26, 150, 55, 0.07)),
        (0.8, 0.0, noise(0.26, 200, 1500, 0.035)),
        (0.4, 0.0, noise(0.03, 2000, 6000, 0.005)))),
    'hit_heavy': lambda: finish(mix(0.42,
        (1.3, 0.0, thump(0.42, 130, 38, 0.11, 0.06)),
        (0.9, 0.0, noise(0.42, 150, 1300, 0.05)),
        (0.7, 0.0, noise(0.05, 1800, 6500, 0.008)),
        (0.3, 0.03, noise(0.2, 80, 400, 0.08))), drive=2.2),
    'hit_counter': lambda: finish(mix(0.5,
        (1.3, 0.0, thump(0.5, 140, 36, 0.13, 0.06)),
        (1.0, 0.0, noise(0.5, 200, 1800, 0.05)),
        (1.0, 0.0, noise(0.06, 2500, 9000, 0.010)),
        (0.25, 0.0, thump(0.5, 900, 620, 0.09, 0.2))), drive=2.4),
    'block': lambda: finish(mix(0.16,
        (0.7, 0.0, thump(0.16, 320, 190, 0.028)),
        (0.9, 0.0, noise(0.16, 500, 1800, 0.018)),
        (0.3, 0.0, noise(0.02, 3000, 8000, 0.003))), drive=1.2, peak=0.6),
    'wall': lambda: finish(mix(0.7,
        (1.4, 0.0, thump(0.7, 95, 30, 0.16, 0.08)),
        (0.9, 0.0, noise(0.7, 100, 900, 0.12)),
        (0.6, 0.0, noise(0.08, 1500, 5000, 0.012)),
        (0.4, 0.06, noise(0.5, 1200, 4500, 0.10))), drive=2.4),
    'throw': lambda: finish(mix(0.3,
        (0.8, 0.0, noise(0.12, 900, 3500, 0.03)),
        (0.6, 0.0, thump(0.12, 240, 140, 0.03)),
        (0.7, 0.12, noise(0.15, 700, 2800, 0.04))), drive=1.2, peak=0.6),
    'fall': lambda: finish(mix(0.5,
        (1.2, 0.0, thump(0.5, 100, 40, 0.09, 0.05)),
        (0.8, 0.0, noise(0.5, 100, 700, 0.07)),
        (0.5, 0.0, noise(0.04, 1200, 4000, 0.008)),
        (0.5, 0.13, thump(0.3, 85, 45, 0.06)),
        (0.3, 0.13, noise(0.3, 100, 600, 0.05))), drive=1.8, peak=0.8),
    'whoosh_light': lambda: finish(whoosh(0.20, 500, 2400), drive=1.0, peak=0.35),
    'whoosh_heavy': lambda: finish(whoosh(0.34, 300, 1500, 0.55), drive=1.0, peak=0.45),
}

os.makedirs(OUT, exist_ok=True)
for name, make in SOUNDS.items():
    data = make()
    with wave.open(os.path.join(OUT, name + '.wav'), 'wb') as f:
        f.setnchannels(1)
        f.setsampwidth(2)
        f.setframerate(RATE)
        f.writeframes((data * 32767).astype('<i2').tobytes())
    print('SOUND %s %.2f s peak %.2f' % (name, len(data) / RATE, np.abs(data).max()))
