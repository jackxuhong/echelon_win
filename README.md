# <img src="docs/icon.svg" width="48" height="48" alt="" align="top"> Echelon Console

A workout console for the Echelon Connect EX-5 bike, talking to it over Bluetooth LE. It was built for an old
Windows 8.1 tablet (Samsung ATIV Smart PC 500T, Atom Z2760, 32-bit), but it should run on any Windows 8.1, 10 or 11
PC with Bluetooth 4.0 (LE), 32-bit or 64-bit. It's a single small exe that only uses what comes with Windows:
Direct2D for drawing, the Win32 Bluetooth LE API for the bike, WinHTTP for updates. It needs no runtime, framework
or app store. The screen scales to any resolution, and it's designed for touch, a mouse or both.

So far it has been tested with the bike only on the 8.1 tablet. It builds and passes its self-checks on Windows 11
and Windows Server 2022 (CI).

## Screenshots

| | |
|---|---|
| ![Home: pick who's riding and a workout](docs/screenshots/home-profiles.png) | ![Free ride](docs/screenshots/main.png) |
| **Home:** pick who's riding and how | **Free ride:** big numbers, you set the resistance |
| ![Hills preset program](docs/screenshots/preset-hills.png) | ![Route ride from a GPX file](docs/screenshots/route.png) |
| **Presets:** the program sets the resistance | **Routes:** resistance follows the GPX route's terrain |
| ![Workout summary](docs/screenshots/summary-saved.png) | ![Workout history](docs/screenshots/history.png) |
| **Summary:** saved to the rider's profile as CSV | **History:** every past ride, with power and heart rate |

(Drawn by the app itself with `--shot`, using a simulated bike.)

## Why

Old tablets and laptops usually end up in a drawer or in landfill. They still work, but they can't keep up with
today's apps. A bike console doesn't need much: big numbers, a Bluetooth connection and a screen. This project gives
a 2012 tablet a second life as a dedicated, always-ready console, so nobody has to buy new hardware. Every device
reused is one less piece of e-waste and one less new gadget to make, ship and eventually throw away. 🌍♻️

If you have an old Windows tablet or laptop collecting dust, try it before you recycle it.

## Files

- `docs/spec.html`: feature spec and screen mockups
- `check-ble.cmd`: run on the tablet after pairing; checks Windows sees the bike's data service
- `echelon_test.cpp`: console test that reads cadence/resistance and sets resistance (Win32 Bluetooth LE API)
- `src/`: the console app (`main.cpp` screens, `bike.cpp` Bluetooth, `workout.h` workout logic, `store.cpp` profiles and saved workouts, `update.cpp` auto-update from GitHub Releases, `selftest.cpp` checks)
- `console-setup.cmd`: run once on the tablet, next to the exe, to make it a console (app starts at sign-in, straight to the desktop); `console-setup.cmd remove` undoes it
- `build.cmd`: builds 32-bit x86 exes with the static runtime into `build\` using VS 2022 Build Tools, and runs the self-checks
- `make-icon.ps1`: redraws `src\app.ico`, the exe's icon, from the shapes in `docs\icon.svg`; run it after changing the icon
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

The bike must be paired in Windows first: on 8.1, PC settings → PC and devices → Bluetooth; on 10 and 11,
Settings → Bluetooth & devices. The app doesn't pair devices itself.
