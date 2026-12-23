# Build/check record

The installed Arduino CLI executable was located inside Arduino IDE, not on PATH:

`C:Program FilesArduino IDE
esourcesapplibackend
esourcesarduino-cli.exe`

Commands were run against new workspace copies with `--fqbn esp32:esp32:esp32` and separate build directories under the task workspace. No original source was used as a build output location. Installed core: 3.3.12; CLI: 1.5.1. Main sketch compilation failed at the first missing external library; later compiler/linker behavior remains untested. No dependency installations or hardware uploads were performed.

Ayn: `fatal error: TFT_eSPI.h: No such file or directory`. ArduinoJson 7.4.3 was installed locally.

Python sources passed `ast.parse`; see `python-syntax-check.txt`. No module imports or application execution occurred. Source review, inventory, sanitation and original-file integrity are separate from a successful firmware build. See REVIEW.md and REPOSITORY-VERIFICATION.md for scope and final placement checks.

Final configuration-header copies were compiled again; see `final-compile-check.txt`. Historical ESP32 core 3.3.7 and partition settings are recorded in `build-provenance.json`; local checks used installed core 3.3.12.
