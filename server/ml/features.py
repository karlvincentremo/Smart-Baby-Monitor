import numpy as np
RATE = 16000  # mono, signed 16-bit little-endian, 1 s windows

def features(pcm: bytes) -> np.ndarray:
    x = np.frombuffer(pcm, dtype="<i2").astype(np.float32) / 32768
    if len(x) != RATE:
        raise ValueError("need exactly 1 s of 16 kHz PCM16")
    x = x - x.mean()
    x = x / (x.std() + 1e-4)  # ignore loudness: the board mic is quiet
    frames = np.lib.stride_tricks.sliding_window_view(x, 512)[::256] * np.hanning(512)
    power = np.abs(np.fft.rfft(frames)) ** 2
    bands = np.array_split(power, 32, axis=1)
    e = np.log(np.stack([b.sum(axis=1) for b in bands], axis=1) + 1e-9)
    return np.concatenate([e.mean(axis=0), e.std(axis=0)])
