# BespLib (v2.1.0)

Lekka, modułowa biblioteka **header-only** dla **ESP8266** i **ESP32** zgodna ze Standardem Pisania Kodu ESP v4.0.

## Struktura (`src/`)

### Rdzeń Warstwy 1 (`#include <BespLib.h>`) — zero zewnętrznych zależności
- `BespLib.h` / `besp-lib.h` — zbiorczy nagłówek rdzenia
- `platform.h` — `Platform`, makra ISR/sekcji krytycznych (`ESP_CRITICAL_*`), `ESP_PSTR`
- `log.h` — `Log::error`, `Log::warn`, `Log::info`, `Log::debug` (tagi 8-znakowe, `if constexpr`, obsługa `F("...")` oraz opcjonalny bufor logów WWW `#define LOG_WEB_BUFFER_LINES 24`)
- `watchdog.h` — `Watchdog` (`init`, `feed`, `reboot`, obsługa tasków FreeRTOS na ESP32)
- `eeprom.h` — `Eeprom` (`init`, `load<T>`, `save<T>`, `clear` — EEPROM+CRC16 na ESP8266, NVS/Preferences na ESP32)
- `crc16.h` — `Crc16` (CCITT-FALSE, bez tablic w RAM)
- `non-blocking-timer.h` — `NonBlockingTimer` (odporny na przepełnienie `millis()`)

### Moduły opt-in Warstwy 1 (`src/besp/storage/`)
- `#include <besp/storage/ring-storage.h>` — `RingStorage` (binarny bufor kołowy LittleFS z `CRC16`, `restoreOnBoot`, `drop-oldest` i OOM guardem)
- `#include <besp/storage/time-sync.h>` — `TimeSync` (nieblokujący NTP na ESP8266 i ESP32)

### Moduły opt-in Warstwy 2 (`src/besp/drivers/`) — niezależne sterowniki wieloinstancyjne
- `#include <besp/drivers/ds18b20-sensor.h>` — `Ds18b20Sensor` (asynchroniczny 1-Wire, zero `new`/sterty; wymaga `OneWire` + `DallasTemperature`)
- `#include <besp/drivers/flowmeter-sensor.h>` — `FlowmeterSensor` (przerwania `IRAM_ATTR` + sekcje krytyczne, do 4 instancji)
- `#include <besp/drivers/battery-adc.h>` — `BatteryAdc` (`BatteryAdcConfig`, ESP8266 10-bit / ESP32 `analogReadMilliVolts`, opcjonalne wygładzanie EMA)
- `#include <besp/drivers/pir-sensor.h>` — `PirSensor` (`PirConfig`, nieblokujący debounce, hold time, `justTriggered()` / `justCleared()`)

### Moduły opt-in Warstwy 3 (`src/besp/net/`) — sieć i usługi
- `#include <besp/net/wifi-manager.h>` — `WifiManager` (`WifiConfig`, tryby `WifiMode::AP` / `STA` / `MIXED`, statyczne IP, awaryjny AP, nieblokujące skanowanie sieci)
- `#include <besp/net/ota-manager.h>` — `OtaManager` (`OtaConfig`, ArduinoOTA + `Watchdog::feed()` + callbacki bezpieczeństwa `onBeforeStart` / `onAfterEnd`)
- `#include <besp/net/influx-client.h>` — `InfluxClient` (`InfluxConfig`, HTTP i HTTPS `setInsecure()`, `writeFields()`, `writeLine()`, `queryFlux()`, `parseFluxValue()`)

## Przykłady (`examples/` — dostępne w Arduino IDE: *Plik → Przykłady → BespLib*)
- `basic-usage` — rdzeń Warstwy 1 (`Platform`, `Log`, `Watchdog`, `Eeprom`, `NonBlockingTimer`)
- `wifi-ota-influx` — `WifiManager` (`AP`/`STA`/`MIXED`), `OtaManager`, `InfluxClient` (HTTP/HTTPS + Flux), `TimeSync` i kolejka offline `RingStorage`
- `sensors-plc-loop` — `Ds18b20Sensor`, `FlowmeterSensor`, `BatteryAdc` i `PirSensor` w pętli PLC (ESP8266/ESP32)
- `web-log-buffer` — opcjonalny bufor logów WWW (`LOG_WEB_BUFFER_LINES`) i endpoint `/api/logs`

## Instalacja

### Arduino IDE (Gitea / Library Manager)
```bash
git clone https://gitea.beszuuu.ovh/securesync/BespLib.git ~/Documents/Arduino/libraries/BespLib
```

### PlatformIO (`platformio.ini`)
```ini
lib_deps =
    https://github.com/Beszuuu/BespLib.git#v2.1.0
```
