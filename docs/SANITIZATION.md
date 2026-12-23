# Copy preparation changes

Source logic was retained for review. Embedded passwords, Wi-Fi identities in examples, cloud project/document identities, recipient numbers, VPN addresses and recorded GPS samples were replaced or removed where present. No behavior fixes were silently applied. Text copies use UTF-8 and normalized newlines. Binary hardware exports were copied byte-for-byte.

Changed/sanitized copies:

- `firmware/AYN_Merged/AYN_Merged.ino`
- `tools/windows-viewer/stream_code.py`
- `examples/integrates/integrates.ino`
- `examples/list_all_caregivers/list_all_caregivers.ino`
- `examples/test_firestore_oled/test_firestore_oled.ino`
- `examples/test_gps/test_gps.ino`
- `examples/test_oled-DB/test_oled-DB.ino`
- `examples/Integrating_codes/test_firestore_oled/test_firestore_oled.ino`
- `examples/gps_tracker_fixed/gps_tracker_fixed.ino`
- `archive/smart_stand_fixed/smart_stand_fixed.ino`
- `research/ayn.ipynb (metadata and outputs stripped)`

Arduino sketch folders were arranged to match their main `.ino` name. The merged Ayn sketch originally lacked a nearby `webPage.h`; its matching provisioning header was copied from `AYN/integrates/`. Dependency versions remain unpinned unless locally observed.

The primary sketch now selects ignored `config.local.h` when available, otherwise `config.example.h`. Its AP password and, for Ayn, Firestore endpoints use these configuration macros. This is configuration extraction only; the runtime findings remain unfixed.
