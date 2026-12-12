# Acceptance checklist on a CardputerZero

What was checked by machine on a real CardputerZero is listed in
[coverage.md](coverage.md) with the level "on the device (machine-checked)". This
list is what a person has to judge at the device: what is seen, heard and felt.
It takes about ten minutes.

## Install

1. Copy the package to the device and install it the way the store does:
   `sudo apt install ./hermes-gadget_0.1.5_arm64.deb` (or `sudo dpkg -i`).
2. Within a few seconds the launcher shows **Hermes Gadget** with a speech-bubble icon.
3. Create `~/.config/hermes-gadget/config.json` from
   `/usr/share/hermes-gadget/config.example.json` and set `server` to your Hermes
   gadget plugin (`hermes gadget info` on the Hermes computer prints it).

## At the device

| # | Do | Expect |
|---|---|---|
| 1 | Start Hermes Gadget from the launcher | The app fills the screen within about a second; text is sharp and readable at arm's length |
| 2 | On first start | A pairing code; after `hermes gadget pair` on the host the face and "hold Space to talk" |
| 3 | Hold Space, say a sentence at a normal distance, release | The listening screen while held; Hermes understood you (the transcript is right); the spoken reply is clear at the default volume. If Hermes mishears quiet speech, try `"audio": {"mic_gain": 3}` in the configuration |
| 4 | Type a message (just start typing), Enter | Keys feel right, Shift and Sym (one tap, double tap, hold) give the characters printed on the keys; the reply streams in |
| 5 | Fn+S / Fn+D, Fn+A | The device volume steps down/up by 10 % with a notice line, the launcher shows the same value afterwards; mute is silent |
| 6 | Fn+U / Fn+I | Brightness steps visibly |
| 7 | Settings (F2): turn on face-down sleep; lay the CardputerZero on its screen, then turn it back | It goes dark and quiet face down and comes back when turned over; ask Hermes for the compass heading (sensor `heading_deg`) while it points north: about 0 |
| 8 | Point the back at something lit, F5 | The live view is upright, not mirrored and shows the whole field; TAB takes a picture after the countdown; Enter on the picture asks for a question about it: type one and press Enter (or just Enter), or hold TAB and speak; Hermes answers about the picture, in the language of the question. TAB on the picture instead takes another |
| 9 | Ask Hermes to send an infrared code to a TV it knows (`ir.send`), and to learn a button of a remote (`ir.learn`, then press it towards the CardputerZero) | The TV reacts; Hermes reports the learned code |
| 10 | Plug in headphones during a reply | Sound moves to the headphones |
| 11 | Hold ESC for three seconds | The app closes and the launcher is back |
| 12 | Settings: microphone, speaker and display checks | The level moves when you speak; a tone plays; the colour bars look right |
| 13 | Start the app and look at the bottom bar | For about six seconds its right end says "Fn+H for hotkeys" (in the screen's language), beside the bar's usual hint; Fn+H opens the key page |
| 14 | F2, Gadget settings, down to Language; TAB until it says Deutsch | Menus, hints and the app's own screens (typing, key page, F2 menu, setup) are German with ä, ö, ü and ß, as sharp and as dense as the English ones |
| 15 | TAB again to 中文, then to 日本語 | The app restarts for about a second each time the kind of font changes and comes back to the Language row; the characters are larger, on taller lines, and readable at arm's length; nothing is cut off or overlaps. TAB on to English: the dense screens are back |

Report anything that looks or sounds wrong with the step number.

## 0.1.5 at a device

By machine, 0.1.5 ran on a CardputerZero on 2026-12-03 ([coverage.md](coverage.md)): the
end-to-end run against the device (`tests/e2e/e2e.py --target ssh:... --direct
/usr/bin/hermes-gadget`, [tests/e2e/README.md](../tests/e2e/README.md)), which works the
profile grid with the keys and looks for a thumbnail in it, and an update image
(`--update-image`) once as the ESP32 envelope and once as HGIMG1. What is left is by hand:

| # | Do | Expect |
|---|---|---|
| 16 | Install 0.1.5 over 0.1.4 and start it from the launcher | Pairing, settings and language carried over; `--version` says 0.1.5 |
| 17 | F2, Gadget settings | The bottom bar says "TAB: change \| ESC: back"; ESC goes back to the F2 menu on its row, ESC again closes it |
| 18 | Settings, Input check, Enter; then ESC | The check ends with "Check stopped" and the row stays; ESC again leaves the settings |
| 19 | Hold ESC for three seconds on the home screen, in the settings and on the profile grid; start the app again | Each time the app ends and the launcher is back; Hermes shows the same conversation as before (no new session) |
| 20 | With two or more Hermes profiles: F12 | A grid of the profiles, the one in use marked; Fn+F/X and Fn+Z/C move the highlight one cell, round to the first after the Settings cell; names readable at arm's length |
| 21 | Enter on another profile; then F12, back to the first, TAB | Each switches ("Now talking to ..."); holding TAB on the grid records nothing |
| 22 | F12, then ESC; F12 twice | The grid closes both ways, nothing switches |
| 23 | A profile with an avatar in Hermes (colour faces on) | Its picture appears in its cell a few seconds after connecting; others keep their initial |
| 24 | Language Deutsch, then 日本語 | German: the settings are titled "Optionen", the F2 menu says "Geräte-Optionen"; Japanese: a question's buttons read "TAB:OK" and "ESC:NO"; nothing cut off on either line pitch |
| 25 | `"updates": "hermes"`; from a Hermes with the released plugin, `hermes gadget update` with `tools/make-update.py`'s default image of a newer build; with a plugin from the SDK's `main`, the same with `--format hgimg1`; an image made with `--board` of another board | The first two install, restart on probation and are confirmed once back at Hermes; the third is refused with the other board's name |
