import os, sys, json, time, sqlite3, pathlib, threading, wave
from http.server import ThreadingHTTPServer, BaseHTTPRequestHandler

sys.path.insert(0, str(pathlib.Path(__file__).parent.parent / "ml"))
# Example thresholds: justify and document your own
TEMP_RANGE, RH_MAX, THRESHOLD, NEED, COOLDOWN = (18, 33), 85, float(os.environ.get("BM_THRESHOLD", "0.4")), 2, 60

class App:
    def __init__(self, db=":memory:", classify=None):
        self.db = sqlite3.connect(db, check_same_thread=False)
        self.db.executescript("""
        CREATE TABLE IF NOT EXISTS readings(ts REAL, device TEXT, data TEXT);
        CREATE TABLE IF NOT EXISTS events(id INTEGER PRIMARY KEY, ts REAL, device TEXT, kind TEXT, ack REAL);""")
        self.classify, self.streak, self.lock = classify, {}, threading.Lock()
        self.moved, self.bad_temp, self.humid = {}, {}, {}

    def alert(self, device, kind):
        last = self.db.execute("SELECT MAX(ts) FROM events WHERE device=? AND kind=?", (device, kind)).fetchone()[0]
        if last is None or time.time() - last >= COOLDOWN:
            self.db.execute("INSERT INTO events(ts,device,kind) VALUES(?,?,?)", (time.time(), device, kind))

    def reading(self, device, d):
        t, rh = float(d["temp_c"]), float(d["rh"])
        self.db.execute("INSERT INTO readings VALUES(?,?,?)", (time.time(), device, json.dumps(d)))
        # one alert when a limit is crossed; re-arms only after a clear recovery
        lo, hi = TEMP_RANGE
        was = self.bad_temp.get(device, False)
        bad = t < lo or t >= hi
        if bad and not was: self.alert(device, "temperature")
        self.bad_temp[device] = bad or (was and not lo + 0.5 <= t <= hi - 0.5)
        was = self.humid.get(device, False)
        if rh > RH_MAX and not was: self.alert(device, "humidity")
        self.humid[device] = rh > RH_MAX or (was and rh > RH_MAX - 3)
        if d.get("moved") and not self.moved.get(device): self.alert(device, "device_moved")
        self.moved[device] = d.get("moved")

    def event(self, device, d):
        """An event the board queued itself, possibly while the network was down."""
        kind, ts = d["kind"], time.time() - max(0.0, float(d["age_s"]))
        if kind not in ("temperature", "device_moved", "blocked"):
            raise ValueError("unknown kind")
        same = self.db.execute("SELECT 1 FROM events WHERE device=? AND kind=? AND ABS(ts-?)<?",
                               (device, kind, ts, COOLDOWN)).fetchone()
        if not same:
            self.db.execute("INSERT INTO events(ts,device,kind) VALUES(?,?,?)", (ts, device, kind))
        return {"ok": True}

    def audio(self, device, pcm):
        p = self.classify(pcm)
        count, seen = self.streak.get(device, (0, 0))
        if time.time() - seen > 20: count = 0  # the board needs about 10 s per clip
        count = count + 1 if p >= THRESHOLD else 0
        self.streak[device] = (count, time.time())
        print(f"cry score {p:.2f} (needs {THRESHOLD}), in a row {count} (needs {NEED})", flush=True)
        if count >= NEED: self.alert(device, "cry")
        return {"probability": p, "consecutive": count}

    def status(self):
        rows = self.db.execute("SELECT device, data, MAX(ts) FROM readings GROUP BY device").fetchall()
        out = []
        for d, j, ts in rows:
            count, seen = self.streak.get(d, (0, 0))
            out.append({"device": d, **json.loads(j), "age_s": round(time.time() - ts),
                        "stale": time.time() - ts > 15,
                        "hot": float(json.loads(j)["temp_c"]) >= TEMP_RANGE[1],
                        "cry": count >= NEED and time.time() - seen < 15})
        return out

    def history(self):
        rows = self.db.execute("SELECT ts, data FROM readings ORDER BY ts DESC LIMIT 100")
        return [{"ts": ts, **json.loads(j)} for ts, j in rows]

    def events(self):
        rows = self.db.execute("SELECT id,ts,device,kind,ack FROM events ORDER BY id DESC LIMIT 200")
        return [dict(zip(["id", "ts", "device", "kind", "ack"], r)) for r in rows]

def save_clip(folder, pcm):
    """Opt-in recording for dataset collection (set BM_SAVE_DIR)."""
    pathlib.Path(folder).mkdir(parents=True, exist_ok=True)
    with wave.open(os.path.join(folder, f"{time.time_ns()}.wav"), "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(16000)
        w.writeframes(pcm)

def make_server(app, token, port=8000, host="0.0.0.0"):
    class H(BaseHTTPRequestHandler):
        timeout = 10
        def reply(self, code, body):
            data = json.dumps(body).encode()
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(data)))
            self.end_headers(); self.wfile.write(data)

        def handle_any(self):
            if self.headers.get("Authorization") != f"Bearer {token}":
                return self.reply(401, {"error": "unauthorized"})
            try:
                n = int(self.headers.get("Content-Length", 0))
                if not 0 <= n <= 40000: return self.reply(413, {"error": "too large"})
                body = self.rfile.read(n)
                device = self.headers.get("X-Device", "board1")
                route = (self.command, self.path)
                save_dir = os.environ.get("BM_SAVE_DIR")
                if route == ("POST", "/audio") and save_dir and len(body) == 32000:
                    save_clip(save_dir, body)
                    if app.classify is None:
                        return self.reply(200, {"saved": True})
                if route == ("POST", "/audio") and app.classify is None:
                    return self.reply(503, {"error": "no model loaded"})
                with app.lock, app.db:
                    if route == ("GET", "/status"): out = app.status()
                    elif route == ("GET", "/events"): out = app.events()
                    elif route == ("GET", "/history"): out = app.history()
                    elif route == ("GET", "/settings"):
                        out = {"temp_min": TEMP_RANGE[0], "temp_max": TEMP_RANGE[1], "rh_max": RH_MAX,
                               "cry_threshold": THRESHOLD, "cry_windows": NEED, "cooldown_s": COOLDOWN}
                    elif route == ("POST", "/readings"): out = app.reading(device, json.loads(body)) or {"ok": True}
                    elif route == ("POST", "/audio"): out = app.audio(device, body)
                    elif route == ("POST", "/event"): out = app.event(device, json.loads(body))
                    elif route == ("POST", "/ack"):
                        cur = app.db.execute("UPDATE events SET ack=? WHERE id=?", (time.time(), int(json.loads(body)["id"])))
                        out = {"ok": cur.rowcount == 1}
                    else: return self.reply(404, {"error": "not found"})
                self.reply(200, out)
            except (ValueError, KeyError, TypeError):
                self.reply(400, {"error": "bad request"})
        do_GET = do_POST = handle_any
    return ThreadingHTTPServer((host, port), H)

if __name__ == "__main__":
    token = os.environ.get("BM_TOKEN") or sys.exit("Set BM_TOKEN first")
    classify = None
    if os.path.exists("model.joblib"):
        import joblib
        from features import features
        model = joblib.load("model.joblib")
        classify = lambda pcm: float(model.predict_proba([features(pcm)])[0, 1])
    else:
        print("WARNING: no model.joblib, cry detection is OFF")
    make_server(App("baby.db", classify), token).serve_forever()