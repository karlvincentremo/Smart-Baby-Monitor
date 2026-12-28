"""Usage (from server/): python ml/eval_clips.py   Scores whole clips with the alert rule."""
import wave, pathlib, joblib
from features import features

model = joblib.load("model.joblib")
for label in ("cry", "noncry"):
    total = alerts = 0
    for path in sorted(pathlib.Path("data/test", label).glob("*.wav")):
        with wave.open(str(path)) as w:
            pcm = w.readframes(w.getnframes())
        run = best = 0
        for i in range(0, len(pcm) - 31999, 32000):
            p = model.predict_proba([features(pcm[i:i + 32000])])[0, 1]
            run = run + 1 if p >= 0.4 else 0
            best = max(best, run)
        total += 1
        alerts += best >= 2
    print(f"{label}: {alerts} of {total} clips raised an alert")