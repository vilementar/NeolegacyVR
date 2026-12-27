// ==============================================================================
// VRLocomotionSwing.cpp - Implementation of Controller Physics & Breaking Algorithm
// ==============================================================================

#include "VRLocomotionSwing.h"
#include "../stubs/AndroidStubs.h"
#include <cmath>

VRLocomotionSwing::VRLocomotionSwing()
    : m_moveVector(0.0f, 0.0f), m_turnDelta(0.0f),
      m_swingIntensity(0.0f), m_isSwinging(false),
      m_prevLinearVelocity(0.0f, 0.0f, 0.0f) {
    m_prevSample.timestamp = 0;
    m_prevSample.position = Vector3(0, 0, 0);
    m_prevSample.orientation = Quaternion(0, 0, 0, 1);
}

void VRLocomotionSwing::Update(double currentTime, const Vector3& rightHandPos, const Quaternion& rightHandRot,
                               float leftThumbstickX, float leftThumbstickY,
                               float rightThumbstickX, float rightThumbstickY) {
    // 1. Thumbstick Locomotion
    // Deadzone application
    const float deadzone = 0.12f;
    float lx = fabsf(leftThumbstickX) > deadzone ? leftThumbstickX : 0.0f;
    float ly = fabsf(leftThumbstickY) > deadzone ? leftThumbstickY : 0.0f;

    // Direct mapping to legacy forward/strafe motion
    m_moveVector = Vector2(lx, ly);

    // Right thumbstick: Snap / smooth rotation
    float rx = fabsf(rightThumbstickX) > deadzone ? rightThumbstickX : 0.0f;
    m_turnDelta = rx * 45.0f; // Degrees per second scale

    // 2. Velocity-Based Block Breaking (Swing Detection)
    if (m_prevSample.timestamp > 0) {
        float dt = (float)(currentTime - m_prevSample.timestamp);
        if (dt > 1e-4f && dt < 0.2f) {
            // Linear velocity: v = dx / dt
            Vector3 linearVel = (rightHandPos - m_prevSample.position) / dt;
            float linearSpeed = linearVel.Length();

            // Linear acceleration: a = dv / dt
            Vector3 linearAcc = (linearVel - m_prevLinearVelocity) / dt;
            float linearAccMag = linearAcc.Length();

            // Angular velocity calculation via quaternion delta
            // q_delta = q_cur * q_prev_inv
            Quaternion qPrevInv(-m_prevSample.orientation.x, -m_prevSample.orientation.y,
                                -m_prevSample.orientation.z, m_prevSample.orientation.w);
            Quaternion qCur = rightHandRot;

            Quaternion qDelta(
                qCur.w * qPrevInv.x + qCur.x * qPrevInv.w + qCur.y * qPrevInv.z - qCur.z * qPrevInv.y,
                qCur.w * qPrevInv.y - qCur.x * qPrevInv.z + qCur.y * qPrevInv.w + qCur.z * qPrevInv.x,
                qCur.w * qPrevInv.z + qCur.x * qPrevInv.y - qCur.y * qPrevInv.x + qCur.z * qPrevInv.w,
                qCur.w * qPrevInv.w - qCur.x * qPrevInv.x - qCur.y * qPrevInv.y - qCur.z * qPrevInv.z
            );

            // Angle theta = 2 * acos(clamp(qDelta.w, -1, 1))
            float clampedW = fmaxf(-1.0f, fminf(1.0f, qDelta.w));
            float deltaAngle = 2.0f * acosf(clampedW);
            float angularSpeed = deltaAngle / dt; // rad/sec

            // Combined Vivecraft swing metric: 40% linear speed + 60% angular velocity
            m_swingIntensity = (linearSpeed * 0.4f) + (angularSpeed * 0.6f);

            if (m_swingIntensity >= SWING_THRESHOLD) {
                m_isSwinging = true;
                if (m_destroyBlockCallback) {
                    float damageScale = fminf(2.0f, m_swingIntensity / SWING_THRESHOLD);
                    m_destroyBlockCallback(damageScale);
                }
            } else {
                m_isSwinging = false;
            }

            m_prevLinearVelocity = linearVel;
        }
    }

    m_prevSample.position = rightHandPos;
    m_prevSample.orientation = rightHandRot;
    m_prevSample.timestamp = currentTime;
}
