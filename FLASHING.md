# Flashing one LEDVANCE AC29010 to ESPHome

Needs a Linux machine with a spare 2.4 GHz WiFi adapter (called `wlan1` here; use your own interface name), Docker, and a checkout of tuya-cloudcutter. Flash **one lamp at a time**.

## 0. Check the firmware first (do not skip)
The cloudcutter profile is tied to the exact firmware build, not to the model. In the LEDVANCE/Tuya app open the lamp → settings → device information and read the **Main and MCU version**.
- v2.9.16 → profile `orbecco-rgbcct-gu10-spotlight-bulb`
- v1.1.6 → profile `lsc-3004919-gu10-rgbct-bulb-v1.1.6`

Wrong profile symptom: stage 1 says "saved device config", but after the power cycle the lamp comes back as `LDV SMART+-XXXX` instead of `A-XXXX`, every time. Our lamps were a mix of both versions; one lamp cost nine failed rounds before this was found.

## 1. Build the ESPHome image
```
docker run --rm -v $PWD:/config -v /path/to/secrets.yaml:/config/secrets.yaml:ro ghcr.io/esphome/esphome:stable compile lamp.yaml
```
The file is `.esphome/build/ledvance-lamp/.pioenvs/ledvance-lamp/image_bk7231t_app.ota.rbl`.

## 2. Reset the lamp and run cloudcutter
1. Only the lamp being flashed may be powered. Other lamps in pairing mode jam the timing-sensitive exploit.
2. Switch it on/off 5× until fast blink, 5× more until slow blink.
3. Check the AP: `sudo iw dev wlan1 scan | grep "LDV SMART"` shows exactly one.
4. `cd tuya-cloudcutter && script -qfec "sudo ./tuya-cloudcutter.sh -w wlan1 -f OpenBK7231T_UG_1.18.322.bin -p <profile> -o <4-hex-ending-of-the-SSID>" log`. It needs a TTY, hence `script`. `-o` is a regex on the SSID, so use only the bare 4 hex characters.
5. After "saved device config", power-cycle the lamp **once** (not the 5+5 reset). If it returns as `A-XXXX`, cloudcutter flashes OpenBeken (exit 0). If it returns as `LDV SMART+-XXXX`, repeat from step 2; it is probabilistic.

## 3. Flash ESPHome through OpenBeken
1. Power-cycle once; the lamp is dark (normal) and opens `OpenBK7231T_<hex>`.
2. Join it: `sudo nmcli dev wifi connect "OpenBK7231T_<hex>" ifname wlan1` (gateway 192.168.4.1).
3. **Send the image as raw binary, not multipart:**
   `curl --data-binary @image_bk7231t_app.ota.rbl -H "Content-Type: application/octet-stream" http://192.168.4.1/api/ota`
   It must answer `{"size":478464}` (the exact file size). `curl -F` adds bytes, corrupts the image, and the lamp silently boots back to OpenBeken.
4. `curl "http://192.168.4.1/index?restart=1"`, then `sudo nmcli dev disconnect wlan1`.

## 4. First boot
- The BK7231T has **one radio**. Anything connected to the lamp's own AP (OpenBeken or `lamp-setup`) stops it joining home WiFi, and with `reboot_timeout: 0s` ESPHome never retries. Take `wlan1` **down**, power-cycle the lamp once, leave it alone, and find it from the home LAN (`avahi-resolve -4 -n ledvance-lamp.local`, or the ARP table by MAC).
- If only port 8892 is open it is in safe mode: `esphome upload lamp.yaml --device <ip>`, or a cold power cycle (off ~10 s).
- Full mode shows ports 6053 (API) and 80 (web).

## 5. Home Assistant
Add the ESPHome integration with the lamp's IP (port 6053), rename the entity, and (if migrating from another integration) disable the old entity.

## Gotchas
- `wlan1` may vanish (Intel iwlwifi): `sudo modprobe -r iwlwifi && sudo modprobe iwlwifi`.
- Repeatedly reset lamps may need re-adding in the vendor app if you ever leave them stock.
