#pragma once

#include <Arduino.h>
#include <LittleFS.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../../crc16.h"
#include "../../log.h"
#include "../../platform.h"

// BespLib — Warstwa 1 (opt-in): Segmentowany binarny bufor kolowy LittleFS (Append-Only Ring Buffer)
// Format ramki: [uint16_t len][uint8_t payload[len]][uint16_t crc16]
// Zamiast nadpisywac offset 0 duzego pliku (co w LittleFS CTZ wymusza CoW calego pliku i trwa ~1.5 s),
// dane dopisywane sa wylacznie na koniec malych plikow-segmentow (.00..15), a 28-bajtowy indeks lezy w osobnym pliku .idx (~5 ms/zapis).
class RingStorage {
public:
    bool init(const char* filePath, uint32_t maxFileBytes, bool restoreOnBoot = true, uint32_t minFreeHeapBytes = 8192U) {
        m_isReady          = false;
        m_minFreeHeapBytes = minFreeHeapBytes;

        if (filePath == nullptr || filePath[0] == '\0' || maxFileBytes < 1024U) {
            Log::error("STORAGE", F("Invalid init parameters (maxBytes=%lu)"), static_cast<unsigned long>(maxFileBytes));
            return false;
        }

        const uint16_t numSegs = chooseSegmentCount(maxFileBytes);
        const uint32_t segSize = maxFileBytes / static_cast<uint32_t>(numSegs);
        if (segSize < (FRAME_OVERHEAD + 16U)) {
            Log::error("STORAGE", F("Segment too small (maxBytes=%lu, segs=%u)"), static_cast<unsigned long>(maxFileBytes), static_cast<unsigned int>(numSegs));
            return false;
        }

        strncpy(m_basePath, filePath, sizeof(m_basePath) - 1U);
        m_basePath[sizeof(m_basePath) - 1U] = '\0';
        snprintf(m_idxPath, sizeof(m_idxPath), "%.38s.idx", m_basePath);
        m_segMaxBytes = segSize;

        if (!ensureFsMounted()) {
            Log::error("STORAGE", F("LittleFS mount failed"));
            return false;
        }

        // Usun ewentualny stary jednoplikowy bufor BUF2 z wczesniejszych wersji, aby natychmiast odzyskac bloki Flash
        if (LittleFS.exists(m_basePath)) {
            LittleFS.remove(m_basePath);
            Log::info("STORAGE", F("Removed legacy single-file buffer %s"), m_basePath);
        }

        bool restored = false;
        if (restoreOnBoot && loadAndValidateIndex(maxFileBytes, numSegs)) {
            restored = true;
            Log::info("STORAGE", F("Restored %s (count=%lu, rSeg=%u, wSeg=%u)"), m_basePath, static_cast<unsigned long>(m_index.count), static_cast<unsigned int>(m_index.readSeg), static_cast<unsigned int>(m_index.writeSeg));
        }

        if (!restored) {
            if (!resetAll(maxFileBytes, numSegs)) {
                Log::error("STORAGE", F("Failed to initialize segmented buffer %s"), m_basePath);
                return false;
            }
            Log::info("STORAGE", F("Initialized clean buffer %s (max=%lu B, %u x %lu B)"), m_basePath, static_cast<unsigned long>(maxFileBytes), static_cast<unsigned int>(numSegs), static_cast<unsigned long>(m_segMaxBytes));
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
        if (frameSize > m_segMaxBytes) {
            Log::error("STORAGE", F("Frame too large (%lu B > seg %lu B)"), static_cast<unsigned long>(frameSize), static_cast<unsigned long>(m_segMaxBytes));
            return false;
        }

        // Jesli ramka nie miesci sie w biezacym segmencie, przejdz na nastepny segment (z drop-oldest w razie potrzeby)
        if ((m_index.writeOffset + frameSize) > m_segMaxBytes) {
            if (!rotateWriteSegment()) {
                return false;
            }
        }

        char segPath[48];
        makeSegPath(m_index.writeSeg, segPath, sizeof(segPath));

        // Ochrona po zaniku zasilania: jesli plik segmentu nie istnieje lub ma inny rozmiar niz writeOffset, otworz czysty nastepny segment
        if (m_index.writeOffset > 0U) {
            File checkFile          = LittleFS.open(segPath, "r");
            const bool sizeMismatch = (!checkFile || static_cast<uint32_t>(checkFile.size()) != m_index.writeOffset);
            if (checkFile) {
                checkFile.close();
            }
            if (sizeMismatch) {
                if (!rotateWriteSegment()) {
                    return false;
                }
                makeSegPath(m_index.writeSeg, segPath, sizeof(segPath));
            }
        }

        const char* mode = (m_index.writeOffset == 0U) ? "w" : "a";
        File file        = LittleFS.open(segPath, mode);
        if (!file) {
            Log::error("STORAGE", F("Failed to open %s for push"), segPath);
            return false;
        }

        const uint16_t payloadCrc = Crc16::calculate(data, len);
        size_t written            = 0U;
        written += file.write(reinterpret_cast<const uint8_t*>(&len), sizeof(len));
        written += file.write(data, len);
        written += file.write(reinterpret_cast<const uint8_t*>(&payloadCrc), sizeof(payloadCrc));
        file.flush();
        file.close();

        if (written != frameSize) {
            Log::error("STORAGE", F("Incomplete frame write (%u / %lu B)"), static_cast<unsigned int>(written), static_cast<unsigned long>(frameSize));
            return false;
        }

        m_index.writeOffset += frameSize;
        ++m_index.count;
        return writeIndex();
    }

    bool peek(uint8_t* outBuf, uint16_t outBufSize, uint16_t& outLen) {
        outLen = 0U;
        if (!m_isReady || m_index.count == 0U || outBuf == nullptr || outBufSize == 0U) {
            return false;
        }

        for (uint16_t hop = 0U; hop < m_index.numSegments; ++hop) {
            char segPath[48];
            makeSegPath(m_index.readSeg, segPath, sizeof(segPath));

            File file = LittleFS.open(segPath, "r");
            if (!file) {
                if (m_index.readSeg != m_index.writeSeg) {
                    advanceReadSegment(false);
                    continue;
                }
                Log::warn("STORAGE", F("Missing active segment %s, resetting buffer"), segPath);
                resetAll(m_index.maxBytes, m_index.numSegments);
                return false;
            }

            const uint32_t fileSize = static_cast<uint32_t>(file.size());
            if ((m_index.readOffset + FRAME_OVERHEAD) > fileSize) {
                file.close();
                if (m_index.readSeg != m_index.writeSeg) {
                    advanceReadSegment(true);
                    continue;
                }
                Log::warn("STORAGE", F("Unexpected EOF at %s (off=%lu, size=%lu), resetting buffer"), segPath, static_cast<unsigned long>(m_index.readOffset), static_cast<unsigned long>(fileSize));
                resetAll(m_index.maxBytes, m_index.numSegments);
                return false;
            }

            file.seek(m_index.readOffset, SeekSet);
            uint8_t lenRaw[sizeof(uint16_t)];
            if (file.read(lenRaw, sizeof(lenRaw)) != sizeof(lenRaw)) {
                file.close();
                resetAll(m_index.maxBytes, m_index.numSegments);
                return false;
            }

            uint16_t len = 0U;
            memcpy(&len, lenRaw, sizeof(len));
            if (len == 0U || (m_index.readOffset + FRAME_OVERHEAD + static_cast<uint32_t>(len)) > fileSize) {
                file.close();
                Log::warn("STORAGE", F("Corrupted frame len=%u in %s, dropping segment"), static_cast<unsigned int>(len), segPath);
                if (m_index.readSeg != m_index.writeSeg) {
                    dropReadSegment();
                    continue;
                }
                resetAll(m_index.maxBytes, m_index.numSegments);
                return false;
            }

            if (len > outBufSize) {
                file.close();
                Log::error("STORAGE", F("Peek buffer too small (%u < %u B)"), static_cast<unsigned int>(outBufSize), static_cast<unsigned int>(len));
                return false;
            }

            const size_t payloadRead = file.read(outBuf, len);
            uint8_t crcRaw[sizeof(uint16_t)];
            const size_t crcRead = file.read(crcRaw, sizeof(crcRaw));
            file.close();

            if (payloadRead != len || crcRead != sizeof(crcRaw)) {
                Log::warn("STORAGE", F("Truncated frame in %s, resetting buffer"), segPath);
                resetAll(m_index.maxBytes, m_index.numSegments);
                return false;
            }

            uint16_t storedCrc = 0U;
            memcpy(&storedCrc, crcRaw, sizeof(storedCrc));
            const uint16_t calcCrc = Crc16::calculate(outBuf, len);
            if (calcCrc != storedCrc) {
                Log::warn("STORAGE", F("Frame CRC mismatch (stored=0x%04X, calc=0x%04X), dropping frame"), storedCrc, calcCrc);
                pop();
                return false;
            }

            outLen = len;
            return true;
        }

        return false;
    }

    bool pop() {
        if (!m_isReady || m_index.count == 0U) {
            return false;
        }

        char segPath[48];
        makeSegPath(m_index.readSeg, segPath, sizeof(segPath));

        File file = LittleFS.open(segPath, "r");
        if (!file) {
            if (m_index.readSeg != m_index.writeSeg) {
                advanceReadSegment(false);
                return true;
            }
            resetAll(m_index.maxBytes, m_index.numSegments);
            return false;
        }

        const uint32_t fileSize = static_cast<uint32_t>(file.size());
        uint32_t nextOffset     = fileSize;

        if ((m_index.readOffset + FRAME_OVERHEAD) <= fileSize) {
            file.seek(m_index.readOffset, SeekSet);
            uint8_t lenRaw[sizeof(uint16_t)];
            if (file.read(lenRaw, sizeof(lenRaw)) == sizeof(lenRaw)) {
                uint16_t len = 0U;
                memcpy(&len, lenRaw, sizeof(len));
                if (len > 0U && (m_index.readOffset + FRAME_OVERHEAD + static_cast<uint32_t>(len)) <= fileSize) {
                    nextOffset = m_index.readOffset + FRAME_OVERHEAD + static_cast<uint32_t>(len);
                }
            }
        }
        file.close();

        --m_index.count;
        if (m_index.count == 0U) {
            // Bufor calkowicie pusty: natychmiast usun ostatni segment i wyzeruj indeks
            LittleFS.remove(segPath);
            m_index.readSeg     = 0U;
            m_index.writeSeg    = 0U;
            m_index.readOffset  = 0U;
            m_index.writeOffset = 0U;
            return writeIndex();
        }

        if (nextOffset >= fileSize && m_index.readSeg != m_index.writeSeg) {
            LittleFS.remove(segPath);
            m_index.readSeg    = static_cast<uint16_t>((m_index.readSeg + 1U) % m_index.numSegments);
            m_index.readOffset = 0U;
            return writeIndex();
        }

        m_index.readOffset = nextOffset;
        return writeIndex();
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
        const bool ok = resetAll(m_index.maxBytes, m_index.numSegments);
        Log::info("STORAGE", F("Buffer %s cleared"), m_basePath);
        return ok;
    }

    uint32_t getCount() const {
        return m_index.count;
    }

    bool isEmpty() const {
        return m_index.count == 0U;
    }

    bool isReady() const {
        return m_isReady;
    }

    uint32_t getMaxBytes() const {
        return m_index.maxBytes;
    }

private:
    struct RingIndex {
        uint32_t magic;
        uint32_t maxBytes;
        uint32_t readOffset;
        uint32_t writeOffset;
        uint32_t count;
        uint16_t readSeg;
        uint16_t writeSeg;
        uint16_t numSegments;
        uint16_t crc16;
    };

    static constexpr uint32_t INDEX_MAGIC    = 0x42554633U; // "BUF3"
    static constexpr uint32_t FRAME_OVERHEAD = sizeof(uint16_t) + sizeof(uint16_t);
    static constexpr uint16_t MAX_SEGMENTS   = 16U;

    static inline bool s_fsMounted = false;

    char m_basePath[40]         = "";
    char m_idxPath[48]          = "";
    RingIndex m_index           = {};
    uint32_t m_segMaxBytes      = 0U;
    uint32_t m_minFreeHeapBytes = 8192U;
    bool m_isReady              = false;

    static uint16_t chooseSegmentCount(uint32_t maxFileBytes) {
        if (maxFileBytes >= 65536U) {
            return 16U;
        }
        if (maxFileBytes >= 16384U) {
            return 8U;
        }
        return 4U;
    }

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

    void makeSegPath(uint16_t segId, char* outBuf, size_t outSize) const {
        snprintf(outBuf, outSize, "%.38s.%02u", m_basePath, static_cast<unsigned int>(segId));
    }

    static uint16_t computeIndexCrc(const RingIndex& idx) {
        RingIndex copy = idx;
        copy.crc16     = 0U;
        return Crc16::calculate(reinterpret_cast<const uint8_t*>(&copy), sizeof(copy));
    }

    bool writeIndex() {
        m_index.crc16 = computeIndexCrc(m_index);

        uint8_t raw[sizeof(RingIndex)];
        memcpy(raw, &m_index, sizeof(RingIndex));

        File file = LittleFS.open(m_idxPath, "w");
        if (!file) {
            Log::error("STORAGE", F("Failed to open %s for write"), m_idxPath);
            return false;
        }
        const size_t written = file.write(raw, sizeof(raw));
        file.flush();
        file.close();
        return (written == sizeof(raw));
    }

    bool loadAndValidateIndex(uint32_t expectedMaxBytes, uint16_t expectedNumSegs) {
        if (!LittleFS.exists(m_idxPath)) {
            return false;
        }

        File file = LittleFS.open(m_idxPath, "r");
        if (!file) {
            return false;
        }

        uint8_t raw[sizeof(RingIndex)];
        const size_t n = file.read(raw, sizeof(raw));
        file.close();
        if (n != sizeof(raw)) {
            return false;
        }

        RingIndex idx;
        memcpy(&idx, raw, sizeof(RingIndex));

        if (idx.magic != INDEX_MAGIC || idx.maxBytes != expectedMaxBytes || idx.numSegments != expectedNumSegs) {
            return false;
        }
        if (computeIndexCrc(idx) != idx.crc16) {
            return false;
        }
        if (idx.readSeg >= idx.numSegments || idx.writeSeg >= idx.numSegments) {
            return false;
        }
        if (idx.readOffset > m_segMaxBytes || idx.writeOffset > m_segMaxBytes) {
            return false;
        }

        m_index = idx;
        return true;
    }

    uint32_t countFramesInSegment(const char* segPath, uint32_t startOffset) const {
        File file = LittleFS.open(segPath, "r");
        if (!file) {
            return 0U;
        }
        const uint32_t fileSize = static_cast<uint32_t>(file.size());
        uint32_t pos            = startOffset;
        uint32_t frames         = 0U;

        while ((pos + FRAME_OVERHEAD) <= fileSize) {
            file.seek(pos, SeekSet);
            uint8_t lenRaw[sizeof(uint16_t)];
            if (file.read(lenRaw, sizeof(lenRaw)) != sizeof(lenRaw)) {
                break;
            }
            uint16_t len = 0U;
            memcpy(&len, lenRaw, sizeof(len));
            if (len == 0U || (pos + FRAME_OVERHEAD + static_cast<uint32_t>(len)) > fileSize) {
                break;
            }
            pos += FRAME_OVERHEAD + static_cast<uint32_t>(len);
            ++frames;
        }
        file.close();
        return frames;
    }

    void dropReadSegment() {
        char segPath[48];
        makeSegPath(m_index.readSeg, segPath, sizeof(segPath));

        const uint32_t dropped = countFramesInSegment(segPath, m_index.readOffset);
        LittleFS.remove(segPath);

        if (dropped >= m_index.count) {
            m_index.count = 0U;
        } else {
            m_index.count -= dropped;
        }

        m_index.readSeg    = static_cast<uint16_t>((m_index.readSeg + 1U) % m_index.numSegments);
        m_index.readOffset = 0U;
        writeIndex();
    }

    void advanceReadSegment(bool removeFile) {
        if (removeFile) {
            char segPath[48];
            makeSegPath(m_index.readSeg, segPath, sizeof(segPath));
            LittleFS.remove(segPath);
        }
        m_index.readSeg    = static_cast<uint16_t>((m_index.readSeg + 1U) % m_index.numSegments);
        m_index.readOffset = 0U;
        writeIndex();
    }

    bool rotateWriteSegment() {
        const uint16_t nextSeg = static_cast<uint16_t>((m_index.writeSeg + 1U) % m_index.numSegments);
        if (nextSeg == m_index.readSeg && m_index.count > 0U) {
            // Pelny bufor: drop-oldest calego najstarszego segmentu (~1/16 pojemnosci)
            dropReadSegment();
        }

        char nextPath[48];
        makeSegPath(nextSeg, nextPath, sizeof(nextPath));
        if (LittleFS.exists(nextPath)) {
            LittleFS.remove(nextPath);
        }

        m_index.writeSeg    = nextSeg;
        m_index.writeOffset = 0U;
        if (m_index.count == 0U) {
            m_index.readSeg    = nextSeg;
            m_index.readOffset = 0U;
        }
        return writeIndex();
    }

    bool resetAll(uint32_t maxFileBytes, uint16_t numSegs) {
        char segPath[48];
        for (uint16_t i = 0U; i < MAX_SEGMENTS; ++i) {
            makeSegPath(i, segPath, sizeof(segPath));
            if (LittleFS.exists(segPath)) {
                LittleFS.remove(segPath);
            }
        }

        m_index.magic       = INDEX_MAGIC;
        m_index.maxBytes    = maxFileBytes;
        m_index.readOffset  = 0U;
        m_index.writeOffset = 0U;
        m_index.count       = 0U;
        m_index.readSeg     = 0U;
        m_index.writeSeg    = 0U;
        m_index.numSegments = numSegs;
        return writeIndex();
    }
};
