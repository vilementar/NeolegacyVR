// ==============================================================================
// OpenXRLoaderDynamic.cpp - Dynamic OpenXR Runtime Loader for Meta Quest 3
// ==============================================================================

#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_OPENGL_ES
#include <jni.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl32.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <dlfcn.h>
#include <android/log.h>

static void* s_xrModule = nullptr;

static void* GetXrProc(const char* name) {
    if (!s_xrModule) {
        s_xrModule = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_GLOBAL);
        if (!s_xrModule) {
            s_xrModule = dlopen("/system/lib64/libopenxr_loader.so", RTLD_NOW | RTLD_GLOBAL);
        }
        if (!s_xrModule) {
            s_xrModule = dlopen("/vendor/lib64/libopenxr_loader.so", RTLD_NOW | RTLD_GLOBAL);
        }
        if (s_xrModule) {
            __android_log_print(ANDROID_LOG_INFO, "OpenXRContext", "Successfully loaded OpenXR loader library");
        } else {
            __android_log_print(ANDROID_LOG_WARN, "OpenXRContext", "Could not load libopenxr_loader.so: %s", dlerror());
        }
    }
    if (s_xrModule) {
        return dlsym(s_xrModule, name);
    }
    return nullptr;
}

extern "C" {

XRAPI_ATTR XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function) {
    typedef XrResult (XRAPI_PTR *PFN)(XrInstance, const char*, PFN_xrVoidFunction*);
    static PFN fn = (PFN)GetXrProc("xrGetInstanceProcAddr");
    if (fn) return fn(instance, name, function);
    if (function) *function = (PFN_xrVoidFunction)GetXrProc(name);
    return (function && *function) ? XR_SUCCESS : XR_ERROR_FUNCTION_UNSUPPORTED;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateInstance(const XrInstanceCreateInfo* createInfo, XrInstance* instance) {
    typedef XrResult (XRAPI_PTR *PFN)(const XrInstanceCreateInfo*, XrInstance*);
    static PFN fn = (PFN)GetXrProc("xrCreateInstance");
    return fn ? fn(createInfo, instance) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroyInstance(XrInstance instance) {
    typedef XrResult (XRAPI_PTR *PFN)(XrInstance);
    static PFN fn = (PFN)GetXrProc("xrDestroyInstance");
    return fn ? fn(instance) : XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrGetSystem(XrInstance instance, const XrSystemGetInfo* getInfo, XrSystemId* systemId) {
    typedef XrResult (XRAPI_PTR *PFN)(XrInstance, const XrSystemGetInfo*, XrSystemId*);
    static PFN fn = (PFN)GetXrProc("xrGetSystem");
    return fn ? fn(instance, getInfo, systemId) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateSession(XrInstance instance, const XrSessionCreateInfo* createInfo, XrSession* session) {
    typedef XrResult (XRAPI_PTR *PFN)(XrInstance, const XrSessionCreateInfo*, XrSession*);
    static PFN fn = (PFN)GetXrProc("xrCreateSession");
    return fn ? fn(instance, createInfo, session) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrDestroySession(XrSession session) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession);
    static PFN fn = (PFN)GetXrProc("xrDestroySession");
    return fn ? fn(session) : XR_SUCCESS;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo* createInfo, XrSpace* space) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession, const XrReferenceSpaceCreateInfo*, XrSpace*);
    static PFN fn = (PFN)GetXrProc("xrCreateReferenceSpace");
    return fn ? fn(session, createInfo, space) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateViewConfigurationViews(XrInstance instance, XrSystemId systemId, XrViewConfigurationType viewConfigurationType, uint32_t viewCapacityInput, uint32_t* viewCountOutput, XrViewConfigurationView* views) {
    typedef XrResult (XRAPI_PTR *PFN)(XrInstance, XrSystemId, XrViewConfigurationType, uint32_t, uint32_t*, XrViewConfigurationView*);
    static PFN fn = (PFN)GetXrProc("xrEnumerateViewConfigurationViews");
    return fn ? fn(instance, systemId, viewConfigurationType, viewCapacityInput, viewCountOutput, views) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrCreateSwapchain(XrSession session, const XrSwapchainCreateInfo* createInfo, XrSwapchain* swapchain) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession, const XrSwapchainCreateInfo*, XrSwapchain*);
    static PFN fn = (PFN)GetXrProc("xrCreateSwapchain");
    return fn ? fn(session, createInfo, swapchain) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEnumerateSwapchainImages(XrSwapchain swapchain, uint32_t imageCapacityInput, uint32_t* imageCountOutput, XrSwapchainImageBaseHeader* images) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSwapchain, uint32_t, uint32_t*, XrSwapchainImageBaseHeader*);
    static PFN fn = (PFN)GetXrProc("xrEnumerateSwapchainImages");
    return fn ? fn(swapchain, imageCapacityInput, imageCountOutput, images) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrWaitFrame(XrSession session, const XrFrameWaitInfo* frameWaitInfo, XrFrameState* frameState) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession, const XrFrameWaitInfo*, XrFrameState*);
    static PFN fn = (PFN)GetXrProc("xrWaitFrame");
    return fn ? fn(session, frameWaitInfo, frameState) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrBeginFrame(XrSession session, const XrFrameBeginInfo* frameBeginInfo) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession, const XrFrameBeginInfo*);
    static PFN fn = (PFN)GetXrProc("xrBeginFrame");
    return fn ? fn(session, frameBeginInfo) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrLocateViews(XrSession session, const XrViewLocateInfo* viewLocateInfo, XrViewState* viewState, uint32_t viewCapacityInput, uint32_t* viewCountOutput, XrView* views) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession, const XrViewLocateInfo*, XrViewState*, uint32_t, uint32_t*, XrView*);
    static PFN fn = (PFN)GetXrProc("xrLocateViews");
    return fn ? fn(session, viewLocateInfo, viewState, viewCapacityInput, viewCountOutput, views) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrAcquireSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageAcquireInfo* acquireInfo, uint32_t* index) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSwapchain, const XrSwapchainImageAcquireInfo*, uint32_t*);
    static PFN fn = (PFN)GetXrProc("xrAcquireSwapchainImage");
    return fn ? fn(swapchain, acquireInfo, index) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrWaitSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageWaitInfo* waitInfo) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSwapchain, const XrSwapchainImageWaitInfo*);
    static PFN fn = (PFN)GetXrProc("xrWaitSwapchainImage");
    return fn ? fn(swapchain, waitInfo) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrReleaseSwapchainImage(XrSwapchain swapchain, const XrSwapchainImageReleaseInfo* releaseInfo) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSwapchain, const XrSwapchainImageReleaseInfo*);
    static PFN fn = (PFN)GetXrProc("xrReleaseSwapchainImage");
    return fn ? fn(swapchain, releaseInfo) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

XRAPI_ATTR XrResult XRAPI_CALL xrEndFrame(XrSession session, const XrFrameEndInfo* frameEndInfo) {
    typedef XrResult (XRAPI_PTR *PFN)(XrSession, const XrFrameEndInfo*);
    static PFN fn = (PFN)GetXrProc("xrEndFrame");
    return fn ? fn(session, frameEndInfo) : XR_ERROR_RUNTIME_UNAVAILABLE;
}

} // extern "C"
