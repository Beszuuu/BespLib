#pragma once

#include <Arduino.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

// Poziomy logowania (mozna nadpisac przed #include <logger.h>, np. w config.h)
#define LOG_LEVEL_NONE 0
#define LOG_LEVEL_ERR  1
#define LOG_LEVEL_WARN 2
#define LOG_LEVEL_INFO 3
#define LOG_LEVEL_DBG  4

#ifndef LOG_LEVEL
    #define LOG_LEVEL LOG_LEVEL_INFO
#endif

// BespLib — Warstwa 1 (Logger z wyrownanymi tagami 8-znakowymi i PROGMEM na ESP8266)
class Logger {
public:
    static bool init(uint32_t baudRate = 115200U, uint8_t runtimeLevel = LOG_LEVEL) {
        s_runtimeLevel = runtimeLevel;
#if LOG_LEVEL > LOG_LEVEL_NONE
        Serial.begin(baudRate);
        s_isReady = true;
        printP(LOG_LEVEL_INFO, ESP_PSTR("LOGGER"), ESP_PSTR("Initialized (%lu baud, arch=%s, heap=%lu B)"), static_cast<unsigned long>(baudRate), Platform::getArchName(), static_cast<unsigned long>(Platform::getFreeHeap()));
#else
        (void)baudRate;
        s_isReady = true;
#endif
        return s_isReady;
    }

    static void setLevel(uint8_t runtimeLevel) {
        s_runtimeLevel = runtimeLevel;
    }

    static uint8_t getLevel() {
        return s_runtimeLevel;
    }

    static bool isReady() {
        return s_isReady;
    }

    static void printP(uint8_t level, const char* tagP, const char* fmtP, ...) {
        if (!s_isReady || level == LOG_LEVEL_NONE || level > s_runtimeLevel) {
            return;
        }

        char tagBuf[9];
#if defined(ESP8266)
        strncpy_P(tagBuf, tagP, 8);
#else
        strncpy(tagBuf, tagP, 8);
#endif
        tagBuf[8] = '\0';

        // ESP8266 (4 KB stosu) -> static oszczedza stos; ESP32 (2 rdzenie) -> bufor lokalny dla thread-safety
#if defined(ESP8266)
        static char msgBuf[192];
#else
        char msgBuf[192];
#endif

        va_list args;
        va_start(args, fmtP);
#if defined(ESP8266)
        vsnprintf_P(msgBuf, sizeof(msgBuf), fmtP, args);
#else
        vsnprintf(msgBuf, sizeof(msgBuf), fmtP, args);
#endif
        va_end(args);

        char prefix[18];
        snprintf(prefix, sizeof(prefix), "[%c] %-8s : ", levelToChar(level), tagBuf);

        Serial.print(prefix);
        Serial.println(msgBuf);
    }

private:
    static inline bool s_isReady         = false;
    static inline uint8_t s_runtimeLevel = LOG_LEVEL;

    static char levelToChar(uint8_t level) {
        switch (level) {
            case LOG_LEVEL_ERR:  return 'E';
            case LOG_LEVEL_WARN: return 'W';
            case LOG_LEVEL_INFO: return 'I';
            case LOG_LEVEL_DBG:  return 'D';
            default:             return '?';
        }
    }
};

// Makra kompilowane warunkowo — przy wylaczonym poziomie generuja ZERO kodu i ZERO zuzycia RAM
#if LOG_LEVEL >= LOG_LEVEL_ERR
    #define LogErr(tag, fmt, ...)  do { Logger::printP(LOG_LEVEL_ERR, ESP_PSTR(tag), ESP_PSTR(fmt), ##__VA_ARGS__); } while (0)
#else
    #define LogErr(tag, fmt, ...)  do {} while (0)
#endif

#if LOG_LEVEL >= LOG_LEVEL_WARN
    #define LogWarn(tag, fmt, ...) do { Logger::printP(LOG_LEVEL_WARN, ESP_PSTR(tag), ESP_PSTR(fmt), ##__VA_ARGS__); } while (0)
#else
    #define LogWarn(tag, fmt, ...) do {} while (0)
#endif

#if LOG_LEVEL >= LOG_LEVEL_INFO
    #define LogInfo(tag, fmt, ...) do { Logger::printP(LOG_LEVEL_INFO, ESP_PSTR(tag), ESP_PSTR(fmt), ##__VA_ARGS__); } while (0)
#else
    #define LogInfo(tag, fmt, ...) do {} while (0)
#endif

#if LOG_LEVEL >= LOG_LEVEL_DBG
    #define LogDbg(tag, fmt, ...)  do { Logger::printP(LOG_LEVEL_DBG, ESP_PSTR(tag), ESP_PSTR(fmt), ##__VA_ARGS__); } while (0)
#else
    #define LogDbg(tag, fmt, ...)  do {} while (0)
#endif
