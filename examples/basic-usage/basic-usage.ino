#define LOG_LEVEL            3
#define LOG_WEB_BUFFER_LINES 16

#include <Arduino.h>
#include <BespLib.h>

struct DemoConfig {
    uint32_t bootCount;
};

static constexpr uint16_t DEMO_MAGIC   = 0xBEEFU;
static constexpr uint16_t DEMO_VERSION = 1U;

static DemoConfig s_cfg = {0U};
static NonBlockingTimer s_heartbeatTimer(2000U);

void setup() {
    Platform::init();
    Log::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);

    if (Eeprom::init(512U)) {
        if (!Eeprom::load(s_cfg, DEMO_MAGIC, DEMO_VERSION)) {
            s_cfg.bootCount = 0U;
        }
        ++s_cfg.bootCount;
        Eeprom::save(s_cfg, DEMO_MAGIC, DEMO_VERSION);
    }

    s_heartbeatTimer.reset();
    Log::info("DEMO", "Started (bootCount=%lu)", static_cast<unsigned long>(s_cfg.bootCount));
    Log::warn("Testowy log 1-argumentowy (domyslny tag APP)");
}

void loop() {
    Watchdog::feed();

    if (s_heartbeatTimer.isReady()) {
        Log::info("DEMO", "Alive, free heap=%lu B, bufferedLines=%u", static_cast<unsigned long>(Platform::getFreeHeap()), static_cast<unsigned int>(Log::getBufferedLineCount()));
    }
}
