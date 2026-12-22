"""Generate a deterministic 2.9 s mono impulse with a decaying bass sweep."""
import sys
import wave
import numpy as np

rate = 48_000
rng = np.random.default_rng(128)
t = np.arange(int(rate * 2.4)) / rate
phase = 2 * np.pi * (t * 43 + 6 * (1 - np.exp(-19 * t)) + 14 * (1 - np.exp(-2 * t)))
harmonics = np.sin(phase) + .42 * np.sin(phase * 2.016) + .16 * np.sin(phase * 3.1)
dry = np.tanh(harmonics * 2 * np.exp(-2.6 * t) + rng.normal(size=t.size) * .55 * np.exp(-32 * t))
wet = np.pad(dry, (0, rate // 2))
for delay in range(40, 480, 13):
    offset = delay * 48
    wet[offset:offset + t.size] += dry * rng.uniform(-.17, .17) * np.exp(-delay / 170)
wet -= wet.mean()
with wave.open(sys.argv[1], "wb") as stream:
    stream.setparams((1, 2, rate, 0, "NONE", "NONE"))
    stream.writeframes((wet / np.max(np.abs(wet)) * .88 * 32767).astype("<i2").tobytes())
