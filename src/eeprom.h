#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <type_traits>

#include "crc16.h"
#include "log.h"

#if defined(ESP32)
    #include <Preferences.h>
    #include <freertos/FreeRTOS.h>
    #include <freertos/semphr.h>
#elif defined(ESP8266)
    #include <EEPROM.h>
#endif

// BespLib — Warstwa 1 (Trwaly zapis konfiguracji: thread-safe NVS/Preferences na ESP32, EEPROM + CRC16 na ESP8266)
class Eeprom {
public:
    static bool init(uint16_t eepromSizeBytes = 512U, const char* nvsNamespace = "besp-cfg") {
        s_isReady = false;

#if defined(ESP32)
        (void)eepromSizeBytes;
        if (s_nvsMutex == nullptr) {
            s_nvsMutex = xSemaphoreCreateMutex();
        }
        strncpy(s_namespace, nvsNamespace, sizeof(s_namespace) - 1U);
        s_namespace[sizeof(s_namespace) - 1U] = '\0';
        s_isReady                             = (s_nvsMutex != nullptr);
        if (s_isReady) {
            Log::info("EEPROM", "Initialized NVS (ns=%s)", s_namespace);
        } else {
            Log::error("EEPROM", "Failed to create NVS mutex");
        }
#elif defined(ESP8266)
        (void)nvsNamespace;
        if (eepromSizeBytes < sizeof(Header) || eepromSizeBytes > 4096U) {
            Log::error("EEPROM", F("Invalid EEPROM size=%u"), static_cast<unsigned int>(eepromSizeBytes));
            return false;
        }
        EEPROM.begin(eepromSizeBytes);
        s_maxSize       = eepromSizeBytes;
        s_commitPending = false;
        s_isReady       = true;
        Log::info("EEPROM", F("Initialized EEPROM (size=%u B)"), static_cast<unsigned int>(s_maxSize));
#endif

        return s_isReady;
    }

    template <typename T>
    static bool load(T& outData, uint16_t magic, uint16_t version = 1U) {
        static_assert(std::is_trivially_copyable<T>::value, "Eeprom wymaga prostej struktury POD (bez String)");

        if (!s_isReady) {
            Log::error("EEPROM", F("Load failed: not initialized"));
            return false;
        }

        const size_t totalSize = sizeof(Header) + sizeof(T);

#if defined(ESP32)
        static_assert(sizeof(Header) + sizeof(T) <= MAX_NVS_BLOB_BYTES, "Config struct exceeds 1024 B limit");

        if (!lockNvs()) {
            return false;
        }

        Preferences prefs;
        if (!prefs.begin(s_namespace, true)) {
            unlockNvs();
            Log::warn("EEPROM", "NVS namespace missing, using defaults");
            return false;
        }

        if (prefs.getBytesLength("blob") != totalSize) {
            prefs.end();
            unlockNvs();
            Log::warn("EEPROM", "NVS blob size mismatch, using defaults");
            return false;
        }

        uint8_t raw[sizeof(Header) + sizeof(T)];
        const size_t readBytes = prefs.getBytes("blob", raw, totalSize);
        prefs.end();
        unlockNvs();

        if (readBytes != totalSize) {
            Log::warn("EEPROM", "NVS read incomplete");
            return false;
        }

        Header hdr;
        memcpy(&hdr, raw, sizeof(Header));

        if (hdr.magic != magic || hdr.version != version || hdr.payloadSize != sizeof(T)) {
            Log::warn("EEPROM", "Invalid header (magic=0x%04X, ver=%u), using defaults", hdr.magic, hdr.version);
            return false;
        }

        const uint16_t calcCrc = Crc16::calculate(raw + sizeof(Header), sizeof(T));
        if (calcCrc != hdr.crc16) {
            Log::warn("EEPROM", "CRC mismatch (stored=0x%04X, calc=0x%04X)", hdr.crc16, calcCrc);
            return false;
        }

        memcpy(&outData, raw + sizeof(Header), sizeof(T));
        Log::info("EEPROM", "Loaded from NVS (%u B)", static_cast<unsigned int>(sizeof(T)));
        return true;

#elif defined(ESP8266)
        if (totalSize > s_maxSize) {
            Log::error("EEPROM", F("Struct (%u B) exceeds EEPROM size (%u B)"), static_cast<unsigned int>(totalSize), static_cast<unsigned int>(s_maxSize));
            return false;
        }

        uint8_t hdrRaw[sizeof(Header)];
        for (size_t i = 0U; i < sizeof(Header); ++i) {
            hdrRaw[i] = EEPROM.read(static_cast<int>(i));
        }

        Header hdr;
        memcpy(&hdr, hdrRaw, sizeof(Header));

        if (hdr.magic != magic || hdr.version != version || hdr.payloadSize != sizeof(T)) {
            Log::warn("EEPROM", F("Invalid header (magic=0x%04X, ver=%u), using defaults"), hdr.magic, hdr.version);
            return false;
        }

        uint16_t calcCrc = 0xFFFFU;
        for (size_t i = 0U; i < sizeof(T); ++i) {
            uint8_t byteVal = EEPROM.read(static_cast<int>(sizeof(Header) + i));
            calcCrc         = Crc16::calculate(&byteVal, 1U, calcCrc);
        }

        if (calcCrc != hdr.crc16) {
            Log::warn("EEPROM", F("CRC mismatch (stored=0x%04X, calc=0x%04X)"), hdr.crc16, calcCrc);
            return false;
        }

        uint8_t* dst = reinterpret_cast<uint8_t*>(&outData);
        for (size_t i = 0U; i < sizeof(T); ++i) {
            dst[i] = EEPROM.read(static_cast<int>(sizeof(Header) + i));
        }

        Log::info("EEPROM", F("Loaded (%u B)"), static_cast<unsigned int>(sizeof(T)));
        return true;
#else
        (void)outData;
        (void)magic;
        (void)version;
        (void)totalSize;
        return false;
#endif
    }

    template <typename T>
    static bool save(const T& data, uint16_t magic, uint16_t version = 1U) {
        static_assert(std::is_trivially_copyable<T>::value, "Eeprom wymaga prostej struktury POD (bez String)");

        if (!s_isReady) {
            Log::error("EEPROM", F("Save failed: not initialized"));
            return false;
        }

        const uint8_t* payload = reinterpret_cast<const uint8_t*>(&data);
        Header hdr;
        hdr.magic       = magic;
        hdr.version     = version;
        hdr.payloadSize = static_cast<uint16_t>(sizeof(T));
        hdr.crc16       = Crc16::calculate(payload, sizeof(T));

        const size_t totalSize = sizeof(Header) + sizeof(T);

#if defined(ESP32)
        static_assert(sizeof(Header) + sizeof(T) <= MAX_NVS_BLOB_BYTES, "Config struct exceeds 1024 B limit");

        uint8_t raw[sizeof(Header) + sizeof(T)];
        memcpy(raw, &hdr, sizeof(Header));
        memcpy(raw + sizeof(Header), payload, sizeof(T));

        if (!lockNvs()) {
            return false;
        }

        Preferences prefs;
        if (!prefs.begin(s_namespace, false)) {
            unlockNvs();
            Log::error("EEPROM", "Failed to open NVS for write");
            return false;
        }

        const size_t written = prefs.putBytes("blob", raw, totalSize);
        prefs.end();
        unlockNvs();

        if (written != totalSize) {
            Log::error("EEPROM", "NVS write failed");
            return false;
        }

        Log::info("EEPROM", "Saved to NVS (%u B)", static_cast<unsigned int>(sizeof(T)));
        return true;

#elif defined(ESP8266)
        if (totalSize > s_maxSize) {
            Log::error("EEPROM", F("Struct (%u B) exceeds EEPROM size (%u B)"), static_cast<unsigned int>(totalSize), static_cast<unsigned int>(s_maxSize));
            return false;
        }

        uint8_t hdrRaw[sizeof(Header)];
        memcpy(hdrRaw, &hdr, sizeof(Header));

        bool changed = false;
        for (size_t i = 0U; i < sizeof(Header); ++i) {
            if (EEPROM.read(static_cast<int>(i)) != hdrRaw[i]) {
                EEPROM.write(static_cast<int>(i), hdrRaw[i]);
                changed = true;
            }
        }

        for (size_t i = 0U; i < sizeof(T); ++i) {
            int addr = static_cast<int>(sizeof(Header) + i);
            if (EEPROM.read(addr) != payload[i]) {
                EEPROM.write(addr, payload[i]);
                changed = true;
            }
        }

        if (!changed && !s_commitPending) {
            Log::debug("EEPROM", F("Unchanged, commit skipped"));
            return true;
        }

        if (!EEPROM.commit()) {
            s_commitPending = true;
            Log::error("EEPROM", F("EEPROM commit failed (will retry on next save)"));
            return false;
        }

        s_commitPending = false;
        Log::info("EEPROM", F("Saved (%u B)"), static_cast<unsigned int>(sizeof(T)));
        return true;
#else
        (void)totalSize;
        return false;
#endif
    }

    static bool clear() {
        if (!s_isReady) {
            return false;
        }

#if defined(ESP32)
        if (!lockNvs()) {
            return false;
        }
        Preferences prefs;
        if (!prefs.begin(s_namespace, false)) {
            unlockNvs();
            return false;
        }
        const bool ok = prefs.clear();
        prefs.end();
        unlockNvs();
        Log::warn("EEPROM", "NVS cleared");
        return ok;
#elif defined(ESP8266)
        for (size_t i = 0U; i < sizeof(Header); ++i) {
            EEPROM.write(static_cast<int>(i), 0U);
        }
        const bool ok   = EEPROM.commit();
        s_commitPending = !ok;
        Log::warn("EEPROM", F("Header cleared"));
        return ok;
#else
        return false;
#endif
    }

    static bool isReady() {
        return s_isReady;
    }

private:
    struct Header {
        uint16_t magic;
        uint16_t version;
        uint16_t payloadSize;
        uint16_t crc16;
    };

    static inline bool s_isReady = false;
#if defined(ESP32)
    static constexpr size_t MAX_NVS_BLOB_BYTES     = 1024U;
    static inline char s_namespace[16]             = "besp-cfg";
    static inline SemaphoreHandle_t s_nvsMutex     = nullptr;

    static bool lockNvs() {
        if (s_nvsMutex == nullptr) {
            return false;
        }
        return (xSemaphoreTake(s_nvsMutex, pdMS_TO_TICKS(2000)) == pdTRUE);
    }

    static void unlockNvs() {
        if (s_nvsMutex != nullptr) {
            xSemaphoreGive(s_nvsMutex);
        }
    }
#elif defined(ESP8266)
    static inline uint16_t s_maxSize   = 0U;
    static inline bool s_commitPending = false;
#endif
};
