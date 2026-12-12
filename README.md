# Hermes Gadget for the M5Stack CardputerZero

Hold Space, ask your own [Hermes Agent](https://github.com/NousResearch/hermes-agent) and
hear the answer, or just start typing. This app turns the
[M5Stack CardputerZero](https://docs.m5stack.com/en/CardputerZero) into a Hermes Gadget:
push-to-talk through the built-in microphone, spoken and written replies, cards, lists
and pictures from your agent, confirmation questions you answer with a key, and the
device's camera, motion sensor, battery and infrared offered to the agent as tools.

Built on the [Hermes Gadget SDK](https://github.com/Adolanium/hermes-gadget-sdk) by
Adolanium (MIT): the app runs the SDK's device core and adds the CardputerZero port
around it (display, keyboard, audio, sensors, packaging).

The screen speaks English, Spanish, German, Chinese and Japanese.

![First start: the setup](docs/screenshots/device-setup/01-setup-first-start.png)
![Ready](docs/screenshots/device/02-ready.png)
![A typed message](docs/screenshots/device/08-compose.png)
![A card with a list](docs/screenshots/device/10-card-list.png)

*Screenshots from a real CardputerZero's panel.*

## What you need

- A CardputerZero with its stock image (Debian 13, the APPLaunch launcher), on Wi-Fi.
- A Hermes Agent with the Hermes Gadget plugin, reachable from the CardputerZero
  ([Connect Hermes](https://github.com/Adolanium/hermes-gadget-sdk/blob/main/docs/connect-hermes.md)).
  `hermes gadget info` on the Hermes computer prints the address. For voice, Hermes
  needs speech recognition and text-to-speech configured.

## Install

- **From the store:** open the Store on the CardputerZero and install **Hermes Gadget**.
- **From a package:** copy `hermes-gadget_<version>_arm64.deb` to the device and run
  `sudo apt install ./hermes-gadget_<version>_arm64.deb`. The launcher shows
  **Hermes** a few seconds later.

**Upgrading from 0.1.0:** up to 0.1.0 the package was called `hermes-gadget-cz`. The
`hermes-gadget` package replaces it: installing it (store, `apt install` or `dpkg -i`)
removes `hermes-gadget-cz` in the same step. The settings and the pairing stay. On its
first start the app moves `~/.config/hermes-gadget-cz` to `~/.config/hermes-gadget` and
`~/.local/state/hermes-gadget-cz` to `~/.local/state/hermes-gadget` (or the same under
`$XDG_CONFIG_HOME` and `$XDG_STATE_HOME`), and notes each move in its log. It moves a
directory only when the new one does not exist yet, and never when it runs with
`--config` or `--state-dir`.

**The name `hermes-gadget`** is also the Hermes Gadget SDK's Python command (its
simulator and developer tools, installed with `pip`). On a CardputerZero with this app,
`/usr/bin/hermes-gadget` is the app.

## Set up on the device

Start **Hermes** in the launcher. The first start asks for:

1. **Hermes address:** the host name or IP address of your Hermes, optionally with a
   port (`192.168.1.20`, `hermes.local:8765`); a full `ws://` or `wss://` URL works
   too. The app fills in the plugin's port 8765 and path `/gadget` and shows the URL it
   will use. On the keyboard, `:` is Sym+S, `/` is Sym+N, `.` is Sym+B, `-` is Sym+R.
2. **Gadget name:** how the gadget appears in Hermes.
3. **Access token:** only if your gateway sets `GADGET_ACCESS_TOKEN` (Ctrl+T shows it).

**Test** connects and says what is wrong in words (nothing answers, the name does not
resolve, not the gadget plugin, TLS, token refused); **Save** keeps the settings (also
after a failed test) and connects. The gadget then shows a pairing code: approve it on
the Hermes computer with `hermes gadget pair`.

Later, **F2** opens the app's menu: the Hermes connection, the gadget's settings
(volume, screen, talk mode, hardware checks), forgetting the pairing, and the key page.
The settings are stored in `~/.config/hermes-gadget/config.json` (`server`, `name`,
`token`; written 0600), so they can also be set over SSH.

## Languages

The device's own text (menus, hints, status, the key page, the setup) is in English,
Spanish, German (Deutsch), Chinese (中文, Simplified) or Japanese (日本語): F2, *Gadget
settings*, *Language*; TAB steps to the next one, and after the last comes *Automatic*,
which follows the language your Hermes is set to. Replies come from Hermes in whatever
language it answers in. The app's own screens (typing, key page, menu, setup) have no
Spanish text yet and stay English there.

English, Spanish and German use the small 5x7 letters on 9 px lines. Chinese and
Japanese need larger characters (12x12, on 13 px lines), which leaves fewer lines on the
screen, so the app switches to them only for these two languages: choosing one restarts
the app for a second and comes back to the settings where you were. Replies in Chinese or
Japanese are readable only in that mode; with `"display": {"font": "wide"}` in
`~/.config/hermes-gadget/config.json` the app always uses it, whatever the language.

For a moment after the start, the right end of the bottom bar says where the keys are
explained: **Fn+H for hotkeys**.

![German](docs/screenshots/languages/de-ready.png)
![German settings](docs/screenshots/languages/de-settings.png)
![Chinese](docs/screenshots/languages/zh-ready.png)
![Chinese settings](docs/screenshots/languages/zh-settings.png)
![Japanese](docs/screenshots/languages/ja-ready.png)
![Japanese key page](docs/screenshots/languages/ja-help.png)

*From the end-to-end run on a PC (`tests/e2e/e2e.py --language de|zh|ja`).*

## Keys

| Key | Does |
|---|---|
| Space (hold) when no message is open | Talk; release to send |
| Any letter or digit | Start writing a message; Enter sends, Esc closes |
| ESC (short) | Back: close, leave the settings or the menu, cancel, answer no; on the home screen the sessions, as its hint says |
| ESC (hold 3 s) | Leave the app (the launcher's gesture) |
| Enter | Send, select, answer yes |
| y / n, 1..6 | Answer a question, pick an answer |
| Fn+F / Fn+X (F / X where nothing can be typed) | Scroll up / down |
| Fn+Z / Fn+C | Previous / next widget |
| Ctrl+N | New conversation |
| F2 (Fn+2) | The app's menu |
| F3 / F4 / F5 (Fn+3/4/5) | Hermes sessions / widgets / camera (TAB takes a photo; Enter sends it to Hermes with a question you type or, holding TAB, speak) |
| F10 / F12 (Fn+0 / Fn+P) | Screen off and on / the Hermes profiles: arrows move, Enter or TAB picks, ESC closes |
| Fn+U / Fn+I, Fn+S / Fn+D, Fn+A | Brightness; device volume, mute (the launcher's volume: the setting in the app's settings list is the same one) |
| Fn+J | Screenshot to `~/Pictures/Screenshots` |
| Fn+H | All keys |

F12 opens the grid of Hermes profiles at the one in use (the settings' *Hermes profile* row
opens the same grid). With colour faces, each profile shows its picture there, as Hermes
sends it.

![The profile grid](docs/screenshots/languages/en-profile-grid.png)

*From the end-to-end run on a PC: "Ops" highlighted, with its picture from Hermes.*

## Build

```bash
git clone --recurse-submodules https://github.com/GottZ/hermes-gadget-cardputerzero
cd hermes-gadget-cardputerzero
cmake -S . -B build -G Ninja && ninja -C build && (cd build && ctest)   # host build, unit tests
tools/build-arm64.sh                 # the arm64 package in out/ (in a Debian trixie container)
tools/run-arm64.sh -- --version      # the arm64 binary under qemu
packaging/check-store-policy.sh      # the store's own package and listing checks
```

The host build needs CMake 3.16+, a C++17 compiler and the development files of
libpulse, ALSA, libopus, OpenSSL and zlib; the package build brings its own in the
container (Docker). End-to-end runs against the SDK's device hub, on this computer, under
qemu or on a CardputerZero: [tests/e2e/README.md](tests/e2e/README.md).

## How it is built

The SDK is a git submodule at a pinned commit. Its portable core (`firmware/core`) is
compiled from it unchanged; what this port needed from the SDK is merged there
([upstream/README.md](upstream/README.md)). The program holds the app twice, once per line
pitch (the 12x12 font for Chinese and Japanese needs taller lines), and starts the one the
language needs. Around the core, this repository adds a native Linux port: the panel
through its fbdev emulation, the keyboard through evdev, PulseAudio (PipeWire) for the
microphone and speaker with an automatic gain for the CardputerZero's quiet capture
path, Opus for replies, the battery gauge, backlight, IMU, headphone jack, infrared and
camera, a WebSocket client, the setup screen, and the store package.
[DESIGN.md](DESIGN.md) explains the choices; [docs/cardputerzero-hardware.md](docs/cardputerzero-hardware.md)
lists the device facts it relies on.

## What is covered, and what is not checked

[docs/coverage.md](docs/coverage.md) maps every interface of the SDK's hardware layer,
every protocol message and every SDK feature to where the app covers it and how it was
checked: on a real CardputerZero (machine-checked), on arm64 under qemu, on a PC, or
only read. Not covered: Wi-Fi setup, tailnet and Bluetooth (the operating system does
those), touch and round-screen features. 0.1.5 (the SDK at its merged state, the profile
grid, the new ESC handling, both update formats) has run on a PC and under qemu, not yet on
a device.

Not checked on a device by machine, so far: sound quality and loudness as a person
hears it; the camera's picture (the lens lay on a table); whether infrared light leaves
the LED and codes from a real remote arrive; the motion sensor's axes; plugging in
headphones; switching off from the app; the clock surviving power-off; key feel;
`wss://` on the device. [docs/acceptance-checklist.md](docs/acceptance-checklist.md) is
the list to go through at a device.

## Affiliation and trademarks

This app is an **independent, community-made project**. It is not affiliated with,
endorsed by, sponsored by or supported by Nous Research, M5Stack or the Hermes Gadget
SDK's authors. "Hermes", "Hermes Agent", "Nous Research" and the Hermes Agent mascot are
trademarks or brand assets of Nous Research; they appear here to describe compatibility
with Hermes Agent. The app icon is the Hermes Agent mascot as the SDK ships it; see
[NOTICE](NOTICE).

## License

MIT ([LICENSE](LICENSE)). The Hermes Gadget SDK and its third-party parts keep their
licenses; see [NOTICE](NOTICE). The MIT license grants no rights to Nous Research's
names or marks.
