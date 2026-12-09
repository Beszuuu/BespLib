#define LOG_LEVEL 3

#include <Arduino.h>
#include <besp-lib.h>

struct DemoConfig {
    uint32_t bootCount;
};

static constexpr uint16_t DEMO_MAGIC   = 0xBEEFU;
static constexpr uint16_t DEMO_VERSION = 1U;

static DemoConfig s_cfg = {0U};
static NonBlockingTimer s_heartbeatTimer(2000U);

void setup() {
    Platform::init();
    Logger::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);

    if (ConfigStore::init(512U)) {
        if (!ConfigStore::load(s_cfg, DEMO_MAGIC, DEMO_VERSION)) {
            s_cfg.bootCount = 0U;
        }
        ++s_cfg.bootCount;
        ConfigStore::save(s_cfg, DEMO_MAGIC, DEMO_VERSION);
    }

    s_heartbeatTimer.reset();
    LogInfo("DEMO", "Started (bootCount=%lu)", static_cast<unsigned long>(s_cfg.bootCount));
}

void loop() {
    Watchdog::feed();

    if (s_heartbeatTimer.isReady()) {
        LogInfo("DEMO", "Alive, free heap=%lu B", static_cast<unsigned long>(Platform::getFreeHeap()));
    }
}
