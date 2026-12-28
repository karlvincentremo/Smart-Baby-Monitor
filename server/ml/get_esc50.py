"""Usage (from server/): python ml/get_esc50.py
Downloads ESC-50 (CC BY-NC, https://github.com/karolpiczak/ESC-50) into data/.
Needs numpy and scipy. Train and test never share a source recording."""
import csv, io, pathlib, random, urllib.request, wave, zipfile
import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly

URL = "https://github.com/karolpiczak/ESC-50/archive/refs/heads/master.zip"
zpath = pathlib.Path("data/esc50.zip")
zpath.parent.mkdir(exist_ok=True)
if not zpath.exists():
    print("downloading about 600 MB ...")
    urllib.request.urlretrieve(URL, zpath)
z = zipfile.ZipFile(zpath)
rows = list(csv.DictReader(io.TextIOWrapper(z.open("ESC-50-master/meta/esc50.csv"), "utf-8")))

rng = random.Random(0)
cry = [r for r in rows if r["category"] == "crying_baby"]
sources = sorted({r["src_file"] for r in cry})
rng.shuffle(sources)
test_src = set()
for s in sources:                       # at least 20 cry clips for testing
    if sum(r["src_file"] in test_src for r in cry) >= 20: break
    test_src.add(s)
picked = list(cry)
for name in sorted({r["category"] for r in rows} - {"crying_baby"}):
    group = [r for r in rows if r["category"] == name]
    picked += rng.sample(group, 5)      # 5 clips of every other sound
others = sorted({r["src_file"] for r in picked} - set(sources))
test_src |= set(rng.sample(others, len(others) // 2))

for r in picked:
    split = "test" if r["src_file"] in test_src else "train"
    label = "cry" if r["category"] == "crying_baby" else "noncry"
    out = pathlib.Path("data", split, label, f"{r['category']}_{r['filename']}")
    out.parent.mkdir(parents=True, exist_ok=True)
    rate, x = wavfile.read(io.BytesIO(z.read("ESC-50-master/audio/" + r["filename"])))
    y = resample_poly(x.astype(np.float32), 160, 441)   # 44.1 kHz -> 16 kHz
    with wave.open(str(out), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
        w.writeframes(np.clip(y, -32768, 32767).astype("<i2").tobytes())

for split in ("train", "test"):
    for label in ("cry", "noncry"):
        print(split, label, len(list(pathlib.Path("data", split, label).glob("*.wav"))))
