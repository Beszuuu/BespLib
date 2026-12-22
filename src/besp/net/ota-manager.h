#pragma once

#include <Arduino.h>
#include <ArduinoOTA.h>
#include <stdint.h>

#include "../../log.h"
#include "../../watchdog.h"

struct OtaConfig {
    const char* hostname    = "besp-device";
    const char* password    = nullptr;
    uint16_t port           = 0U;      // 0 = domyslny port (8266 na ESP8266, 3232 na ESP32)
    void (*onBeforeStart)() = nullptr; // opcjonalny callback bezpieczenstwa przed flashem
    void (*onAfterEnd)()    = nullptr; // opcjonalny callback po zakonczeniu lub bledzie
};

// BespLib — Warstwa 3 (opt-in): ArduinoOTA z ochrona Watchdoga i callbackami bezpieczenstwa
class OtaManager {
public:
    static bool init(const OtaConfig& cfg) {
        s_onBeforeStart = cfg.onBeforeStart;
        s_onAfterEnd    = cfg.onAfterEnd;
        s_isActive      = false;
        s_lastLoggedPct = 255U;

        const char* host = (cfg.hostname != nullptr && cfg.hostname[0] != '\0') ? cfg.hostname : "besp-device";
        ArduinoOTA.setHostname(host);

        if (cfg.password != nullptr && cfg.password[0] != '\0') {
            ArduinoOTA.setPassword(cfg.password);
        }

        uint16_t port = cfg.port;
        if (port == 0U) {
#if defined(ESP32)
            port = 3232U;
#else
            port = 8266U;
#endif
        }
        ArduinoOTA.setPort(port);

        ArduinoOTA.onStart([]() {
            s_isActive      = true;
            s_lastLoggedPct = 255U;
            Log::warn("OTA", F("Update started"));

            if (s_onBeforeStart != nullptr) {
                s_onBeforeStart();
            }

            Watchdog::unsubscribeCurrentTask();
            Watchdog::feed();
        });

        ArduinoOTA.onEnd([]() {
            s_isActive = false;
            Watchdog::subscribeCurrentTask();

            if (s_onAfterEnd != nullptr) {
                s_onAfterEnd();
            }

            Log::info("OTA", F("Update finished, rebooting"));
        });

        ArduinoOTA.onProgress([](unsigned int progress, unsigned int total) {
            Watchdog::feed();
            if (total == 0U) {
                return;
            }
            const uint8_t pct    = static_cast<uint8_t>((static_cast<uint32_t>(progress) * 100U) / static_cast<uint32_t>(total));
            const uint8_t bucket = static_cast<uint8_t>((pct / 10U) * 10U);
            if (bucket != s_lastLoggedPct) {
                s_lastLoggedPct = bucket;
                Log::info("OTA", F("Progress: %u%%"), static_cast<unsigned int>(pct));
            }
        });

        ArduinoOTA.onError([](ota_error_t error) {
            s_isActive = false;
            Watchdog::subscribeCurrentTask();

            if (s_onAfterEnd != nullptr) {
                s_onAfterEnd();
            }

            Log::error("OTA", F("Error (%u): %s"), static_cast<unsigned int>(error), errorToString(error));
        });

        ArduinoOTA.begin();
        s_isReady = true;
        Log::info("OTA", F("Initialized (host=%s, port=%u)"), host, static_cast<unsigned int>(port));
        return true;
    }

    static void update() {
        if (!s_isReady) {
            return;
        }
        ArduinoOTA.handle();
    }

    static bool isActive() {
        return s_isActive;
    }

    static bool isReady() {
        return s_isReady;
    }

private:
    static inline bool s_isReady              = false;
    static inline bool s_isActive             = false;
    static inline uint8_t s_lastLoggedPct     = 255U;
    static inline void (*s_onBeforeStart)()   = nullptr;
    static inline void (*s_onAfterEnd)()      = nullptr;

    static const char* errorToString(ota_error_t error) {
        switch (error) {
            case OTA_AUTH_ERROR:
                return "Auth failed";
            case OTA_BEGIN_ERROR:
                return "Begin failed";
            case OTA_CONNECT_ERROR:
                return "Connect failed";
            case OTA_RECEIVE_ERROR:
                return "Receive failed";
            case OTA_END_ERROR:
                return "End failed";
            default:
                return "Unknown error";
        }
    }
};
