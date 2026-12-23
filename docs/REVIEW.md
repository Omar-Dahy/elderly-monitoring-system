# Ayn implementation review

## Variant choices

| Variant | Decision |
| --- | --- |
| `New folder/AYN_Merged.ino` | Primary: most comprehensive source integration of provisioning, TFT, Pi handshake, modem GPS/SMS and Firestore commands. No adjacent `webPage.h` was present; the matching header from `AYN/integrates` is supplied in its Arduino sketch directory. Broadest feature set does not establish correctness or deployment status. |
| `AYN/integrates/integrates.ino`, `New folder/Halloooo_ESP32.ino` | Pre-GPS provisioning/TFT/Firestore implementations; the files differ only in a comment on the Wi-Fi check interval. The first is retained in `examples/integrates/`; the comment-only duplicate is omitted and inventoried. |
| `New folder/integrates.ino` and backup TXT variants | Earlier/superseded integration snapshots; inventory retained, no redundant build entry points combined with the primary sketch. |
| `New folder/Halloooo.py` | Primary Pi companion: matching credential handling and RPI_CONNECTED/RPI_DISCONNECTED protocol, Wi-Fi join and RTSP launch. |
| `New folder/ayn_service.py` + `smart_stand_fixed.ino` | Archived earlier daemon/TFT protocol pair. Sends CLEAR/numbered display lines and expects BTN:0/1; these are not the merged firmware protocol. No camera pipeline. |
| `elderly_monitor_fixed (1).py` | Independent recorder selected over `elderly_monitor_fixed.py` because it explicitly evicts/deletes an old deque entry before appending and changes capture format. Camera color order remains unverified. Earlier source preserved as an archive. |
| `AYN/test_gps`, `gps_tracker_fixed (2).ino` | Useful standalone modem diagnostic revisions, not extra tabs to compile into the merged sketch. Numbers/GPS samples sanitized. One diagnostic sends multiple SMS formats and can incur multiple messages if run. |
| `New folder/ayn.ipynb` | Separate research implementation with YOLO/pose/tracking/face/zone/fall code. Preserve as research, not as a Pi deployment or a claimed working fall detector. Outputs and metadata stripped; no cells executed. |
| Root `TSSSST.py`, original install/service files | Legacy desktop/provisioning helpers; inventory only. Desktop GUI uses a fixed COM port, mutates Tkinter widgets from its reader thread and speaks legacy display commands. |

## Serial protocol traced

The merged ESP32 calls `Serial.begin(115200)`. Pi opens `/dev/ttyACM0` at 115200 in `raspberry-pi/Halloooo.py:connect_serial`. Connection over the board's USB serial bridge is assumed; no independent Pi UART pin map is specified by code.

| Direction | Message / handler |
| --- | --- |
| ESP -> Pi | `ESP_READY` -> request `GET_WIFI_STATUS` |
| ESP -> Pi | `WIFI_CREDENTIALS:ssid,password,ip` -> parse fields, spawn Wi-Fi/camera startup |
| ESP -> Pi | `WIFI_CONNECTING:ssid`, `WIFI_LOST`, `ESP_STATUS:DISCONNECTED` -> disconnect/reset Pi networking and streams |
| ESP -> Pi | `ESP_STATUS:CONNECTED` -> Pi waits for credential message |
| Pi -> ESP | `GET_WIFI_STATUS` -> status block plus saved/current credentials |
| Pi -> ESP | `RPI_CONNECTED` / `RPI_DISCONNECTED` -> TFT readiness state |
| ESP -> Pi | `BTN_PRESS` -> **log only**; no emergency SMS or reboot action |
| Legacy only | Pi still has BTN:0/1 long/short-press branches, but selected firmware emits BTN_PRESS, not held/released events. SHORT_PRESS is not handled by merged firmware. |
| Manual ESP commands | `GPS_SMS`, `GPS_STATUS`, `SMS:number:message`, alarm/buzzer commands, STATUS and CLEAR_WIFI; Pi does not automatically generate GPS_SMS. |

Status blocks include Wi-Fi/GPS and may contain live coordinates when running. No such runtime data was copied. Credential fields are comma-separated without escaping, so SSIDs/passwords containing commas break parsing. Logging the complete incoming line currently exposes passwords; disable/redact before a real deployment. This review did not run the logging path.

## Firestore and emergency behavior

Primary file: `firmware/AYN_Merged/AYN_Merged.ino`.

- `phoneFetchUpdate()` fetches the caregivers collection over **Wi-Fi HTTPS** every 60 seconds. `fetchAndStorePhoneNumbers()` extracts `fields.phoneNumber.stringValue` or `integerValue`, normalizes phone numbers and stores at most 20. No pagination is implemented. First array entry is displayed and is the sole GPS SMS recipient; no deterministic caregiver ordering is specified.
- `firestoreCmdSync()` polls `Embedded_System_work/controller` every 10 seconds. Typed fields: `command`, `display_text`, `buzzer`, `button_override`, `sms_number`, `sms_message`, `sms_send`. Recognized commands are buzz, display, send_sms, gps_sms and idle.
- `send_sms` and `gps_sms` repeat on each poll while the command remains set. `sms_send` has only an in-memory flag until the field becomes false; a reboot resets that protection. Simultaneous `send_sms` and `sms_send` can send twice. `sendSMS()` returns void, so the flag cannot distinguish delivered messages from failures.
- Comments discuss command/status resets, but the implementation makes GET requests and does not PATCH acknowledgement/status back to Firestore. Field consumption/acknowledgement is missing.
- No authentication token/API authorization header is attached to these REST requests. Reads depend on external rules permitting access, and rules/deployment are not supplied. `WiFiClientSecure.setInsecure()` disables peer-certificate validation. These are security deficiencies to fix, not instructions to open a database.
- The button ISR merely flags a press. The physical-button branch beeps, updates TFT and emits `BTN_PRESS`; `sendLocationSMS()` is explicitly commented out. The selected Pi handler only logs that message.

## Findings

| Priority | File/function | Finding and effect |
| --- | --- | --- |
| High | Primary sketch `pollGPSOnce()`, `gpsUpdate()`, `sendLocationSMS()` | AT polling stops after first fix. `gpsFixTime` is set but never used to reject stale location; if NMEA is absent or becomes invalid, old coordinates remain marked fixed and may be sent. |
| High | Primary `parseCGNSSINFO()` / `parseNMEA()` | AT parser assumes decimal degrees without unit/range validation; verify real modem response format before use. RMC conversion handles DDMM but does not verify checksums or invalidate a previous fix on V status. Zero/short numeric strings are rejected by the AT parser; hemisphere/coordinate edge cases need tests. |
| High | Primary `firestoreCmdSync()` | Repeated command SMS and weak acknowledgement/deduplication behavior, as detailed above. Cloud-controlled alarm/SMS paths have no implemented authenticated identity or certificate validation. |
| High | `raspberry-pi/Halloooo.py:read_serial`, `connect_wifi`, `handle_disconnect` | Credentials are sent in plaintext and printed in whole serial lines; networking code deletes saved connection profiles. Multiple asynchronous disconnect paths can race with the connection worker. |
| High | `Halloooo.py:stop_camera` | Broad `pkill -f` patterns target all rpicam-vid, ffmpeg and mediamtx processes, including unrelated work. The script was not executed. Replace with owned process handles before service use. |
| Medium | `Halloooo.py:run_post_connect_commands` | Successful Popen is treated as a healthy stream; handles are discarded, stderr suppressed and no stream health/restart check is made. Isolated mock probe confirmed false readiness with exited child processes. |
| Medium | Primary `sendAT`, `sendSMS`, HTTPS GET and `modemInit` | Modem/network operations block the main loop for seconds (SMS confirmation up to 20 s; command GET timeout 8 s; setup has substantial delays). Beeper scheduling alone does not make the whole firmware nonblocking. Serial/UI/web service can stall. |
| Medium | Primary display and GPIO definitions | TFT User_Setup/controller/pins absent; GPIO conflicts with older prototypes. Seven 40-pixel lines need at least 280 pixels of height, while some legacy code assumes a 240x240 display. Actual display size unknown. |
| Medium | Primary AP / web handlers | Provisioning endpoints have no application authentication, credentials are in query parameters, EEPROM stores plaintext and status JSON concatenates SSIDs without escaping. A placeholder config does not repair runtime design. |
| Medium | Primary `rpiConnected` state | No implemented heartbeat expiry for a Pi that dies after acknowledging; timing constants exist but do not establish liveness. |
| Medium | Recorder `handle_fall_event()` | Waits 125 seconds, then takes latest segments rather than anchoring the event's segment. Synthetic timing check confirmed loss of before segment for late events. Deque access and event flags are not consistently locked; concurrent eviction/merge can race. |
| Medium | Recorder `record_loop()`, `merge_videos()` | Starts/stops FFmpeg per segment, so “zero gaps” is unproven. Errors are suppressed and merge failures can still print a saved-success message. Camera startup/storage work occurs at import; GUI shutdown does not coordinate worker completion. |
| Medium | Recorder storage and color | Hard-coded removable-storage path, no free-space or mount validation; retained event clips are not bounded by the rolling segment limit. Picamera2 format/OpenCV byte-order assumptions changed between variants and need a real color-target check. |
| Medium | `archive/recording-original/elderly_monitor_fixed.py` | `deque(maxlen=BUFFER_MINUTES)` silently evicts before `len > BUFFER_MINUTES` can be true, leaking files on disk. This is why the alternate recorder was selected. |
| Medium | `research/ayn.ipynb` | Research heuristics and externally fetched models have no included validation dataset/metrics; camera and serial integration absent. Cannot infer fall-detection performance or face-matching suitability from the notebook. |

## Verification

- **Blocked/failed:** Arduino CLI 1.5.1 / ESP32 core 3.3.12, generic target, primary copy. Missing `TFT_eSPI.h` stops compilation. ArduinoJson 7.4.3 is installed, but full compatibility and generated Arduino prototypes remain unverified after the first blocker.
- **Passed:** AST syntax parsing of five copied Python scripts, without importing modules or launching applications. Notebook source parses after removing IPython shell escapes/continuations; no cells executed.
- **Passed:** selected buffer-manager probe with 12 synthetic segment names, confirming oldest-two eviction and 10 entries retained. Deletion was replaced by an in-memory callback; no recordings created/deleted.
- **Confirmed issue:** event-window probe uses synthetic time and files, showing before-frame loss after a late-in-segment event.
- **Confirmed issue:** stream startup probe uses fake already-exited process objects and still reports camera_started=True.
- See `isolated-review-checks.txt` and `checks/review_checks.py` for reproducible probes; they execute selected AST-extracted functions only. These are narrow logic checks, not application or device validation.
- PDF hardware pages and supporting-document types reviewed; no private footage, device connection, SMS, cloud query, network mutation, installer, systemd action, hardware flash or push performed.

## Requires Raspberry Pi / hardware

Supply and validate TFT configuration, board pin map and voltage levels; confirm modem GNSS response units, fresh-fix behavior and SIM SMS delivery to a test recipient; exercise disconnect/reconnect and comma-containing credentials; add a real fall/button-to-alert integration and explicit consent/retention policy before any actual monitoring; verify camera availability, color order, frame timing, storage pressure, event segment selection, process health and RTSP clients; configure MediaMTX and remote access securely. Verify that camera ownership is exclusive between streamer and recorder. None was tested on hardware.
