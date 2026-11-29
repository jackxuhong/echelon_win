# Echelon Tablet Console

A workout console for the Echelon Connect EX-5 bike, running on an old Windows 8.1 tablet
(Samsung ATIV Smart PC 500T, Atom Z2760, 32-bit) over Bluetooth LE.

- `docs/spec.html`: feature spec and screen mockups
- `check-ble.cmd`: run on the tablet after pairing; checks Windows sees the bike's data service
- `echelon_test.cpp`: console test that reads cadence/resistance and sets resistance (Win32 Bluetooth LE API)
- `src/`: the console app (`main.cpp` screens, `bike.cpp` Bluetooth, `workout.h` workout logic, `store.cpp` profiles and saved workouts, `update.cpp` auto-update from GitHub Releases, `selftest.cpp` checks)
- `console-setup.cmd`: run once on the tablet, next to the exe, to make it a console (app starts at sign-in, straight to the desktop); `console-setup.cmd remove` undoes it
- `build.cmd`: builds 32-bit x86 exes with the static runtime into `build\` using VS 2022 Build Tools, and runs the self-checks
- `VERSION`: the app's version; `build.cmd` stamps it into the exe's file properties and the home screen
- `bump.cmd patch|minor|major`: raises `VERSION`, commits and tags it (`v1.2.3`); then `git push --follow-tags`
- `package.cmd`: builds and makes `dist\EchelonConsole-<version>.zip` with `installer\install.cmd` and `uninstall.cmd`
- `.github/workflows/build.yml`: builds and self-checks every pull request; on a `v*` tag, publishes the zip as a GitHub Release
- `.github/workflows/release.yml`: run from the Actions tab to cut a release (bump, tag, build, publish)

## Releasing and installing

See [docs/RELEASING.md](docs/RELEASING.md): version numbers, making a release, and installing, upgrading and
uninstalling on the tablet.

For development, run `build\echelon_console.exe` directly. `--sim` fakes a pedalling bike (space toggles pedalling), `--window` runs windowed.
Profiles and workouts are kept in a `Data` folder next to the exe (one folder per profile, one CSV per workout), so put the exe
somewhere writable, not in Program Files. For route rides, copy GPX files with elevation into a `Routes` folder next to the exe
(the app creates it the first time Routes is opened).

The bike must be paired first in PC settings → Bluetooth (Windows 8.1 apps can't pair devices).
