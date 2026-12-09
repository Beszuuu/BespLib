#pragma once

#include <Arduino.h>
#include <stdint.h>

#if defined(ESP32)
    #include <freertos/FreeRTOS.h>
    #include <freertos/portmacro.h>

    #define ESP_CRITICAL_DECL(mux)  static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED
    #define ESP_CRITICAL_ENTER(mux) portENTER_CRITICAL(&mux)
    #define ESP_CRITICAL_EXIT(mux)  portEXIT_CRITICAL(&mux)
    #define ESP_PSTR(str)           (str)
#elif defined(ESP8266)
    #include <pgmspace.h>

    #define ESP_CRITICAL_DECL(mux)
    #define ESP_CRITICAL_ENTER(mux) noInterrupts()
    #define ESP_CRITICAL_EXIT(mux)  interrupts()
    #define ESP_PSTR(str)           PSTR(str)
#else
    #define ESP_CRITICAL_DECL(mux)
    #define ESP_CRITICAL_ENTER(mux) noInterrupts()
    #define ESP_CRITICAL_EXIT(mux)  interrupts()
    #define ESP_PSTR(str)           (str)
#endif

#ifndef IRAM_ATTR
    #define IRAM_ATTR
#endif

// BespLib — Warstwa 1 (HAL / Abstrakcja platformy ESP8266 / ESP32)
class Platform {
public:
    static bool init() {
        return true;
    }

    static uint32_t getFreeHeap() {
        return static_cast<uint32_t>(ESP.getFreeHeap());
    }

    static uint32_t getChipId() {
#if defined(ESP32)
        return static_cast<uint32_t>(ESP.getEfuseMac() & 0xFFFFFFFFULL);
#elif defined(ESP8266)
        return static_cast<uint32_t>(ESP.getChipId());
#else
        return 0U;
#endif
    }

    static const char* getArchName() {
#if defined(ESP32)
        return "ESP32";
#elif defined(ESP8266)
        return "ESP8266";
#else
        return "UNKNOWN";
#endif
    }

    static bool isElapsed(uint32_t lastMs, uint32_t intervalMs) {
        return (millis() - lastMs) >= intervalMs;
    }

    static void yieldSafe() {
        yield();
    }
};
