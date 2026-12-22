# BespLib (v2.0.0)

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

### Moduły opt-in Warstwy 1 (`src/besp/storage/`) — ładowane wyłącznie jawnym `#include`
- `#include <besp/storage/ring-storage.h>` — `RingStorage` (binarny bufor kołowy LittleFS z `CRC16`, `restoreOnBoot`, `drop-oldest` i OOM guardem)
- `#include <besp/storage/time-sync.h>` — `TimeSync` (nieblokujący NTP na ESP8266 i ESP32)

## Instalacja

### Arduino IDE (Library Manager / Gitea)
Sklonuj repozytorium do `Arduino/libraries/BespLib` lub zainstaluj z Library Managera.

### PlatformIO (`platformio.ini`)
```ini
lib_deps =
    https://github.com/Beszuuu/BespLib.git#v2.0.0
```

## Użycie
```cpp
#define LOG_LEVEL 3
// #define LOG_WEB_BUFFER_LINES 24  // opcjonalny bufor kołowy logów pod /api/logs

#include <BespLib.h>

NonBlockingTimer heartbeatTimer(2000U);

void setup() {
    Platform::init();
    Log::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);
    heartbeatTimer.reset();
    Log::info("APP", "System ready");
}

void loop() {
    Watchdog::feed();
    if (heartbeatTimer.isReady()) {
        Log::info("APP", "Free heap=%lu B", static_cast<unsigned long>(Platform::getFreeHeap()));
    }
}
```
