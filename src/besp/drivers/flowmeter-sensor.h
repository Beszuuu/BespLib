#pragma once

#include <Arduino.h>
#include <stdint.h>

#include "../../log.h"
#include "../../platform.h"

// BespLib — Warstwa 2 (opt-in): Przeplywomierz impulsowy ISR (IRAM_ATTR + sekcje krytyczne, do 4 instancji)
class FlowmeterSensor {
public:
    static constexpr uint8_t MAX_INSTANCES = 4U;

    ~FlowmeterSensor() {
        detach();
    }

    bool init(uint8_t pin, float pulsesPerLiter = 660.0f, uint32_t calcIntervalMs = 1000U, uint8_t pinModeType = INPUT_PULLUP, int interruptMode = FALLING) {
        detach();

        if (pulsesPerLiter <= 0.0f) {
            Log::error("FLOW", F("Invalid pulsesPerLiter"));
            return false;
        }

        const int8_t slot = allocateSlot(this);
        if (slot < 0) {
            Log::error("FLOW", F("Max flowmeter instances (%u) reached"), static_cast<unsigned int>(MAX_INSTANCES));
            return false;
        }

        m_slot           = slot;
        m_pin            = pin;
        m_pulsesPerLiter = pulsesPerLiter;
        m_calcIntervalMs = (calcIntervalMs > 0U) ? calcIntervalMs : 1000U;
        m_pulseCount     = 0U;
        m_lastPulseCount = 0U;
        m_flowRateLpm    = 0.0f;
        m_totalLiters    = 0.0f;
        m_lastCalcMs     = millis();

        pinMode(m_pin, pinModeType);
        attachInterrupt(digitalPinToInterrupt(m_pin), getIsrForSlot(slot), interruptMode);
        m_isReady = true;

        Log::info("FLOW", F("Initialized on pin=%u (ppl=%.1f, slot=%d)"), static_cast<unsigned int>(m_pin), static_cast<double>(m_pulsesPerLiter), static_cast<int>(m_slot));
        return true;
    }

    void update() {
        if (!m_isReady) {
            return;
        }

        const uint32_t nowMs     = millis();
        const uint32_t elapsedMs = nowMs - m_lastCalcMs;
        if (elapsedMs < m_calcIntervalMs) {
            return;
        }
        m_lastCalcMs = nowMs;

        enterIsrCritical();
        const uint32_t currentPulses = m_pulseCount;
        exitIsrCritical();

        const uint32_t deltaPulses = currentPulses - m_lastPulseCount;
        m_lastPulseCount           = currentPulses;

        const float litersInPeriod = static_cast<float>(deltaPulses) / m_pulsesPerLiter;
        m_flowRateLpm              = litersInPeriod * (60000.0f / static_cast<float>(elapsedMs));
        m_totalLiters += litersInPeriod;
    }

    float getFlowRateLpm() const {
        return m_flowRateLpm;
    }

    float getTotalLiters() const {
        return m_totalLiters;
    }

    void setTotalLiters(float liters) {
        m_totalLiters = (liters >= 0.0f) ? liters : 0.0f;
    }

    void resetTotal() {
        m_totalLiters = 0.0f;
        enterIsrCritical();
        m_pulseCount     = 0U;
        m_lastPulseCount = 0U;
        exitIsrCritical();
        Log::info("FLOW", F("Total liters reset (pin=%u)"), static_cast<unsigned int>(m_pin));
    }

    uint32_t getTotalPulses() const {
        enterIsrCritical();
        const uint32_t pulses = m_pulseCount;
        exitIsrCritical();
        return pulses;
    }

    bool isReady() const {
        return m_isReady;
    }

private:
    static inline FlowmeterSensor* s_slots[MAX_INSTANCES] = {};
#if defined(ESP32)
    static inline portMUX_TYPE s_isrMux = portMUX_INITIALIZER_UNLOCKED;
#endif

    int8_t m_slot                = -1;
    uint8_t m_pin                = 0U;
    float m_pulsesPerLiter       = 660.0f;
    uint32_t m_calcIntervalMs    = 1000U;
    uint32_t m_lastCalcMs        = 0U;
    volatile uint32_t m_pulseCount = 0U;
    uint32_t m_lastPulseCount    = 0U;
    float m_flowRateLpm          = 0.0f;
    float m_totalLiters          = 0.0f;
    bool m_isReady               = false;

    static void enterIsrCritical() {
#if defined(ESP32)
        portENTER_CRITICAL(&s_isrMux);
#else
        noInterrupts();
#endif
    }

    static void exitIsrCritical() {
#if defined(ESP32)
        portEXIT_CRITICAL(&s_isrMux);
#else
        interrupts();
#endif
    }

    void detach() {
        if (m_isReady) {
            detachInterrupt(digitalPinToInterrupt(m_pin));
            m_isReady = false;
        }
        if (m_slot >= 0 && m_slot < static_cast<int8_t>(MAX_INSTANCES)) {
            s_slots[m_slot] = nullptr;
            m_slot          = -1;
        }
    }

    static int8_t allocateSlot(FlowmeterSensor* instance) {
        for (uint8_t i = 0U; i < MAX_INSTANCES; ++i) {
            if (s_slots[i] == nullptr) {
                s_slots[i] = instance;
                return static_cast<int8_t>(i);
            }
        }
        return -1;
    }

    static void IRAM_ATTR handleSlotPulse(uint8_t idx) {
#if defined(ESP32)
        portENTER_CRITICAL_ISR(&s_isrMux);
#endif
        FlowmeterSensor* inst = s_slots[idx];
        if (inst != nullptr) {
            inst->m_pulseCount = inst->m_pulseCount + 1U;
        }
#if defined(ESP32)
        portEXIT_CRITICAL_ISR(&s_isrMux);
#endif
    }

    static void IRAM_ATTR isrSlot0() {
        handleSlotPulse(0U);
    }

    static void IRAM_ATTR isrSlot1() {
        handleSlotPulse(1U);
    }

    static void IRAM_ATTR isrSlot2() {
        handleSlotPulse(2U);
    }

    static void IRAM_ATTR isrSlot3() {
        handleSlotPulse(3U);
    }

    static void (*getIsrForSlot(int8_t slot))() {
        switch (slot) {
            case 0:
                return isrSlot0;
            case 1:
                return isrSlot1;
            case 2:
                return isrSlot2;
            default:
                return isrSlot3;
        }
    }
};
