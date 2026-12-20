<p align="center">
    <img src="assets/logo.png" alt="Logo">
</p>

# xow for Android

User mode driver for the **Xbox One wireless adapter** on **Android TV boxes**,
based on [medusalix/xow](https://github.com/medusalix/xow).
It makes Xbox One controllers (tested with model 1708) work like native
Android gamepads, with every button mapped and **working vibration**,
including in [Moonlight](https://moonlight-stream.org).

> Français : voir [LISEZMOI.md](LISEZMOI.md).

## About this project

This repository is based on **[XOW](https://github.com/medusalix/xow)**,
adapted for the **modified X96Q** Android TV box running **Android 10**,
for the **model 1708** Xbox One controller used with the **wireless
adapter (dongle)**. The adaptation was done with the help of
**Claude Opus 5.5** (Anthropic).

| | |
|---|---|
| Base project | XOW by Medusalix (GPL-2.0) |
| Box | X96Q (modified), Allwinner H313 |
| System | Android 10, Linux 4.9, 32-bit userland |
| Controller | Xbox One model 1708 |
| Adapter | Xbox wireless adapter (dongle) `045e:02fe` |
| Made with | Claude Opus 5.5 |

Tested on an X96Q box (Allwinner H313, Android 10, Linux 4.9, 32-bit
userland) with the adapter `045e:02fe` and a model 1708 controller
(product `02ea`, firmware 3.1.1221.0).

## Features

- **Every control is native to Android**: A, B, X, Y, LB, RB, View, Menu,
  Xbox button, stick clicks, D-pad, both sticks and analog triggers.
  Key layout files (`Vendor_045e_Product_XXXX_Version_0778.kl`) give the
  same mapping on every box.
- **Analog triggers also work as L2/R2 buttons** (`BTN_TL2`/`BTN_TR2`), for
  apps that only read buttons. Moonlight still gets the analog values.
- **Vibration through Android**: `InputDevice.getVibrator()` works, so apps
  and Moonlight can make the controller vibrate.
- **Steady vibration from Android 10 patterns**: apps with no amplitude
  control (Moonlight) send fast on/off patterns. xow turns them into a steady
  vibration of the intended strength.
- **All four motors**: both grips and both impulse triggers, through the
  local control interface (`xowctl`).
- **Local control interface** (UDP, 127.0.0.1 only): lists controllers
  (firmware, serial number, battery), drives the motors and the LED, and
  starts pairing.
- **Configuration file**: `/data/local/xow/xow.conf`.
- **Starts on its own** after Android boots (init service).

## Kernel and Android issues found, and how xow deals with them

| Issue | Effect | Workaround in xow |
|---|---|---|
| Linux < 5.2 doesn't translate the 32-bit numbers of `UI_BEGIN_FF_UPLOAD`/`UI_END_FF_UPLOAD` ("uinput - add compat ioctl number translation") | With a 32-bit userland, uploads fail with `EINVAL` and Android's input thread waits 30 s. Upstream xow never vibrated on these boxes. | When the native number fails, xow uses the 64-bit numbers. The kernel still reads the 32-bit structure. |
| Linux < 4.15 erases force feedback effects when the device is removed ("uinput - avoid FF flush when destroying device") | Turning a controller off after it vibrated deadlocks the removal. On the H313 the whole box freezes. | **Play on upload** (default on Android): each effect is played when it is uploaded, then the upload is refused. Android never owns an effect, so the removal has nothing to erase. Android uploads and plays each vibration step at once, so the result is the same. |
| Android 10 `stop <service>` sends SIGKILL | xow can't shut down cleanly. On the H313 a quick restart can wedge the USB host until a power cycle. | Settings are read at start: reboot the box to apply them. |
| Android 10 vibrates input devices at a fixed strength of 75 % | Weaker vibration | `XOW_RUMBLE_GAIN=133` gives 100 %. |

## Requirements

- An Android box where `adb root` works (userdebug build) or a rooted box.
  The service runs as root in the `su` SELinux domain.
- The kernel's `uinput` module (`/dev/uinput`).
- The adapter's firmware (`FW_ACC_00U.bin`, Microsoft). **It is not part of
  this repository and must not be redistributed.** `android/get-firmware.ps1`
  downloads it from Windows Update and checks it.

## Building

### Windows (cross-compiling for Android with Zig)

1. Install [Zig](https://ziglang.org/download/) (tested with 0.17.1).
2. Get the [libusb](https://github.com/libusb/libusb) source code (tested
   with v1.0.30). It is compiled in statically.
3. Build:

```powershell
cd android
.\build.ps1 -Zig C:\path\to\zig.exe -LibUsb C:\path\to\libusb
```

The result is `android\out\xow`, a static ARMv7 binary (about 630 KB).
Options:
- `-Target`/`-Cpu`: default `arm-linux-musleabihf` / `cortex_a7`; use
  `aarch64-linux-musl` for a 64-bit userland.
- `-Firmware` and `-Config`: paths on the box.
- `-Version`.
- `-DebugBuild`: debug logs and sanitizers.

### Linux

The original `make` build still works (`make BUILD=RELEASE`, needs
`libusb-1.0-0-dev`). There, play-on-upload is off by default. See
[README.upstream.md](README.upstream.md).

## Installing on the box

```powershell
cd android
.\get-firmware.ps1                       # first install only
.\install.ps1 -Device 192.168.1.33:5555 -Firmware .\FW_ACC_00U.bin
```

`install.ps1` (needs `adb` in the PATH, or `-Adb`) does the following:
1. Runs `adb root` and `adb remount`.
2. Installs these files:
   - `/system/bin/xow`
   - `/system/bin/xowctl`
   - `/system/etc/init/xow.rc`
   - the key layouts, into `/system/usr/keylayout/`
   - the firmware, into `/system/etc/xow/xow_dongle.bin`
   - `/data/local/xow/xow.conf`, unless it already exists
3. Reboots the box.

The running xow is replaced only at the reboot, on purpose.

Pairing: press the adapter's button, or run `adb shell xowctl pair`. Then
hold the controller's pairing button.

## Configuration

`/data/local/xow/xow.conf`, `KEY=value` lines; reboot to apply.
An environment variable with the same name takes precedence.

| Key | Default | Meaning |
|---|---|---|
| `XOW_RUMBLE_GAIN` | 100 | Strength of every vibration in percent (0-400). 133 makes Android's 75 % reach 100 %. |
| `XOW_RUMBLE_SMOOTHING` | 1 | Turns fast on/off patterns into a steady vibration. |
| `XOW_RUMBLE_PLAY_ON_UPLOAD` | 1 on Android | See the table above. Keep it on with kernels older than 4.15. |
| `XOW_TRIGGER_RUMBLE` | 0 | Copies part of the grip vibration to the impulse triggers (0-100 %). |
| `XOW_TRIGGER_BUTTONS` | 1 | Also reports the triggers as L2/R2 buttons. |
| `XOW_LED_BRIGHTNESS` | 20 | Brightness of the Xbox button (0-32). |
| `XOW_CONTROL_PORT` | 20777 | UDP port of the control interface, 0 disables it. |
| `XOW_COMPATIBILITY` | 0 | Pretends to be an Xbox 360 controller. |

## Control interface

```
adb shell xowctl list
1 ready=1 product=045e:02ea firmware=3.1.1221.0 serial=... battery=medium (alkaline) rumble=0,0,0,0

adb shell xowctl rumble all 40 40 20 20 500   # left, right, left trigger, right trigger (0-100), ms (0 = until stopped)
adb shell xowctl stop all
adb shell xowctl led 1 blink 20
adb shell xowctl pair
```

Any program on the box can send these text commands to `127.0.0.1:20777`
over UDP. For example, an app could drive the impulse triggers this way.

## Test tools

- `android/test/VibeTest.java`: vibrates the controller through Android's
  input service, the way apps do. Build it with `javac`/`d8`; see the file.
- `android/test/watch.sh`: diagnostic script used to track down the
  kernel freeze. Every second it saves the thread states and kernel messages
  to flash. It turns on magic SysRq: set `/proc/sys/kernel/sysrq` back to 0
  afterwards.

## Limitations

- **Impulse trigger vibration from apps**: Android before 12 exposes a single
  vibrator per input device. Moonlight therefore can't pass on the PC's
  trigger rumble; only the control interface reaches the trigger motors.
- **Stopping a vibration early**: in play-on-upload mode Android can't stop a
  step before its end. Moonlight's steps last 20 ms at most, but a single
  long vibration (for example 5 s) runs to its end.
- In play-on-upload mode, Android logs a harmless warning for every vibration
  step: `EventHub: Could not upload force feedback effect ... error 28`.
- The headset jack of the controller isn't supported (same as upstream).
- One adapter per box.

## How it works

See [README.upstream.md](README.upstream.md#how-it-works). Main additions
over upstream:
- `controller/rumble.*`: rumble engine. It covers effect timing, the gain,
  the smoothing of on/off patterns and the rate limit (the adapter drops
  packets sent closer than 10 ms apart).
- `controller/input.*`: changes for Android, namely the uinput fixes and
  sending only the values that changed.
- `control/`: the control interface.
- `utils/config.*`: the settings.
- `android/`: build, install, init service, key layouts and tools.

## License

GNU General Public License, version 2 ([LICENSE](LICENSE)), like xow.

```
Copyright (C) 2019 Medusalix
Copyright (C) 2026 xow-android contributors
```

Xbox is a trademark of Microsoft. This project isn't affiliated with
Microsoft.
