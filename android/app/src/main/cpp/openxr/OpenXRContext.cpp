// ==============================================================================
// OpenXRContext.cpp - Implementation of EGL & OpenXR Pipeline on Quest 3
// ==============================================================================

#include "OpenXRContext.h"
#include "../stubs/AndroidStubs.h"
#include "../stubs/RealGL.h"
// IggyRenderGLES removed — fullscreen copy done via glBlitFramebuffer
#include "../vr/VRGuiRaycast.h"
#include "../vr/VRCameraBridge.h"
#include <dlfcn.h>

OpenXRContext::OpenXRContext()
    : m_eglDisplay(EGL_NO_DISPLAY), m_eglContext(EGL_NO_CONTEXT), m_eglSurface(EGL_NO_SURFACE),
      m_instance(XR_NULL_HANDLE), m_session(XR_NULL_HANDLE), m_appSpace(XR_NULL_HANDLE),
      m_headSpace(XR_NULL_HANDLE), m_sessionRunning(false), m_sessionState(XR_SESSION_STATE_UNKNOWN), m_viewCount(2),
      m_eglConfig(nullptr), app(nullptr) {
    m_handSpaces[0] = XR_NULL_HANDLE;
    m_handSpaces[1] = XR_NULL_HANDLE;
    m_frameState.type = XR_TYPE_FRAME_STATE;
    m_frameState.next = nullptr;
    m_uiSwapchain = XR_NULL_HANDLE;
    m_uiTextureSubmitted = false;
    // The UI composition layer is a fixed 1920x1080 texture (matches every 1080p SWF and
    // the FBO that Iggy renders into). These must be set before CreateSwapchains() sizes
    // the UI swapchain and before SubmitUITexture()/EndFrame() use them as the blit rect.
    m_uiWidth = 1920;
    m_uiHeight = 1080;
    m_uiBlitSrcFBO = 0;
}

OpenXRContext::~OpenXRContext() {
    Shutdown();
}

bool OpenXRContext::InitEGL(android_app* app) {
    m_eglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (m_eglDisplay == EGL_NO_DISPLAY) {
        LOGE("Failed to get EGL display");
        return false;
    }
    eglInitialize(m_eglDisplay, nullptr, nullptr);

    const EGLint configAttribs[] = {
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_DEPTH_SIZE, 24,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_NONE
    };

    EGLint numConfigs = 0;
    eglChooseConfig(m_eglDisplay, configAttribs, &m_eglConfig, 1, &numConfigs);

    const EGLint contextAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE
    };
    m_eglContext = eglCreateContext(m_eglDisplay, m_eglConfig, EGL_NO_CONTEXT, contextAttribs);
    if (m_eglContext == EGL_NO_CONTEXT) {
        LOGE("Failed to create EGL context");
        return false;
    }

    // Pbuffer surface for context initialization
    const EGLint pbufferAttribs[] = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
    m_eglSurface = eglCreatePbufferSurface(m_eglDisplay, m_eglConfig, pbufferAttribs);
    eglMakeCurrent(m_eglDisplay, m_eglSurface, m_eglSurface, m_eglContext);

    LOGI("EGL successfully initialized on Quest 3");
    return true;
}

static bool g_hasFoveationExt = false;
static PFN_xrCreateFoveationProfileFB g_xrCreateFoveationProfileFB = nullptr;
static PFN_xrDestroyFoveationProfileFB g_xrDestroyFoveationProfileFB = nullptr;
static PFN_xrUpdateSwapchainFB g_xrUpdateSwapchainFB = nullptr;

bool OpenXRContext::InitInstance(android_app* app) {
    PFN_xrInitializeLoaderKHR xrInitializeLoaderKHR = nullptr;
    xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR", (PFN_xrVoidFunction*)&xrInitializeLoaderKHR);
    if (xrInitializeLoaderKHR) {
        XrLoaderInitInfoAndroidKHR loaderInit;
        loaderInit.type = XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR;
        loaderInit.next = nullptr;
        loaderInit.applicationVM = app->activity->vm;
        loaderInit.applicationContext = app->activity->clazz;
        xrInitializeLoaderKHR((const XrLoaderInitInfoBaseHeaderKHR*)&loaderInit);
    }

    std::vector<const char*> extensions = {
        XR_KHR_OPENGL_ES_ENABLE_EXTENSION_NAME,
        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME
    };

    // Enable Fixed Foveated Rendering on Meta Quest 3 / 3S when supported by the runtime.
    uint32_t extCount = 0;
    xrEnumerateInstanceExtensionProperties(nullptr, 0, &extCount, nullptr);
    std::vector<XrExtensionProperties> availExts(extCount, {XR_TYPE_EXTENSION_PROPERTIES});
    if (extCount > 0) xrEnumerateInstanceExtensionProperties(nullptr, extCount, &extCount, availExts.data());
    auto hasExt = [&](const char* name) {
        for (const auto& ep : availExts) if (strcmp(ep.extensionName, name) == 0) return true;
        return false;
    };
    if (hasExt(XR_FB_FOVEATION_EXTENSION_NAME) &&
        hasExt(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME) &&
        hasExt(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME)) {
        extensions.push_back(XR_FB_FOVEATION_EXTENSION_NAME);
        extensions.push_back(XR_FB_FOVEATION_CONFIGURATION_EXTENSION_NAME);
        extensions.push_back(XR_FB_SWAPCHAIN_UPDATE_STATE_EXTENSION_NAME);
        g_hasFoveationExt = true;
    }

    XrInstanceCreateInfoAndroidKHR createInfoAndroid;
    createInfoAndroid.type = XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR;
    createInfoAndroid.next = nullptr;
    createInfoAndroid.applicationVM = app->activity->vm;
    createInfoAndroid.applicationActivity = app->activity->clazz;

    XrInstanceCreateInfo createInfo;
    createInfo.type = XR_TYPE_INSTANCE_CREATE_INFO;
    createInfo.next = &createInfoAndroid;
    createInfo.createFlags = 0;
    strcpy(createInfo.applicationInfo.applicationName, "Minecraft Legacy VR");
    createInfo.applicationInfo.applicationVersion = 1;
    strcpy(createInfo.applicationInfo.engineName, "4J Studios Console Engine");
    createInfo.applicationInfo.engineVersion = 1;
    createInfo.applicationInfo.apiVersion = XR_CURRENT_API_VERSION;
    createInfo.enabledExtensionCount = (uint32_t)extensions.size();
    createInfo.enabledExtensionNames = extensions.data();
    createInfo.enabledApiLayerCount = 0;

    XrResult res = xrCreateInstance(&createInfo, &m_instance);
    if (XR_FAILED(res)) {
        LOGE("xrCreateInstance failed: %d", res);
        return false;
    }

    XrSystemGetInfo systemInfo;
    systemInfo.type = XR_TYPE_SYSTEM_GET_INFO;
    systemInfo.next = nullptr;
    systemInfo.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    res = xrGetSystem(m_instance, &systemInfo, &m_systemId);
    if (XR_FAILED(res)) {
        LOGE("xrGetSystem failed: %d", res);
        return false;
    }

    LOGI("OpenXR Instance & System initialized successfully");
    return true;
}

bool OpenXRContext::InitSession() {
    PFN_xrGetOpenGLESGraphicsRequirementsKHR pfnGetReq = nullptr;
    xrGetInstanceProcAddr(m_instance, "xrGetOpenGLESGraphicsRequirementsKHR", (PFN_xrVoidFunction*)&pfnGetReq);
    if (pfnGetReq) {
        XrGraphicsRequirementsOpenGLESKHR req;
        req.type = XR_TYPE_GRAPHICS_REQUIREMENTS_OPENGL_ES_KHR;
        req.next = nullptr;
        pfnGetReq(m_instance, m_systemId, &req);
    }

    XrGraphicsBindingOpenGLESAndroidKHR graphicsBinding;
    graphicsBinding.type = XR_TYPE_GRAPHICS_BINDING_OPENGL_ES_ANDROID_KHR;
    graphicsBinding.next = nullptr;
    graphicsBinding.display = m_eglDisplay;
    graphicsBinding.config  = m_eglConfig;
    graphicsBinding.context = m_eglContext;

    XrSessionCreateInfo sessionInfo;
    sessionInfo.type = XR_TYPE_SESSION_CREATE_INFO;
    sessionInfo.next = &graphicsBinding;
    sessionInfo.createFlags = 0;
    sessionInfo.systemId = m_systemId;

    XrResult res = xrCreateSession(m_instance, &sessionInfo, &m_session);
    if (XR_FAILED(res)) {
        LOGE("xrCreateSession failed: %d", res);
        return false;
    }

    // Reference spaces: Stage / Local
    XrReferenceSpaceCreateInfo spaceInfo;
    spaceInfo.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    spaceInfo.next = nullptr;
    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    spaceInfo.poseInReferenceSpace.position = {0.0f, 0.0f, 0.0f};
    spaceInfo.poseInReferenceSpace.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
    xrCreateReferenceSpace(m_session, &spaceInfo, &m_appSpace);

    spaceInfo.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    xrCreateReferenceSpace(m_session, &spaceInfo, &m_headSpace);

    // 1. Create ActionSet for Quest 3 Touch Controllers
    XrActionSetCreateInfo setInfo{XR_TYPE_ACTION_SET_CREATE_INFO};
    strcpy(setInfo.actionSetName, "gameplay");
    strcpy(setInfo.localizedActionSetName, "Gameplay");
    setInfo.priority = 0;
    xrCreateActionSet(m_instance, &setInfo, &m_actionSet);

    xrStringToPath(m_instance, "/user/hand/left", &m_handSubactionPaths[0]);
    xrStringToPath(m_instance, "/user/hand/right", &m_handSubactionPaths[1]);

    // 2. Aim Pose Action (for 6DoF Vivecraft-style raycast laser pointer)
    XrActionCreateInfo aimInfo{XR_TYPE_ACTION_CREATE_INFO};
    aimInfo.actionType = XR_ACTION_TYPE_POSE_INPUT;
    strcpy(aimInfo.actionName, "aim_pose");
    strcpy(aimInfo.localizedActionName, "Aim Pose");
    aimInfo.countSubactionPaths = 2;
    aimInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &aimInfo, &m_aimPoseAction);

    // 3. Trigger Action (for UI button selection and block breaking)
    XrActionCreateInfo triggerInfo{XR_TYPE_ACTION_CREATE_INFO};
    triggerInfo.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
    strcpy(triggerInfo.actionName, "trigger");
    strcpy(triggerInfo.localizedActionName, "Trigger");
    triggerInfo.countSubactionPaths = 2;
    triggerInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &triggerInfo, &m_triggerAction);

    // 3b. Grip / Squeeze Action (for hotbar cycling LB / RB)
    XrActionCreateInfo gripInfo{XR_TYPE_ACTION_CREATE_INFO};
    gripInfo.actionType = XR_ACTION_TYPE_FLOAT_INPUT;
    strcpy(gripInfo.actionName, "grip");
    strcpy(gripInfo.localizedActionName, "Grip");
    gripInfo.countSubactionPaths = 2;
    gripInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &gripInfo, &m_gripAction);

    // 4. Thumbstick Action (for walking & snap turning)
    XrActionCreateInfo thumbInfo{XR_TYPE_ACTION_CREATE_INFO};
    thumbInfo.actionType = XR_ACTION_TYPE_VECTOR2F_INPUT;
    strcpy(thumbInfo.actionName, "thumbstick");
    strcpy(thumbInfo.localizedActionName, "Thumbstick");
    thumbInfo.countSubactionPaths = 2;
    thumbInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &thumbInfo, &m_thumbstickAction);

    // 5. Button A / X Action (A on Right, X on Left)
    XrActionCreateInfo btnAInfo{XR_TYPE_ACTION_CREATE_INFO};
    btnAInfo.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    strcpy(btnAInfo.actionName, "button_a");
    strcpy(btnAInfo.localizedActionName, "Button A");
    btnAInfo.countSubactionPaths = 2;
    btnAInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &btnAInfo, &m_buttonAAction);

    // 6. Button B / Y Action (B on Right, Y on Left)
    XrActionCreateInfo btnBInfo{XR_TYPE_ACTION_CREATE_INFO};
    btnBInfo.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    strcpy(btnBInfo.actionName, "button_b");
    strcpy(btnBInfo.localizedActionName, "Button B");
    btnBInfo.countSubactionPaths = 2;
    btnBInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &btnBInfo, &m_buttonBAction);

    // 7. Thumbstick Click Action (L3 / R3)
    XrActionCreateInfo stickClickInfo{XR_TYPE_ACTION_CREATE_INFO};
    stickClickInfo.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    strcpy(stickClickInfo.actionName, "stick_click");
    strcpy(stickClickInfo.localizedActionName, "Stick Click");
    stickClickInfo.countSubactionPaths = 2;
    stickClickInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &stickClickInfo, &m_stickClickAction);

    // 8. Menu Button Action (Left Controller Menu button)
    XrActionCreateInfo menuInfo{XR_TYPE_ACTION_CREATE_INFO};
    menuInfo.actionType = XR_ACTION_TYPE_BOOLEAN_INPUT;
    strcpy(menuInfo.actionName, "menu_button");
    strcpy(menuInfo.localizedActionName, "Menu Button");
    menuInfo.countSubactionPaths = 2;
    menuInfo.subactionPaths = m_handSubactionPaths;
    xrCreateAction(m_actionSet, &menuInfo, &m_menuAction);

    // 9. Oculus Touch controller bindings
    XrPath touchProfilePath;
    xrStringToPath(m_instance, "/interaction_profiles/oculus/touch_controller", &touchProfilePath);

    XrPath leftAimPath, rightAimPath;
    XrPath leftTriggerPath, rightTriggerPath;
    XrPath leftGripPath, rightGripPath;
    XrPath leftThumbPath, rightThumbPath;
    XrPath leftXPath, rightAPath;
    XrPath leftYPath, rightBPath;
    XrPath leftStickClickPath, rightStickClickPath;
    XrPath leftMenuPath;

    xrStringToPath(m_instance, "/user/hand/left/input/aim/pose", &leftAimPath);
    xrStringToPath(m_instance, "/user/hand/right/input/aim/pose", &rightAimPath);
    xrStringToPath(m_instance, "/user/hand/left/input/trigger/value", &leftTriggerPath);
    xrStringToPath(m_instance, "/user/hand/right/input/trigger/value", &rightTriggerPath);
    xrStringToPath(m_instance, "/user/hand/left/input/squeeze/value", &leftGripPath);
    xrStringToPath(m_instance, "/user/hand/right/input/squeeze/value", &rightGripPath);
    xrStringToPath(m_instance, "/user/hand/left/input/thumbstick", &leftThumbPath);
    xrStringToPath(m_instance, "/user/hand/right/input/thumbstick", &rightThumbPath);
    xrStringToPath(m_instance, "/user/hand/left/input/x/click", &leftXPath);
    xrStringToPath(m_instance, "/user/hand/right/input/a/click", &rightAPath);
    xrStringToPath(m_instance, "/user/hand/left/input/y/click", &leftYPath);
    xrStringToPath(m_instance, "/user/hand/right/input/b/click", &rightBPath);
    xrStringToPath(m_instance, "/user/hand/left/input/thumbstick/click", &leftStickClickPath);
    xrStringToPath(m_instance, "/user/hand/right/input/thumbstick/click", &rightStickClickPath);
    xrStringToPath(m_instance, "/user/hand/left/input/menu/click", &leftMenuPath);

    std::vector<XrActionSuggestedBinding> bindings = {
        { m_aimPoseAction, leftAimPath },
        { m_aimPoseAction, rightAimPath },
        { m_triggerAction, leftTriggerPath },
        { m_triggerAction, rightTriggerPath },
        { m_gripAction, leftGripPath },
        { m_gripAction, rightGripPath },
        { m_thumbstickAction, leftThumbPath },
        { m_thumbstickAction, rightThumbPath },
        { m_buttonAAction, leftXPath },
        { m_buttonAAction, rightAPath },
        { m_buttonBAction, leftYPath },
        { m_buttonBAction, rightBPath },
        { m_stickClickAction, leftStickClickPath },
        { m_stickClickAction, rightStickClickPath },
        { m_menuAction, leftMenuPath }
    };

    XrInteractionProfileSuggestedBinding suggestedBindings{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggestedBindings.interactionProfile = touchProfilePath;
    suggestedBindings.suggestedBindings = bindings.data();
    suggestedBindings.countSuggestedBindings = (uint32_t)bindings.size();
    xrSuggestInteractionProfileBindings(m_instance, &suggestedBindings);

    // KHR Simple controller fallback
    XrPath simpleProfilePath;
    xrStringToPath(m_instance, "/interaction_profiles/khr/simple_controller", &simpleProfilePath);
    XrPath leftSimpleAim, rightSimpleAim, leftSimpleSelect, rightSimpleSelect;
    xrStringToPath(m_instance, "/user/hand/left/input/aim/pose", &leftSimpleAim);
    xrStringToPath(m_instance, "/user/hand/right/input/aim/pose", &rightSimpleAim);
    xrStringToPath(m_instance, "/user/hand/left/input/select/click", &leftSimpleSelect);
    xrStringToPath(m_instance, "/user/hand/right/input/select/click", &rightSimpleSelect);

    std::vector<XrActionSuggestedBinding> simpleBindings = {
        { m_aimPoseAction, leftSimpleAim },
        { m_aimPoseAction, rightSimpleAim },
        { m_triggerAction, leftSimpleSelect },
        { m_triggerAction, rightSimpleSelect }
    };
    suggestedBindings.interactionProfile = simpleProfilePath;
    suggestedBindings.suggestedBindings = simpleBindings.data();
    suggestedBindings.countSuggestedBindings = (uint32_t)simpleBindings.size();
    xrSuggestInteractionProfileBindings(m_instance, &suggestedBindings);

    // Attach ActionSet to Session
    XrSessionActionSetsAttachInfo attachInfo{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
    attachInfo.countActionSets = 1;
    attachInfo.actionSets = &m_actionSet;
    xrAttachSessionActionSets(m_session, &attachInfo);

    // 6. Create Action Spaces for Left and Right Controllers
    for (int i = 0; i < 2; ++i) {
        XrActionSpaceCreateInfo actionSpaceInfo{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        actionSpaceInfo.action = m_aimPoseAction;
        actionSpaceInfo.subactionPath = m_handSubactionPaths[i];
        actionSpaceInfo.poseInActionSpace.orientation = {0.0f, 0.0f, 0.0f, 1.0f};
        actionSpaceInfo.poseInActionSpace.position = {0.0f, 0.0f, 0.0f};
        xrCreateActionSpace(m_session, &actionSpaceInfo, &m_handSpaces[i]);
    }

    CreateSwapchains();
    m_sessionRunning = false;
    LOGI("OpenXR Session, Swapchains & Touch Controller Spaces created, awaiting XR_SESSION_STATE_READY");
    return true;
}

bool OpenXRContext::CreateSwapchains() {
    uint32_t viewCountOutput = 0;
    xrEnumerateViewConfigurationViews(m_instance, m_systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 0, &viewCountOutput, nullptr);
    m_configViews.resize(viewCountOutput, {XR_TYPE_VIEW_CONFIGURATION_VIEW});
    xrEnumerateViewConfigurationViews(m_instance, m_systemId, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, viewCountOutput, &viewCountOutput, m_configViews.data());

    m_views.resize(viewCountOutput, {XR_TYPE_VIEW});
    m_swapchains.resize(viewCountOutput);
    m_swapchainImages.resize(viewCountOutput);
    m_framebuffers.resize(viewCountOutput);
    m_depthBuffers.resize(viewCountOutput);
    // These back the per-eye swapchain dimensions read back in RenderEyes()/EndFrame().
    // They must be sized before the indexed writes below; an empty vector indexed with
    // operator[] is out-of-bounds and was the SIGSEGV inside CreateSwapchains().
    m_eyeSwapchainWidth.assign(viewCountOutput, 0);
    m_eyeSwapchainHeight.assign(viewCountOutput, 0);

    for (uint32_t i = 0; i < viewCountOutput; ++i) {
        // Compute scaled swapchain size WITHOUT overwriting recommendedImageRectWidth/Height.
        // GetScreenWidth()/GetScreenHeight() return recommendedImageRectWidth, so overwriting it
        // would make each session reconnect degrade to 75% of the already-scaled value (56%, 42%...).
        uint32_t targetWidth = (uint32_t)(m_configViews[i].recommendedImageRectWidth * 1.00f);
        uint32_t targetHeight = (uint32_t)(m_configViews[i].recommendedImageRectHeight * 1.00f);
        if (targetWidth < 1024) targetWidth = 1024;
        if (targetHeight < 1024) targetHeight = 1024;
        if (m_configViews[i].maxImageRectWidth > 0)
            targetWidth = std::min(targetWidth, m_configViews[i].maxImageRectWidth);
        if (m_configViews[i].maxImageRectHeight > 0)
            targetHeight = std::min(targetHeight, m_configViews[i].maxImageRectHeight);
        // Store actual swapchain size in dedicated fields — NOT in recommendedImageRectWidth
        m_eyeSwapchainWidth[i]  = targetWidth;
        m_eyeSwapchainHeight[i] = targetHeight;

        XrSwapchainCreateInfo scInfo;
        scInfo.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
        scInfo.next = nullptr;
        scInfo.createFlags = 0;
        scInfo.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
        scInfo.format = GL_RGBA8;
        scInfo.sampleCount = 1;
        scInfo.width = targetWidth;
        scInfo.height = targetHeight;
        scInfo.faceCount = 1;
        scInfo.arraySize = 1;
        scInfo.mipCount = 1;

        XrSwapchainCreateInfoFoveationFB fovCreateInfo{XR_TYPE_SWAPCHAIN_CREATE_INFO_FOVEATION_FB};
        fovCreateInfo.next = nullptr;
        fovCreateInfo.flags = XR_SWAPCHAIN_CREATE_FOVEATION_SCALED_BIN_BIT_FB;
        scInfo.next = g_hasFoveationExt ? &fovCreateInfo : nullptr;

        XrResult eyeScRes = xrCreateSwapchain(m_session, &scInfo, &m_swapchains[i]);
        if (XR_FAILED(eyeScRes) && g_hasFoveationExt) {
            // Fallback without foveation if runtime rejects scaled bin flag.
            scInfo.next = nullptr;
            xrCreateSwapchain(m_session, &scInfo, &m_swapchains[i]);
        } else if (g_hasFoveationExt) {
            if (!g_xrCreateFoveationProfileFB) {
                xrGetInstanceProcAddr(m_instance, "xrCreateFoveationProfileFB", (PFN_xrVoidFunction*)&g_xrCreateFoveationProfileFB);
                xrGetInstanceProcAddr(m_instance, "xrDestroyFoveationProfileFB", (PFN_xrVoidFunction*)&g_xrDestroyFoveationProfileFB);
                xrGetInstanceProcAddr(m_instance, "xrUpdateSwapchainFB", (PFN_xrVoidFunction*)&g_xrUpdateSwapchainFB);
            }
            if (g_xrCreateFoveationProfileFB && g_xrUpdateSwapchainFB) {
                XrFoveationLevelProfileCreateInfoFB levelInfo{XR_TYPE_FOVEATION_LEVEL_PROFILE_CREATE_INFO_FB};
                levelInfo.next = nullptr;
                levelInfo.level = XR_FOVEATION_LEVEL_HIGH_FB;
                levelInfo.verticalOffset = 0.0f;
                levelInfo.dynamic = XR_FOVEATION_DYNAMIC_DISABLED_FB;
                XrFoveationProfileCreateInfoFB profInfo{XR_TYPE_FOVEATION_PROFILE_CREATE_INFO_FB};
                profInfo.next = &levelInfo;
                XrFoveationProfileFB profile = XR_NULL_HANDLE;
                if (XR_SUCCEEDED(g_xrCreateFoveationProfileFB(m_session, &profInfo, &profile))) {
                    XrSwapchainStateFoveationFB fovState{XR_TYPE_SWAPCHAIN_STATE_FOVEATION_FB};
                    fovState.next = nullptr;
                    fovState.flags = 0;
                    fovState.profile = profile;
                    XrResult upRes = g_xrUpdateSwapchainFB(m_swapchains[i], (XrSwapchainStateBaseHeaderFB*)&fovState);
                    LOGI("OpenXR Fixed Foveated Rendering (HIGH) eye %u: %d", i, (int)upRes);
                    if (g_xrDestroyFoveationProfileFB) g_xrDestroyFoveationProfileFB(profile);
                }
            }
        }

        uint32_t imgCount = 0;
        xrEnumerateSwapchainImages(m_swapchains[i], 0, &imgCount, nullptr);
        m_swapchainImages[i].resize(imgCount, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        xrEnumerateSwapchainImages(m_swapchains[i], imgCount, &imgCount, (XrSwapchainImageBaseHeader*)m_swapchainImages[i].data());

        m_framebuffers[i].resize(imgCount);
        m_depthBuffers[i].resize(imgCount);
        for (uint32_t j = 0; j < imgCount; ++j) {
            glGenFramebuffers(1, &m_framebuffers[i][j]);
            glBindFramebuffer(GL_FRAMEBUFFER, m_framebuffers[i][j]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_swapchainImages[i][j].image, 0);

            // Create and attach depth-stencil renderbuffer
            glGenRenderbuffers(1, &m_depthBuffers[i][j]);
            glBindRenderbuffer(GL_RENDERBUFFER, m_depthBuffers[i][j]);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, scInfo.width, scInfo.height);
            glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_depthBuffers[i][j]);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);

            GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (status != GL_FRAMEBUFFER_COMPLETE) {
                __android_log_print(ANDROID_LOG_ERROR, "MCVR_OpenXR", "Swapchain FBO eye %u img %u incomplete: 0x%X", i, j, status);
            } else {
                __android_log_print(ANDROID_LOG_INFO, "MCVR_OpenXR", "Swapchain FBO eye %u img %u complete with depth/stencil (%ux%u)", i, j, scInfo.width, scInfo.height);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }

    // Create UI Composition Layer Swapchain (1920x1080)
    XrSwapchainCreateInfo uiScInfo{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    uiScInfo.next = nullptr;
    uiScInfo.createFlags = 0;
    uiScInfo.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    uiScInfo.format = GL_RGBA8;
    uiScInfo.sampleCount = 1;
    uiScInfo.width = 1920;
    uiScInfo.height = 1080;
    uiScInfo.faceCount = 1;
    uiScInfo.arraySize = 1;
    uiScInfo.mipCount = 1;

    {
        XrResult uiScResult = xrCreateSwapchain(m_session, &uiScInfo, &m_uiSwapchain);
        if (XR_FAILED(uiScResult)) {
            __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[UI SWAPCHAIN] xrCreateSwapchain FAILED: %d — UI quad layer will not work!", (int)uiScResult);
            m_uiSwapchain = XR_NULL_HANDLE;
        } else {
            __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[UI SWAPCHAIN] xrCreateSwapchain OK (1920x1080 GL_RGBA8)");
        }
    }

    if (m_uiSwapchain != XR_NULL_HANDLE) {
        uint32_t uiImgCount = 0;
        xrEnumerateSwapchainImages(m_uiSwapchain, 0, &uiImgCount, nullptr);
        m_uiSwapchainImages.resize(uiImgCount, {XR_TYPE_SWAPCHAIN_IMAGE_OPENGL_ES_KHR});
        xrEnumerateSwapchainImages(m_uiSwapchain, uiImgCount, &uiImgCount, (XrSwapchainImageBaseHeader*)m_uiSwapchainImages.data());
        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[UI SWAPCHAIN] Got %u swapchain images", uiImgCount);

        m_uiFramebuffers.resize(uiImgCount);
        for (uint32_t j = 0; j < uiImgCount; ++j) {
            glGenFramebuffers(1, &m_uiFramebuffers[j]);
            glBindFramebuffer(GL_FRAMEBUFFER, m_uiFramebuffers[j]);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_uiSwapchainImages[j].image, 0);
            GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
            if (status != GL_FRAMEBUFFER_COMPLETE) {
                __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[UI SWAPCHAIN] FBO %u INCOMPLETE: 0x%X — DrawFullscreenCopy will fail silently!", j, status);
            } else {
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[UI SWAPCHAIN] FBO %u complete (tex=%u)", j, m_uiSwapchainImages[j].image);
            }
            glBindFramebuffer(GL_FRAMEBUFFER, 0);
        }
    }

    // Create persistent blit source FBO once — reused every frame in SubmitUITexture
    glGenFramebuffers(1, &m_uiBlitSrcFBO);

    return true;
}

bool OpenXRContext::Initialize(android_app* app) {
    if (!InitEGL(app)) return false;
    if (!InitInstance(app)) return false;
    if (!InitSession()) return false;
    return true;
}

void OpenXRContext::Shutdown() {
    if (m_uiBlitSrcFBO) {
        glDeleteFramebuffers(1, &m_uiBlitSrcFBO);
        m_uiBlitSrcFBO = 0;
    }
    for (size_t i = 0; i < m_depthBuffers.size(); ++i) {
        for (size_t j = 0; j < m_depthBuffers[i].size(); ++j) {
            if (m_depthBuffers[i][j]) {
                glDeleteRenderbuffers(1, &m_depthBuffers[i][j]);
            }
        }
    }
    m_depthBuffers.clear();

    for (size_t i = 0; i < m_framebuffers.size(); ++i) {
        for (size_t j = 0; j < m_framebuffers[i].size(); ++j) {
            if (m_framebuffers[i][j]) {
                glDeleteFramebuffers(1, &m_framebuffers[i][j]);
            }
        }
    }
    m_framebuffers.clear();

    if (m_session) {
        xrDestroySession(m_session);
        m_session = XR_NULL_HANDLE;
    }
    if (m_instance) {
        xrDestroyInstance(m_instance);
        m_instance = XR_NULL_HANDLE;
    }
}

void OpenXRContext::PollEvents() {
    if (!m_instance) return;

    XrEventDataBuffer eventData;
    eventData.type = XR_TYPE_EVENT_DATA_BUFFER;
    eventData.next = nullptr;

    while (xrPollEvent(m_instance, &eventData) == XR_SUCCESS) {
        switch (eventData.type) {
            case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED: {
                auto* sessionStateChanged = (XrEventDataSessionStateChanged*)&eventData;
                m_sessionState = sessionStateChanged->state;
                LOGI("OpenXR SessionState changed to: %d", (int)m_sessionState);

                if (m_sessionState == XR_SESSION_STATE_READY) {
                    XrSessionBeginInfo beginInfo;
                    beginInfo.type = XR_TYPE_SESSION_BEGIN_INFO;
                    beginInfo.next = nullptr;
                    beginInfo.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                    XrResult res = xrBeginSession(m_session, &beginInfo);
                    if (XR_SUCCEEDED(res)) {
                        m_sessionRunning = true;
                        LOGI("OpenXR Session successfully begun!");
                    } else {
                        LOGE("xrBeginSession failed: %d", res);
                    }
                } else if (m_sessionState == XR_SESSION_STATE_STOPPING) {
                    m_sessionRunning = false;
                    xrEndSession(m_session);
                    LOGI("OpenXR Session stopped");
                } else if (m_sessionState == XR_SESSION_STATE_LOSS_PENDING || m_sessionState == XR_SESSION_STATE_EXITING) {
                    m_sessionRunning = false;
                }
                break;
            }
            default:
                break;
        }
        eventData.type = XR_TYPE_EVENT_DATA_BUFFER;
        eventData.next = nullptr;
    }
}

bool OpenXRContext::BeginFrame() {
    PollEvents();
    if (!m_sessionRunning) return false;
    m_uiTextureSubmitted = false;

    XrFrameWaitInfo waitInfo;
    waitInfo.type = XR_TYPE_FRAME_WAIT_INFO;
    waitInfo.next = nullptr;
    XrResult res = xrWaitFrame(m_session, &waitInfo, &m_frameState);
    if (XR_FAILED(res)) {
        LOGE("xrWaitFrame failed: %d", res);
        return false;
    }

    XrFrameBeginInfo beginInfo;
    beginInfo.type = XR_TYPE_FRAME_BEGIN_INFO;
    beginInfo.next = nullptr;
    res = xrBeginFrame(m_session, &beginInfo);
    if (XR_FAILED(res)) {
        LOGE("xrBeginFrame failed: %d", res);
        return false;
    }

    UpdatePoses(m_frameState.predictedDisplayTime);

    // XR spec: every successful xrBeginFrame MUST be paired with xrEndFrame.
    // When shouldRender==false the compositor is still tracking frame timing; skipping
    // EndFrame causes XR_ERROR_CALL_ORDER_INVALID and eventually session abort.
    if (!m_frameState.shouldRender) {
        XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
        endInfo.type = XR_TYPE_FRAME_END_INFO;
        endInfo.next = nullptr;
        endInfo.displayTime = m_frameState.predictedDisplayTime;
        endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
        endInfo.layerCount = 0;
        endInfo.layers = nullptr;
        xrEndFrame(m_session, &endInfo);
        return false;
    }
    return true;
}

void OpenXRContext::UpdatePoses(XrTime predictedTime) {
    XrViewState viewState{XR_TYPE_VIEW_STATE};
    uint32_t viewCountOutput = 0;
    XrViewLocateInfo locateInfo{XR_TYPE_VIEW_LOCATE_INFO};
    locateInfo.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    locateInfo.displayTime = predictedTime;
    locateInfo.space = m_appSpace;

    XrResult locateResult = xrLocateViews(m_session, &locateInfo, &viewState, (uint32_t)m_views.size(), &viewCountOutput, m_views.data());

    // Guard: only update poses when tracking is valid. During tracking loss viewStateFlags will be 0
    // and pose fields contain garbage — keep the last good pose instead.
    const XrViewStateFlags validFlags = XR_VIEW_STATE_POSITION_VALID_BIT | XR_VIEW_STATE_ORIENTATION_VALID_BIT;
    if (XR_FAILED(locateResult) || !(viewState.viewStateFlags & validFlags)) return;

    if (viewCountOutput > 0) {
        // Average eye positions for center HMD pose
        m_hmdPosition = Vector3(
            (m_views[0].pose.position.x + m_views[1].pose.position.x) * 0.5f,
            (m_views[0].pose.position.y + m_views[1].pose.position.y) * 0.5f,
            (m_views[0].pose.position.z + m_views[1].pose.position.z) * 0.5f
        );
        m_hmdOrientation = Quaternion(
            m_views[0].pose.orientation.x,
            m_views[0].pose.orientation.y,
            m_views[0].pose.orientation.z,
            m_views[0].pose.orientation.w
        );

        Vector3 hmdFwd = m_hmdOrientation.TransformDirection(Vector3(0.0f, 0.0f, -1.0f));
        Vector3 hmdRight = m_hmdOrientation.TransformDirection(Vector3(1.0f, 0.0f, 0.0f));
        Vector3 hmdUp = m_hmdOrientation.TransformDirection(Vector3(0.0f, 1.0f, 0.0f));

        // Sync OpenXR action states
        if (m_sessionRunning && m_actionSet != XR_NULL_HANDLE) {
            XrActiveActionSet activeSet{m_actionSet, XR_NULL_PATH};
            XrActionsSyncInfo syncInfo{XR_TYPE_ACTIONS_SYNC_INFO};
            syncInfo.countActiveActionSets = 1;
            syncInfo.activeActionSets = &activeSet;
            xrSyncActions(m_session, &syncInfo);

            for (int i = 0; i < 2; ++i) {
                XrSpaceLocation loc{XR_TYPE_SPACE_LOCATION};
                loc.next = nullptr;
                XrResult resLoc = xrLocateSpace(m_handSpaces[i], m_appSpace, predictedTime, &loc);

                if (XR_SUCCEEDED(resLoc) &&
                    (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) &&
                    (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
                    m_controllers[i].isActive = true;
                    m_controllers[i].position = Vector3(loc.pose.position.x, loc.pose.position.y, loc.pose.position.z);
                    m_controllers[i].orientation = Quaternion(loc.pose.orientation.x, loc.pose.orientation.y,
                                                              loc.pose.orientation.z, loc.pose.orientation.w);
                    m_controllers[i].forward = m_controllers[i].orientation.TransformDirection(Vector3(0.0f, 0.0f, -1.0f));
                } else {
                    float side = (i == 1) ? 0.22f : -0.22f;
                    m_controllers[i].isActive = true;
                    m_controllers[i].position = m_hmdPosition + (hmdRight * side) - (hmdUp * 0.22f) + (hmdFwd * 0.35f);
                    m_controllers[i].orientation = m_hmdOrientation;
                    m_controllers[i].forward = hmdFwd;
                }

                // Read Trigger (Float)
                XrActionStateFloat trigState{XR_TYPE_ACTION_STATE_FLOAT};
                trigState.next = nullptr;
                XrActionStateGetInfo getTrig{XR_TYPE_ACTION_STATE_GET_INFO};
                getTrig.action = m_triggerAction;
                getTrig.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateFloat(m_session, &getTrig, &trigState);
                m_controllers[i].trigger = trigState.currentState;

                // Read Grip / Squeeze (Float)
                XrActionStateFloat gripState{XR_TYPE_ACTION_STATE_FLOAT};
                gripState.next = nullptr;
                XrActionStateGetInfo getGrip{XR_TYPE_ACTION_STATE_GET_INFO};
                getGrip.action = m_gripAction;
                getGrip.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateFloat(m_session, &getGrip, &gripState);
                m_controllers[i].grip = gripState.currentState;

                // Read Thumbstick (Vector2f)
                XrActionStateVector2f stickState{XR_TYPE_ACTION_STATE_VECTOR2F};
                stickState.next = nullptr;
                XrActionStateGetInfo getStick{XR_TYPE_ACTION_STATE_GET_INFO};
                getStick.action = m_thumbstickAction;
                getStick.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateVector2f(m_session, &getStick, &stickState);
                m_controllers[i].stickX = stickState.currentState.x;
                m_controllers[i].stickY = stickState.currentState.y;

                // Read Button A / X (Boolean)
                XrActionStateBoolean btnAState{XR_TYPE_ACTION_STATE_BOOLEAN};
                btnAState.next = nullptr;
                XrActionStateGetInfo getBtnA{XR_TYPE_ACTION_STATE_GET_INFO};
                getBtnA.action = m_buttonAAction;
                getBtnA.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateBoolean(m_session, &getBtnA, &btnAState);
                m_controllers[i].buttonA = (btnAState.currentState == XR_TRUE);

                // Read Button B / Y (Boolean)
                XrActionStateBoolean btnBState{XR_TYPE_ACTION_STATE_BOOLEAN};
                btnBState.next = nullptr;
                XrActionStateGetInfo getBtnB{XR_TYPE_ACTION_STATE_GET_INFO};
                getBtnB.action = m_buttonBAction;
                getBtnB.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateBoolean(m_session, &getBtnB, &btnBState);
                m_controllers[i].buttonB = (btnBState.currentState == XR_TRUE);

                // Read Stick Click (Boolean)
                XrActionStateBoolean clickState{XR_TYPE_ACTION_STATE_BOOLEAN};
                clickState.next = nullptr;
                XrActionStateGetInfo getClick{XR_TYPE_ACTION_STATE_GET_INFO};
                getClick.action = m_stickClickAction;
                getClick.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateBoolean(m_session, &getClick, &clickState);
                m_controllers[i].stickClick = (clickState.currentState == XR_TRUE);

                // Read Menu Button (Boolean)
                XrActionStateBoolean menuState{XR_TYPE_ACTION_STATE_BOOLEAN};
                menuState.next = nullptr;
                XrActionStateGetInfo getMenu{XR_TYPE_ACTION_STATE_GET_INFO};
                getMenu.action = m_menuAction;
                getMenu.subactionPath = m_handSubactionPaths[i];
                xrGetActionStateBoolean(m_session, &getMenu, &menuState);
                m_controllers[i].buttonMenu = (menuState.currentState == XR_TRUE);
            }
        }
    }
}

void OpenXRContext::RenderEyes(void (*renderCallback)(int eyeIndex, const VREyeView& eyeView)) {
    for (uint32_t eye = 0; eye < 2; ++eye) {
        uint32_t imageIndex = 0;
        XrSwapchainImageAcquireInfo acquireInfo{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XrResult acquireResult = xrAcquireSwapchainImage(m_swapchains[eye], &acquireInfo, &imageIndex);
        if (XR_FAILED(acquireResult)) {
            // Do NOT release — spec says release is only valid after a successful acquire.
            __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[RenderEyes] eye %u: xrAcquireSwapchainImage failed (%d), skipping eye", eye, acquireResult);
            continue;
        }

        XrSwapchainImageWaitInfo waitInfo{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        waitInfo.timeout = 100000000LL; // 100ms — bounded wait prevents permanent render-thread hang
        XrResult waitResult = xrWaitSwapchainImage(m_swapchains[eye], &waitInfo);
        if (XR_FAILED(waitResult)) {
            // Compositor overloaded / session pausing — must still release to avoid deadlock.
            __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[RenderEyes] eye %u: xrWaitSwapchainImage timeout (%d), releasing without render", eye, waitResult);
            XrSwapchainImageReleaseInfo rel{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
            xrReleaseSwapchainImage(m_swapchains[eye], &rel);
            continue;
        }

        VREyeView eyeView;
        eyeView.width  = m_eyeSwapchainWidth[eye];   // actual swapchain size, not native HMD res
        eyeView.height = m_eyeSwapchainHeight[eye];
        eyeView.swapchainFramebuffer = m_framebuffers[eye][imageIndex];

        // Convert OpenXR view pose to View Matrix (world-to-eye transform)
        // Center camera precisely on the player character body (eliminates arbitrary room-space drift/right shift)
        Quaternion q(m_views[eye].pose.orientation.x, m_views[eye].pose.orientation.y,
                     m_views[eye].pose.orientation.z, m_views[eye].pose.orientation.w);
        Vector3 pos(m_views[eye].pose.position.x, m_views[eye].pose.position.y, m_views[eye].pose.position.z);
        Vector3 eyeRelPos(
            pos.x - m_hmdPosition.x,
            pos.y - m_hmdPosition.y,
            pos.z - m_hmdPosition.z
        );
        float bodyYawRad = VRCameraBridge::Instance().GetBodyYaw() * (3.1415926535f / 180.0f);
        eyeView.appViewMatrix = Matrix4::ViewFromOpenXR(q, eyeRelPos);
        eyeView.viewMatrix = eyeView.appViewMatrix * Matrix4::RotationY(bodyYawRad);

        // Convert OpenXR asymmetric FOV to accurate Projection Matrix
        float tanLeft = tanf(m_views[eye].fov.angleLeft);
        float tanRight = tanf(m_views[eye].fov.angleRight);
        float tanDown = tanf(m_views[eye].fov.angleDown);
        float tanUp = tanf(m_views[eye].fov.angleUp);

        float width = tanRight - tanLeft;
        float height = tanUp - tanDown;
        float zNear = 0.12f;
        float zFar = 512.0f;

        memset(eyeView.projectionMatrix.m, 0, sizeof(eyeView.projectionMatrix.m));
        eyeView.projectionMatrix.m[0] = 2.0f / width;
        eyeView.projectionMatrix.m[5] = 2.0f / height;
        eyeView.projectionMatrix.m[8] = (tanRight + tanLeft) / width;
        eyeView.projectionMatrix.m[9] = (tanUp + tanDown) / height;
        eyeView.projectionMatrix.m[10] = -(zFar + zNear) / (zFar - zNear);
        eyeView.projectionMatrix.m[11] = -1.0f;
        eyeView.projectionMatrix.m[14] = -(2.0f * zFar * zNear) / (zFar - zNear);

        RealGLES::BindFramebuffer(GL_FRAMEBUFFER, eyeView.swapchainFramebuffer);
        RealGLES::Viewport(0, 0, eyeView.width, eyeView.height);

        renderCallback((int)eye, eyeView);

        // On Adreno TBDR (Quest 3S), discard depth+stencil attachments before unbinding the eye FBO
        // so the GPU never writes ~40 MB/frame of transient depth data back to system RAM.
        static const GLenum kDiscardDepthStencil[2] = { GL_DEPTH_ATTACHMENT, GL_STENCIL_ATTACHMENT };
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, kDiscardDepthStencil);

        RealGLES::BindFramebuffer(GL_FRAMEBUFFER, 0);

        XrSwapchainImageReleaseInfo releaseInfo{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xrReleaseSwapchainImage(m_swapchains[eye], &releaseInfo);
    }
}

void OpenXRContext::SubmitUITexture(GLuint texture) {
    if (m_uiSwapchain == XR_NULL_HANDLE || texture == 0) return;

    uint32_t imgIndex = 0;
    XrSwapchainImageAcquireInfo acquireInfo{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (XR_FAILED(xrAcquireSwapchainImage(m_uiSwapchain, &acquireInfo, &imgIndex))) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[UI] SubmitUITexture: xrAcquireSwapchainImage FAILED");
        return;
    }

    XrSwapchainImageWaitInfo waitInfo{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    waitInfo.timeout = 100000000LL; // 100 ms — bounded, same as RenderEyes
    XrResult uiWaitResult = xrWaitSwapchainImage(m_uiSwapchain, &waitInfo);
    if (XR_FAILED(uiWaitResult)) {
        __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[UI] SubmitUITexture: xrWaitSwapchainImage failed (%d), releasing", uiWaitResult);
        XrSwapchainImageReleaseInfo rel{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        xrReleaseSwapchainImage(m_uiSwapchain, &rel);
        return;
    }

    // Save GL state
    GLint prevFBO = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    GLint prevViewport[4];
    glGetIntegerv(GL_VIEWPORT, prevViewport);

    // Bind swapchain framebuffer and clear to transparent black
    glBindFramebuffer(GL_FRAMEBUFFER, m_uiFramebuffers[imgIndex]);
    
    glViewport(0, 0, (int)m_uiWidth, (int)m_uiHeight);
    // Use the dlsym pointers: the engine's glWrapper.cpp exports its own `glClearColor`
    // with C linkage, so the plain symbol resolves to that no-op-on-GL wrapper and the
    // following glClear would use the leftover eye-buffer clear colour.
    RealGLES::ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
    RealGLES::Clear(GL_COLOR_BUFFER_BIT);

    // Blit FBO texture to swapchain via glBlitFramebuffer (reuse cached m_uiBlitSrcFBO)
    {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, m_uiBlitSrcFBO);
        glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, m_uiFramebuffers[imgIndex]);
        // The source FBO and OpenXR swapchain are both GLES images. Preserve their
        // texel orientation; reversing either axis mirrors or rotates the UI layer.
        glBlitFramebuffer(0, 0, (int)m_uiWidth, (int)m_uiHeight,
                          0, 0, (int)m_uiWidth, (int)m_uiHeight,
                          GL_COLOR_BUFFER_BIT, GL_LINEAR);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    }

    // Verify draw completed without GL errors
    GLenum glErr = glGetError();
    if (glErr != GL_NO_ERROR) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[UI] DrawFullscreenCopy GL error: 0x%X", glErr);
    }

    // Restore GL state — DrawFullscreenCopy disables GL_DEPTH_TEST; if not restored here
    // all subsequent RenderEyes 3D passes run without depth testing (sky over terrain, etc.)
    glBindFramebuffer(GL_FRAMEBUFFER, prevFBO);
    glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
    glDisable(GL_SCISSOR_TEST);

    XrSwapchainImageReleaseInfo releaseInfo{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    xrReleaseSwapchainImage(m_uiSwapchain, &releaseInfo);

    m_uiTextureSubmitted = true;

    // Log once to confirm the pipeline ran successfully
    static bool s_loggedOnce = false;
    if (!s_loggedOnce) {
        s_loggedOnce = true;
        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[UI] SubmitUITexture SUCCESS: tex=%u → swapchain img=%u → quad layer submitted", texture, imgIndex);
    }
}

void OpenXRContext::EndFrame() {
    XrCompositionLayerProjectionView projViews[2];
    for (int i = 0; i < 2; ++i) {
        projViews[i].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
        projViews[i].next = nullptr;
        projViews[i].pose = m_views[i].pose;
        // Fix ATW: submitted position must match RenderEyes eyeRelPos (HMD-center-relative).
        // RenderEyes subtracts m_hmdPosition so the game engine controls world height.
        projViews[i].pose.position.x -= m_hmdPosition.x;
        projViews[i].pose.position.y -= m_hmdPosition.y;
        projViews[i].pose.position.z -= m_hmdPosition.z;
        projViews[i].fov = m_views[i].fov;
        projViews[i].subImage.swapchain = m_swapchains[i];
        projViews[i].subImage.imageRect.offset = {0, 0};
        projViews[i].subImage.imageRect.extent = {
            (int32_t)m_eyeSwapchainWidth[i],   // must match actual swapchain allocation
            (int32_t)m_eyeSwapchainHeight[i]
        };
        projViews[i].subImage.imageArrayIndex = 0;
    }

    XrCompositionLayerProjection layerProj{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    layerProj.layerFlags = XR_COMPOSITION_LAYER_CORRECT_CHROMATIC_ABERRATION_BIT;
    layerProj.space = m_appSpace;
    layerProj.viewCount = 2;
    layerProj.views = projViews;

    const XrCompositionLayerBaseHeader* layers[2];
    int layerCount = 0;
    layers[layerCount++] = (XrCompositionLayerBaseHeader*)&layerProj;

    XrCompositionLayerQuad quadLayer{XR_TYPE_COMPOSITION_LAYER_QUAD};
    if (m_uiTextureSubmitted) {
        // Use texture alpha: transparent FBO areas (alpha=0) show the 3D scene through.
        // UI elements drawn with solid alpha show correctly; background panorama fills non-transparent areas.
        quadLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
        quadLayer.space = m_appSpace;
        quadLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quadLayer.subImage.swapchain = m_uiSwapchain;
        quadLayer.subImage.imageRect.offset = {0, 0};
        quadLayer.subImage.imageRect.extent = {(int32_t)m_uiWidth, (int32_t)m_uiHeight};
        quadLayer.subImage.imageArrayIndex = 0;
        
        Matrix4 qm = VRGuiRaycast::Instance().GetQuadWorldMatrix();
        // Absolute app-space position. The raycast plane (m_quadCenter) and this layer
        // must agree in the same space, because the laser/reticle is drawn into the eye
        // buffer at (worldHitPos - hmdPos), which the compositor maps back to the same
        // absolute point that this quad occupies. Shifting only one of the two by
        // hmdPos separates the reticle from the panel it is pointing at.
        quadLayer.pose.position = {qm.m[12], qm.m[13], qm.m[14]};
        Quaternion qrot = VRGuiRaycast::Instance().GetQuadOrientation();
        quadLayer.pose.orientation = {qrot.x, qrot.y, qrot.z, qrot.w};
        quadLayer.size.width = VRGuiRaycast::Instance().GetQuadWidth();
        quadLayer.size.height = VRGuiRaycast::Instance().GetQuadHeight();
        
        layers[layerCount++] = (XrCompositionLayerBaseHeader*)&quadLayer;
    }

    XrFrameEndInfo endInfo{XR_TYPE_FRAME_END_INFO};
    endInfo.displayTime = m_frameState.predictedDisplayTime;
    endInfo.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    endInfo.layerCount = layerCount;
    endInfo.layers = layers;

    m_uiTextureSubmitted = false;

    xrEndFrame(m_session, &endInfo);
}
void OpenXRContext::SetAndroidAppState(android_app* appState) {
    app = appState;
}

void OpenXRContext::ShowKeyboard() {
#ifdef __ANDROID__
    if (app && app->activity) {
        ANativeActivity_showSoftInput(app->activity, ANATIVEACTIVITY_SHOW_SOFT_INPUT_IMPLICIT);
    } else {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "Android app state not set or invalid!");
    }
#endif
}
