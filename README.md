# EX-5 Tablet Console

A workout console for the Echelon Connect EX-5 bike, running on an old Windows 8.1 tablet
(Samsung ATIV Smart PC 500T, Atom Z2760, 32-bit) over Bluetooth LE.

- `docs/spec.html`: feature spec and screen mockups
- `check-ble.cmd`: run on the tablet after pairing; checks Windows sees the bike's data service
- `echelon_test.cpp`: console test that reads cadence/resistance and sets resistance (Win32 Bluetooth LE API)
- `build.cmd`: builds a 32-bit x86 exe with the static runtime, using VS 2022 Build Tools

The bike must be paired first in PC settings → Bluetooth (Windows 8.1 apps can't pair devices).
