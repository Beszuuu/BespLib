#pragma once

#include <Arduino.h>
#include <stdint.h>

#include "../../log.h"
#include "../../non-blocking-timer.h"

struct BatteryAdcConfig {
    uint8_t pin             = 0U;
    float dividerRatio      = 4.2f;
    float minVoltage        = 3.5f;
    float maxVoltage        = 4.2f;
    float adcRefVoltage     = 1.0f;  // Uzywane na ESP8266 (ESP32 korzysta z analogReadMilliVolts)
    float calibrationOffset = 0.0f;
    uint32_t readIntervalMs = 2000U;
    float emaAlpha          = 1.0f;  // 1.0 = czysty odczyt bez filtra, np. 0.25 = wygladzanie EMA
};

// BespLib — Warstwa 2 (opt-in): Pomiar napiecia baterii ADC (ESP8266 10-bit / ESP32 mV + opcjonalne EMA)
class BatteryAdc {
public:
    bool init(const BatteryAdcConfig& cfg) {
        if (cfg.dividerRatio <= 0.0f || cfg.maxVoltage <= cfg.minVoltage) {
            Log::error("BATTERY", F("Invalid ADC battery config"));
            return false;
        }

        m_cfg = cfg;
        if (m_cfg.emaAlpha <= 0.0f || m_cfg.emaAlpha > 1.0f) {
            m_cfg.emaAlpha = 1.0f;
        }

        m_readTimer.setInterval((m_cfg.readIntervalMs > 0U) ? m_cfg.readIntervalMs : 2000U);
        m_readTimer.reset();
        m_hasReading = false;
        m_isReady    = true;

        readNow();
        Log::info("BATTERY", F("Initialized on pin=%u (V=%.2f V, pct=%.0f%%)"), static_cast<unsigned int>(m_cfg.pin), static_cast<double>(m_voltage), static_cast<double>(m_percent));
        return true;
    }

    void update() {
        if (!m_isReady) {
            return;
        }
        if (m_readTimer.isReady()) {
            readNow();
        }
    }

    float readNow() {
        if (!m_isReady) {
            return 0.0f;
        }

        const float rawVoltage = sampleRawVoltage();
        if (!m_hasReading || m_cfg.emaAlpha >= 1.0f) {
            m_voltage    = rawVoltage;
            m_hasReading = true;
        } else {
            m_voltage = (m_cfg.emaAlpha * rawVoltage) + ((1.0f - m_cfg.emaAlpha) * m_voltage);
        }

        m_percent = computePercent(m_voltage);
        return m_voltage;
    }

    float getVoltage() const {
        return m_voltage;
    }

    float getPercent() const {
        return m_percent;
    }

    bool isLowBattery() const {
        return m_isReady && m_hasReading && (m_voltage <= m_cfg.minVoltage);
    }

    bool isReady() const {
        return m_isReady;
    }

private:
    BatteryAdcConfig m_cfg{};
    NonBlockingTimer m_readTimer{2000U};
    float m_voltage  = 0.0f;
    float m_percent  = 0.0f;
    bool m_hasReading = false;
    bool m_isReady    = false;

    float sampleRawVoltage() const {
#if defined(ESP32)
        const float pinVoltage = static_cast<float>(analogReadMilliVolts(m_cfg.pin)) / 1000.0f;
#else
        const float pinVoltage = (static_cast<float>(analogRead(m_cfg.pin)) * m_cfg.adcRefVoltage) / 1024.0f;
#endif
        const float result = (pinVoltage * m_cfg.dividerRatio) + m_cfg.calibrationOffset;
        return (result > 0.0f) ? result : 0.0f;
    }

    float computePercent(float voltage) const {
        const float span = m_cfg.maxVoltage - m_cfg.minVoltage;
        if (span <= 0.0f) {
            return 0.0f;
        }
        float pct = ((voltage - m_cfg.minVoltage) / span) * 100.0f;
        if (pct < 0.0f) {
            pct = 0.0f;
        } else if (pct > 100.0f) {
            pct = 100.0f;
        }
        return pct;
    }
};
