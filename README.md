# esp-ble-kbd

A BLE keyboard on the ESP32-C3 SuperMini: press BOOT and it types the string from `.env`.

## Getting started

Install [PlatformIO Core](https://docs.platformio.org/en/latest/core/installation/index.html)
first, for example with `brew install platformio` or `pipx install platformio`
(the PlatformIO IDE extension for VS Code works too). The first `pio run`
downloads the ESP32 platform, the toolchain, the Arduino core and the libraries,
so it needs an internet connection and takes a while.

```sh
cp .env.example .env      # then set TYPE_STRING
pio run -t upload         # build and flash
pio device monitor        # log (optional)
```

Then connect "ESP32-C3 Keyboard" (or your `DEVICE_NAME`) in the Bluetooth
settings. The blue LED is lit while there is no connection and goes off when the
keyboard is ready. Pressing BOOT types the string, and the LED blinks on every
key. There is a random 50–100 ms pause between characters (`PAUSE_MIN_MS` and
`PAUSE_MAX_MS` in `src/main.cpp`).

Flash again after changing `.env`. A `#` comment may follow a quoted value.
An unquoted value runs to the end of the line, `#` included.

## macOS

By default the board identifies itself as an Apple device (VID `0x05AC`, PID
`0x820A`, configurable in `.env`) so that the Keyboard Setup Assistant does not
appear. This is for personal use only. After changing the identifiers, "forget"
the device in the Bluetooth settings and connect it again.

## Limitations

- Key codes are sent, not characters: the computer must be set to the English
  (US) layout.
- ASCII only.
- Do not hold BOOT while powering up or resetting: the board will enter the
  bootloader.

## Security

- The string is stored in the firmware as plain text: anyone holding the board
  can read it out.
- Pairing uses no PIN: while the keyboard is free, anyone nearby can connect to
  it, and pressing BOOT will then type the string on their device. If the string
  is a password, press only when you are sure your own computer is connected.
- A device that connects without pairing is dropped after 30 seconds. It can
  connect again, so this does not stop someone who keeps reconnecting.

## Resetting the pairing

If the computer does not connect after reflashing, "forget" the device in the
Bluetooth settings and run `pio run -t erase && pio run -t upload`.
