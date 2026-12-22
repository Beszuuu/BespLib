#pragma once

#include <Arduino.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "platform.h"

// Poziomy logowania (mozna nadpisac przed #include <BespLib.h>, np. w config.h)
#define LOG_LEVEL_NONE  0
#define LOG_LEVEL_ERROR 1
#define LOG_LEVEL_WARN  2
#define LOG_LEVEL_INFO  3
#define LOG_LEVEL_DEBUG 4

// Aliasy kompatybilnosci dla stalych poziomow w config.h
#define LOG_LEVEL_ERR LOG_LEVEL_ERROR
#define LOG_LEVEL_DBG LOG_LEVEL_DEBUG

#ifndef LOG_LEVEL
    #define LOG_LEVEL LOG_LEVEL_INFO
#endif

// Opcjonalny bufor kolowy logow w RAM dla podgladu WWW (np. #define LOG_WEB_BUFFER_LINES 24 w config.h)
// Domyslnie wylaczony = 0 bajtow RAM.

// BespLib — Warstwa 1 (Log z pelnymi metodami Log::error/warn/info/debug i wyrownanymi tagami 8-znakowymi)
class Log {
public:
    static bool init(uint32_t baudRate = 115200U, uint8_t runtimeLevel = LOG_LEVEL) {
        s_runtimeLevel = runtimeLevel;
#if LOG_LEVEL > LOG_LEVEL_NONE
        Serial.begin(baudRate);
        s_isReady = true;
        info("LOG", F("Initialized (%lu baud, arch=%s, heap=%lu B)"), static_cast<unsigned long>(baudRate), Platform::getArchName(), static_cast<unsigned long>(Platform::getFreeHeap()));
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

    // ------------------------------------------------------------------------
    // Log::error
    // ------------------------------------------------------------------------
    static void error(const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_ERROR) {
            emitRaw(LOG_LEVEL_ERROR, "APP", msg);
        } else {
            (void)msg;
        }
    }

    static void error(const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_ERROR) {
            emitFlash(LOG_LEVEL_ERROR, "APP", msgF);
        } else {
            (void)msgF;
        }
    }

    static void error(const char* tag, const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_ERROR) {
            emitRaw(LOG_LEVEL_ERROR, tag, msg);
        } else {
            (void)tag;
            (void)msg;
        }
    }

    static void error(const char* tag, const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_ERROR) {
            emitFlash(LOG_LEVEL_ERROR, tag, msgF);
        } else {
            (void)tag;
            (void)msgF;
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void error(const char* tag, const char* fmt, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_ERROR) {
            emitFormatted(LOG_LEVEL_ERROR, tag, fmt, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmt;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void error(const char* tag, const __FlashStringHelper* fmtF, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_ERROR) {
            emitFormattedFlash(LOG_LEVEL_ERROR, tag, fmtF, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmtF;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    // ------------------------------------------------------------------------
    // Log::warn
    // ------------------------------------------------------------------------
    static void warn(const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_WARN) {
            emitRaw(LOG_LEVEL_WARN, "APP", msg);
        } else {
            (void)msg;
        }
    }

    static void warn(const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_WARN) {
            emitFlash(LOG_LEVEL_WARN, "APP", msgF);
        } else {
            (void)msgF;
        }
    }

    static void warn(const char* tag, const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_WARN) {
            emitRaw(LOG_LEVEL_WARN, tag, msg);
        } else {
            (void)tag;
            (void)msg;
        }
    }

    static void warn(const char* tag, const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_WARN) {
            emitFlash(LOG_LEVEL_WARN, tag, msgF);
        } else {
            (void)tag;
            (void)msgF;
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void warn(const char* tag, const char* fmt, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_WARN) {
            emitFormatted(LOG_LEVEL_WARN, tag, fmt, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmt;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void warn(const char* tag, const __FlashStringHelper* fmtF, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_WARN) {
            emitFormattedFlash(LOG_LEVEL_WARN, tag, fmtF, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmtF;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    // ------------------------------------------------------------------------
    // Log::info
    // ------------------------------------------------------------------------
    static void info(const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_INFO) {
            emitRaw(LOG_LEVEL_INFO, "APP", msg);
        } else {
            (void)msg;
        }
    }

    static void info(const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_INFO) {
            emitFlash(LOG_LEVEL_INFO, "APP", msgF);
        } else {
            (void)msgF;
        }
    }

    static void info(const char* tag, const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_INFO) {
            emitRaw(LOG_LEVEL_INFO, tag, msg);
        } else {
            (void)tag;
            (void)msg;
        }
    }

    static void info(const char* tag, const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_INFO) {
            emitFlash(LOG_LEVEL_INFO, tag, msgF);
        } else {
            (void)tag;
            (void)msgF;
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void info(const char* tag, const char* fmt, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_INFO) {
            emitFormatted(LOG_LEVEL_INFO, tag, fmt, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmt;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void info(const char* tag, const __FlashStringHelper* fmtF, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_INFO) {
            emitFormattedFlash(LOG_LEVEL_INFO, tag, fmtF, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmtF;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    // ------------------------------------------------------------------------
    // Log::debug
    // ------------------------------------------------------------------------
    static void debug(const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_DEBUG) {
            emitRaw(LOG_LEVEL_DEBUG, "APP", msg);
        } else {
            (void)msg;
        }
    }

    static void debug(const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_DEBUG) {
            emitFlash(LOG_LEVEL_DEBUG, "APP", msgF);
        } else {
            (void)msgF;
        }
    }

    static void debug(const char* tag, const char* msg) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_DEBUG) {
            emitRaw(LOG_LEVEL_DEBUG, tag, msg);
        } else {
            (void)tag;
            (void)msg;
        }
    }

    static void debug(const char* tag, const __FlashStringHelper* msgF) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_DEBUG) {
            emitFlash(LOG_LEVEL_DEBUG, tag, msgF);
        } else {
            (void)tag;
            (void)msgF;
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void debug(const char* tag, const char* fmt, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_DEBUG) {
            emitFormatted(LOG_LEVEL_DEBUG, tag, fmt, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmt;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

    template <typename FirstArg, typename... RestArgs>
    static void debug(const char* tag, const __FlashStringHelper* fmtF, FirstArg firstArg, RestArgs... restArgs) {
        if constexpr (LOG_LEVEL >= LOG_LEVEL_DEBUG) {
            emitFormattedFlash(LOG_LEVEL_DEBUG, tag, fmtF, firstArg, restArgs...);
        } else {
            (void)tag;
            (void)fmtF;
            (void)firstArg;
            ((void)restArgs, ...);
        }
    }

#if defined(LOG_WEB_BUFFER_LINES) && (LOG_WEB_BUFFER_LINES > 0)
    // ------------------------------------------------------------------------
    // Opcjonalny bufor kolowy logow w RAM (pod endpoint /api/logs w WebPortal)
    // ------------------------------------------------------------------------
    static size_t getBufferedLineCount() {
        enterWebCritical();
        size_t count = s_webCount;
        exitWebCritical();
        return count;
    }

    static void clearBuffer() {
        enterWebCritical();
        s_webHead  = 0U;
        s_webCount = 0U;
        exitWebCritical();
    }

    static size_t copyBuffer(char* outBuf, size_t outSize) {
        if (outBuf == nullptr || outSize == 0U) {
            return 0U;
        }

        outBuf[0]     = '\0';
        size_t offset = 0U;

        enterWebCritical();
        const size_t count = s_webCount;
        const size_t start = (s_webHead + WEB_BUFFER_CAPACITY - count) % WEB_BUFFER_CAPACITY;

        for (size_t i = 0U; i < count; ++i) {
            const char* line     = s_webLines[(start + i) % WEB_BUFFER_CAPACITY];
            const size_t lineLen = strlen(line);
            const size_t needNew = (i + 1U < count) ? 1U : 0U;

            if (offset + lineLen + needNew + 1U > outSize) {
                break;
            }

            memcpy(outBuf + offset, line, lineLen);
            offset += lineLen;

            if (needNew != 0U) {
                outBuf[offset++] = '\n';
            }
        }

        outBuf[offset] = '\0';
        exitWebCritical();
        return offset;
    }
#endif

private:
    static constexpr size_t MSG_BUF_SIZE = 192U;

    static inline bool s_isReady         = false;
    static inline uint8_t s_runtimeLevel = LOG_LEVEL;

#if defined(LOG_WEB_BUFFER_LINES) && (LOG_WEB_BUFFER_LINES > 0)
    static constexpr size_t WEB_BUFFER_CAPACITY = static_cast<size_t>(LOG_WEB_BUFFER_LINES);
    static constexpr size_t WEB_LINE_MAX_LEN    = 128U;

    static inline char s_webLines[WEB_BUFFER_CAPACITY][WEB_LINE_MAX_LEN] = {};
    static inline size_t s_webHead                                       = 0U;
    static inline size_t s_webCount                                      = 0U;
    #if defined(ESP32)
    static inline portMUX_TYPE s_webMux = portMUX_INITIALIZER_UNLOCKED;
    #endif

    static void enterWebCritical() {
    #if defined(ESP32)
        portENTER_CRITICAL(&s_webMux);
    #else
        noInterrupts();
    #endif
    }

    static void exitWebCritical() {
    #if defined(ESP32)
        portEXIT_CRITICAL(&s_webMux);
    #else
        interrupts();
    #endif
    }

    static void pushWebLine(const char* prefix, const char* msg) {
        enterWebCritical();
        snprintf(s_webLines[s_webHead], WEB_LINE_MAX_LEN, "%s%s", prefix, msg);
        s_webHead = (s_webHead + 1U) % WEB_BUFFER_CAPACITY;
        if (s_webCount < WEB_BUFFER_CAPACITY) {
            ++s_webCount;
        }
        exitWebCritical();
    }
#endif

    static bool shouldLog(uint8_t level) {
        return s_isReady && level != LOG_LEVEL_NONE && level <= s_runtimeLevel;
    }

    static char levelToChar(uint8_t level) {
        switch (level) {
            case LOG_LEVEL_ERROR:
                return 'E';
            case LOG_LEVEL_WARN:
                return 'W';
            case LOG_LEVEL_INFO:
                return 'I';
            case LOG_LEVEL_DEBUG:
                return 'D';
            default:
                return '?';
        }
    }

    static void outputLine(uint8_t level, const char* tag, const char* msg) {
        char tagBuf[9];
        const char* safeTag = (tag != nullptr) ? tag : "APP";
        strncpy(tagBuf, safeTag, 8U);
        tagBuf[8] = '\0';

        const char* safeMsg = (msg != nullptr) ? msg : "";
        char prefix[18];
        snprintf(prefix, sizeof(prefix), "[%c] %-8s : ", levelToChar(level), tagBuf);

        Serial.print(prefix);
        Serial.println(safeMsg);

#if defined(LOG_WEB_BUFFER_LINES) && (LOG_WEB_BUFFER_LINES > 0)
        pushWebLine(prefix, safeMsg);
#endif
    }

    static void emitRaw(uint8_t level, const char* tag, const char* msg) {
        if (!shouldLog(level)) {
            return;
        }
        outputLine(level, tag, msg);
    }

    static void emitFlash(uint8_t level, const char* tag, const __FlashStringHelper* msgF) {
        if (!shouldLog(level) || msgF == nullptr) {
            return;
        }

        // ESP8266 (4 KB stosu) -> static oszczedza stos; ESP32 (2 rdzenie) -> bufor lokalny dla thread-safety
#if defined(ESP8266)
        static char msgBuf[MSG_BUF_SIZE];
        strncpy_P(msgBuf, reinterpret_cast<PGM_P>(msgF), sizeof(msgBuf) - 1U);
#else
        char msgBuf[MSG_BUF_SIZE];
        strncpy(msgBuf, reinterpret_cast<const char*>(msgF), sizeof(msgBuf) - 1U);
#endif
        msgBuf[sizeof(msgBuf) - 1U] = '\0';
        outputLine(level, tag, msgBuf);
    }

    static void emitFormatted(uint8_t level, const char* tag, const char* fmt, ...) __attribute__((format(printf, 3, 4))) {
        if (!shouldLog(level) || fmt == nullptr) {
            return;
        }

#if defined(ESP8266)
        static char msgBuf[MSG_BUF_SIZE];
#else
        char msgBuf[MSG_BUF_SIZE];
#endif

        va_list args;
        va_start(args, fmt);
        vsnprintf(msgBuf, sizeof(msgBuf), fmt, args);
        va_end(args);

        outputLine(level, tag, msgBuf);
    }

    static void emitFormattedFlash(uint8_t level, const char* tag, const __FlashStringHelper* fmtF, ...) {
        if (!shouldLog(level) || fmtF == nullptr) {
            return;
        }

#if defined(ESP8266)
        static char msgBuf[MSG_BUF_SIZE];
#else
        char msgBuf[MSG_BUF_SIZE];
#endif

        va_list args;
        va_start(args, fmtF);
#if defined(ESP8266)
        vsnprintf_P(msgBuf, sizeof(msgBuf), reinterpret_cast<PGM_P>(fmtF), args);
#else
        vsnprintf(msgBuf, sizeof(msgBuf), reinterpret_cast<const char*>(fmtF), args);
#endif
        va_end(args);

        outputLine(level, tag, msgBuf);
    }
};
