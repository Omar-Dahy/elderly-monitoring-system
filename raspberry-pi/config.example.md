# Deployment configuration placeholders

No private Pi configuration is stored here. The current scripts retain explicit source constants rather than loading an environment file.

| Setting | Source location / placeholder to supply |
| --- | --- |
| Serial device | `Halloooo.py:connect_serial()`, currently `/dev/ttyACM0`; choose the actual device or stable by-id path |
| Baud | 115200, must match ESP32 |
| MediaMTX directory | `Halloooo.py:run_post_connect_commands()`, currently `~/mediamtx` |
| RTSP path | `rtsp://localhost:8554/stream` publisher; configure MediaMTX path stream |
| Client host | `tools/windows-viewer/stream_code.py`, `YOUR_PI_HOST` |
| Recording directory | Recorder `OUTPUT_DIR`; replace `/media/ayn/KINGSTON/videos` with an isolated writable test path |
| Wi-Fi | Provision at runtime using ESP32; never commit saved credentials or serial/service logs |
| Service user/path | Replace every `YOUR_USER` and `YOUR_REPO` in the systemd example; review NetworkManager and serial permissions |

Review process killing, credential logging and network profile deletion before running. Do not use the independent recorder and streaming service against the same camera simultaneously. Runtime configuration, private cloud identities and models are intentionally excluded.
