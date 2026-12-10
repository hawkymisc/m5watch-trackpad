# m5watch-trackpad

**English** | [日本語](README.ja.md) | [简体中文](README.zh-CN.md)

Firmware that turns the M5Stack StopWatch (C152) into a mouse for the Mac. It connects over Bluetooth (BLE), and the `usb` build also works as a wired mouse over a USB cable. A long press on the screen holds down Claude Code's voice input key (Space). The full specification is in [SPEC.md](SPEC.md) (Japanese).

## Controls

| Gesture | Action |
|---|---|
| Slide on the center of the screen | Move the cursor (faster strokes go farther) |
| Tap the screen | Left click |
| Left button / right button | Left click / right click (hold left and slide on the screen to drag) |
| Trace along the outer ring | Scroll (clockwise = down) |
| Long-press the outer ring, then release | Switch trackpad ⇄ trackball (flick to glide with inertia) |
| Long-press the outer ring at 3 or 9 o'clock, then slide up or down | Set the glide friction in 5 steps (up = lighter, down = heavier) |
| Long-press the center | Hold Space while pressed (Claude Code voice input) |

The screen is drawn as neon light and shows no text while in use: the mode is a picture, friction is a feather or a weight, and connection and battery are marks and arcs on the rim. After 10 seconds without a touch, it shows control hints, alternating between English and Japanese.

## Build and flash

```sh
~/.platformio/penv/bin/pio run -e ble                       # BLE only (start with this one)
~/.platformio/penv/bin/pio run -e ble -t upload --upload-port /dev/cu.usbmodemXXXX
~/.platformio/penv/bin/pio run -e usb -t upload --upload-port /dev/cu.usbmodemXXXX   # BLE + wired USB
```

Host tests:

```sh
c++ -std=c++17 -Wall -Wextra -Iinclude test/pointer_engine_test.cpp -o /tmp/pet && /tmp/pet
c++ -std=c++17 -Wall -Wextra -Iinclude test/hid_reports_test.cpp -o /tmp/hrt && /tmp/hrt
c++ -std=c++17 -Wall -Wextra -Iinclude test/held_state_test.cpp -o /tmp/hst && /tmp/hst
c++ -std=c++17 -Wall -Wextra -Iinclude test/neon_style_test.cpp -o /tmp/nst && /tmp/nst
```

After flashing, the serial output shows `STOPWATCH_MOUSE_READY`.

## Mac setup

1. In System Settings → Bluetooth, connect to `StopWatch Mouse` (Just Works, no passkey).
2. In Claude Code (in a terminal), run `/voice` and turn on voice input in hold mode. It uses the microphone selected in the Mac's Sound → Input.
3. With Claude Code open in the terminal, long-press the center of the screen, speak, and lift your finger to get the transcription.

When the `usb` build is connected over USB, USB takes priority and nothing is sent over BLE, so the same Mac does not receive every input twice. Unplug it and it goes back to BLE.

## Restoring the stock firmware

- **Before you flash for the first time, save the whole stock flash (16 MB) yourself.** This repository does not include the stock firmware. `backups/` is ignored by Git.
  ```sh
  mkdir -p backups
  python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port <port> read_flash 0 0x1000000 backups/c152-before-trackpad.bin
  ```
  To restore it:
  `python ~/.platformio/packages/tool-esptoolpy/esptool.py --chip esp32s3 --port <port> write_flash 0 backups/c152-before-trackpad.bin`
- If you flashed without saving a backup, use M5Stack's official recovery procedure (below) to get the stock firmware back.
- If the USB port disappears, long-press the red button to enter download mode. M5Stack's official recovery procedure: <https://docs.m5stack.com/en/guide/restore_factory/stopwatch>

## Attribution

The power-rail setup, `scripts/patch_m5gfx_board_retry.py`, and the BLE pairing settings come from [buddy-watch](https://github.com/hawkymisc/buddy-watch) (MIT). Their copyright notices are kept in [LICENSE](LICENSE).
