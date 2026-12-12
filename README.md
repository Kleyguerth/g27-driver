# Logitech G27 User-Mode Driver (Windows 11)

A pure user-mode driver and Force Feedback implementation for the **Logitech G27 Racing Wheel** on Windows 11.  
Works **without disabling** Secure Boot, Driver Signature Enforcement (DSE), or Core Isolation / Memory Integrity (HVCI).

## Components

- `build/g27_ctl.exe` — CLI utility for wheel detection, 900° native mode switching, rotation range/soft-lock/LEDs/auto-center/FFB testing, and DirectInput COM registration.
- `build/g27_tray.exe` — Lightweight system tray app that automatically switches the G27 into 900° native mode on USB plug-in and applies saved range, auto-center, and optional boundary-spring preferences (`g27_settings.ini`).
- `build/g27_ffb_x64.dll` & `build/g27_ffb_x86.dll` — 64-bit and 32-bit `IDirectInputEffectDriver` COM servers registered under `OEMForceFeedback` for `VID_046D&PID_C29B`.
- `build/g27_ffb_test_x64.exe` & `build/g27_ffb_test_x86.exe` — Offline protocol & COM self-tests.

## Pre-built Download (No Compiler Needed)

1. Download `g27-driver-win11.zip` from the **Releases** page (or the latest **Actions** workflow artifact) and extract it to a permanent folder (e.g. `D:\G27Driver\`).
   *(Because the binaries are statically linked, no MSYS2 or Visual C++ runtime is required. If Windows SmartScreen warns on first run because the binaries are unsigned, click **More info → Run anyway**.)*
2. Follow **Setup & Usage With the G27 Connected** below (running `g27_ctl.exe register` once as Administrator from that folder).

## Build Requirements (MSYS2 UCRT64)

Install the 64-bit UCRT and 32-bit MinGW toolchains plus `make` in MSYS2:

```bash
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-i686-gcc make
```

Then build and run the offline COM/protocol self-tests:

```bash
make && make test
```

## Setup & Usage With the G27 Connected

1. **Ensure Windows uses its built-in USB HID driver (`hidusb.sys`):**
   - Uninstall legacy Logitech Gaming Software 5.10 (`lgs510_x64`) if installed.
   - If Device Manager still shows *Logitech G27 Racing Wheel USB* (5.9.x), uninstall it (checking *"Attempt to remove the driver for this device"*) or switch it to **USB Input Device** so Memory Integrity (HVCI) can remain enabled.
2. **Check detection and switch to 900° native mode:**
   ```powershell
   .\build\g27_ctl.exe status
   .\build\g27_ctl.exe native
   .\build\g27_ctl.exe range 900
   .\build\g27_ctl.exe led-sweep
   .\build\g27_ctl.exe ffb-test
   ```
   Optional flags/commands:
   - `.\build\g27_ctl.exe range 360 --softlock` (or `softlock 360` / `softlock off`) — adds a hardware boundary spring (`0x0B`) at the target angle.
   - `.\build\g27_ctl.exe autocenter <0..255>` — sets desktop centering spring strength (`0` = free).
3. **Register the 64-bit & 32-bit DirectInput Force Feedback DLLs** (run PowerShell or Terminal as **Administrator**):
   ```powershell
   .\build\g27_ctl.exe register
   ```
   To revert at any time:
   ```powershell
   .\build\g27_ctl.exe unregister
   ```
4. **Run the tray app** (`.\build\g27_tray.exe`) for automatic 900° switching on plug-in, rotation/auto-center presets, optional boundary spring, and *Start with Windows*.
