#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <type_traits>

#include "crc16.h"
#include "logger.h"

#if defined(ESP32)
    #include <Preferences.h>
#elif defined(ESP8266)
    #include <EEPROM.h>
#endif

// BespLib — Warstwa 1 (Trwaly zapis konfiguracji: NVS na ESP32, EEPROM + CRC16 na ESP8266)
class ConfigStore {
public:
    static bool init(uint16_t eepromSizeBytes = 512U, const char* nvsNamespace = "besp-cfg") {
        s_isReady = false;

#if defined(ESP32)
        (void)eepromSizeBytes;
        strncpy(s_namespace, nvsNamespace, sizeof(s_namespace) - 1U);
        s_namespace[sizeof(s_namespace) - 1U] = '\0';
        s_isReady                             = true;
        LogInfo("CONFIG", "Initialized NVS (ns=%s)", s_namespace);
#elif defined(ESP8266)
        (void)nvsNamespace;
        if (eepromSizeBytes < sizeof(Header) || eepromSizeBytes > 4096U) {
            LogErr("CONFIG", "Invalid EEPROM size=%u", static_cast<unsigned int>(eepromSizeBytes));
            return false;
        }
        EEPROM.begin(eepromSizeBytes);
        s_maxSize = eepromSizeBytes;
        s_isReady = true;
        LogInfo("CONFIG", "Initialized EEPROM (size=%u B)", static_cast<unsigned int>(s_maxSize));
#endif

        return s_isReady;
    }

    template <typename T>
    static bool load(T& outData, uint16_t magic, uint16_t version = 1U) {
        static_assert(std::is_trivially_copyable<T>::value, "ConfigStore wymaga prostej struktury POD (bez String)");

        if (!s_isReady) {
            LogErr("CONFIG", "Load failed: store not initialized");
            return false;
        }

        const size_t totalSize = sizeof(Header) + sizeof(T);

#if defined(ESP32)
        static_assert(sizeof(Header) + sizeof(T) <= MAX_NVS_BLOB_BYTES, "Config struct exceeds 1024 B limit");

        Preferences prefs;
        if (!prefs.begin(s_namespace, true)) {
            LogWarn("CONFIG", "NVS namespace missing, using defaults");
            return false;
        }

        if (prefs.getBytesLength("blob") != totalSize) {
            prefs.end();
            LogWarn("CONFIG", "NVS blob size mismatch, using defaults");
            return false;
        }

        size_t readBytes = prefs.getBytes("blob", s_nvsBuf, totalSize);
        prefs.end();

        if (readBytes != totalSize) {
            LogWarn("CONFIG", "NVS read incomplete");
            return false;
        }

        Header hdr;
        memcpy(&hdr, s_nvsBuf, sizeof(Header));

        if (hdr.magic != magic || hdr.version != version || hdr.payloadSize != sizeof(T)) {
            LogWarn("CONFIG", "Invalid header (magic=0x%04X, ver=%u), using defaults", hdr.magic, hdr.version);
            return false;
        }

        uint16_t calcCrc = Crc16::calculate(s_nvsBuf + sizeof(Header), sizeof(T));
        if (calcCrc != hdr.crc16) {
            LogWarn("CONFIG", "CRC mismatch (stored=0x%04X, calc=0x%04X)", hdr.crc16, calcCrc);
            return false;
        }

        memcpy(&outData, s_nvsBuf + sizeof(Header), sizeof(T));
        LogInfo("CONFIG", "Loaded from NVS (%u B)", static_cast<unsigned int>(sizeof(T)));
        return true;

#elif defined(ESP8266)
        if (totalSize > s_maxSize) {
            LogErr("CONFIG", "Struct (%u B) exceeds EEPROM size (%u B)", static_cast<unsigned int>(totalSize), static_cast<unsigned int>(s_maxSize));
            return false;
        }

        uint8_t hdrRaw[sizeof(Header)];
        for (size_t i = 0; i < sizeof(Header); ++i) {
            hdrRaw[i] = EEPROM.read(static_cast<int>(i));
        }

        Header hdr;
        memcpy(&hdr, hdrRaw, sizeof(Header));

        if (hdr.magic != magic || hdr.version != version || hdr.payloadSize != sizeof(T)) {
            LogWarn("CONFIG", "Invalid EEPROM header (magic=0x%04X, ver=%u), using defaults", hdr.magic, hdr.version);
            return false;
        }

        uint16_t calcCrc = 0xFFFFU;
        for (size_t i = 0; i < sizeof(T); ++i) {
            uint8_t byteVal = EEPROM.read(static_cast<int>(sizeof(Header) + i));
            calcCrc         = Crc16::calculate(&byteVal, 1U, calcCrc);
        }

        if (calcCrc != hdr.crc16) {
            LogWarn("CONFIG", "EEPROM CRC mismatch (stored=0x%04X, calc=0x%04X)", hdr.crc16, calcCrc);
            return false;
        }

        uint8_t* dst = reinterpret_cast<uint8_t*>(&outData);
        for (size_t i = 0; i < sizeof(T); ++i) {
            dst[i] = EEPROM.read(static_cast<int>(sizeof(Header) + i));
        }

        LogInfo("CONFIG", "Loaded from EEPROM (%u B)", static_cast<unsigned int>(sizeof(T)));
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
        static_assert(std::is_trivially_copyable<T>::value, "ConfigStore wymaga prostej struktury POD (bez String)");

        if (!s_isReady) {
            LogErr("CONFIG", "Save failed: store not initialized");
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

        memcpy(s_nvsBuf, &hdr, sizeof(Header));
        memcpy(s_nvsBuf + sizeof(Header), payload, sizeof(T));

        Preferences prefs;
        if (!prefs.begin(s_namespace, false)) {
            LogErr("CONFIG", "Failed to open NVS for write");
            return false;
        }

        size_t written = prefs.putBytes("blob", s_nvsBuf, totalSize);
        prefs.end();

        if (written != totalSize) {
            LogErr("CONFIG", "NVS write failed");
            return false;
        }

        LogInfo("CONFIG", "Saved to NVS (%u B)", static_cast<unsigned int>(sizeof(T)));
        return true;

#elif defined(ESP8266)
        if (totalSize > s_maxSize) {
            LogErr("CONFIG", "Struct (%u B) exceeds EEPROM size (%u B)", static_cast<unsigned int>(totalSize), static_cast<unsigned int>(s_maxSize));
            return false;
        }

        uint8_t hdrRaw[sizeof(Header)];
        memcpy(hdrRaw, &hdr, sizeof(Header));

        bool changed = false;
        for (size_t i = 0; i < sizeof(Header); ++i) {
            if (EEPROM.read(static_cast<int>(i)) != hdrRaw[i]) {
                EEPROM.write(static_cast<int>(i), hdrRaw[i]);
                changed = true;
            }
        }

        for (size_t i = 0; i < sizeof(T); ++i) {
            int addr = static_cast<int>(sizeof(Header) + i);
            if (EEPROM.read(addr) != payload[i]) {
                EEPROM.write(addr, payload[i]);
                changed = true;
            }
        }

        if (!changed) {
            LogDbg("CONFIG", "EEPROM unchanged, commit skipped");
            return true;
        }

        if (!EEPROM.commit()) {
            LogErr("CONFIG", "EEPROM commit failed");
            return false;
        }

        LogInfo("CONFIG", "Saved to EEPROM (%u B)", static_cast<unsigned int>(sizeof(T)));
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
        Preferences prefs;
        if (!prefs.begin(s_namespace, false)) {
            return false;
        }
        bool ok = prefs.clear();
        prefs.end();
        LogWarn("CONFIG", "NVS cleared");
        return ok;
#elif defined(ESP8266)
        for (size_t i = 0; i < sizeof(Header); ++i) {
            EEPROM.write(static_cast<int>(i), 0U);
        }
        bool ok = EEPROM.commit();
        LogWarn("CONFIG", "EEPROM header cleared");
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
    static constexpr size_t MAX_NVS_BLOB_BYTES         = 1024U;
    static inline char s_namespace[16]                 = "besp-cfg";
    static inline uint8_t s_nvsBuf[MAX_NVS_BLOB_BYTES] = {};
#elif defined(ESP8266)
    static inline uint16_t s_maxSize = 0U;
#endif
};
