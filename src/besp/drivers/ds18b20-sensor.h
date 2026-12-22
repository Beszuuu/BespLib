#pragma once

#include <Arduino.h>
#include <DallasTemperature.h>
#include <OneWire.h>
#include <math.h>
#include <stdint.h>

#include "../../log.h"
#include "../../non-blocking-timer.h"

// BespLib — Warstwa 2 (opt-in): Nieblokujacy sterownik czujnikow DS18B20 (1-Wire, zero alokacji na stercie)
class Ds18b20Sensor {
public:
    static constexpr uint8_t MAX_SENSORS     = 8U;
    static constexpr float INVALID_TEMP_C    = -127.0f;

    bool init(uint8_t pin, uint32_t readIntervalMs = 1000U, uint8_t resolutionBits = 12U, uint8_t maxSensors = MAX_SENSORS) {
        m_pin           = pin;
        m_isConverting  = false;
        m_hasNewReading = false;
        m_sensorCount   = 0U;

        const uint8_t clampedRes = (resolutionBits < 9U) ? 9U : ((resolutionBits > 12U) ? 12U : resolutionBits);
        const uint8_t clampedMax = (maxSensors == 0U || maxSensors > MAX_SENSORS) ? MAX_SENSORS : maxSensors;

        m_conversionWaitMs = conversionTimeForResolution(clampedRes) + 20U;
        m_readTimer.setInterval((readIntervalMs > 0U) ? readIntervalMs : 1000U);
        m_readTimer.triggerNow();

        for (uint8_t i = 0U; i < MAX_SENSORS; ++i) {
            m_tempsC[i] = INVALID_TEMP_C;
            m_valid[i]  = false;
        }

        m_oneWire.begin(m_pin);
        m_sensors.setOneWire(&m_oneWire);
        m_sensors.begin();
        m_sensors.setResolution(clampedRes);
        m_sensors.setWaitForConversion(false);

        const uint8_t detected = m_sensors.getDeviceCount();
        m_sensorCount          = (detected > clampedMax) ? clampedMax : detected;
        m_isReady              = (m_sensorCount > 0U);

        if (m_isReady) {
            Log::info("DS18B20", F("Initialized on pin=%u (found=%u, res=%u bit)"), static_cast<unsigned int>(m_pin), static_cast<unsigned int>(m_sensorCount), static_cast<unsigned int>(clampedRes));
        } else {
            Log::warn("DS18B20", F("No sensors found on pin=%u"), static_cast<unsigned int>(m_pin));
        }

        return m_isReady;
    }

    void update() {
        if (!m_isReady) {
            return;
        }

        if (!m_isConverting) {
            if (m_readTimer.isReady()) {
                m_sensors.requestTemperatures();
                m_conversionStartMs = millis();
                m_isConverting      = true;
            }
            return;
        }

        // Nieblokujace czekanie na katalogowy czas konwersji bez ciaglego odpytywania 1-Wire (ochrona przerwan)
        if ((millis() - m_conversionStartMs) < m_conversionWaitMs) {
            return;
        }

        bool anyUpdated = false;
        for (uint8_t i = 0U; i < m_sensorCount; ++i) {
            float temp = m_sensors.getTempCByIndex(i);
            if (!isTempInRange(temp)) {
                temp = m_sensors.getTempCByIndex(i);
            }

            if (isTempInRange(temp)) {
                m_tempsC[i] = temp;
                m_valid[i]  = true;
                anyUpdated  = true;
            }
        }

        m_isConverting = false;
        if (anyUpdated) {
            m_hasNewReading = true;
        }
    }

    float getTempC(uint8_t index = 0U) const {
        if (index >= m_sensorCount || !m_valid[index]) {
            return INVALID_TEMP_C;
        }
        return m_tempsC[index];
    }

    bool isValid(uint8_t index = 0U) const {
        return (index < m_sensorCount) && m_valid[index];
    }

    uint8_t getCount() const {
        return m_sensorCount;
    }

    bool hasNewReading() {
        const bool flag = m_hasNewReading;
        m_hasNewReading = false;
        return flag;
    }

    bool isReady() const {
        return m_isReady;
    }

private:
    OneWire m_oneWire{};
    DallasTemperature m_sensors{};
    NonBlockingTimer m_readTimer{1000U};
    uint8_t m_pin                    = 0U;
    uint8_t m_sensorCount            = 0U;
    uint32_t m_conversionStartMs     = 0U;
    uint32_t m_conversionWaitMs      = 770U;
    bool m_isReady                   = false;
    bool m_isConverting              = false;
    bool m_hasNewReading             = false;
    float m_tempsC[MAX_SENSORS]      = {};
    bool m_valid[MAX_SENSORS]        = {};

    static uint32_t conversionTimeForResolution(uint8_t bits) {
        switch (bits) {
            case 9U:
                return 100U;
            case 10U:
                return 200U;
            case 11U:
                return 400U;
            default:
                return 750U;
        }
    }

    static bool isTempInRange(float temp) {
        return isfinite(temp) && temp != DEVICE_DISCONNECTED_C && temp > -55.0f && temp < 125.0f;
    }
};
