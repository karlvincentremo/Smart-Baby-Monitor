import json, sys, urllib.request, serial

port = serial.Serial(sys.argv[1], 115200)
while True:
    try:
        t, rh, light, prox = map(int, port.readline().split(b","))
    except ValueError:
        continue
    body = {"temp_c": t / 100, "rh": rh / 100, "light_raw": light, "proximity_raw": prox}
    req = urllib.request.Request("http://localhost:8000/readings", json.dumps(body).encode(),
                                 {"Authorization": "Bearer test123456"})
    urllib.request.urlopen(req)
    print(body)