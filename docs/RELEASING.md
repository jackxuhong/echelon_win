# Versioning, releasing and installing

## Version numbers

The version is `MAJOR.MINOR.PATCH`, kept in the `VERSION` file at the root of the repo. That file is the only place
it lives. The build reads it and puts it in:

- the exe's file properties (right-click `echelon_console.exe` → Properties → Details)
- the home screen, next to the title ("v1.0.0")
- the zip's name, `EchelonConsole-1.0.0.zip`
- the git tag, `v1.0.0`

Which part to raise:

| Change | Raise | Example |
|---|---|---|
| Fixes and small tweaks: wording, layout, a bug | `patch` | 1.0.0 → 1.0.1 |
| New features: a new preset, a new screen, a new setting | `minor` | 1.0.1 → 1.1.0 |
| Changes that need care when upgrading: a new saved-data format, a different Windows version | `major` | 1.1.0 → 2.0.0 |

Don't edit `VERSION` by hand. `bump.cmd` (which the release workflow runs) changes it, commits it and tags the
commit, so every released version has a matching tag.

## Making a release

From GitHub, no build PC needed:

1. Merge the pull requests that go into the release.
2. On the repo's **Actions** tab, pick **release** on the left, then **Run workflow**. Leave the branch on `main`,
   choose **patch**, **minor** or **major**, and click **Run workflow**.
3. In a few minutes, the release appears on the **Releases** page with its zip, and with notes listing the merged pull
   requests. Tablets offer it the next time the app starts.

The workflow (`.github/workflows/release.yml`) runs `bump.cmd` on `main`, pushes the version commit and tag, runs the
self-checks, builds the zip and publishes the release. If the self-checks fail, nothing is published, but the
version commit and tag are already pushed; fix the problem and run it again with **patch**.

The zip contains `echelon_console.exe`, `install.cmd`, `uninstall.cmd`, `console-setup.cmd` and `VERSION`.

### From the build PC instead

You need the VS 2022 Build Tools (C++ x86/x64 tools and a Windows SDK):

```
winget install Microsoft.VisualStudio.2022.BuildTools --override "--quiet --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
```

1. Merge the pull request, then get the latest `main`:
   ```
   git checkout main
   git pull
   ```
2. Raise the version. This refuses to run if you have uncommitted changes, or if the tag already exists.
   ```
   bump.cmd patch          (or minor, or major)
   ```
3. Push the version commit and its tag:
   ```
   git push --follow-tags
   ```
4. That's it. GitHub Actions (`.github/workflows/build.yml`) sees the tag, runs the self-checks, builds
   `EchelonConsole-<version>.zip` and publishes it on the repo's **Releases** page, with notes listing the merged pull
   requests. Watch it on the **Actions** tab; it takes a few minutes.

### Continuous integration

The same workflow builds and runs the self-checks on every pull request and every push to `main`; a red cross on
the pull request means the build or a check failed. It can't test Bluetooth or the touch screen, so test on the
tablet before merging as usual.

### Building the zip by hand

Without GitHub (or if Actions is down), on the build PC after step 3:

```
package.cmd
gh release create v1.0.1 dist\EchelonConsole-1.0.1.zip --title "Echelon Console 1.0.1" --generate-notes
```

`package.cmd` runs the self-checks first and stops if any fail, then makes `dist\EchelonConsole-<version>.zip`. `dist\`
isn't committed. The `gh` line is optional; skip it to just copy the zip to the tablet on a USB stick.

## Installing on the tablet

### First install

1. Pair the bike in **PC settings → PC and devices → Bluetooth**, and the heart-rate monitor too if you use one.
   Windows 8.1 apps can't pair devices themselves. While pairing, nothing else (the phone app, another tablet) may be
   connected to the bike.
2. Copy the zip to the tablet (USB stick, or download it from Releases), unzip it anywhere, and double-click
   `install.cmd`.
3. It installs for the signed-in Windows user. No admin is needed. It installs into:
   ```
   %LOCALAPPDATA%\Programs\Echelon Console
   ```
   It adds a desktop shortcut, and a Start menu folder with **Echelon Console**, **Echelon Routes folder** and
   **Uninstall Echelon Console**.
4. It asks **"Start Echelon Console by itself when you sign in (console mode)"**. If you answer **Y**:
   - the app starts at sign-in
   - Windows opens the desktop instead of the Start screen, which would otherwise hide the app
   - Windows' 10-second delay for startup apps is removed
   - the automatic sign-in window opens. Untick **"Users must enter a user name and password to use this
     computer"**, click OK, and type your password.
   - Then, in **PC settings → Accounts → Sign-in options**, set **"Require a password"** to **Never**, so the tablet
     doesn't ask after it wakes up.
5. Restart. Windows should sign in by itself and open the console full screen.

Put GPX files with elevation into the Routes folder: Start menu → Echelon Console → **Echelon Routes folder**.

### Moving data from an earlier copy

Versions before the installer ran from whatever folder held the exe, with `Data` and `Routes` next to it. After
installing, move those two folders into `%LOCALAPPDATA%\Programs\Echelon Console`. If you'd set up console mode with
the old copy, answer **Y** again when installing, so sign-in starts the installed app instead of the old one.

### Upgrading

**Automatically:** each time the app starts, it asks GitHub for the latest release. If that's newer, the home screen
shows **"Update available"**:

- **Upgrade** downloads the zip and checks it against the SHA-256 checksum GitHub publishes for it. The app then
  closes, a small window installs the new version (keeping `Data` and `Routes`, with no questions), and the new
  version starts.
- **Ignore** hides it until the app next starts.

The check needs Wi-Fi when the app starts. Without it, or if GitHub can't be reached, nothing is shown. Only an
installed copy checks; one run from `build\` doesn't. The first release with auto-update is 1.1.0, so a tablet with
1.0.0 needs one upgrade by hand.

**By hand:** unzip the newer zip and run its `install.cmd`. If the app is open, the installer asks you to tap **Exit** first. It
replaces the program and keeps `Data` (profiles and workouts) and `Routes`. Answer **N** to the console-mode
question if console mode is already set up; **Y** sets it up again and is harmless.

### Uninstalling

Use Start menu → Echelon Console → **Uninstall Echelon Console**. This removes the program, its shortcuts and console mode.
Profiles, workouts and routes stay in the install folder; delete that folder to remove them too. Automatic sign-in
stays as you set it in `netplwiz`.

## Where things are on the tablet

| What | Where |
|---|---|
| Program and scripts | `%LOCALAPPDATA%\Programs\Echelon Console` |
| Profiles and workouts | `Data\<profile>\` in that folder: `profile.txt`, and one CSV per workout |
| GPX routes | `Routes\` in that folder |
| Shortcuts | Desktop, and Start menu → Echelon Console |
| Console mode | Startup folder shortcut `Echelon Console.lnk`; `HKCU\...\Explorer\StartPage\OpenAtLogon = 0`; `HKCU\...\Explorer\Serialize\StartupDelayInMSec = 0` |

## Troubleshooting

- **"Echelon Console is running"** when installing or uninstalling: tap **Exit** on the app's home screen first.
- **No "Update available" although there's a newer release**: check the tablet's Wi-Fi, and that the release has
  finished publishing on the Actions tab. If the download fails, the app says so and offers **Try again**.
- **"Connecting to bike…" never ends**: something else is connected to the bike, such as the phone app or the other
  tablet. Close it, or turn the bike off and on. `check-ble.cmd` (in the repo) checks that Windows sees the bike.
- **Console mode opens the Start screen**: run `console-setup.cmd` from the install folder again.
- **The app doesn't start at sign-in**: check that `Echelon Console.lnk` is in the Startup folder (type `shell:startup`
  in the Run box).
