#pragma once

#include <cmath>

struct RbrWorldVelocity {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

struct RbrQuaternion {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    float w = 1.0f;
};

struct RbrDecodedMotion {
    RbrWorldVelocity worldVelocity;
    RbrWorldVelocity localVelocity;
    RbrQuaternion orientation;
    float speedMs = 0.0f;
    float yawRad = 0.0f;
    float quaternionNorm = 0.0f;
    bool valid = false;
};

inline float rbrVectorLength(const RbrWorldVelocity& v) {
    return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
}

inline RbrWorldVelocity rbrRotateWorldToLocal(const RbrWorldVelocity& v,
                                               const RbrQuaternion& q) {
    // Inverse quaternion rotation: q^-1 * v * q.
    const float tx = -2.0f * (q.y * v.z - q.z * v.y);
    const float ty = -2.0f * (q.z * v.x - q.x * v.z);
    const float tz = -2.0f * (q.x * v.y - q.y * v.x);

    RbrWorldVelocity out;
    out.x = v.x + q.w * tx - (q.y * tz - q.z * ty);
    out.y = v.y + q.w * ty - (q.z * tx - q.x * tz);
    out.z = v.z + q.w * tz - (q.x * ty - q.y * tx);
    return out;
}

inline bool rbrDecodeMotion(const RbrWorldVelocity& worldVelocity,
                            const RbrQuaternion& orientation,
                            float speedReferenceMs,
                            RbrDecodedMotion& out) {
    out = {};
    if (!std::isfinite(worldVelocity.x) || !std::isfinite(worldVelocity.y) ||
        !std::isfinite(worldVelocity.z) || !std::isfinite(orientation.x) ||
        !std::isfinite(orientation.y) || !std::isfinite(orientation.z) ||
        !std::isfinite(orientation.w) || !std::isfinite(speedReferenceMs)) {
        return false;
    }

    const float qNorm = std::sqrt(orientation.x * orientation.x +
                                  orientation.y * orientation.y +
                                  orientation.z * orientation.z +
                                  orientation.w * orientation.w);
    if (qNorm < 0.90f || qNorm > 1.10f) return false;

    const float speed = rbrVectorLength(worldVelocity);
    if (!std::isfinite(speed) || speed > 120.0f || speedReferenceMs < 0.0f ||
        speedReferenceMs > 120.0f) {
        return false;
    }

    // The captures show |(0x0220, 0x0224, 0x0228)| == 0x15FC.
    // Reject stale/mismatched reads rather than feeding incoherent motion data.
    const float allowedError = 0.15f + 0.02f * speedReferenceMs;
    if (std::fabs(speed - speedReferenceMs) > allowedError) return false;

    RbrQuaternion q{orientation.x / qNorm, orientation.y / qNorm,
                    orientation.z / qNorm, orientation.w / qNorm};
    out.worldVelocity = worldVelocity;
    out.orientation = q;
    out.localVelocity = rbrRotateWorldToLocal(worldVelocity, q);
    out.speedMs = speedReferenceMs;
    out.quaternionNorm = qNorm;
    out.yawRad = std::atan2(2.0f * (q.w * q.z + q.x * q.y),
                            1.0f - 2.0f * (q.y * q.y + q.z * q.z));
    out.valid = std::isfinite(out.localVelocity.x) &&
                std::isfinite(out.localVelocity.y) &&
                std::isfinite(out.localVelocity.z) && std::isfinite(out.yawRad);
    return out.valid;
}
