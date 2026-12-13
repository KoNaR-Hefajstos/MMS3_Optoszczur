# MMS3 Optoszczur - czujnik światła podpiety do DC

## HW Setup

Potrzebujesz tak
1. [Płytki MMS3 ESP32 C6](https://github.com/Themuse061/MMS3_MCU_ESP32-C6)
2. [I wpiętej w niej hat'a ONE WIRE](https://github.com/Themuse061/MMS3_Hat_One_Wire)
3. W slot #4 i #5 na hat'ie wlutuj fotorezystory (te takie do arduino) między pin GND i SIG

## SW Setup


### MMS3

Dodaj swoje wi-fi i Webhook discorda 

1. Zmień nazwe MMS3_ESP32_C6/src/secrets.h.example na secrets.h
2. Dodaj Wi-fi
3. i DISCORD_WEBHOOK_URL: Discord channel → Edit Channel → Integrations → Webhooks → New Webhook → Copy Webhook URL.

Jak to poprawisz to wgraj kod i będzie git

### CH32

Na hat'ie one wire też jest kod. Przez platformio możesz go grać


Miłego szczurowania (:
