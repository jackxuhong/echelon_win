# EX-5 Tablet Console

A workout console for the Echelon Connect EX-5 bike, running on an old Windows 8.1 tablet
(Samsung ATIV Smart PC 500T, Atom Z2760, 32-bit) over Bluetooth LE.

- `docs/spec.html`: feature spec and screen mockups
- `check-ble.cmd`: run on the tablet after pairing; checks Windows sees the bike's data service
- `echelon_test.cpp`: console test that reads cadence/resistance and sets resistance (Win32 Bluetooth LE API)
- `src/`: the console app (`main.cpp` screens, `bike.cpp` Bluetooth, `workout.h` workout logic, `selftest.cpp` checks)
- `build.cmd`: builds 32-bit x86 exes with the static runtime into `build\` using VS 2022 Build Tools, and runs the self-checks

Run `build\echelon_console.exe` on the tablet. `--sim` fakes a pedalling bike (space toggles pedalling), `--window` runs windowed.

The bike must be paired first in PC settings → Bluetooth (Windows 8.1 apps can't pair devices).
