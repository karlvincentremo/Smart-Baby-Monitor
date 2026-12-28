# Smart Baby Monitoring System

BCA182 Embedded Systems Programming, Project 1, MSU-IIT.

> **Educational prototype only.** It is not a medical or safety-certified device and does not replace adult supervision. It does not detect breathing or infant movement, and a cry alert is not a diagnosis. Never place it or its cables in an infant's sleep space.

## Objective

Monitor room conditions, identify possible baby crying through audio classification, and notify a caregiver through an Android app. The firmware uses STM32Cube HAL and FreeRTOS on the RT-Thread RT-Spark (STM32F407ZGT6). The RT-Thread operating system is not used.

## Project status 



| Requirement | Status |
|---|---|
| PlatformIO build, flashing, FreeRTOS tasks | Tested |
| Temperature/humidity, light/proximity, IMU readings | Tested |
| Microphone level responds to sound | Tested |
| Wi-Fi upload of readings to the server | Tested |
| Server storage of temperature alerts and acknowledgement | Tested |
| Server unit tests (3) | Passed |
| Android app shows a server-unreachable and old-data state | Tested |
| LCD, LEDs, buzzer, buttons | Implemented |
| Cry detection from board to app notification | Implemented |
| Movement and obstruction alerts | Implemented |
| Wi-Fi loss, reconnection, queued events | Implemented |
| Classifier evaluation results | Implemented |
| Watchdog restart | Implemented |
| RTC timestamps and local event log | Tested (obstruction event) |
| Encrypted transport (TLS) | Not implemented (plain HTTP with token) |

## Architecture and data flow

```
RT-Spark (FreeRTOS)                 Computer                    Android app
sensors + microphone  --Wi-Fi-->    HTTP server + token  <--    values, history,
LCD, LEDs, buzzer, buttons          cry classifier              notifications,
event queue                         SQLite database             acknowledgement
```

The board sends readings every 5 s. After a loud sound it sends 1 s audio windows (16 kHz, mono, 16-bit).

**Why inference runs on the server:** the classifier is a scikit-learn random forest, which was not ported to the microcontroller. On-device memory and timing were not measured. The trade-offs are that cry detection needs the network and that short audio windows leave the device.

## Component inventory

| Resource | Use in this project | Pins |
|---|---|---|
| AHT21 temperature/humidity | Room conditions and alerts | SCL PE0, SDA PE1 |
| AP3216C light/proximity | Room light; proximity only indicates obstruction | SCL PF1, SDA PF0 |
| ICM20608 IMU | Movement or tilt of the **device** | SCL PF1, SDA PF0 |
| Microphone + ES8388 codec | Audio capture | PC7, PA15, PB3, PB5, PB4 |
| RW007 Wi-Fi | Readings, events, audio | PB13, PC2, PC3, PF10, PG11, PG15 |
| ST7789 240x240 LCD | Readings and status | FSMC, PD3, PF9 |
| Red and blue LEDs | Normal, alert, fault | PF12, PF11 |
| Buzzer | Cry and temperature alarms | PB0 |
| UP, DOWN buttons | Mute and tilt reset; force recording | PC5, PC1 |
| USB / ST-LINK | Flashing, debugging, serial output | PA9 (serial TX) |
| RTC and backup registers | Event timestamps and local log | internal |
| Independent watchdog | Restart if sensor tasks stall | internal |
| External flash, TF card | Not used | - |

All parts used are onboard, so **no external modules or wiring** were added. The pins are internal board connections taken from the firmware.

Differences from the course brief:
- The brief lists an AHT10; this project's driver targets the AHT21.
- The brief expects an external microphone. This board's onboard microphone and ES8388 responded to sound in testing, so none was added.

## FreeRTOS design

| Task | Priority | Stack (words) | Job |
|---|---|---|---|
| LED | 2 | 192 | Status patterns |
| Health | 1 | 192 | Uptime counter, watchdog refresh |
| Diagnostics | 1 | 256 | Heap and stack figures |
| SensorProbe | 1 | 384 | IMU, light, proximity (2 s) |
| AHT21 | 1 | 384 | Temperature, humidity (2 s) |
| Mic | 1 | 384 | Audio level; DMA capture |
| Button | 1 | 192 | Buttons, buzzer, event queuing |
| Telemetry | 1 | 384 | Serial output for debugging |
| WiFi | 1 | 1024 | Wi-Fi, TCP/IP, uploads |
| LCD | 1 | 512 | Display |

Board events pass to the Wi-Fi task through a 16-entry FreeRTOS queue. The queue is in RAM and is lost on reset. Readings and the audio clip are shared through global variables and flags. Heap margin, stack high-water marks, task periods and latency still need to be recorded.

## Watchdog and local log

The independent watchdog is refreshed only while the sensor and temperature tasks keep running.

The board keeps the last 9 events (temperature, movement, obstruction, cry) with date and time in the RTC backup registers. The clock is set in UTC from the server's HTTP reply, so events raised before the first reply have no correct time. The log is lost on power removal unless the board has a backup battery.

## Measured memory

| Resource | Used | Available |
|---|---|---|
| RAM (static, build report) | 92,676 bytes (70.7 %) | 131,072 bytes |
| Flash | 64,984 bytes (6.2 %) | 1,048,576 bytes |

## Alert rules (example thresholds)

| Alert | Rule |
|---|---|
| Temperature | Below 18 °C, or 33 °C and above |
| Humidity | Above 85 % |
| Cry | Score of 0.4 or more in 2 consecutive windows |
| Device moved | Tilt of more than about 20° |
| Repeat limit | 60 s per alert type |

## Build and flash

Tools: VS Code, PlatformIO, ST STM32 platform 20.0.0, STM32CubeF4 1.28.3, GCC 7.2.1, ST-LINK. The board profile `black_f407zg` is a substitute for an RT-Spark manifest. The firmware runs on the default internal clock.

1. Copy `include/wifi_config.example.h` to `include/wifi_config.h` and fill it in.
2. Run:
   ```
   pio run -e rt_spark_f407zg
   pio run -e rt_spark_f407zg -t upload
   ```

## Server and classifier (Windows PowerShell)

```
cd server
pip install numpy scipy scikit-learn joblib
python test_server.py
python ml/get_esc50.py          # downloads about 600 MB
python ml/train.py data         # writes model.joblib
$env:BM_TOKEN="same-token-as-wifi_config"
python backend/server.py
```

## Android app

Open `android/` in Android Studio and run it. Tap **Connection** and enter the computer's IP address and the token (`10.0.2.2` on the emulator). The computer, board and phone must be on the same network.

## Privacy and security

- Traffic is plain HTTP with a token. Use only a private test network.
- The server does not save audio unless `BM_SAVE_DIR` is set for dataset collection.
- Passwords, tokens, recordings, the database and the model are excluded from Git.
