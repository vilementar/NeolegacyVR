// ==============================================================================
// VRLocomotionSwing.h - VR Thumbstick Locomotion & Velocity Swing Block Breaking
// ==============================================================================

#pragma once

#include "../stubs/AndroidMaths.h"
#include <functional>

struct ControllerMotionSample {
    Vector3 position;
    Quaternion orientation;
    double timestamp;
};

class VRLocomotionSwing {
public:
    static VRLocomotionSwing& Instance() {
        static VRLocomotionSwing s_instance;
        return s_instance;
    }

    void Update(double currentTime, const Vector3& rightHandPos, const Quaternion& rightHandRot,
                float leftThumbstickX, float leftThumbstickY,
                float rightThumbstickX, float rightThumbstickY);

    // Locomotion vectors for 4J Input
    Vector2 GetMovementVector() const { return m_moveVector; }
    float GetTurnDelta() const { return m_turnDelta; }

    // Block breaking callback
    void SetDestroyBlockCallback(std::function<void(float damageScale)> cb) {
        m_destroyBlockCallback = cb;
    }

    // Velocity / swing properties
    float GetSwingIntensity() const { return m_swingIntensity; }
    bool IsSwinging() const { return m_isSwinging; }

private:
    VRLocomotionSwing();

    Vector2 m_moveVector;
    float m_turnDelta;

    ControllerMotionSample m_prevSample;
    Vector3 m_prevLinearVelocity;
    float m_swingIntensity;
    bool m_isSwinging;
    const float SWING_THRESHOLD = 2.4f; // m/s equivalent threshold

    std::function<void(float damageScale)> m_destroyBlockCallback;
};
