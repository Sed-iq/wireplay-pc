# Wireplay PC server

The desktop half of Wireplay: it turns an Android phone running the Wireplay app
into a game controller for this PC over the local network. C++17, CMake,
Linux (GCC/Clang) and Windows (MSVC). The wire protocol is specified in
[`docs/PROTOCOL.md`](docs/PROTOCOL.md).

## Download (Windows, portable)

Grab `Wireplay.exe` from the latest
[release](../../releases/latest) (or the *Windows portable build* workflow
artifacts) and run it: no installer, no VC++ redistributable. The runtime,
fonts, icons and shaders are all inside the one file. Settings go to
`%APPDATA%\Wireplay\config.json`. Virtual controllers still need the
[ViGEmBus](https://github.com/nefarius/ViGEmBus/releases/latest) driver
installed once on the PC.

Every push to `main` builds the exe and publishes a release with the next
patch tag (`v0.1.0`, `v0.1.1`, ...). To bump the minor or major version, push
that tag by hand once (e.g. `v0.2.0`); later pushes count on from it.

## Features

- **Pairing**: QR code with the `wireplay://connect?...` URI (every LAN IPv4
  address, ports, PIN, PC name), the address and PIN in plain text, a random
  6-digit PIN at start (regenerate any time), and LAN discovery (`WPDISCOVER/1`
  on UDP 47822). Up to 4 phones = players 1 to 4. A phone that reconnects with
  the same `client_id` within 10 s gets its old slot and pad back.
- **Virtual controllers** that games treat like real pads:
  - Linux: `/dev/uinput` devices that reproduce the kernel drivers' evdev
    layouts. **DualShock 4** (054c:09cc, as `hid-playstation` creates it): the
    gamepad, a *Motion Sensors* device (accelerometer + gyro with the driver's
    resolutions) and a multitouch *Touchpad* device. **Xbox 360** (045e:028e,
    as `xpad` creates it, including its `BTN_X`/`BTN_Y` quirk). Force feedback
    (`FF_RUMBLE` plus the periodic/gain effects ff-memless adds) is served
    through `UI_BEGIN/END_FF_UPLOAD` and sent to the phone as `rumble`.
  - Windows: **ViGEmBus** through ViGEmClient, Xbox 360 and DualShock 4 targets
    (DS4 extended report with motion and touchpad); rumble and the DS4
    lightbar come back through ViGEm notifications.
  - Per-player button remap table, pad type switch (PC UI or the phone's
    `set_pad`), stale input (500 ms) resets the pad to neutral.
- **Mouse passthrough** (global toggle): relative moves from the loss-tolerant
  totals, wheel, buttons, and absolute positioning mapped onto the captured
  monitor. Linux: a uinput relative mouse plus an absolute pointer; Windows:
  `SendInput`.
- **Video sync** (global toggle): captures a monitor (Linux X11 MIT-SHM,
  Windows DXGI Desktop Duplication with a GDI fallback), draws the cursor in,
  downscales (box + bilinear), encodes JPEG (libjpeg-turbo), fragments into
  UDP `VIDEO` packets and paces them. One encoder thread serves every phone;
  frames are dropped, never queued, when it falls behind.
- **Rumble, lightbar, heartbeat**: TCP `ping`/`pong`, UDP `PING` → `PONG`
  echo, rumble refreshed every 500 ms while active.
- **GUI**: Dear ImGui + GLFW + OpenGL 3.3 in the Wireplay design system
  (XMB-inspired cross menu, animated wave background shader, Public Sans and
  IBM Plex Sans Condensed, the design icon atlas). Keyboard (arrows, Enter,
  Esc/Backspace, Tab for options) and mouse.
- **Headless mode**: `wireplay --headless` prints the QR code as Unicode block
  art plus the addresses and PIN, and logs connections.
- **Settings** are saved to `~/.config/wireplay/config.json` (Linux) or
  `%APPDATA%\Wireplay\config.json` (Windows).

## Building on Linux

```sh
sudo apt install build-essential cmake ninja-build pkg-config \
    libx11-dev libxext-dev libxrandr-dev libxfixes-dev libxinerama-dev \
    libxcursor-dev libxi-dev libgl-dev libjpeg-turbo8-dev
cmake -S pc -B pc/build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build pc/build
ctest --test-dir pc/build
```

Dependencies are fetched by CMake (pinned release tarballs with SHA-256):
GLFW 3.4, Dear ImGui 1.92.5, nlohmann/json 3.11.3, Nayuki QR-Code-generator
1.8.0, doctest 2.4.11, stb_image; on Windows also ViGEmClient and
libjpeg-turbo 3.1.4.1.

Outputs in `pc/build/`: `wireplay` (GUI and `--headless`),
`wireplay-fakephone`, `wireplay-bench`, `wireplay_tests`.

CMake options:

| Option | Default | Meaning |
|---|---|---|
| `WIREPLAY_BUILD_GUI` | ON | build the window (headless-only otherwise) |
| `WIREPLAY_BUILD_TESTS` / `WIREPLAY_BUILD_TOOLS` | ON | tests, fake phone, bench |
| `WIREPLAY_BUNDLED_JPEG` | ON on Windows | build libjpeg-turbo from source (ExternalProject) |
| `WIREPLAY_JPEG_STB` | OFF | use stb_image_write instead of libjpeg (slow fallback) |
| `WIREPLAY_SANITIZE` | empty | e.g. `address,undefined` |
| `WIREPLAY_WERROR` | OFF | warnings as errors |

### uinput permissions

The virtual pads and mouse need write access to `/dev/uinput`. Many desktops
already grant it to the logged-in user (Steam's udev rules do). If Wireplay
says *No permission to open /dev/uinput*:

```sh
sudo cp pc/packaging/linux/60-wireplay-uinput.rules /etc/udev/rules.d/
sudo modprobe uinput
echo uinput | sudo tee /etc/modules-load.d/uinput.conf   # load at boot
sudo udevadm control --reload && sudo udevadm trigger
```

Then log out and back in. The rule also keeps libinput off the virtual DS4
touchpad so it doesn't drive the desktop cursor.

Install (optional): `sudo cmake --install pc/build` puts the binary, the
`.desktop` file, the hicolor icons and the udev rule under the prefix; run
`gtk-update-icon-cache -f /usr/local/share/icons/hicolor` afterwards.

## Building on Windows

1. Visual Studio 2022 with *Desktop development with C++* (it includes CMake
   and the Windows SDK). Optional: [NASM](https://www.nasm.us/) on `PATH`, so
   libjpeg-turbo builds with SIMD (about 5x faster JPEG encoding).
2. From a *Developer PowerShell*:
   ```powershell
   cmake -S pc -B pc/build -G "Visual Studio 17 2022" -A x64
   cmake --build pc/build --config Release
   ctest --test-dir pc/build -C Release
   ```
3. Install the **ViGEmBus** driver:
   <https://github.com/nefarius/ViGEmBus/releases/latest>. Without it Wireplay
   still starts, shows the problem in Controllers and About, and refuses phones
   with `busy`.
4. On first start, Windows Firewall asks about network access: allow
   **Private networks**. Wireplay needs TCP 47820 and UDP 47821 (plus UDP
   47822 for discovery).

The `.exe` is a GUI-subsystem program; `wireplay.exe --headless` attaches to
the console it was started from.

## Usage

- `wireplay`: the window. Scan the QR code on the Connect page with the
  Wireplay app, or type the address and PIN.
- `wireplay --headless [--pin 123456] [--pad ds4|x360] [--no-video] ...`:
  terminal mode. Type `r` + Enter for a new PIN, `s` for status, `q` to quit.
  See `wireplay --help`.
- `wireplay-fakephone --uri 'wireplay://...'` or
  `--host 127.0.0.1 --pin 123456`: plays the phone side (scripted buttons,
  sticks, triggers, motion, touch, tiny mouse moves), measures UDP latency,
  `--video balanced --save-jpeg frame.jpg` subscribes to video sync, prints
  rumble/lightbar messages. `--help` lists the scripts.
- `wireplay-bench [--synthetic]`: capture, scale and JPEG timings at the
  preset sizes.

## Layout of the source

```
pc/
  CMakeLists.txt, cmake/      build, dependencies, asset embedding
  assets/                     fonts (+ OFL), icon atlas, app icons, wave shader (from design/)
  packaging/                  Linux .desktop, hicolor icons, udev rule; Windows .rc
  src/core/                   protocol, control framing, pairing URI, QR, video
                              fragments, scaler, JPEG, FF bookkeeping, pad mapping, config
  src/net/                    sockets (BSD / Winsock2), interface enumeration
  src/platform/               IVirtualPad / IMouse / IScreenCapture
    linux/                    uinput pads + mouse, X11 capture
    windows/                  ViGEm pads, SendInput mouse, DXGI/GDI capture
  src/server/                 sessions + IO thread, video streamer
  src/ui/                     theme (all tokens), wave background, icons, XMB menu, panels
  src/app/                    main, headless mode
  tools/                      fakephone, bench
  tests/                      doctest unit and loopback integration tests
```

Swapping the look: every colour, size, duration and font of the UI is in
`src/ui/theme.h/.cpp` (values from `design/tokens.json`). Assets are copies of
the files in `design/`.

## Troubleshooting

- **"No permission to open /dev/uinput"**: see *uinput permissions*. Check
  with `ls -l /dev/uinput` and `getfacl /dev/uinput`.
- **The phone can't connect**: both devices on the same network (guest Wi-Fi
  often isolates clients); allow the ports in the firewall
  (`sudo ufw allow 47820/tcp && sudo ufw allow 47821:47822/udp`); try another
  address from the Connect page's Network item.
- **Video sync says it needs an X11 session**: on Wayland, capture would need
  PipeWire / xdg-desktop-portal, which isn't implemented; log in with an Xorg
  session.
- **Games see the controller but not the gyro (Linux)**: uinput can't set a
  device `uniq`, so SDL pairs the motion device with the pad by an empty
  serial. With one DS4 this works; with several virtual DS4s the pairing can
  be ambiguous.
- **High video latency**: pick the *Low* or *Balanced* preset on the phone and
  use 5 GHz Wi-Fi.
- **Logs**: About > Activity log in the window, stderr in headless mode
  (`--verbose` for debug lines).

## Licences

Wireplay's own code is part of this repository. Third-party: Public Sans and
IBM Plex Sans Condensed (SIL OFL 1.1, licence files in `assets/fonts/`), Dear
ImGui (MIT), GLFW (zlib), nlohmann/json (MIT), QR-Code-generator (MIT),
stb_image (public domain / MIT), libjpeg-turbo (IJG/BSD), ViGEmClient (MIT),
doctest (MIT).
