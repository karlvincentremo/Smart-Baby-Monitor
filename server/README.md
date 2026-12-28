# Smart Baby Monitor: backend and cry classifier
Educational prototype, not a medical or safety device.

    pip install numpy scikit-learn joblib
    python test_server.py
    python ml/train.py data        # writes model.joblib
    BM_TOKEN=choose-a-long-secret python backend/server.py
    # Windows PowerShell: $env:BM_TOKEN="..."; python backend/server.py

All requests need `Authorization: Bearer <token>`; `X-Device` is optional.

| Request | Body |
|---|---|
| POST /readings | {"temp_c":29.5,"rh":70,"light_raw":60,"proximity_raw":8} |
| POST /audio | 32000 bytes: 1 s, 16 kHz mono PCM16 |
| GET /status, GET /events | none |
| POST /ack | {"id":1} |

Plain HTTP: use only on a private test network; add TLS (e.g. a reverse proxy) before submission.

Not included: firmware Wi-Fi, microphone capture, LCD/buzzer/buttons, Android app, push notifications.
