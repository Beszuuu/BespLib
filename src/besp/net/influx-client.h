#pragma once

#include <Arduino.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP32)
    #include <HTTPClient.h>
    #include <WiFi.h>
    #include <errno.h>
#elif defined(ESP8266)
    #include <ESP8266HTTPClient.h>
#endif

#include "../../log.h"
#include "../../non-blocking-timer.h"
#include "../../watchdog.h"

struct InfluxTag {
    char name[32];
    char value[32];
};

struct InfluxConfig {
    bool enabled             = false;
    const char* url          = nullptr; // http:// lub https:// (auto-wykrywanie)
    const char* org          = nullptr;
    const char* bucket       = nullptr;
    const char* token        = nullptr;
    const char* measurement  = nullptr;
    const InfluxTag* tags    = nullptr; // opcjonalna tablica tagow (0..4)
    uint8_t tagCount         = 0U;
    uint32_t timeoutMs       = 3000U;
    uint32_t retryIntervalMs = 10000U;
};

// BespLib — Warstwa 3 (opt-in): Lekki klient InfluxDB v2 (HTTP/HTTPS, Line Protocol, Flux)
class InfluxClient {
public:
    static constexpr uint8_t MAX_TAGS = 4U;

    static bool init(const InfluxConfig& cfg) {
        s_isReady = true;
        configure(cfg);
        Log::info("INFLUX", F("Initialized (enabled=%u, https=%u, timeout=%lu ms, retry=%lu ms)"), static_cast<unsigned int>(s_enabled ? 1U : 0U), static_cast<unsigned int>(s_isHttps ? 1U : 0U), static_cast<unsigned long>(s_timeoutMs), static_cast<unsigned long>(s_retryTimer.getInterval()));
        return true;
    }

    static bool configure(const InfluxConfig& cfg) {
        char prevUrl[sizeof(s_url)];
        copyStr(prevUrl, sizeof(prevUrl), s_url);

        s_enabled     = cfg.enabled;
        s_timeoutMs   = (cfg.timeoutMs > 0U) ? cfg.timeoutMs : 3000U;
        s_inRetryWait = false;
        s_retryTimer.setInterval((cfg.retryIntervalMs > 0U) ? cfg.retryIntervalMs : 10000U);
        s_retryTimer.reset();

        copyStr(s_url, sizeof(s_url), cfg.url);
        copyStr(s_org, sizeof(s_org), cfg.org);
        copyStr(s_bucket, sizeof(s_bucket), cfg.bucket);
        copyStr(s_token, sizeof(s_token), cfg.token);
        copyStr(s_measurement, sizeof(s_measurement), cfg.measurement);

        s_tagCount = 0U;
        if (cfg.tags != nullptr && cfg.tagCount > 0U) {
            const uint8_t limit = (cfg.tagCount < MAX_TAGS) ? cfg.tagCount : MAX_TAGS;
            for (uint8_t i = 0U; i < limit; ++i) {
                if (cfg.tags[i].name[0] != '\0' && cfg.tags[i].value[0] != '\0') {
                    copyStr(s_tags[s_tagCount].name, sizeof(s_tags[s_tagCount].name), cfg.tags[i].name);
                    copyStr(s_tags[s_tagCount].value, sizeof(s_tags[s_tagCount].value), cfg.tags[i].value);
                    ++s_tagCount;
                }
            }
        }

        if (!s_enabled || strcmp(prevUrl, s_url) != 0) {
            disconnect();
        }

        rebuildEndpointsAndAuth();
        return true;
    }

    // Zamyka utrzymywane gniazdo HTTP/TLS Keep-Alive (np. przed OTA lub po utracie WiFi)
    static void disconnect() {
#if defined(ESP32)
        if (s_esp32Http.connected() || s_esp32SecureClient.connected() || s_esp32PlainClient.connected()) {
            s_esp32Http.setReuse(false);
            s_esp32Http.end();
            s_esp32SecureClient.stop();
            s_esp32PlainClient.stop();
        }
#endif
    }

    static bool isReady() {
        return (s_isReady && s_enabled && s_writeUrl[0] != '\0' && s_measurement[0] != '\0');
    }

    static bool isEnabled() {
        return s_enabled;
    }

    static bool isHttps() {
        return s_isHttps;
    }

    static bool isInRetryWait() {
        return s_inRetryWait && !s_retryTimer.hasElapsed();
    }

    // Formatuje i wysyla pojedynczy punkt pomiarowy w Line Protocol (timestampMs=0 -> czas serwera)
    static bool writeFields(const char* fields, uint64_t timestampMs = 0ULL) {
        if (!isReady() || fields == nullptr || fields[0] == '\0') {
            return false;
        }

        if (s_inRetryWait && !s_retryTimer.hasElapsed()) {
            return false;
        }

        const size_t payloadLen = buildLineProtocol(fields, timestampMs);
        if (payloadLen == 0U) {
            Log::error("INFLUX", F("Failed to format Line Protocol payload"));
            return false;
        }

        return writeLine(s_payloadBuf, payloadLen);
    }

    // Wysyla gotowa linie Line Protocol (np. z RingStorage)
    static bool writeLine(const char* lineProtocol, size_t len) {
        if (!s_isReady || !s_enabled || s_writeUrl[0] == '\0' || lineProtocol == nullptr || len == 0U) {
            return false;
        }

        if (s_inRetryWait && !s_retryTimer.hasElapsed()) {
            return false;
        }

        int32_t httpCode = 0;
#if defined(ESP32)
        WiFiClient& client = s_isHttps ? static_cast<WiFiClient&>(s_esp32SecureClient) : s_esp32PlainClient;
        if (s_isHttps) {
            configureSecureClient(s_esp32SecureClient);
        } else {
            configureClientTimeout(s_esp32PlainClient);
        }

        const bool wasConnected = s_esp32Http.connected();
        const uint32_t t0       = millis();
        httpCode                = postWriteRequest(s_esp32Http, client, lineProtocol, len, true);
        if (httpCode < 0 && wasConnected && (millis() - t0) < 2500U) {
            // Szybki blad wygaslego gniazda Keep-Alive (FIN/RST) — czyste odnowienie i jednorazowy retry;
            // przy dlugim timeoutcie (>2.5 s) nie blokujemy Core 0 drugim wiszeniem
            Watchdog::feed();
            disconnect();
            if (s_isHttps) {
                configureSecureClient(s_esp32SecureClient);
            } else {
                configureClientTimeout(s_esp32PlainClient);
            }
            httpCode = postWriteRequest(s_esp32Http, client, lineProtocol, len, true);
        }
        if (httpCode < 0) {
            const uint32_t elapsedMs = millis() - t0;
            const int errNo          = errno;
            if (s_isHttps) {
                char sslErr[64]   = "";
                const int sslCode = s_esp32SecureClient.lastError(sslErr, sizeof(sslErr));
                Log::warn("INFLUX", "TLS write error: ssl=%d (%s), dt=%lu ms, errno=%d, rssi=%ld dBm, heap=%lu B, maxBlk=%lu B", sslCode, sslErr, static_cast<unsigned long>(elapsedMs), errNo, static_cast<long>(WiFi.RSSI()), static_cast<unsigned long>(ESP.getFreeHeap()), static_cast<unsigned long>(ESP.getMaxAllocHeap()));
            }
            disconnect();
        }
#else
        if (s_isHttps) {
            WiFiClientSecure secureClient;
            HTTPClient http;
            configureSecureClient(secureClient);
            httpCode = postWriteRequest(http, secureClient, lineProtocol, len, false);
        } else {
            WiFiClient plainClient;
            HTTPClient http;
            configureClientTimeout(plainClient);
            httpCode = postWriteRequest(http, plainClient, lineProtocol, len, false);
        }
#endif

        if (httpCode == 204) {
            s_inRetryWait = false;
            return true;
        }

        s_inRetryWait = true;
        s_retryTimer.reset();
        Log::warn("INFLUX", F("Write failed, HTTP=%ld (retry in %lu ms)"), static_cast<long>(httpCode), static_cast<unsigned long>(s_retryTimer.getInterval()));
        return false;
    }

    // Wykonuje zapytanie Flux (POST /api/v2/query) i zapisuje odpowiedz CSV bez alokacji String
    static bool queryFlux(const char* fluxQuery, char* outCsvBuf, size_t outBufSize) {
        if (!s_isReady || !s_enabled || s_queryUrl[0] == '\0' || fluxQuery == nullptr || fluxQuery[0] == '\0' || outCsvBuf == nullptr || outBufSize < 2U) {
            return false;
        }

        outCsvBuf[0]     = '\0';
        int32_t httpCode = 0;
        bool ok          = false;

#if defined(ESP32)
        WiFiClient& client = s_isHttps ? static_cast<WiFiClient&>(s_esp32SecureClient) : s_esp32PlainClient;
        if (s_isHttps) {
            configureSecureClient(s_esp32SecureClient);
        } else {
            configureClientTimeout(s_esp32PlainClient);
        }

        const bool wasConnected = s_esp32Http.connected();
        const uint32_t t0       = millis();
        ok                      = postFluxRequest(s_esp32Http, client, fluxQuery, outCsvBuf, outBufSize, httpCode, true);
        if (!ok && httpCode < 0 && wasConnected && (millis() - t0) < 2500U) {
            Watchdog::feed();
            disconnect();
            if (s_isHttps) {
                configureSecureClient(s_esp32SecureClient);
            } else {
                configureClientTimeout(s_esp32PlainClient);
            }
            ok = postFluxRequest(s_esp32Http, client, fluxQuery, outCsvBuf, outBufSize, httpCode, true);
        }
        if (!ok && httpCode < 0) {
            const uint32_t elapsedMs = millis() - t0;
            const int errNo          = errno;
            if (s_isHttps) {
                char sslErr[64]   = "";
                const int sslCode = s_esp32SecureClient.lastError(sslErr, sizeof(sslErr));
                Log::warn("INFLUX", "TLS flux error: ssl=%d (%s), dt=%lu ms, errno=%d, heap=%lu B, maxBlk=%lu B", sslCode, sslErr, static_cast<unsigned long>(elapsedMs), errNo, static_cast<unsigned long>(ESP.getFreeHeap()), static_cast<unsigned long>(ESP.getMaxAllocHeap()));
            }
            disconnect();
        }
#else
        if (s_isHttps) {
            WiFiClientSecure secureClient;
            HTTPClient http;
            configureSecureClient(secureClient);
            ok = postFluxRequest(http, secureClient, fluxQuery, outCsvBuf, outBufSize, httpCode, false);
        } else {
            WiFiClient plainClient;
            HTTPClient http;
            configureClientTimeout(plainClient);
            ok = postFluxRequest(http, plainClient, fluxQuery, outCsvBuf, outBufSize, httpCode, false);
        }
#endif

        if (!ok) {
            Log::warn("INFLUX", F("Flux query failed, HTTP=%ld"), static_cast<long>(httpCode));
        }

        return ok;
    }

    // Wyciaga ostatnia wartosc kolumny _value dla zadanego _field z odpowiedzi CSV InfluxDB v2
    static bool parseFluxValue(const char* csvBuf, const char* fieldName, char* outVal, size_t outValSize) {
        if (csvBuf == nullptr || fieldName == nullptr || fieldName[0] == '\0' || outVal == nullptr || outValSize < 2U) {
            return false;
        }

        outVal[0]        = '\0';
        int16_t fieldCol = -1;
        int16_t valueCol = -1;
        bool found       = false;

        const char* p = csvBuf;
        while (*p != '\0') {
            const char* lineStart = p;
            while (*p != '\0' && *p != '\n') {
                ++p;
            }
            size_t lineLen = static_cast<size_t>(p - lineStart);
            if (*p == '\n') {
                ++p;
            }
            while (lineLen > 0U && (lineStart[lineLen - 1U] == '\r' || lineStart[lineLen - 1U] == ' ')) {
                --lineLen;
            }

            if (lineLen == 0U || lineStart[0] == '#') {
                continue;
            }

            // Pierwszy wiersz niebedacy komentarzem to naglowek kolumn CSV
            if (fieldCol < 0 || valueCol < 0) {
                fieldCol = findCsvColumnIndex(lineStart, lineLen, "_field");
                valueCol = findCsvColumnIndex(lineStart, lineLen, "_value");
                continue;
            }

            char colField[48];
            if (extractCsvColumn(lineStart, lineLen, fieldCol, colField, sizeof(colField)) && strcmp(colField, fieldName) == 0) {
                if (extractCsvColumn(lineStart, lineLen, valueCol, outVal, outValSize)) {
                    found = true;
                }
            }
        }

        return found;
    }

private:
    static inline bool s_isReady             = false;
    static inline bool s_enabled             = false;
    static inline bool s_isHttps             = false;
    static inline bool s_inRetryWait         = false;
    static inline uint32_t s_timeoutMs       = 3000U;
    static inline uint8_t s_tagCount         = 0U;
    static inline InfluxTag s_tags[MAX_TAGS] = {};
    static inline char s_url[128]            = "";
    static inline char s_org[32]             = "";
    static inline char s_bucket[32]          = "";
    static inline char s_token[128]          = "";
    static inline char s_measurement[32]     = "";
    static inline char s_writeUrl[256]       = "";
    static inline char s_queryUrl[224]       = "";
    static inline char s_authHeader[160]     = "";
    static inline char s_payloadBuf[384]     = "";
    static inline NonBlockingTimer s_retryTimer{10000U};
#if defined(ESP32)
    static inline WiFiClientSecure s_esp32SecureClient{};
    static inline WiFiClient s_esp32PlainClient{};
    static inline HTTPClient s_esp32Http{};
#endif

    class FixedBufferStream : public Stream {
    public:
        FixedBufferStream(char* buf, size_t cap) : m_buf(buf), m_cap(cap), m_pos(0U) {
            if (m_buf != nullptr && m_cap > 0U) {
                m_buf[0] = '\0';
            }
        }

        size_t write(uint8_t b) override {
            return write(&b, 1U);
        }

        size_t write(const uint8_t* data, size_t size) override {
            Watchdog::feed();
            if (data == nullptr || size == 0U || m_buf == nullptr || m_cap <= 1U) {
                return size;
            }
            const size_t avail = (m_pos < (m_cap - 1U)) ? (m_cap - 1U - m_pos) : 0U;
            const size_t copyN = (size < avail) ? size : avail;
            if (copyN > 0U) {
                memcpy(m_buf + m_pos, data, copyN);
                m_pos += copyN;
                m_buf[m_pos] = '\0';
            }
            return size;
        }

        int availableForWrite() override {
            return static_cast<int>(m_cap);
        }

        int available() override {
            return 0;
        }

        int read() override {
            return -1;
        }

        int peek() override {
            return -1;
        }

        void flush() override {
        }

    private:
        char* m_buf;
        size_t m_cap;
        size_t m_pos;
    };

    static void configureClientTimeout(WiFiClient& client) {
#if defined(ESP32) && (!defined(ESP_IDF_VERSION_MAJOR) || (ESP_IDF_VERSION_MAJOR < 5))
        uint32_t timeoutSec = (s_timeoutMs + 999U) / 1000U;
        client.setTimeout((timeoutSec > 0U) ? timeoutSec : 1U);
#else
        client.setTimeout(s_timeoutMs);
#endif
    }

    static void configureSecureClient(WiFiClientSecure& client) {
        client.setInsecure();
#if defined(ESP32)
        // Minimum 12 s na jednorazowy handshake TLS (slabe WiFi + BLE); kolejne wysylki ida przez Keep-Alive (~150 ms)
        uint32_t handshakeSec = (s_timeoutMs + 999U) / 1000U;
        if (handshakeSec < 12U) {
            handshakeSec = 12U;
        }
        client.setHandshakeTimeout(handshakeSec);
#endif
        configureClientTimeout(client);
    }

    static size_t buildFluxJsonBody(const char* fluxQuery, char* dst, size_t dstSize) {
        static constexpr char PREFIX[] = "{\"type\":\"flux\",\"query\":\"";
        static constexpr char SUFFIX[] = "\",\"dialect\":{\"annotations\":[\"datatype\"],\"dateTimeFormat\":\"RFC3339\",\"header\":true,\"delimiter\":\",\",\"commentPrefix\":\"#\"}}";
        const size_t prefixLen         = sizeof(PREFIX) - 1U;
        const size_t suffixLen         = sizeof(SUFFIX) - 1U;

        if (dst == nullptr || dstSize <= (prefixLen + suffixLen + 2U)) {
            return 0U;
        }

        memcpy(dst, PREFIX, prefixLen);
        size_t pos = prefixLen;

        for (const char* p = fluxQuery; *p != '\0'; ++p) {
            const char c = *p;
            if (c == '"' || c == '\\') {
                if ((pos + 2U + suffixLen) >= dstSize) {
                    return 0U;
                }
                dst[pos++] = '\\';
                dst[pos++] = c;
            } else if (c == '\n' || c == '\r' || c == '\t') {
                if ((pos + 2U + suffixLen) >= dstSize) {
                    return 0U;
                }
                dst[pos++] = '\\';
                dst[pos++] = (c == '\n') ? 'n' : ((c == '\r') ? 'r' : 't');
            } else {
                if ((pos + 1U + suffixLen) >= dstSize) {
                    return 0U;
                }
                dst[pos++] = c;
            }
        }

        memcpy(dst + pos, SUFFIX, suffixLen);
        pos += suffixLen;
        dst[pos] = '\0';
        return pos;
    }

    static void logHttpErrorBody(HTTPClient& http, int32_t httpCode) {
        if (httpCode < 400) {
            return;
        }
        char errBody[128] = "";
        FixedBufferStream errSink(errBody, sizeof(errBody));
        http.writeToStream(&errSink);
        if (errBody[0] != '\0') {
            Log::warn("INFLUX", F("HTTP %ld response: %s"), static_cast<long>(httpCode), errBody);
        }
    }

    static int32_t postWriteRequest(HTTPClient& http, WiFiClient& client, const char* lineProtocol, size_t len, bool keepAlive) {
        http.setTimeout(static_cast<uint16_t>(s_timeoutMs));
#if defined(ESP32)
        http.setConnectTimeout(static_cast<int32_t>(s_timeoutMs));
#endif
        http.setReuse(keepAlive);
        http.setUserAgent(F("influxdb-client-arduino/3.13.2"));

        if (!http.begin(client, String(s_writeUrl))) {
            return -1;
        }

        http.addHeader(F("Authorization"), s_authHeader);
        http.addHeader(F("Content-Type"), F("text/plain"));

        const int32_t httpCode = static_cast<int32_t>(http.POST(const_cast<uint8_t*>(reinterpret_cast<const uint8_t*>(lineProtocol)), len));
        if (httpCode >= 400) {
            logHttpErrorBody(http, httpCode);
        }
        http.end();
        return httpCode;
    }

    static bool postFluxRequest(HTTPClient& http, WiFiClient& client, const char* fluxQuery, char* outCsvBuf, size_t outBufSize, int32_t& outHttpCode, bool keepAlive) {
        // Format JSON + dialect (100% zgodny z InfluxDBClient, bez alokacji String — wykorzystuje outCsvBuf przed odbiorem)
        const size_t jsonLen = buildFluxJsonBody(fluxQuery, outCsvBuf, outBufSize);
        if (jsonLen == 0U) {
            outHttpCode = -1;
            return false;
        }

        http.setTimeout(static_cast<uint16_t>(s_timeoutMs));
#if defined(ESP32)
        http.setConnectTimeout(static_cast<int32_t>(s_timeoutMs));
#endif
        http.setReuse(keepAlive);
        http.setUserAgent(F("influxdb-client-arduino/3.13.2"));

        if (!http.begin(client, String(s_queryUrl))) {
            outCsvBuf[0] = '\0';
            outHttpCode  = -1;
            return false;
        }

        http.addHeader(F("Authorization"), s_authHeader);
        http.addHeader(F("Content-Type"), F("application/json"));
        http.addHeader(F("Accept"), F("application/csv"));

        outHttpCode = static_cast<int32_t>(http.POST(reinterpret_cast<uint8_t*>(outCsvBuf), jsonLen));
        if (outHttpCode != 200) {
            if (outHttpCode >= 400) {
                logHttpErrorBody(http, outHttpCode);
            }
            outCsvBuf[0] = '\0';
            http.end();
            return false;
        }

        // writeToStream dekoduje Transfer-Encoding: chunked bez alokacji String; pusty HTTP 200 = brak wynikow (OK)
        FixedBufferStream sink(outCsvBuf, outBufSize);
        const int streamRes = http.writeToStream(&sink);
        http.end();
        return (streamRes >= 0);
    }

    static void rebuildEndpointsAndAuth() {
        s_writeUrl[0]   = '\0';
        s_queryUrl[0]   = '\0';
        s_authHeader[0] = '\0';
        s_isHttps       = (strncmp(s_url, "https://", 8U) == 0);

        if (s_url[0] == '\0') {
            return;
        }

        const size_t urlLen = strlen(s_url);
        const char* sep     = (urlLen > 0U && s_url[urlLen - 1U] == '/') ? "" : "/";

        snprintf(s_writeUrl, sizeof(s_writeUrl), "%s%sapi/v2/write?org=%s&bucket=%s&precision=ms", s_url, sep, s_org, s_bucket);
        snprintf(s_queryUrl, sizeof(s_queryUrl), "%s%sapi/v2/query?org=%s", s_url, sep, s_org);
        snprintf(s_authHeader, sizeof(s_authHeader), "Token %s", s_token);
    }

    static size_t formatUint64(uint64_t val, char* outBuf, size_t outSize) {
        if (outSize < 2U) {
            return 0U;
        }
        char tmp[24];
        size_t len = 0U;
        do {
            tmp[len++] = static_cast<char>('0' + (val % 10ULL));
            val /= 10ULL;
        } while (val > 0ULL && len < sizeof(tmp));

        if (len >= outSize) {
            return 0U;
        }
        for (size_t i = 0U; i < len; ++i) {
            outBuf[i] = tmp[len - 1U - i];
        }
        outBuf[len] = '\0';
        return len;
    }

    static size_t buildLineProtocol(const char* fields, uint64_t timestampMs) {
        int written = snprintf(s_payloadBuf, sizeof(s_payloadBuf), "%s", s_measurement);
        if (written <= 0 || static_cast<size_t>(written) >= sizeof(s_payloadBuf)) {
            return 0U;
        }
        size_t pos = static_cast<size_t>(written);

        for (uint8_t i = 0U; i < s_tagCount; ++i) {
            written = snprintf(s_payloadBuf + pos, sizeof(s_payloadBuf) - pos, ",%s=%s", s_tags[i].name, s_tags[i].value);
            if (written <= 0 || (pos + static_cast<size_t>(written)) >= sizeof(s_payloadBuf)) {
                return 0U;
            }
            pos += static_cast<size_t>(written);
        }

        if (timestampMs > 0ULL) {
            char tsBuf[24];
            if (formatUint64(timestampMs, tsBuf, sizeof(tsBuf)) == 0U) {
                return 0U;
            }
            written = snprintf(s_payloadBuf + pos, sizeof(s_payloadBuf) - pos, " %s %s", fields, tsBuf);
        } else {
            written = snprintf(s_payloadBuf + pos, sizeof(s_payloadBuf) - pos, " %s", fields);
        }

        if (written <= 0 || (pos + static_cast<size_t>(written)) >= sizeof(s_payloadBuf)) {
            return 0U;
        }

        return pos + static_cast<size_t>(written);
    }

    static int16_t findCsvColumnIndex(const char* line, size_t lineLen, const char* colName) {
        const size_t nameLen = strlen(colName);
        int16_t col          = 0;
        size_t start         = 0U;

        for (size_t i = 0U; i <= lineLen; ++i) {
            if (i == lineLen || line[i] == ',') {
                const size_t cellLen = i - start;
                if (cellLen == nameLen && strncmp(line + start, colName, nameLen) == 0) {
                    return col;
                }
                ++col;
                start = i + 1U;
            }
        }
        return -1;
    }

    static bool extractCsvColumn(const char* line, size_t lineLen, int16_t targetCol, char* outBuf, size_t outBufSize) {
        if (targetCol < 0 || outBuf == nullptr || outBufSize < 2U) {
            return false;
        }

        int16_t col  = 0;
        size_t start = 0U;
        for (size_t i = 0U; i <= lineLen; ++i) {
            if (i == lineLen || line[i] == ',') {
                if (col == targetCol) {
                    size_t cellLen = i - start;
                    if (cellLen >= outBufSize) {
                        cellLen = outBufSize - 1U;
                    }
                    memcpy(outBuf, line + start, cellLen);
                    outBuf[cellLen] = '\0';
                    return true;
                }
                ++col;
                start = i + 1U;
            }
        }
        return false;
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
};
