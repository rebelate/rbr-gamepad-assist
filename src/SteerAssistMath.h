#pragma once

#include <algorithm>
#include <cmath>

enum class AssistProfile {
    Race,
    Drift,
};

struct AssistSettings {
    float deadzone = 1.0f;
    float steeringGamma = 65.0f;
    float raceNormalRate = 20.0f;
    float raceReturnRate = 15.0f;
    float raceSpeedSensitivity = 50.0f;
    float raceCountersteerGain = 50.0f;
    float raceCountersteerMax = 30.0f;
    float raceSlideInputReduction = 0.0f;
    float driftNormalRate = 10.0f;
    float driftReturnRate = 15.0f;
    float driftSpeedSensitivity = 10.0f;
    float driftCountersteerGain = 50.0f;
    float driftCountersteerMax = 60.0f;
    float driftSlideInputReduction = 50.0f;
};

struct LocalPoint {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct AssistTelemetry {
    float steerStickX = 0.0f;
    float speedKmh = 0.0f;
    float localVelocityX = 0.0f;
    float localVelocityZ = 0.0f;
    float angularX = 0.0f;
    float angularY = 0.0f;
    float angularZ = 0.0f;
    float ndSlipRL = 0.0f;
    float ndSlipRR = 0.0f;
    float steerLock = 0.0f;
    float steerRatio = 0.0f;
    LocalPoint frontAxle;
    LocalPoint rearAxle;
    bool frontLeftLoaded = false;
    bool frontRightLoaded = false;
};

struct AssistState {
    float manualSteer = 0.0f;
    float assistSteer = 0.0f;
};

inline float clampf(float v, float lo, float hi) {
    return (v < lo) ? lo : (v > hi) ? hi : v;
}

inline bool isFiniteFloat(float v) {
    return std::isfinite(v);
}

inline float saturate(float v) {
    return clampf(v, 0.0f, 1.0f);
}

inline float mapAssistSetting(float value, float lo, float hi) {
    return lo + (hi - lo) * saturate(value / 100.0f);
}

inline float smoothstep01(float x) {
    x = saturate(x);
    return x * x * (3.0f - 2.0f * x);
}

inline float smoothApproach(float current, float target, float rate, float dt) {
    const float amount = 1.0f - std::exp(-rate * dt);
    return current + (target - current) * amount;
}

inline float clampEased(float value, float minValue, float maxValue, float easingWindow) {
    const float span = maxValue - minValue;
    if (span <= 0.0f) return minValue;

    const float windowScaled = easingWindow * span;
    if (windowScaled <= 0.0f) return clampf(value, minValue, maxValue);

    const float halfWindow = windowScaled * 0.5f;
    const float minLow = minValue - halfWindow;
    const float minHigh = minValue + halfWindow;
    const float maxLow = maxValue - halfWindow;
    const float maxHigh = maxValue + halfWindow;

    if (value < minLow) return minValue;
    if (value > maxHigh) return maxValue;
    if (value < minHigh) {
        const float t = (value - minLow) / windowScaled;
        return minValue + t * t * halfWindow;
    }
    if (value > maxLow) {
        const float t = (value - maxLow - windowScaled) / windowScaled;
        return maxValue - t * t * halfWindow;
    }
    return value;
}

struct AssistAxleData {
    float frontZ = 0.0f;
    float rearZ = 0.0f;
    float frontSpeed = 0.0f;
    float rearAngleDeg = 0.0f;
    float angleDifferenceDeg = 0.0f;
};

inline LocalPoint pointVelocity(const LocalPoint& position, const AssistTelemetry& t) {
    LocalPoint v;
    v.x = t.localVelocityX + t.angularY * position.z - t.angularZ * position.y;
    v.z = t.localVelocityZ + t.angularX * position.y - t.angularY * position.x;
    return v;
}

inline AssistAxleData calculateAxleData(const AssistTelemetry& t) {
    const LocalPoint frontVelocity = pointVelocity(t.frontAxle, t);
    const LocalPoint rearVelocity = pointVelocity(t.rearAxle, t);
    const float frontAngle = std::atan2(frontVelocity.x, std::fabs(frontVelocity.z)) * 180.0f / 3.14159265358979323846f;
    const float rearAngle = std::atan2(rearVelocity.x, std::fabs(rearVelocity.z)) * 180.0f / 3.14159265358979323846f;

    AssistAxleData axle;
    axle.frontZ = t.frontAxle.z;
    axle.rearZ = t.rearAxle.z;
    axle.frontSpeed = std::sqrt(frontVelocity.x * frontVelocity.x + frontVelocity.z * frontVelocity.z);
    axle.rearAngleDeg = rearAngle;
    axle.angleDifferenceDeg = std::fabs(frontAngle - rearAngle);
    return axle;
}

inline float normalizedRange(float value, float startValue, float fullValue) {
    if (fullValue <= startValue) return value >= startValue ? 1.0f : 0.0f;
    return smoothstep01((value - startValue) / (fullValue - startValue));
}

inline float getAssistSlideFactor(const AssistTelemetry& t, const AssistAxleData& axle) {
    const float rearSlip = (std::fabs(t.ndSlipRL) + std::fabs(t.ndSlipRR)) * 0.5f;
    float slide = std::max(
        normalizedRange(rearSlip, 0.20f, 1.00f),
        normalizedRange(std::fabs(t.angularY), 0.08f, 0.45f));
    slide = std::max(slide, normalizedRange(axle.angleDifferenceDeg, 2.0f, 15.0f));
    return slide;
}

inline float getAssistDriverInput(const AssistTelemetry& t,
                                  const AssistSettings& settings,
                                  AssistProfile profile,
                                  float slide,
                                  const AssistAxleData& axle) {
    const float deadzone = saturate(settings.deadzone / 100.0f) * 0.30f;
    const float magnitude = std::fabs(t.steerStickX);
    float input = 0.0f;
    if (magnitude > deadzone) {
        input = std::copysign(saturate((magnitude - deadzone) / (1.0f - deadzone)), t.steerStickX);
    }
    if (input == 0.0f) return 0.0f;

    const float gamma = mapAssistSetting(settings.steeringGamma, 0.7f, 2.0f);
    float shapedInput = std::pow(std::fabs(input), gamma);
    const bool drift = profile == AssistProfile::Drift;
    const float slideReduction = saturate((drift ? settings.driftSlideInputReduction
                                                 : settings.raceSlideInputReduction) / 100.0f);
    if (std::fabs(axle.rearAngleDeg) > 1.0f &&
        std::signbit(input) == std::signbit(axle.rearAngleDeg)) {
        shapedInput *= 1.0f - 0.5f * slideReduction * slide;
    }
    return std::copysign(shapedInput, input);
}

inline float calculateAssistTarget(const AssistTelemetry& t,
                                   const AssistSettings& settings,
                                   AssistProfile profile,
                                   const AssistAxleData& axle) {
    const bool drift = profile == AssistProfile::Drift;
    float steeringLock = 35.0f;
    if (std::fabs(t.steerRatio) > 0.001f) {
        const float measured = std::fabs(t.steerLock / t.steerRatio);
        if (measured > 3.0f && measured < 90.0f) steeringLock = measured;
    }

    const float gain = drift ? settings.driftCountersteerGain : settings.raceCountersteerGain;
    const float maxSteer = drift ? settings.driftCountersteerMax : settings.raceCountersteerMax;
    const float response = saturate(gain / 100.0f);
    const float exponent = 2.0f - std::log10(10.0f * (response * 0.9f + 0.1f));
    const float normalizedAngle = clampf(-axle.rearAngleDeg / 72.0f, -1.0f, 1.0f);
    float correction = std::copysign(std::pow(std::fabs(normalizedAngle), exponent), normalizedAngle)
                     * 72.0f / steeringLock;
    correction = clampEased(correction, -saturate(maxSteer / 100.0f),
                            saturate(maxSteer / 100.0f), 0.25f);

    const float damping = t.angularY * 0.50f * 0.15f * (30.0f / steeringLock);
    const float wheelbase = std::fabs(axle.frontZ - axle.rearZ);
    const float wheelbaseFactor = std::max(wheelbase / 2.5f, 0.1f);
    const float speedFade = smoothstep01((axle.frontSpeed - 2.0f * wheelbaseFactor) /
                                         (4.0f * wheelbaseFactor));
    const float forwardFade = t.localVelocityZ >= -0.5f ? 1.0f : 0.0f;
    const float grounded = (t.frontLeftLoaded || t.frontRightLoaded) ? 1.0f : 0.0f;
    return clampf((correction + damping) * speedFade * forwardFade * grounded, -1.0f, 1.0f);
}

inline float updateAssist(const AssistTelemetry& t,
                             const AssistSettings& settings,
                             AssistProfile profile,
                             AssistState& state,
                             float dt,
                             float assistSign = 1.0f) {
    dt = clampf(dt, 0.001f, 0.05f);

    const AssistAxleData axle = calculateAxleData(t);
    const float slide = getAssistSlideFactor(t, axle);
    const float sensitivity = saturate((profile == AssistProfile::Drift
        ? settings.driftSpeedSensitivity : settings.raceSpeedSensitivity) / 100.0f);
    const float highSpeed = profile == AssistProfile::Drift ? 100.0f : 160.0f;
    const float authority = 1.0f - smoothstep01(std::fabs(t.speedKmh) / highSpeed) * sensitivity;
    const float manualTarget = getAssistDriverInput(t, settings, profile, slide, axle) * authority;
    // Integration-only direction calibration. Apply it to the automatic
    // component before smoothing; manual steering keeps its original sign.
    if (!isFiniteFloat(assistSign)) assistSign = 1.0f;
    const float assistTarget = calculateAssistTarget(t, settings, profile, axle) *
                               (assistSign < 0.0f ? -1.0f : 1.0f);

    state.assistSteer = smoothApproach(state.assistSteer, assistTarget, 99.0f, dt);
    const bool returning = manualTarget * state.manualSteer >= 0.0f &&
                           std::fabs(manualTarget) < std::fabs(state.manualSteer);
    const float normalRate = mapAssistSetting(profile == AssistProfile::Drift
        ? settings.driftNormalRate : settings.raceNormalRate, 1.0f, 10.0f);
    const float returnRate = mapAssistSetting(profile == AssistProfile::Drift
        ? settings.driftReturnRate : settings.raceReturnRate, 2.0f, 20.0f);
    state.manualSteer = smoothApproach(state.manualSteer, manualTarget,
                                       returning ? returnRate : normalRate, dt);
    if (std::fabs(state.manualSteer) < 0.0005f && std::fabs(manualTarget) < 0.0005f) {
        state.manualSteer = 0.0f;
    }

    const float blendedAssist = state.assistSteer * (1.0f - std::fabs(state.manualSteer));
    return clampf(state.manualSteer + blendedAssist, -1.0f, 1.0f);
}

