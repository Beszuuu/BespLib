#pragma once

#include <Arduino.h>
#include <stdint.h>

#include "../../log.h"

struct PirConfig {
    uint8_t pin         = 0U;
    uint8_t activeLevel = HIGH;
    uint8_t pinModeType = INPUT;
    uint32_t debounceMs = 50U;
    uint32_t holdTimeMs = 0U;
};

// BespLib — Warstwa 2 (opt-in): Czujnik ruchu PIR z nieblokujacym debounce i czasem podtrzymania
class PirSensor {
public:
    bool init(const PirConfig& cfg) {
        m_cfg            = cfg;
        m_motionActive   = false;
        m_triggeredFlag  = false;
        m_clearedFlag    = false;
        m_lastMotionMs   = 0U;

        pinMode(m_cfg.pin, m_cfg.pinModeType);
        m_rawState        = readPinActive();
        m_debouncedState  = m_rawState;
        m_lastRawChangeMs = millis();
        m_motionActive    = m_debouncedState;
        if (m_motionActive) {
            m_lastMotionMs = millis();
        }

        m_isReady = true;
        Log::info("PIR", F("Initialized on pin=%u (debounce=%lu ms, hold=%lu ms)"), static_cast<unsigned int>(m_cfg.pin), static_cast<unsigned long>(m_cfg.debounceMs), static_cast<unsigned long>(m_cfg.holdTimeMs));
        return true;
    }

    void update() {
        if (!m_isReady) {
            return;
        }

        const uint32_t nowMs = millis();
        const bool rawNow    = readPinActive();

        if (rawNow != m_rawState) {
            m_rawState        = rawNow;
            m_lastRawChangeMs = nowMs;
        }

        if ((nowMs - m_lastRawChangeMs) >= m_cfg.debounceMs) {
            m_debouncedState = m_rawState;
        }

        if (m_debouncedState) {
            m_lastMotionMs = nowMs;
            if (!m_motionActive) {
                m_motionActive  = true;
                m_triggeredFlag = true;
            }
        } else if (m_motionActive) {
            if (m_cfg.holdTimeMs == 0U || (nowMs - m_lastMotionMs) >= m_cfg.holdTimeMs) {
                m_motionActive = false;
                m_clearedFlag  = true;
            }
        }
    }

    bool isMotionDetected() const {
        return m_motionActive;
    }

    bool justTriggered() {
        const bool flag = m_triggeredFlag;
        m_triggeredFlag = false;
        return flag;
    }

    bool justCleared() {
        const bool flag = m_clearedFlag;
        m_clearedFlag   = false;
        return flag;
    }

    uint32_t getLastMotionMs() const {
        return m_lastMotionMs;
    }

    bool isReady() const {
        return m_isReady;
    }

private:
    PirConfig m_cfg{};
    bool m_isReady            = false;
    bool m_rawState           = false;
    bool m_debouncedState     = false;
    bool m_motionActive       = false;
    bool m_triggeredFlag      = false;
    bool m_clearedFlag        = false;
    uint32_t m_lastRawChangeMs = 0U;
    uint32_t m_lastMotionMs    = 0U;

    bool readPinActive() const {
        return (digitalRead(m_cfg.pin) == m_cfg.activeLevel);
    }
};
