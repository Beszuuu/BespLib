#pragma once

#include <Arduino.h>
#include <stdint.h>

#include "log.h"

#if defined(ESP32)
    #include <esp_idf_version.h>
    #include <esp_task_wdt.h>
#endif

// BespLib — Warstwa 1 (Watchdog ESP8266 / ESP32)
class Watchdog {
public:
    static bool init(uint32_t timeoutMs = 8000U) {
        s_isReady = false;

#if defined(ESP32)
    #if defined(ESP_IDF_VERSION_MAJOR) && (ESP_IDF_VERSION_MAJOR >= 5)
        esp_task_wdt_config_t cfg = {};
        cfg.timeout_ms            = timeoutMs;
        cfg.idle_core_mask        = 0;
        cfg.trigger_panic         = true;

        esp_err_t err = esp_task_wdt_reconfigure(&cfg);
        if (err == ESP_ERR_INVALID_STATE) {
            err = esp_task_wdt_init(&cfg);
        }

        if (err == ESP_OK) {
            esp_err_t addErr = esp_task_wdt_add(NULL);
            s_isReady        = (addErr == ESP_OK || addErr == ESP_ERR_INVALID_ARG);
        }
    #else
        uint32_t timeoutSec = (timeoutMs + 999U) / 1000U;
        if (timeoutSec == 0U) {
            timeoutSec = 1U;
        }

        esp_err_t err = esp_task_wdt_init(timeoutSec, true);
        if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
            esp_err_t addErr = esp_task_wdt_add(NULL);
            s_isReady        = (addErr == ESP_OK || addErr == ESP_ERR_INVALID_ARG);
        }
    #endif
#elif defined(ESP8266)
        // Na ESP8266 sprzetowy WDT ma staly czas ~8 s (SW WDT ~3.2 s)
        ESP.wdtEnable(timeoutMs);
        s_isReady = true;
#endif

        if (s_isReady) {
            Log::info("WATCHDOG", F("Initialized (timeout=%lu ms)"), static_cast<unsigned long>(timeoutMs));
        } else {
            Log::error("WATCHDOG", F("Initialization failed"));
        }

        return s_isReady;
    }

    static void feed() {
#if defined(ESP32)
        if (s_isReady && esp_task_wdt_status(NULL) == ESP_OK) {
            esp_task_wdt_reset();
        }
#elif defined(ESP8266)
        ESP.wdtFeed();
        yield();
#endif
    }

    static bool subscribeCurrentTask() {
#if defined(ESP32)
        if (!s_isReady) {
            return false;
        }
        esp_err_t err = esp_task_wdt_add(NULL);
        return (err == ESP_OK || err == ESP_ERR_INVALID_ARG);
#else
        return true;
#endif
    }

    static void unsubscribeCurrentTask() {
#if defined(ESP32)
        if (s_isReady && esp_task_wdt_status(NULL) == ESP_OK) {
            esp_task_wdt_delete(NULL);
        }
#endif
    }

    static void reboot() {
        Log::warn("WATCHDOG", F("System reboot requested"));
        Serial.flush();
        ESP.restart();
    }

    static bool isReady() {
        return s_isReady;
    }

private:
    static inline bool s_isReady = false;
};
