# LEDVANCE SMART+ GU10 (AC29010) on ESPHome – white and colour at the same time

Local, cloud-free firmware for the **LEDVANCE SMART+ WiFi GU10 spot, type AC29010** (RGBCW, 5 W, BK7231T, SM2135E LED driver), plus a modified ESPHome `sm2135` driver that lights the **white and colour diodes together**.

> Made with [Claude Code](https://claude.com/claude-code), tested on real lamps. No warranty: flashing replaces the manufacturer firmware, and there is no way back to the stock app.

## The problem
The SM2135E can drive RGB **or** CW (cold/warm white) at any moment, never both. The stock firmware and the stock ESPHome `sm2135` component therefore show colour or white, not a mix (e.g. green + warm white).

## The fix
`components/sm2135/` is a local ESPHome component that **time-multiplexes** RGB and CW frames from a 500 µs hardware-timer interrupt (RGB:CW time 3:2, FIQ off around each I2C frame, gamma 1.8, mux starts 20 s after boot so WiFi/API come up first). The eye merges the frames, so the bulb shows both at once. A phone camera may show slight flicker at very low brightness; to the eye it is steady. Tested on six lamps in daily use.

Only BK72xx / LibreTiny is supported by the modified driver.

## Files
- `components/sm2135/` – the driver (derived from ESPHome's `sm2135`).
- `lamp.yaml` – example config: `rgbww` light with `color_interlock: false`, channel map R=1 G=0 B=2 C=4 W=3, pins SDA=P24 / SCL=P26. Copy per lamp and change `name`, `friendly_name` and the fallback AP.
- `secrets.example.yaml` – the three secrets it needs.
- `FLASHING.md` – the working recipe: stock Tuya firmware → tuya-cloudcutter → OpenBeken → ESPHome.

## Important: the firmware version differs between lamps
tuya-cloudcutter profiles are tied to the exact firmware build, not the model. Check **Main and MCU version** in the app first:
- v2.9.16 → `orbecco-rgbcct-gu10-spotlight-bulb`
- v1.1.6 → `lsc-3004919-gu10-rgbct-bulb-v1.1.6`

With the wrong profile the exploit appears to work but never succeeds. See `FLASHING.md`.

## License and credits
GPL-3.0 (see `LICENSE`), because the driver is copied from and changed from [ESPHome](https://github.com/esphome/esphome) (`components/sm2135`, original authors in the `CODEOWNERS` lines and the Tasmota note in the source). Flashing relies on [tuya-cloudcutter](https://github.com/tuya-cloudcutter/tuya-cloudcutter), [OpenBeken](https://github.com/openshwprojects/OpenBK7231T_App) and [LibreTiny](https://github.com/libretiny-eu/libretiny). Thanks to all of them.
