# NoSetupWizard Universal

TWRP/OrangeFox-flashable zip that skips the first-boot Setup Wizard. Targets Android 8.1 and newer (text and ABX settings), on AOSP/LineageOS, One UI, ColorOS, MIUI/HyperOS and others.

## Usage
1. Boot the ROM once, until the Setup Wizard appears.
2. Reboot to recovery. Decrypt `/data` if asked.
3. Flash `NoSetupWizard-Universal-*.zip`, then reboot to system.

Never booted (no settings files yet): the zip can only install a one-shot boot hook, and only if Magisk/KernelSU/APatch is present. Without root, repeat steps 1-3.

## What it changes
Only three keys in `/data/system/users/0/`. Nothing else in those files is touched.

| File | Key |
|---|---|
| `settings_global.xml` | `device_provisioned=1` |
| `settings_secure.xml` | `user_setup_complete=1` |
| `settings_system.xml` | `setup_wizard_has_run=1` |

Older zips that overwrite whole settings files from another device are unsafe: `SettingsProvider` skips default migration when the global file exists, and a different settings version triggers a rebuild.

## How it works
- `nsw` (static C; arm, arm64, x86, x86_64) edits a single key.
- Text files are patched byte-exact. ABX files (Android 12+) are read, converted to text, then written back. `Xml.resolvePullParser` reads both, and SettingsProvider rewrites ABX itself.
- Backup goes to `/data/local/tmp/nsw-backup-*`. A failed verification rolls back.
- Stale `.bak` files are removed, because AtomicFile would restore them over the edit.
- Log: `/data/local/tmp/nsw-install.log`.

## Limits
- Not tested on a real device. CI tests the tool (arm/arm64 under qemu) and the installer on a fake `/data`.
- Android 17: no source shows a change, but it is unverified.
- User 0 only. FRP and Google account checks are not bypassed.
- OEM wizards that read other keys or component state in `package-restrictions.xml` are unconfirmed. No public source exists for extra One UI/ColorOS/HyperOS keys.
- Encrypted, undecrypted `/data`: the zip stops with a message.
- Shebang is `#!/sbin/sh`, like Magisk/OpenGApps.

## Build
```
pip install ziglang==0.17.1
./build.sh
python3 tests/test_tool.py bin/nsw-x86_64
dash tests/test_install.sh dist/*.zip dash
```
CI (`.github/workflows/build.yml`) runs all of it. A `v*` tag creates a release.
