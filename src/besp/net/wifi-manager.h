#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP32)
    #include <WiFi.h>
#elif defined(ESP8266)
    #include <ESP8266WiFi.h>
#endif

#include "../../log.h"
#include "../../non-blocking-timer.h"

enum class WifiMode : uint8_t {
    AP    = 1U,
    STA   = 2U,
    MIXED = 3U
};

struct WifiScanEntry {
    char ssid[33];
    int32_t rssi;
    int32_t channel;
    bool encrypted;
};

struct WifiConfig {
    WifiMode mode              = WifiMode::STA;
    const char* staSsid        = nullptr;
    const char* staPass        = nullptr;
    const char* apSsid         = nullptr;
    const char* apPass         = nullptr;
    IPAddress apIp             = IPAddress(192, 168, 4, 1);
    IPAddress apSubnet         = IPAddress(255, 255, 255, 0);
    bool useStaticIp           = false;
    IPAddress staticIp         = IPAddress(0, 0, 0, 0);
    IPAddress staticGateway    = IPAddress(0, 0, 0, 0);
    IPAddress staticSubnet     = IPAddress(255, 255, 255, 0);
    IPAddress staticDns        = IPAddress(0, 0, 0, 0);
    uint32_t checkIntervalMs   = 5000U;
    uint32_t reconnectMs       = 15000U;
    uint32_t fallbackApAfterMs = 0U; // 0 = brak awaryjnego AP w trybie STA
};

// BespLib — Warstwa 3 (opt-in): Nieblokujacy menedzer WiFi (AP / STA / MIXED + static IP + async scan)
class WifiManager {
public:
    static bool init(const WifiConfig& cfg) {
        s_mode              = sanitizeMode(cfg.mode);
        s_apIp              = cfg.apIp;
        s_apSubnet          = cfg.apSubnet;
        s_useStaticIp       = cfg.useStaticIp;
        s_staticIp          = cfg.staticIp;
        s_staticGateway     = cfg.staticGateway;
        s_staticSubnet      = cfg.staticSubnet;
        s_staticDns         = cfg.staticDns;
        s_fallbackApAfterMs = cfg.fallbackApAfterMs;
        s_staConnected      = false;
        s_apActive          = false;
        s_fallbackActive    = false;

        copyStr(s_staSsid, sizeof(s_staSsid), cfg.staSsid);
        copyStr(s_staPass, sizeof(s_staPass), cfg.staPass);
        copyStr(s_apSsid, sizeof(s_apSsid), cfg.apSsid);
        copyStr(s_apPass, sizeof(s_apPass), cfg.apPass);

        s_checkTimer.setInterval((cfg.checkIntervalMs > 0U) ? cfg.checkIntervalMs : 5000U);
        s_checkTimer.reset();
        s_reconnectTimer.setInterval((cfg.reconnectMs > 0U) ? cfg.reconnectMs : 15000U);
        s_reconnectTimer.reset();
        s_fallbackTimer.setInterval((cfg.fallbackApAfterMs > 0U) ? cfg.fallbackApAfterMs : 30000U);
        s_fallbackTimer.reset();

        // Bezpieczny powrot do AP, gdy wybrano STA bez SSID sieci domowej, a skonfigurowano AP
        if (s_mode == WifiMode::STA && s_staSsid[0] == '\0' && s_apSsid[0] != '\0') {
            Log::warn("WIFI", F("STA mode without SSID — falling back to AP"));
            s_mode           = WifiMode::AP;
            s_fallbackActive = true;
        }

        WiFi.persistent(false);

        if (s_mode == WifiMode::AP) {
            WiFi.mode(WIFI_AP);
            s_apActive = startSoftAp();
            s_isReady  = s_apActive;
            Log::info("WIFI", F("Mode=AP"));
        } else if (s_mode == WifiMode::STA) {
            WiFi.mode(WIFI_STA);
            if (s_staSsid[0] != '\0') {
                startStation();
                s_isReady = true;
            } else {
                Log::error("WIFI", F("STA mode init failed: empty SSID"));
                s_isReady = false;
            }
            if (s_isReady && s_fallbackApAfterMs > 0U && s_apSsid[0] != '\0') {
                Log::info("WIFI", F("Mode=STA (fallback AP in %lu ms)"), static_cast<unsigned long>(s_fallbackApAfterMs));
            } else if (s_isReady) {
                Log::info("WIFI", F("Mode=STA"));
            }
        } else {
            WiFi.mode(WIFI_AP_STA);
            s_apActive = startSoftAp();
            if (s_staSsid[0] != '\0') {
                startStation();
            } else {
                Log::info("WIFI", F("STA SSID empty — running AP only"));
            }
            s_isReady = s_apActive || (s_staSsid[0] != '\0');
            Log::info("WIFI", F("Mode=MIXED"));
        }

        return s_isReady;
    }

    static void update() {
        const bool staWanted = (s_mode == WifiMode::STA || s_mode == WifiMode::MIXED);
        if (!staWanted || s_staSsid[0] == '\0') {
            return;
        }

        if (s_checkTimer.isReady()) {
            const bool connectedNow = (WiFi.status() == WL_CONNECTED);
            if (connectedNow != s_staConnected) {
                s_staConnected = connectedNow;
                if (s_staConnected) {
                    char ipBuf[16];
                    char gwBuf[16];
                    char dnsBuf[16];
                    formatIp(WiFi.localIP(), ipBuf, sizeof(ipBuf));
                    formatIp(WiFi.gatewayIP(), gwBuf, sizeof(gwBuf));
                    formatIp(WiFi.dnsIP(), dnsBuf, sizeof(dnsBuf));
                    Log::info("WIFI", F("STA connected, IP=%s, GW=%s, DNS=%s, CH=%ld, RSSI=%ld dBm"), ipBuf, gwBuf, dnsBuf, static_cast<long>(WiFi.channel()), static_cast<long>(WiFi.RSSI()));
                    s_reconnectTimer.reset();
                } else {
                    Log::warn("WIFI", F("STA disconnected from %s"), s_staSsid);
                    s_reconnectTimer.reset();
                    s_fallbackTimer.reset();
                }
            }
        }

        // Opcjonalny awaryjny AP w trybie STA, gdy router nie odpowiada przez fallbackApAfterMs
        if (s_mode == WifiMode::STA && s_fallbackApAfterMs > 0U && s_apSsid[0] != '\0' && !s_staConnected && !s_fallbackActive && s_fallbackTimer.hasElapsed()) {
            Log::warn("WIFI", F("STA timeout — enabling recovery AP (MIXED)"));
            WiFi.mode(WIFI_AP_STA);
            s_apActive       = startSoftAp();
            s_fallbackActive = s_apActive;
            startStation();
        }

        if (!s_staConnected && !isScanRunning() && s_reconnectTimer.isReady()) {
            Log::warn("WIFI", F("STA reconnect attempt to %s"), s_staSsid);
#if defined(ESP32)
            // Wlaczamy rowniez WL_DISCONNECTED — inaczej ESP nie wywoluje reconnect po starcie/utracie AP
            if (WiFi.status() != WL_CONNECTED) {
                WiFi.reconnect();
            }
#else
            WiFi.begin(s_staSsid, s_staPass);
#endif
        }
    }

    static WifiMode parseMode(const char* modeStr) {
        if (modeStr == nullptr) {
            return WifiMode::MIXED;
        }
        if (strcmp(modeStr, "ap") == 0) {
            return WifiMode::AP;
        }
        if (strcmp(modeStr, "sta") == 0) {
            return WifiMode::STA;
        }
        return WifiMode::MIXED;
    }

    static const char* modeToString(WifiMode mode) {
        switch (mode) {
            case WifiMode::AP:
                return "ap";
            case WifiMode::STA:
                return "sta";
            default:
                return "mixed";
        }
    }

    static WifiMode getMode() {
        return s_mode;
    }

    static const char* getModeName() {
        return modeToString(s_mode);
    }

    static bool isReady() {
        return s_isReady;
    }

    static bool isConnected() {
        return s_staConnected;
    }

    static bool isApActive() {
        return s_apActive;
    }

    static bool isFallbackActive() {
        return s_fallbackActive;
    }

    static int32_t getRssi() {
        return s_staConnected ? static_cast<int32_t>(WiFi.RSSI()) : 0;
    }

    static void getStaIp(char* outBuf, size_t outBufSize) {
        if (!s_staConnected) {
            copyStr(outBuf, outBufSize, "0.0.0.0");
            return;
        }
        formatIp(WiFi.localIP(), outBuf, outBufSize);
    }

    static void getApIp(char* outBuf, size_t outBufSize) {
        if (!s_apActive) {
            copyStr(outBuf, outBufSize, "0.0.0.0");
            return;
        }
        formatIp(WiFi.softAPIP(), outBuf, outBufSize);
    }

    // ------------------------------------------------------------------------
    // Nieblokujace (asynchroniczne) skanowanie sieci WiFi
    // ------------------------------------------------------------------------
    static bool startScan(bool showHidden = false) {
        if (isScanRunning()) {
            return true;
        }
        WiFi.scanDelete();
        const int16_t res = static_cast<int16_t>(WiFi.scanNetworks(true, showHidden));
        const bool ok     = (res == WIFI_SCAN_RUNNING || res >= 0);
        if (ok) {
            Log::info("WIFI", F("Async network scan started"));
        } else {
            Log::warn("WIFI", F("Failed to start async scan"));
        }
        return ok;
    }

    static bool isScanRunning() {
        return (WiFi.scanComplete() == WIFI_SCAN_RUNNING);
    }

    static bool isScanReady() {
        return (WiFi.scanComplete() >= 0);
    }

    static int16_t getScanCount() {
        const int16_t count = static_cast<int16_t>(WiFi.scanComplete());
        return (count >= 0) ? count : 0;
    }

    static bool getScanEntry(int16_t index, WifiScanEntry& outEntry) {
        const int16_t count = getScanCount();
        if (index < 0 || index >= count) {
            return false;
        }

        const String ssidStr = WiFi.SSID(index);
        copyStr(outEntry.ssid, sizeof(outEntry.ssid), ssidStr.c_str());
        outEntry.rssi    = static_cast<int32_t>(WiFi.RSSI(index));
        outEntry.channel = static_cast<int32_t>(WiFi.channel(index));
#if defined(ESP32)
        outEntry.encrypted = (WiFi.encryptionType(index) != WIFI_AUTH_OPEN);
#elif defined(ESP8266)
        outEntry.encrypted = (WiFi.encryptionType(index) != ENC_TYPE_NONE);
#else
        outEntry.encrypted = true;
#endif
        return true;
    }

    static void clearScan() {
        WiFi.scanDelete();
    }

private:
    static inline bool s_isReady                = false;
    static inline bool s_apActive               = false;
    static inline bool s_fallbackActive         = false;
    static inline bool s_staConnected           = false;
    static inline bool s_useStaticIp            = false;
    static inline WifiMode s_mode               = WifiMode::STA;
    static inline uint32_t s_fallbackApAfterMs  = 0U;
    static inline IPAddress s_apIp{};
    static inline IPAddress s_apSubnet{};
    static inline IPAddress s_staticIp{};
    static inline IPAddress s_staticGateway{};
    static inline IPAddress s_staticSubnet{};
    static inline IPAddress s_staticDns{};
    static inline char s_apSsid[32]             = "";
    static inline char s_apPass[32]             = "";
    static inline char s_staSsid[32]            = "";
    static inline char s_staPass[32]            = "";
    static inline NonBlockingTimer s_checkTimer{5000U};
    static inline NonBlockingTimer s_reconnectTimer{15000U};
    static inline NonBlockingTimer s_fallbackTimer{30000U};

    static WifiMode sanitizeMode(WifiMode mode) {
        if (mode == WifiMode::AP || mode == WifiMode::STA || mode == WifiMode::MIXED) {
            return mode;
        }
        return WifiMode::MIXED;
    }

    static bool startSoftAp() {
        if (s_apSsid[0] == '\0') {
            Log::error("WIFI", F("Cannot start AP: SSID is empty"));
            return false;
        }

        WiFi.softAPConfig(s_apIp, s_apIp, s_apSubnet);
        const bool apOk = (strlen(s_apPass) >= 8U) ? WiFi.softAP(s_apSsid, s_apPass) : WiFi.softAP(s_apSsid);

        char ipBuf[16];
        formatIp(WiFi.softAPIP(), ipBuf, sizeof(ipBuf));
        if (apOk) {
            Log::info("WIFI", F("AP started: SSID=%s, IP=%s"), s_apSsid, ipBuf);
        } else {
            Log::error("WIFI", F("Failed to start AP: SSID=%s"), s_apSsid);
        }
        return apOk;
    }

    static void startStation() {
#if defined(ESP8266)
        WiFi.setAutoConnect(false);
#elif defined(ESP32)
        // Przy kilku AP o tym samym SSID (np. router + hotspot) zawsze wybiera najsilniejszy sygnal
        WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
        WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);
#endif
        WiFi.setAutoReconnect(true);

        if (s_useStaticIp) {
            if (!WiFi.config(s_staticIp, s_staticGateway, s_staticSubnet, s_staticDns)) {
                Log::warn("WIFI", F("Static IP configuration failed, falling back to DHCP"));
            }
        }

        WiFi.begin(s_staSsid, s_staPass);
        Log::info("WIFI", F("STA connecting in background to: %s"), s_staSsid);
    }

    static void copyStr(char* dst, size_t dstSize, const char* src) {
        if (dst == nullptr || dstSize == 0U) {
            return;
        }
        if (src == nullptr) {
            dst[0] = '\0';
            return;
        }
        strncpy(dst, src, dstSize - 1U);
        dst[dstSize - 1U] = '\0';
    }

    static void formatIp(const IPAddress& ip, char* outBuf, size_t outBufSize) {
        if (outBuf == nullptr || outBufSize == 0U) {
            return;
        }
        snprintf(outBuf, outBufSize, "%u.%u.%u.%u", static_cast<unsigned int>(ip[0]), static_cast<unsigned int>(ip[1]), static_cast<unsigned int>(ip[2]), static_cast<unsigned int>(ip[3]));
    }
};
