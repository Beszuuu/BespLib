#pragma once

#include <Arduino.h>
#include <LittleFS.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "../../crc16.h"
#include "../../log.h"
#include "../../platform.h"

// BespLib — Warstwa 1 (opt-in): Binarny bufor kolowy LittleFS (Single-File Ring Buffer)
// Format ramki: [uint16_t len][uint8_t payload[len]][uint16_t crc16]
class RingStorage {
public:
    bool init(const char* filePath, uint32_t maxFileBytes, bool restoreOnBoot = true, uint32_t minFreeHeapBytes = 8192U) {
        m_isReady          = false;
        m_minFreeHeapBytes = minFreeHeapBytes;

        if (filePath == nullptr || filePath[0] == '\0' || maxFileBytes < (DATA_START + FRAME_OVERHEAD + 16U)) {
            Log::error("STORAGE", F("Invalid init parameters (maxBytes=%lu)"), static_cast<unsigned long>(maxFileBytes));
            return false;
        }

        strncpy(m_filePath, filePath, sizeof(m_filePath) - 1U);
        m_filePath[sizeof(m_filePath) - 1U] = '\0';

        if (!ensureFsMounted()) {
            Log::error("STORAGE", F("LittleFS mount failed"));
            return false;
        }

        bool restored = false;
        if (restoreOnBoot && LittleFS.exists(m_filePath)) {
            File file = LittleFS.open(m_filePath, "r+");
            if (file) {
                if (loadAndValidateHeader(file, maxFileBytes)) {
                    restored = true;
                    Log::info("STORAGE", F("Restored %s (count=%lu, head=%lu, tail=%lu)"), m_filePath, static_cast<unsigned long>(m_header.count), static_cast<unsigned long>(m_header.head), static_cast<unsigned long>(m_header.tail));
                } else {
                    Log::warn("STORAGE", F("Corrupted header in %s, resetting buffer"), m_filePath);
                }
                file.close();
            }
        }

        if (!restored) {
            m_header.magic    = HEADER_MAGIC;
            m_header.maxBytes = maxFileBytes;
            m_header.head     = DATA_START;
            m_header.tail     = DATA_START;
            m_header.count    = 0U;
            m_header.reserved = 0U;

            File file = LittleFS.open(m_filePath, "w+");
            if (!file) {
                Log::error("STORAGE", F("Failed to create %s"), m_filePath);
                return false;
            }

            if (!writeHeader(file)) {
                file.close();
                Log::error("STORAGE", F("Failed to write header to %s"), m_filePath);
                return false;
            }
            file.close();
            Log::info("STORAGE", F("Initialized clean buffer %s (max=%lu B)"), m_filePath, static_cast<unsigned long>(maxFileBytes));
        }

        m_isReady = true;
        return true;
    }

    bool push(const uint8_t* data, uint16_t len) {
        if (!m_isReady || data == nullptr || len == 0U) {
            return false;
        }

        if (Platform::getFreeHeap() < m_minFreeHeapBytes) {
            Log::warn("STORAGE", F("Low heap (%lu B < %lu B), push skipped"), static_cast<unsigned long>(Platform::getFreeHeap()), static_cast<unsigned long>(m_minFreeHeapBytes));
            return false;
        }

        const uint32_t frameSize = FRAME_OVERHEAD + static_cast<uint32_t>(len);
        if (frameSize > (m_header.maxBytes - DATA_START)) {
            Log::error("STORAGE", F("Frame too large (%lu B)"), static_cast<unsigned long>(frameSize));
            return false;
        }

        File file = LittleFS.open(m_filePath, "r+");
        if (!file) {
            Log::error("STORAGE", F("Failed to open %s for push"), m_filePath);
            return false;
        }

        // Zawiniecie na poczatek przestrzeni roboczej, gdy ramka nie miesci sie na koncu pliku
        if (m_header.head + frameSize > m_header.maxBytes) {
            while (m_header.count > 0U && m_header.tail >= m_header.head) {
                if (!dropOldestFrame(file)) {
                    resetLocked(file);
                    break;
                }
            }

            if (m_header.count > 0U && (m_header.maxBytes - m_header.head) >= sizeof(uint16_t)) {
                uint16_t sentinel = WRAP_SENTINEL;
                file.seek(m_header.head, SeekSet);
                file.write(reinterpret_cast<const uint8_t*>(&sentinel), sizeof(sentinel));
            }

            m_header.head = DATA_START;
            if (m_header.count == 0U) {
                m_header.tail = DATA_START;
            }
        }

        // Drop-oldest: zwolnij miejsce, jesli nowy zapis nachodzi na tail
        while (m_header.count > 0U && m_header.tail >= m_header.head && m_header.tail < (m_header.head + frameSize)) {
            if (!dropOldestFrame(file)) {
                resetLocked(file);
                break;
            }
        }

        if (m_header.count == 0U) {
            m_header.head = DATA_START;
            m_header.tail = DATA_START;
        }

        const uint16_t payloadCrc = Crc16::calculate(data, len);
        file.seek(m_header.head, SeekSet);

        size_t written = 0U;
        written += file.write(reinterpret_cast<const uint8_t*>(&len), sizeof(len));
        written += file.write(data, len);
        written += file.write(reinterpret_cast<const uint8_t*>(&payloadCrc), sizeof(payloadCrc));

        if (written != frameSize) {
            file.close();
            Log::error("STORAGE", F("Incomplete frame write (%u / %lu B)"), static_cast<unsigned int>(written), static_cast<unsigned long>(frameSize));
            return false;
        }

        m_header.head += frameSize;
        ++m_header.count;

        // Jesli za nowa ramka zostalo mniej niz FRAME_OVERHEAD bajtow, jawnie zawin head (z zachowaniem spójnosci tail)
        if ((m_header.head + FRAME_OVERHEAD) > m_header.maxBytes) {
            while (m_header.count > 0U && m_header.tail >= m_header.head) {
                if (!dropOldestFrame(file)) {
                    resetLocked(file);
                    break;
                }
            }
            if (m_header.count > 0U && (m_header.maxBytes - m_header.head) >= sizeof(uint16_t)) {
                uint16_t sentinel = WRAP_SENTINEL;
                file.seek(m_header.head, SeekSet);
                file.write(reinterpret_cast<const uint8_t*>(&sentinel), sizeof(sentinel));
            }
            m_header.head = DATA_START;
            if (m_header.count == 0U) {
                m_header.tail = DATA_START;
            }
        }

        bool ok = writeHeader(file);
        file.close();
        return ok;
    }

    bool peek(uint8_t* outBuf, uint16_t outBufSize, uint16_t& outLen) {
        outLen = 0U;
        if (!m_isReady || m_header.count == 0U || outBuf == nullptr || outBufSize == 0U) {
            return false;
        }

        File file = LittleFS.open(m_filePath, "r+");
        if (!file) {
            Log::error("STORAGE", F("Failed to open %s for peek"), m_filePath);
            return false;
        }

        uint32_t readPos = m_header.tail;
        uint16_t len     = 0U;
        if (!locateFrame(file, readPos, len)) {
            Log::warn("STORAGE", F("Corrupted frame at tail=%lu, resetting buffer"), static_cast<unsigned long>(m_header.tail));
            resetLocked(file);
            file.close();
            return false;
        }

        if (len > outBufSize) {
            file.close();
            Log::error("STORAGE", F("Peek buffer too small (%u < %u B)"), static_cast<unsigned int>(outBufSize), static_cast<unsigned int>(len));
            return false;
        }

        file.seek(readPos + sizeof(uint16_t), SeekSet);
        size_t payloadRead = file.read(outBuf, len);

        uint8_t crcRaw[sizeof(uint16_t)];
        size_t crcRead = file.read(crcRaw, sizeof(crcRaw));

        if (payloadRead != len || crcRead != sizeof(crcRaw)) {
            Log::warn("STORAGE", F("Truncated frame at tail=%lu, resetting buffer"), static_cast<unsigned long>(readPos));
            resetLocked(file);
            file.close();
            return false;
        }

        uint16_t storedCrc = 0U;
        memcpy(&storedCrc, crcRaw, sizeof(storedCrc));
        const uint16_t calcCrc = Crc16::calculate(outBuf, len);

        if (calcCrc != storedCrc) {
            Log::warn("STORAGE", F("Frame CRC mismatch (stored=0x%04X, calc=0x%04X), dropping frame"), storedCrc, calcCrc);
            if (!dropOldestFrame(file)) {
                resetLocked(file);
            } else {
                writeHeader(file);
            }
            file.close();
            return false;
        }

        file.close();
        outLen = len;
        return true;
    }

    bool pop() {
        if (!m_isReady || m_header.count == 0U) {
            return false;
        }

        File file = LittleFS.open(m_filePath, "r+");
        if (!file) {
            Log::error("STORAGE", F("Failed to open %s for pop"), m_filePath);
            return false;
        }

        if (!dropOldestFrame(file)) {
            resetLocked(file);
            file.close();
            return false;
        }

        bool ok = writeHeader(file);
        file.close();
        return ok;
    }

    bool pop(uint8_t* outBuf, uint16_t outBufSize, uint16_t& outLen) {
        if (!peek(outBuf, outBufSize, outLen)) {
            return false;
        }
        return pop();
    }

    bool clear() {
        if (!m_isReady) {
            return false;
        }

        File file = LittleFS.open(m_filePath, "r+");
        if (!file) {
            file = LittleFS.open(m_filePath, "w+");
        }
        if (!file) {
            return false;
        }

        bool ok = resetLocked(file);
        file.close();
        Log::info("STORAGE", F("Buffer %s cleared"), m_filePath);
        return ok;
    }

    uint32_t getCount() const {
        return m_header.count;
    }

    bool isEmpty() const {
        return m_header.count == 0U;
    }

    bool isReady() const {
        return m_isReady;
    }

    uint32_t getMaxBytes() const {
        return m_header.maxBytes;
    }

private:
    struct RingHeader {
        uint32_t magic;
        uint32_t maxBytes;
        uint32_t head;
        uint32_t tail;
        uint32_t count;
        uint16_t crc16;
        uint16_t reserved;
    };

    static constexpr uint32_t HEADER_MAGIC   = 0x42554632U; // "BUF2"
    static constexpr uint32_t DATA_START     = sizeof(RingHeader);
    static constexpr uint32_t FRAME_OVERHEAD = sizeof(uint16_t) + sizeof(uint16_t);
    static constexpr uint16_t WRAP_SENTINEL  = 0x0000U;

    static inline bool s_fsMounted = false;

    char m_filePath[48]         = "";
    RingHeader m_header         = {};
    uint32_t m_minFreeHeapBytes = 8192U;
    bool m_isReady              = false;

    static bool ensureFsMounted() {
        if (s_fsMounted) {
            return true;
        }
#if defined(ESP32)
        s_fsMounted = LittleFS.begin(true);
#elif defined(ESP8266)
        s_fsMounted = LittleFS.begin();
#else
        s_fsMounted = false;
#endif
        return s_fsMounted;
    }

    static uint16_t computeHeaderCrc(const RingHeader& hdr) {
        RingHeader copy = hdr;
        copy.crc16      = 0U;
        copy.reserved   = 0U;
        return Crc16::calculate(reinterpret_cast<const uint8_t*>(&copy), sizeof(copy));
    }

    bool writeHeader(File& file) {
        m_header.reserved = 0U;
        m_header.crc16    = computeHeaderCrc(m_header);

        uint8_t raw[sizeof(RingHeader)];
        memcpy(raw, &m_header, sizeof(RingHeader));

        file.seek(0U, SeekSet);
        size_t written = file.write(raw, sizeof(raw));
        file.flush();
        return written == sizeof(raw);
    }

    bool loadAndValidateHeader(File& file, uint32_t expectedMaxBytes) {
        uint8_t raw[sizeof(RingHeader)];
        file.seek(0U, SeekSet);
        if (file.read(raw, sizeof(raw)) != sizeof(raw)) {
            return false;
        }

        RingHeader hdr;
        memcpy(&hdr, raw, sizeof(RingHeader));

        if (hdr.magic != HEADER_MAGIC || hdr.maxBytes != expectedMaxBytes) {
            return false;
        }

        if (computeHeaderCrc(hdr) != hdr.crc16) {
            return false;
        }

        if (hdr.head < DATA_START || hdr.head >= hdr.maxBytes || hdr.tail < DATA_START || hdr.tail >= hdr.maxBytes) {
            return false;
        }

        m_header = hdr;
        return true;
    }

    bool locateFrame(File& file, uint32_t& pos, uint16_t& outLen) const {
        if (pos + FRAME_OVERHEAD > m_header.maxBytes) {
            pos = DATA_START;
        }

        uint8_t lenRaw[sizeof(uint16_t)];
        file.seek(pos, SeekSet);
        if (file.read(lenRaw, sizeof(lenRaw)) != sizeof(lenRaw)) {
            return false;
        }

        uint16_t len = 0U;
        memcpy(&len, lenRaw, sizeof(len));

        if (len == WRAP_SENTINEL) {
            pos = DATA_START;
            file.seek(pos, SeekSet);
            if (file.read(lenRaw, sizeof(lenRaw)) != sizeof(lenRaw)) {
                return false;
            }
            memcpy(&len, lenRaw, sizeof(len));
        }

        if (len == 0U || (pos + FRAME_OVERHEAD + static_cast<uint32_t>(len)) > m_header.maxBytes) {
            return false;
        }

        outLen = len;
        return true;
    }

    bool dropOldestFrame(File& file) {
        if (m_header.count == 0U) {
            return false;
        }

        uint32_t pos = m_header.tail;
        uint16_t len = 0U;
        if (!locateFrame(file, pos, len)) {
            return false;
        }

        m_header.tail = pos + FRAME_OVERHEAD + static_cast<uint32_t>(len);
        --m_header.count;

        if (m_header.count == 0U) {
            m_header.head = DATA_START;
            m_header.tail = DATA_START;
        } else if (m_header.tail + FRAME_OVERHEAD > m_header.maxBytes) {
            m_header.tail = DATA_START;
        } else {
            // Normalizacja tail: jesli nastepna pozycja zawiera WRAP_SENTINEL, przeskocz od razu na DATA_START
            uint8_t nextLenRaw[sizeof(uint16_t)];
            file.seek(m_header.tail, SeekSet);
            if (file.read(nextLenRaw, sizeof(nextLenRaw)) == sizeof(nextLenRaw)) {
                uint16_t nextLen = 0U;
                memcpy(&nextLen, nextLenRaw, sizeof(nextLen));
                if (nextLen == WRAP_SENTINEL) {
                    m_header.tail = DATA_START;
                }
            }
        }

        return true;
    }

    bool resetLocked(File& file) {
        m_header.head  = DATA_START;
        m_header.tail  = DATA_START;
        m_header.count = 0U;
        return writeHeader(file);
    }
};
