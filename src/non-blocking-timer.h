#pragma once

#include <Arduino.h>
#include <stdint.h>

// BespLib — Warstwa 1 (Nieblokujacy timer odporny na przepelnienie millis())
class NonBlockingTimer {
public:
    explicit NonBlockingTimer(uint32_t intervalMs = 1000U) : m_intervalMs(intervalMs), m_lastMs(0U) {
    }

    void setInterval(uint32_t intervalMs) {
        m_intervalMs = intervalMs;
    }

    uint32_t getInterval() const {
        return m_intervalMs;
    }

    void reset() {
        m_lastMs = millis();
    }

    void triggerNow() {
        m_lastMs = millis() - m_intervalMs;
    }

    bool hasElapsed() const {
        return (millis() - m_lastMs) >= m_intervalMs;
    }

    bool isReady() {
        uint32_t nowMs = millis();
        if ((nowMs - m_lastMs) >= m_intervalMs) {
            m_lastMs = nowMs;
            return true;
        }
        return false;
    }

    uint32_t elapsedMs() const {
        return millis() - m_lastMs;
    }

private:
    uint32_t m_intervalMs;
    uint32_t m_lastMs;
};
