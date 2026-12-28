"""Usage: python ml/train.py data
Needs data/{train,test}/{cry,noncry}/*.wav (16 kHz mono PCM16).
Keep each original recording (and each baby) in only one split."""
import sys, wave, pathlib, joblib
import numpy as np
from sklearn.ensemble import RandomForestClassifier
from sklearn.metrics import classification_report, confusion_matrix
from features import features, RATE

def load(folder):
    X, y, clips = [], [], []
    for label, name in enumerate(["noncry", "cry"]):
        for path in sorted((folder / name).glob("*.wav")):
            with wave.open(str(path)) as w:
                if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (RATE, 1, 2):
                    sys.exit(f"{path}: must be 16 kHz mono 16-bit")
                pcm = w.readframes(w.getnframes())
            for i in range(0, len(pcm) - RATE * 2 + 1, RATE * 2):
                X.append(features(pcm[i:i + RATE * 2])); y.append(label); clips.append(path.name)
    if len(set(y)) < 2:
        sys.exit(f"{folder}: need both cry and noncry audio (at least 1 s each)")
    return np.array(X), np.array(y), clips

root = pathlib.Path(sys.argv[1])
X, y, _ = load(root / "train")
model = RandomForestClassifier(n_estimators=300, class_weight="balanced", random_state=0).fit(X, y)
Xt, yt, clips = load(root / "test")
pred = model.predict_proba(Xt)[:, 1] >= 0.4  # keep equal to THRESHOLD in server.py
print("Per 1 s window\n", confusion_matrix(yt, pred))
print(classification_report(yt, pred, target_names=["noncry", "cry"], zero_division=0))
for clip, truth, p in zip(clips, yt, pred):
    if truth != p:
        print("wrong:", clip)
joblib.dump(model, "model.joblib")
