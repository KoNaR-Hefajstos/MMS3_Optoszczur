# MMS3 Swiatloszczur — server-room light → Discord

Zephyr application for the **Konar MMS3 ESP32-C6 baseboard** (normal
`hpcore`, LEDs on the PCA9555 @0x25) with the **One-Wire HAT** in slot 0.
The HAT's CH32V003 (firmware `MMS3_Hat_One_Wire/Software/CH32V003_Termoszczur`)
reads a digital light sensor on **PC3**. This app reads that bit over the
chainbus SPI and posts to a Discord channel (webhook) when the light goes on
or off.

Board target: `konar_mms3/esp32c6/hpcore` (set in `.mms-board`).
Zephyr v4.5.0-rc2.

## Setup

1. `cp src/secrets.h.example src/secrets.h` and fill in:
   - `WIFI_SSID`, `WIFI_PSK` (2.4 GHz network),
   - `DISCORD_WEBHOOK_URL`: Discord channel → Edit Channel → Integrations →
     Webhooks → New Webhook → Copy Webhook URL.

   `src/secrets.h` is in `.gitignore`. Never commit it: anyone with the
   webhook URL can post to the channel. The build stops with an error if the
   file is missing.
2. Light sensor output → PC3 on the One-Wire HAT (connector J706). The
   sensor pulls PC3 LOW when lit (`LIGHT_ACTIVE_HIGH` = 0 in `src/main.c`).
   For a sensor that goes HIGH when lit, set it to 1 (and flip the PD6 LED
   in the CH32 firmware).

## Build and flash

```bash
~/zephyrproject/mms build   .
~/zephyrproject/mms flash   .
~/zephyrproject/mms monitor .
```

Flashing over the CH340: GPIO9 low while leaving reset; keep slots 6/7 empty.

## What you see

| LED (baseboard) | Meaning |
|---|---|
| `led0` (upstream RJ45 RX) | light state as read from the HAT: on = light |
| `led1` (upstream RJ45 TX) | toggles on every successful HAT read (blinks at 2.5 Hz). Stops = HAT not answering |

Discord messages:

| When | Message |
|---|---|
| boot | `Light monitor online (started: <reset reason>)`: power on, brownout, watchdog, software reset, reset button |
| Wi-Fi back after a drop | `Light monitor back online (Wi-Fi was down X min Y s)` |
| boot, once the state is stable | current state (ON/OFF) |
| state changes and holds for 1 s | `Light ON` / `Light OFF` |
| no answer from the HAT for 5 s | `Light sensor HAT is not answering` |
| HAT answers again | `Light sensor HAT is back` |

## How it works

| File | Role |
|---|---|
| `src/main.c` | `main` thread: every 200 ms read HAT → LEDs, 1 s debounce, queue messages |
| `src/light_hat.{c,h}` | reads the CH32V003 frame through the slot 0 SPI bridge |
| `src/wifi.{c,h}` | Wi-Fi station + DHCP, reconnects every 10 s after a drop |
| `src/discord.{c,h}` | `discord` thread: message queue → HTTPS POST to the webhook |
| `src/ca_certs.h` | root CAs used to verify discord.com |
| `boards/konar_mms3_esp32c6_hpcore.overlay` | chainbus + HAT slot 0 + its SPI bridge (CS = GPIO23), hardware RNG |

The CH32V003 is an **SPI slave** on the chainbus SPI. On this HAT its I2C pins
(PC1/PC2) go to sensor connectors, only the chainbus SPI reaches it:
CS → PC4, SCK → PC5, MOSI → PC6, MISO → PC7. On the baseboard the chainbus CS
is **GPIO23** (SCK/MOSI/MISO = GPIO18/19/20).

One transaction = one 9-byte frame, SPI mode 0, MSB first, 500 kHz, with a
30 µs delay after CS low (the CH32 arms its SPI in the CS pin interrupt):

| Byte | Type | Content |
|---|---|---|
| 0 | uint8 | 0x5A marker |
| 1..4 | float32 LE | PD2 voltage [V] |
| 5..6 | uint16 LE | PD2 raw ADC 0..1023 |
| 7 | uint8 | bit0 = PC3 level (raw pin, 0 = light) |
| 8 | uint8 | XOR of bytes 0..7 |

A frame with a wrong marker or checksum counts as a failed read.

Notes:

- Only `main` touches the buses (HAT through the SPI bridge, baseboard LEDs
  directly on `i2c0`), so there is no chainbus/expander locking to worry about.
- The Discord thread never touches the buses. A slow or failing post never delays
  the LEDs. Failed posts are retried 5 times, 10 s apart (after Wi-Fi is up),
  then dropped. Queue: 8 messages; extra ones are dropped and logged.
- TLS: the server certificate is verified. discord.com currently chains to
  **GTS Root R4** (checked 2026-12-09); GTS Root R1 and ISRG Root X1/X2 are
  also loaded in case Discord changes CA. If posting starts failing with a
  handshake error, check the chain with
  `openssl s_client -connect discord.com:443 -showcerts` and add the root
  to `src/ca_certs.h`.
- Certificate expiry dates are **not** checked (no clock on the board, no
  SNTP); signatures and hostname are. The hardware RNG (`trng0`, enabled in
  the overlay) seeds TLS.
- The board can't post "offline" itself (no connection at that moment). A
  power cut shows up as the next boot message; a Wi-Fi drop as "back online".
  Messages that waited in the queue for 1 min or more (e.g. a light change
  while Wi-Fi was down) get `(N min ago)` appended. For a real "went offline"
  alert, an outside heartbeat monitor would be needed.
- Messages are put into JSON as-is: no `"`, `\` or newlines in them.
- `led1` is on expander pin 4, which the board also names `fix_led0`.
