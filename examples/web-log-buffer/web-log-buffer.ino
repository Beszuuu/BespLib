// ============================================================================
// BespLib Example: Podglad logow na zywo przez WWW (LOG_WEB_BUFFER_LINES)
// Pokazuje, jak wlaczyc bufor kolowy logow w RAM i wystawic go na /api/logs.
// Kompiluje sie bez zmian na ESP8266 oraz ESP32.
// ============================================================================

#define LOG_LEVEL            3
#define LOG_WEB_BUFFER_LINES 24

#include <Arduino.h>
#include <BespLib.h>
#include <besp/net/wifi-manager.h>

#if defined(ESP32)
    #include <WebServer.h>
    using DemoWebServer = WebServer;
#else
    #include <ESP8266WebServer.h>
    using DemoWebServer = ESP8266WebServer;
#endif

static DemoWebServer Server(80);
static NonBlockingTimer heartbeatTimer(3000U);
static char logRespBuf[2048] = "";

static void handleApiLogs() {
    Log::copyBuffer(logRespBuf, sizeof(logRespBuf));
    Server.sendHeader(F("Cache-Control"), F("no-store"));
    Server.send(200, "text/plain; charset=utf-8", logRespBuf);
}

static void handleRoot() {
    static const char HTML[] PROGMEM =
        "<!doctype html><html><body style='background:#111;color:#eee;font-family:monospace;padding:16px'>"
        "<h3>BespLib Live Logs</h3><pre id='out'>Loading...</pre>"
        "<script>setInterval(()=>fetch('/api/logs').then(r=>r.text()).then(t=>out.textContent=t),1500);</script>"
        "</body></html>";
    Server.send_P(200, PSTR("text/html; charset=utf-8"), HTML);
}

void setup() {
    Platform::init();
    Log::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);

    WifiConfig wifiCfg;
    wifiCfg.mode   = WifiMode::AP;
    wifiCfg.apSsid = "BespLogs-AP";
    wifiCfg.apPass = "12345678";
    WifiManager::init(wifiCfg);

    Server.on("/", HTTP_GET, handleRoot);
    Server.on("/api/logs", HTTP_GET, handleApiLogs);
    Server.begin();

    heartbeatTimer.reset();
    Log::info("WEB", F("Open http://192.168.4.1/ or /api/logs"));
}

void loop() {
    Watchdog::feed();
    WifiManager::update();
    Server.handleClient();

    if (heartbeatTimer.isReady()) {
        Log::info("DEMO", F("Heartbeat: heap=%lu B, buffered=%u lines"), static_cast<unsigned long>(Platform::getFreeHeap()), static_cast<unsigned int>(Log::getBufferedLineCount()));
    }
}
