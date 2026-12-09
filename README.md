# BespLib

Lekka, header-only biblioteka Warstwy 1 (System / HAL) dla **ESP8266** i **ESP32**.

## Moduły (`src/`)

- `besp-lib.h` — zbiorczy nagłówek dołączający wszystkie moduły
- `platform.h` — `Platform`, sekcje krytyczne ISR, `ESP_PSTR`
- `logger.h` — `Logger` oraz makra `LogErr`, `LogWarn`, `LogInfo`, `LogDbg` (tagi 8-znakowe, `PROGMEM` na ESP8266)
- `watchdog.h` — `Watchdog` (`init`, `feed`, `reboot`, obsługa tasków ESP32)
- `crc16.h` — `Crc16` (CCITT-FALSE, bez tablic w RAM)
- `non-blocking-timer.h` — `NonBlockingTimer` (odporny na przepełnienie `millis()`)
- `config-store.h` — `ConfigStore` (EEPROM + CRC16 na ESP8266, NVS/Preferences na ESP32)

## Instalacja

### Arduino IDE
```bash
git clone --branch v1.0.0 https://gitea.beszuuu.ovh/securesync/BespLib.git ~/Documents/Arduino/libraries/BespLib
```

### PlatformIO (`platformio.ini`)
```ini
lib_deps =
    https://gitea.beszuuu.ovh/securesync/BespLib.git#v1.0.0
```

## Użycie
```cpp
#define LOG_LEVEL 3
#include <besp-lib.h>

NonBlockingTimer heartbeatTimer(1000U);

void setup() {
    Platform::init();
    Logger::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);
    heartbeatTimer.reset();
    LogInfo("APP", "System ready");
}

void loop() {
    Watchdog::feed();
    if (heartbeatTimer.isReady()) {
        LogInfo("APP", "Free heap=%lu B", static_cast<unsigned long>(Platform::getFreeHeap()));
    }
}
```
