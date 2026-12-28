import json, threading, unittest, urllib.request, urllib.error, sys
sys.path.insert(0, "backend")
from server import App, make_server

class Test(unittest.TestCase):
    def setUp(self):
        self.s = make_server(App(classify=lambda pcm: 0.9), "t", 0, "127.0.0.1")
        threading.Thread(target=self.s.serve_forever, daemon=True).start()

    def tearDown(self):
        self.s.shutdown(); self.s.server_close()

    def call(self, path, body=None, token="t"):
        req = urllib.request.Request(f"http://127.0.0.1:{self.s.server_port}{path}", body,
                                     {"Authorization": f"Bearer {token}"})
        with urllib.request.urlopen(req) as r: return json.load(r)

    def test_flow(self):
        self.call("/readings", json.dumps({"temp_c": 35, "rh": 60}).encode())
        for _ in range(3): self.call("/audio", b"x")
        events = self.call("/events")
        self.assertEqual([e["kind"] for e in events], ["cry", "temperature"])
        self.assertTrue(self.call("/ack", json.dumps({"id": events[0]["id"]}).encode())["ok"])
        self.assertFalse(self.call("/status")[0]["stale"])

    def test_queued_event(self):
        body = json.dumps({"kind": "blocked", "age_s": 120}).encode()
        self.call("/event", body); self.call("/event", body)   # a retry must not duplicate
        self.assertEqual([e["kind"] for e in self.call("/events")], ["blocked"])

    def test_auth(self):
        with self.assertRaises(urllib.error.HTTPError) as c: self.call("/status", token="no")
        self.assertEqual(c.exception.code, 401)

unittest.main()
