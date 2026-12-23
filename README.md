# Elderly Monitoring System (Ayn)

ESP32 and Raspberry Pi prototype for Wi-Fi provisioning, live camera streaming, local status/control and GPS-location SMS. The repository preserves the broadest ESP32 implementation and the Pi streaming service, plus independent recording and research experiments. **It is not a verified, integrated fall-alert system.**

## Selected implementation and verified features

The primary ESP32 sketch is `firmware/AYN_Merged/AYN_Merged.ino`, copied from `New folder/AYN_Merged.ino`. It combines AP provisioning, EEPROM Wi-Fi persistence, TFT status, button/buzzer, USB serial Pi handshake, A7608 modem/GPS/SMS and Firestore caregiver/command polling. `raspberry-pi/Halloooo.py` is the most complete live-streaming companion: it uses the same credential and connection messages and starts a camera pipeline after joining Wi-Fi.

| Feature | Actual implementation and limits |
| --- | --- |
| Live video | Pi launches `rpicam-vid` H.264 -> FFmpeg RTSP publisher -> MediaMTX at `rtsp://localhost:8554/stream`. The viewer connects to a configured Pi hostname. MediaMTX binary/config and remote-access setup are not supplied. |
| GPS emergency alerts | ESP32 parses UART RMC NMEA and polls modem `AT+CGNSSINFO`, sends location SMS on `GPS_SMS` serial command or `gps_sms` cloud command to the first fetched caregiver. Physical button auto-SMS is commented out. Pi has no path connecting fall detection or `BTN_PRESS` to `GPS_SMS`. |
| Wi-Fi provisioning | ESP32 AP `Ayn`, HTTP form, station connection state machine, EEPROM credentials and serial credential transfer to the Pi. Pi joins via NetworkManager `nmcli`, then sends `RPI_CONNECTED`. |
| Display status | Selected and inspected “oled” examples actually include **TFT_eSPI** and drive a TFT. No OLED driver implementation was found in the Ayn firmware inspected. The display controller/pins/User_Setup are missing. |
| Board communication | USB/UART serial at 115200 baud; ESP32 serial console is also the protocol transport. This is not a camera/video link. |
| Recording | Separate Picamera2/OpenCV/FFmpeg application with 60-second MP4 segments, 10-segment rolling buffer and manual fall-event clip generation. Its `ai_detect_fall()` always returns `False`. It is not wired to the streaming service or ESP32. |
| AI research | `research/ayn.ipynb` contains YOLO person/pose, tracking, face matching, zone/height and heuristic fall/event code for an offline `/content/...` workflow. No models, face database, footage, benchmark results or Pi/ESP integration are included. |

These statements are verified by source inspection. Neither video, cellular/GPS, cloud access nor hardware behavior was run during repository preparation. The selected firmware removes voice calling; microphone/speaker tests are separate experiments.

## Architecture and layout

Provisioning browser -> ESP32 HTTP AP/station -> newline-delimited serial credentials -> Pi NetworkManager -> camera/RTSP pipeline. The Pi acknowledges readiness over serial; the ESP32 renders its own display. Separately, ESP32 Wi-Fi fetches Firestore caregiver phones and control fields, and the modem supplies GPS and sends SMS. Cellular data is not the firmware's Firestore internet transport.

- `firmware/AYN_Merged/`: main Arduino sketch, placeholder config, and `webPage.h` supplied from `AYN/integrates/` because the merged source's original directory lacked the header.
- `raspberry-pi/Halloooo.py`: selected streaming/provisioning companion.
- `raspberry-pi/recording/elderly_monitor_fixed.py`: selected independent recorder, originally `elderly_monitor_fixed (1).py`; it fixes the earlier deque eviction leak, but still has event selection/health issues.
- `tools/windows-viewer/`: OpenCV/pywin32 always-on-top RTSP viewer, with host placeholder.
- `examples/`: original integrated pre-GPS firmware, caregiver/display, button/buzzer, GPS/SMS and microphone/speaker tests. `gps_tracker_fixed/` preserves a distinct diagnostic variant that can send multiple SMS formats. Build examples individually.
- `archive/`: earlier Wi-Fi/TFT firmware and daemon, plus original recorder demonstrating the bounded-deque cleanup bug. These are references, not the default deployment pair.
- `research/ayn.ipynb`: notebook source with metadata/output removed; original had zero recorded outputs. Nothing in it was executed.
- `hardware/connection.pdf`: original board connection diagram; it uses a TFT and represents a prototype, not a verified merged-firmware pinout. No electrical CAD/PCB source was found for Ayn.
- `docs/`: [review](docs/REVIEW.md), [inventory and exclusions](docs/INVENTORY.md), [source hashes/mapping](docs/source-manifest.json), [sanitization](docs/SANITIZATION.md) and checks.

## Hardware and wiring assumptions

The merged sketch names ESP32 plus LILYGO T-A7608SA-H (4G/GPS), TFT, active-low buzzer and button; Pi needs a supported camera and USB serial connection.

| Selected ESP32 signal | GPIO / setting |
| --- | --- |
| Button | 32, pull-up, falling-edge interrupt |
| Buzzer | 19, active LOW |
| Modem RX / TX | 27 / 26 at 115200 |
| Modem power key / power on | 4 / 12 |
| GPS RX / TX | 34 / 33 at 9600 |
| Pi link | `Serial`, 115200, via the selected board's USB serial interface |
| TFT | Controller, SPI pins, geometry and TFT_eSPI setup not supplied |

RX/TX in this table are ESP32 peripheral directions. Confirm actual module wiring and cross TX to RX as appropriate. The legacy prototypes use button 27 and buzzer 26, which conflict with the merged modem assignment; do not combine their pinouts. Confirm voltage levels, common ground, SIM/GNSS/LTE antennas, supply current and board revision. The included connection PDF does not replace the missing TFT configuration or establish that all merged functions ran on one board.

## Dependencies and setup

Observed local versions: Arduino CLI **1.5.1**, ESP32 Arduino core **3.3.12**, ArduinoJson **7.4.3**. The original build output in `AYN/integrates/build/` records core **3.3.7**, generic `esp32:esp32:esp32`, 4 MB flash and default partitions; it belongs to a different sketch and cannot establish a successful merged build. TFT_eSPI is missing locally, and its original version and display User_Setup are unknown. Core libraries provide WiFi, WebServer, EEPROM, WiFiClientSecure, HTTPClient and HardwareSerial. Historical `test_oled-DB` also needs `Firebase_ESP_Client`, which the primary sketch does not use.

### ESP32

1. Install/configure the ESP32 toolchain, ArduinoJson and TFT_eSPI. Supply the actual TFT_eSPI controller/pin configuration and confirm it does not overlap modem/button/buzzer GPIOs.
2. Copy `firmware/AYN_Merged/config.example.h` to ignored `config.local.h`. Enter a private AP password and a Firestore project you control. Collection schema is described in `docs/REVIEW.md`. No real credentials or client project IDs are included.
3. Open `firmware/AYN_Merged/AYN_Merged.ino`, or compile from this repository root:

```powershell
arduino-cli compile --fqbn esp32:esp32:esp32 --build-path build/ayn firmware/AYN_Merged
```

This is a baseline compile target, not a confirmed physical board selection. No upload was performed. Existing unauthenticated REST access and `setInsecure()` are review findings, not a complete cloud configuration; do not relax database rules to make the prototype work.

### Raspberry Pi streaming

Use a Raspberry Pi OS environment with NetworkManager (`nmcli`), Python 3, pyserial, `rpicam-vid`, FFmpeg and MediaMTX. Exact source-era Pi OS and package versions are unknown. Review [raspberry-pi/config.example.md](raspberry-pi/config.example.md) and the review findings before running: the service changes network profiles and stops processes by broad name patterns.

1. Prepare camera support and verify each camera/media dependency independently on the Pi. No MediaMTX executable or configuration was present in the original project.
2. Install pyserial in the chosen Python environment; review `/dev/ttyACM0` in `connect_serial()` and set the actual serial device/permissions. Do not run multiple serial consumers at once.
3. Provide an executable MediaMTX installation under `~/mediamtx` and configure path `stream`, RTSP publishing, access control and client reachability. These settings must be supplied and tested locally; no ready-made media server config is claimed.
4. Start the reviewed script manually from the Pi with `python3 raspberry-pi/Halloooo.py`. Provision Wi-Fi through the ESP32 gateway (normally `http://192.168.4.1`). The service receives credentials and starts streaming after joining.
5. For Windows viewing, supply `opencv-python` and `pywin32`, replace `YOUR_PI_HOST` in `tools/windows-viewer/stream_code.py`, then run it. Remote/VPN setup is separate and no private VPN addresses are retained.

An optional [systemd template](raspberry-pi/ayn-stream.service.example) is included for adaptation after manual validation. Original deployment-specific services/install scripts remain in the original tree and are inventoried; none was installed or enabled.

### Independent recording and research

The recorder needs Picamera2, OpenCV, Tkinter, FFmpeg with libx264 and a writable storage path. It assumes `/media/ayn/KINGSTON/videos`; replace it with a dedicated test output directory before use. It starts camera/storage work at import, so do not import it as a utility. Avoid running it concurrently with the streaming camera owner. It creates, overwrites and removes runtime recordings; it was never run against real storage during this review. “Zero gaps” and exact pre/post event coverage are not verified.

The research notebook's first cell lists package constraints (Ultralytics >=8, OpenCV >=4.8, DeepFace >=0.0.79, NumPy >=1.24, pandas >=2, PyTorch >=2, torchvision >=0.15, Pillow >=10, filterpy, scipy and others). These are notebook declarations, not a tested lockfile. Model/data downloads, consent/rights for face data and compute support remain owner decisions. No automatic fall-alert accuracy is claimed.

## Review summary and verification

| Result | Finding |
| --- | --- |
| Compile blocked | Merged copied sketch stopped at missing `TFT_eSPI.h`; no full build success. |
| Python syntax passed | All five copied `.py` files parsed without importing or running applications. Notebook Python also parses after filtering shell commands. |
| Isolated buffer check passed | Selected recorder evicted oldest synthetic entries correctly; earlier original bounded-deque version never reaches its cleanup branch. |
| Isolated event check confirmed bug | Fixed 125-second wait can omit the pre-fall segment and include an extra later segment. |
| Isolated stream check confirmed bug | The service marks stream startup successful even when simulated child processes have already exited. |
| Missing integration | `BTN_PRESS` is only logged by Pi; no fall-to-SMS bridge. Main firmware uses TFT, not OLED. GPS AT fixes can become stale. |
| Runtime/security issues | Blocking modem/cloud requests, repeatable cloud SMS commands, missing cloud authentication/certificate validation, plaintext credential transfer/logging and disconnect races. |

See [docs/REVIEW.md](docs/REVIEW.md) for source paths, protocol, cloud fields, detailed findings, check scope and hardware requirements. Runtime findings were left visible for review; only packaging/configuration sanitation was applied.

## Media, supporting documents and licensing

Phase-two photos, screenshots, renders and demo media: [docs/images/README.md](docs/images/README.md). No private footage, GPS samples, face data, deployed credentials, models or build binaries are included. Courier PODs are delivery proofs, not completion certificates. The academic report, technical notes, vendor manual and planning document remain in the original tree pending privacy/publication-rights review; every path is listed in [docs/INVENTORY.md](docs/INVENTORY.md).

### License

Original project software and accompanying original documentation are licensed under the [MIT License](LICENSE), copyright (c) 2026 Omar Dahy.

Third-party libraries, models, and hardware/reference materials retain their applicable rights and terms; this license does not grant rights belonging to others.

This is a local repository with no remote; no GitHub project was created or pushed.
