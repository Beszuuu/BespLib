// ============================================================================
// BespLib Example: Warstwa 2 (besp/drivers/) w nieblokujacej petli PLC
// Pokazuje: Ds18b20Sensor, FlowmeterSensor, BatteryAdc, PirSensor.
// Kompiluje sie bez zmian na ESP8266 oraz ESP32.
// ============================================================================

#define LOG_LEVEL 3

#include <Arduino.h>
#include <BespLib.h>
#include <besp/drivers/ds18b20-sensor.h>
#include <besp/drivers/flowmeter-sensor.h>
#include <besp/drivers/battery-adc.h>
#include <besp/drivers/pir-sensor.h>

#if defined(ESP32)
    static constexpr uint8_t PIN_DS18B20   = 4U;
    static constexpr uint8_t PIN_FLOWMETER = 5U;
    static constexpr uint8_t PIN_BATTERY   = 34U;
    static constexpr uint8_t PIN_PIR       = 14U;
#else
    static constexpr uint8_t PIN_DS18B20   = 4U;  // D2
    static constexpr uint8_t PIN_FLOWMETER = 5U;  // D1
    static constexpr uint8_t PIN_BATTERY   = A0;  // A0
    static constexpr uint8_t PIN_PIR       = 12U; // D6
#endif

static Ds18b20Sensor s_tempBus;
static FlowmeterSensor s_flow;
static BatteryAdc s_battery;
static PirSensor s_pir;
static NonBlockingTimer s_reportTimer(2000U);

void setup() {
    // 1. Warstwa 1: System / HAL
    Platform::init();
    Log::init(115200U, LOG_LEVEL);
    Watchdog::init(8000U);

    // 2. Warstwa 2: Sterowniki czujnikow (wieloinstancyjne klasy)
    s_tempBus.init(PIN_DS18B20, 1000U, 12U, 4U);
    s_flow.init(PIN_FLOWMETER, 660.0f, 1000U);

    BatteryAdcConfig battCfg;
    battCfg.pin               = PIN_BATTERY;
    battCfg.dividerRatio      = 4.2f;
    battCfg.minVoltage        = 3.5f;
    battCfg.maxVoltage        = 4.2f;
    battCfg.adcRefVoltage     = 1.0f;
    battCfg.calibrationOffset = 0.0f;
    battCfg.readIntervalMs    = 2000U;
    battCfg.emaAlpha          = 0.25f;
    s_battery.init(battCfg);

    PirConfig pirCfg;
    pirCfg.pin         = PIN_PIR;
    pirCfg.activeLevel = HIGH;
    pirCfg.pinModeType = INPUT;
    pirCfg.debounceMs  = 50U;
    pirCfg.holdTimeMs  = 5000U;
    s_pir.init(pirCfg);

    s_reportTimer.reset();
    Log::info("APP", F("Sensors demo ready (arch=%s)"), Platform::getArchName());
}

void loop() {
    // 1. KRYTYCZNE
    Watchdog::feed();

    // 2. WYSOKI PRIORYTET: nieblokujace aktualizacje czujnikow
    s_tempBus.update();
    s_flow.update();
    s_battery.update();
    s_pir.update();

    if (s_pir.justTriggered()) {
        Log::info("PIR", F("Motion detected!"));
    }
    if (s_pir.justCleared()) {
        Log::info("PIR", F("Motion cleared"));
    }

    // 3. Raport okresowy
    if (s_reportTimer.isReady()) {
        Log::info("SENSORS", F("T0=%.2f C (n=%u) | Flow=%.2f L/min (tot=%.2f L) | Batt=%.2f V (%.0f%%) | PIR=%u"), static_cast<double>(s_tempBus.getTempC(0U)), static_cast<unsigned int>(s_tempBus.getCount()), static_cast<double>(s_flow.getFlowRateLpm()), static_cast<double>(s_flow.getTotalLiters()), static_cast<double>(s_battery.getVoltage()), static_cast<double>(s_battery.getPercent()), static_cast<unsigned int>(s_pir.isMotionDetected() ? 1U : 0U));

        if (s_battery.isLowBattery()) {
            Log::warn("BATTERY", F("Low battery voltage: %.2f V"), static_cast<double>(s_battery.getVoltage()));
        }
    }
}
