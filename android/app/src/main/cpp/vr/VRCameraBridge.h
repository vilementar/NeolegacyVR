// ==============================================================================
// VRCameraBridge.h - Direct Mapping of HMD 6DoF Pose to 4J Studios PlayerCamera
// ==============================================================================

#pragma once

#include "../stubs/AndroidMaths.h"

class VRCameraBridge {
public:
    static VRCameraBridge& Instance() {
        static VRCameraBridge s_bridge;
        return s_bridge;
    }

    // Converts HMD quaternion into Pitch / Yaw / Roll degrees for 4J Player Camera
    void UpdateHmdPose(const Vector3& hmdPos, const Quaternion& hmdRot) {
        m_hmdPosition = hmdPos;
        m_hmdOrientation = hmdRot;

        // Quaternion to Euler angles (in degrees)
        float qx = hmdRot.x, qy = hmdRot.y, qz = hmdRot.z, qw = hmdRot.w;

        // Pitch (X-axis rotation)
        float sinPitch = 2.0f * (qw * qx - qy * qz);
        if (fabsf(sinPitch) >= 1.0f) {
            m_cameraPitch = copysignf(90.0f, sinPitch);
        } else {
            m_cameraPitch = asinf(sinPitch) * (180.0f / 3.1415926535f);
        }

        // Yaw (Y-axis rotation)
        float sinYaw = 2.0f * (qw * qy + qz * qx);
        float cosYaw = 1.0f - 2.0f * (qx * qx + qy * qy);
        m_cameraYaw = atan2f(sinYaw, cosYaw) * (180.0f / 3.1415926535f);

        // Roll (Z-axis rotation)
        float sinRoll = 2.0f * (qw * qz + qx * qy);
        float cosRoll = 1.0f - 2.0f * (qx * qx + qz * qz);
        m_cameraRoll = atan2f(sinRoll, cosRoll) * (180.0f / 3.1415926535f);

        // Forward vector
        m_forward = hmdRot.TransformDirection(Vector3(0.0f, 0.0f, -1.0f));
        m_up = hmdRot.TransformDirection(Vector3(0.0f, 1.0f, 0.0f));
    }

    Vector3 GetHmdPosition() const { return m_hmdPosition; }
    Quaternion GetHmdOrientation() const { return m_hmdOrientation; }
    float GetPitch() const { return m_cameraPitch; }
    float GetYaw() const { return m_cameraYaw; }
    float GetRoll() const { return m_cameraRoll; }
    Vector3 GetForward() const { return m_forward; }
    Vector3 GetUp() const { return m_up; }

    void AddBodyYaw(float deltaYaw) {
        m_bodyYaw += deltaYaw;
        while (m_bodyYaw >= 360.0f) m_bodyYaw -= 360.0f;
        while (m_bodyYaw < 0.0f) m_bodyYaw += 360.0f;
    }
    void SetBodyYaw(float yaw) { m_bodyYaw = yaw; }
    float GetBodyYaw() const { return m_bodyYaw; }

private:
    VRCameraBridge() : m_cameraPitch(0), m_cameraYaw(0), m_cameraRoll(0), m_bodyYaw(0.0f) {}

    Vector3 m_hmdPosition;
    Quaternion m_hmdOrientation;
    Vector3 m_forward;
    Vector3 m_up;
    float m_cameraPitch;
    float m_cameraYaw;
    float m_cameraRoll;
    float m_bodyYaw;
};
