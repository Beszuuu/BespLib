// ============================================================================
// BespLib Example: WiFi (AP/STA/MIXED) + OTA + InfluxDB (HTTP/HTTPS + Flux)
//                  + TimeSync (NTP) + RingStorage (kolejka offline w LittleFS)
// Kompiluje sie bez zmian na ESP8266 oraz ESP32.
// ============================================================================

#define LOG_LEVEL 3

#include <Arduino.h>
#include <BespLib.h>
#include <besp/storage/ring-storage.h>
#include <besp/storage/time-sync.h>
#include <besp/net/wifi-manager.h>
#include <besp/net/ota-manager.h>
#include <besp/net/influx-client.h>

// Dane testowe (w prawdziwym projekcie trzymaj je w config.h + secrets.h!)
static constexpr char WIFI_SSID[]          = "TWOJA_SIEC_WIFI";
static constexpr char WIFI_PASS[]          = "TWOJE_HASLO_WIFI";
static constexpr char AP_SSID[]            = "BespDemo-AP";
static constexpr char AP_PASS[]            = "12345678";
static constexpr char OTA_HOST[]           = "besp-demo";
static constexpr char OTA_PASS[]           = "ota123";
static constexpr char INFLUX_URL[]         = "https://influxdb.example.com";
static constexpr char INFLUX_ORG[]         = "my-org";
static constexpr char INFLUX_BUCKET[]      = "my-bucket";
static constexpr char INFLUX_TOKEN[]       = "my-token";
static constexpr char INFLUX_MEASUREMENT[] = "demo_metrics";

static RingStorage s_offlineBuf;
static NonBlockingTimer s_sampleTimer(5000U);
static NonBlockingTimer s_fluxTimer(30000U);

static char s_lineBuf[192]        = "";
static char s_offlineLineBuf[256] = "";
static char s_csvBuf[512]         = "";
static uint8_t s_peekBuf[256]     = {};

static void onOtaBeforeStart() {
    Log::warn("APP", F("OTA starting — pausing background tasks"));
}

static void onOtaAfterEnd() {
    Log::info("APP", F("OTA finished callback"));
}

// Krok 1 (cykl PLC): wyslij 1 rekord z kolejki offline, jesli WiFi jest gotowe
static void drainOfflineBufferStep() {
    if (!WifiManager::isConnected() || !InfluxClient::isReady() || s_offlineBuf.isEmpty()) {
        return;
    }

    uint16_t len = 0U;
    if (!s_offlineBuf.peek(s_peekBuf, sizeof(s_peekBuf) - 1U, len)) {
        return;
    }
    s_peekBuf[len] = '\0';

    if (InfluxClient::writeLine(reinterpret_cast<const char*>(s_peekBuf), len)) {
        s_offlineBuf.pop();
        Log::info("APP", F("Flushed 1 offline record (remaining=%lu)"), static_cast<unsigned long>(s_offlineBuf.getCount()));
    }
}

void setup() {
    // 1. Warstwa 1: System / HAL
    Platform::init();
    Log::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);
    TimeSync::init();
    s_offlineBuf.init("/offline.bin", 32768U, true);

    // 2. Warstwa 3: Siec (konfiguracja przez struktury *Config)
    WifiConfig wifiCfg;
    wifiCfg.mode              = WifiMode::MIXED; // AP / STA / MIXED
    wifiCfg.staSsid           = WIFI_SSID;
    wifiCfg.staPass           = WIFI_PASS;
    wifiCfg.apSsid            = AP_SSID;
    wifiCfg.apPass            = AP_PASS;
    wifiCfg.fallbackApAfterMs = 30000U;
    WifiManager::init(wifiCfg);

    OtaConfig otaCfg;
    otaCfg.hostname      = OTA_HOST;
    otaCfg.password      = OTA_PASS;
    otaCfg.onBeforeStart = onOtaBeforeStart;
    otaCfg.onAfterEnd    = onOtaAfterEnd;
    OtaManager::init(otaCfg);

    static const InfluxTag tags[1] = {{"device", "besp-demo"}};
    InfluxConfig influxCfg;
    influxCfg.enabled         = false; // ustaw true po wpisaniu prawdziwego serwera
    influxCfg.url             = INFLUX_URL;
    influxCfg.org             = INFLUX_ORG;
    influxCfg.bucket          = INFLUX_BUCKET;
    influxCfg.token           = INFLUX_TOKEN;
    influxCfg.measurement     = INFLUX_MEASUREMENT;
    influxCfg.tags            = tags;
    influxCfg.tagCount        = 1U;
    influxCfg.timeoutMs       = 3000U;
    influxCfg.retryIntervalMs = 10000U;
    InfluxClient::init(influxCfg);

    s_sampleTimer.reset();
    s_fluxTimer.reset();
    Log::info("APP", F("Setup complete (arch=%s)"), Platform::getArchName());
}

void loop() {
    // 1. KRYTYCZNE
    Watchdog::feed();
    OtaManager::update();
    if (OtaManager::isActive()) {
        return;
    }

    // 2. WYSOKI PRIORYTET: zbieranie probki i zapis offline, gdy brak sieci
    if (s_sampleTimer.isReady()) {
        const uint64_t tsMs = TimeSync::isSynced() ? (static_cast<uint64_t>(TimeSync::nowEpoch()) * 1000ULL) : 0ULL;
        const int written   = snprintf(s_lineBuf, sizeof(s_lineBuf), "free_heap=%luu,rssi=%ldi", static_cast<unsigned long>(Platform::getFreeHeap()), static_cast<long>(WifiManager::getRssi()));

        if (written > 0 && InfluxClient::isReady()) {
            bool sent = WifiManager::isConnected() && InfluxClient::writeFields(s_lineBuf, tsMs);
            if (!sent) {
                const int n = snprintf(s_offlineLineBuf, sizeof(s_offlineLineBuf), "%s,device=besp-demo %s", INFLUX_MEASUREMENT, s_lineBuf);
                if (n > 0 && static_cast<size_t>(n) < sizeof(s_offlineLineBuf)) {
                    s_offlineBuf.push(reinterpret_cast<const uint8_t*>(s_offlineLineBuf), static_cast<uint16_t>(n));
                }
            }
        }
    }

    // 3. NISKI PRIORYTET: siec, krokowe oproznianie bufora i opcjonalne zapytanie Flux
    WifiManager::update();
    drainOfflineBufferStep();

    if (s_fluxTimer.isReady() && WifiManager::isConnected() && InfluxClient::isReady()) {
        static constexpr char FLUX_QUERY[] = "from(bucket:\"my-bucket\") |> range(start:-5m) |> filter(fn:(r) => r._measurement == \"commands\") |> last()";
        if (InfluxClient::queryFlux(FLUX_QUERY, s_csvBuf, sizeof(s_csvBuf))) {
            char cmdVal[32];
            if (InfluxClient::parseFluxValue(s_csvBuf, "reset_system", cmdVal, sizeof(cmdVal))) {
                Log::info("APP", F("Flux command reset_system=%s"), cmdVal);
            }
        }
    }
}
