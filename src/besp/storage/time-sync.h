#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#include "../../log.h"

// BespLib — Warstwa 1 (opt-in): Nieblokujaca synchronizacja czasu NTP (ESP8266 / ESP32)
class TimeSync {
public:
    static bool init(const char* ntpServer1 = "pool.ntp.org", const char* ntpServer2 = "time.nist.gov", int32_t gmtOffsetSec = 0, int32_t daylightOffsetSec = 0, uint32_t minValidEpoch = 1700000000U) {
        s_minValidEpoch = minValidEpoch;
        s_loggedSync    = false;

        const char* srv1 = (ntpServer1 != nullptr && ntpServer1[0] != '\0') ? ntpServer1 : "pool.ntp.org";
        const char* srv2 = (ntpServer2 != nullptr && ntpServer2[0] != '\0') ? ntpServer2 : "time.nist.gov";

        // configTime jest w 100% nieblokujace — SNTP synchronizuje sie w tle po polaczeniu WiFi
        configTime(static_cast<long>(gmtOffsetSec), static_cast<int>(daylightOffsetSec), srv1, srv2);
        s_isReady = true;

        Log::info("TIME", F("NTP configured (%s, %s, offset=%ld s)"), srv1, srv2, static_cast<long>(gmtOffsetSec));
        return true;
    }

    static bool isReady() {
        return s_isReady;
    }

    static bool isSynced() {
        if (!s_isReady) {
            return false;
        }

        const time_t now = time(nullptr);
        const bool ok    = (now >= static_cast<time_t>(s_minValidEpoch));

        if (ok && !s_loggedSync) {
            s_loggedSync = true;
            char isoBuf[24];
            if (formatIso8601(isoBuf, sizeof(isoBuf))) {
                Log::info("TIME", F("NTP synced: %s"), isoBuf);
            }
        }

        return ok;
    }

    static uint32_t nowEpoch() {
        if (!isSynced()) {
            return 0U;
        }
        return static_cast<uint32_t>(time(nullptr));
    }

    static bool formatIso8601(char* outBuf, size_t outSize) {
        if (outBuf == nullptr || outSize < 21U) {
            return false;
        }

        const time_t now = time(nullptr);
        if (now < static_cast<time_t>(s_minValidEpoch)) {
            outBuf[0] = '\0';
            return false;
        }

        struct tm tmUtc = {};
        gmtime_r(&now, &tmUtc);
        snprintf(outBuf, outSize, "%04d-%02d-%02dT%02d:%02d:%02dZ", tmUtc.tm_year + 1900, tmUtc.tm_mon + 1, tmUtc.tm_mday, tmUtc.tm_hour, tmUtc.tm_min, tmUtc.tm_sec);
        return true;
    }

private:
    static inline bool s_isReady            = false;
    static inline bool s_loggedSync         = false;
    static inline uint32_t s_minValidEpoch  = 1700000000U;
};
