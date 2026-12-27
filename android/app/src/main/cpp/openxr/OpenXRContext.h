// ==============================================================================
// OpenXRContext.h - OpenXR Lifecycle & Stereoscopic Swapchains for Quest 3
// ==============================================================================

#pragma once

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <android_native_app_glue.h>

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#include "../stubs/AndroidMaths.h"
#include <vector>

struct VREyeView {
    Matrix4 projectionMatrix;
    Matrix4 viewMatrix;
    Matrix4 appViewMatrix; // OpenXR app-space view (hmdPos-relative, NO bodyYaw)
    uint32_t width;
    uint32_t height;
    GLuint swapchainFramebuffer;
};

struct ControllerPose {
    Vector3 position;
    Quaternion orientation;
    Vector3 forward;
    float trigger;
    float grip;
    float stickX;
    float stickY;
    bool buttonA; // A on Right, X on Left
    bool buttonB; // B on Right, Y on Left
    bool stickClick;
    bool buttonMenu; // Menu button (Left controller)
    bool isActive;
};

class OpenXRContext {
public:
    static OpenXRContext& Instance() {
        static OpenXRContext s_ctx;
        return s_ctx;
    }

    bool Initialize(android_app* app);
    void Shutdown();
    void SetAndroidAppState(android_app* appState);

    bool BeginFrame();
    void RenderEyes(void (*renderCallback)(int eyeIndex, const VREyeView& eyeView));
    void EndFrame();
    void PollEvents();

    // UI composition layer
    void SubmitUITexture(GLuint texture);
    int  GetUIWidth() const { return (int)m_uiWidth; }
    int  GetUIHeight() const { return (int)m_uiHeight; }

    void ShowKeyboard();

    // 6DoF Poses
    Vector3 GetHmdPosition() const { return m_hmdPosition; }
    Quaternion GetHmdOrientation() const { return m_hmdOrientation; }
    ControllerPose GetController(int handIndex) const { return m_controllers[handIndex]; }

    bool IsSessionRunning() const { return m_sessionRunning; }
    XrSessionState GetSessionState() const { return m_sessionState; }

private:
    OpenXRContext();
    ~OpenXRContext();

    bool InitEGL(android_app* app);
    bool InitInstance(android_app* app);
    bool InitSession();
    bool CreateSwapchains();
    void UpdatePoses(XrTime predictedTime);

    // EGL handles
    EGLDisplay m_eglDisplay;
    EGLContext m_eglContext;
    EGLSurface m_eglSurface;
    EGLConfig  m_eglConfig;

    // OpenXR handles
    XrInstance m_instance;
    XrSystemId m_systemId;
    XrSession m_session;
    XrSpace m_appSpace;
    XrSpace m_headSpace;
    XrSpace m_handSpaces[2];

    XrActionSet m_actionSet;
    XrAction m_aimPoseAction;
    XrAction m_triggerAction;
    XrAction m_thumbstickAction;
    XrAction m_buttonAAction;
    XrAction m_buttonBAction;
    XrAction m_stickClickAction;
    XrAction m_gripAction;
    XrAction m_menuAction;
    XrPath m_handSubactionPaths[2];

    bool m_sessionRunning;
    XrSessionState m_sessionState;
    XrFrameState m_frameState;

    // Stereoscopic views
    uint32_t m_viewCount;
    std::vector<XrViewConfigurationView> m_configViews;
    std::vector<XrView> m_views;
    std::vector<XrSwapchain> m_swapchains;
    std::vector<std::vector<XrSwapchainImageOpenGLESKHR>> m_swapchainImages;
    std::vector<std::vector<GLuint>> m_framebuffers;
    std::vector<std::vector<GLuint>> m_depthBuffers;
    std::vector<uint32_t> m_eyeSwapchainWidth;
    std::vector<uint32_t> m_eyeSwapchainHeight;

    // UI composition layer
    XrSwapchain m_uiSwapchain;
    std::vector<XrSwapchainImageOpenGLESKHR> m_uiSwapchainImages;
    std::vector<GLuint> m_uiFramebuffers;
    GLuint m_uiBlitSrcFBO;
    uint32_t m_uiWidth;
    uint32_t m_uiHeight;
    bool m_uiTextureSubmitted;

    // Tracking state
    Vector3 m_hmdPosition;
    Quaternion m_hmdOrientation;
    ControllerPose m_controllers[2]; // 0: Left, 1: Right

    android_app* app;
};
