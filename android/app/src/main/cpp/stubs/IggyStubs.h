#pragma once

#include "AndroidTypes.h"
#include <GLES3/gl3.h>
#include "iggy.h"
#include "gdraw.h"
#include "iggyexpruntime.h"
#include "iggyperfmon.h"
#include "RealGL.h"
#include "4J_Render_GLES.h"
#include <android/asset_manager.h>
#include <android/log.h>
#include <vector>
#include <string>
#include <cstring>

extern AAssetManager* g_AssetManager;

struct VRLanSessionInfo {
    char name[48];
    char ip[64];
    int port;
    int players;
    int maxPlayers;
    bool joinable;
};
extern std::vector<VRLanSessionInfo> g_lanSessions;
extern int g_lanJoinState;
extern bool g_pendingLanJoin;
extern char g_pendingLanJoinIP[64];
extern int g_pendingLanJoinPort;

class CRIggyVRBridge {
public:
    static CRIggyVRBridge& Instance() {
        static CRIggyVRBridge s_instance;
        return s_instance;
    }

    void InitFBO(int width = 1920, int height = 1080) {
        RealGLES::Init();
        m_uiWidth = width;
        m_uiHeight = height;

        RealGLES::GenFramebuffers(1, &m_fboId);
        RealGLES::BindFramebuffer(GL_FRAMEBUFFER, m_fboId);

        RealGLES::GenTextures(1, &m_fboTexture);
        RealGLES::BindTexture(GL_TEXTURE_2D, m_fboTexture);
        RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, m_uiWidth, m_uiHeight, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        RealGLES::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, m_fboTexture, 0);

        RealGLES::GenRenderbuffers(1, &m_rboDepth);
        RealGLES::BindRenderbuffer(GL_RENDERBUFFER, m_rboDepth);
        RealGLES::RenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, m_uiWidth, m_uiHeight);
        RealGLES::FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, m_rboDepth);

        RealGLES::BindFramebuffer(GL_FRAMEBUFFER, 0);
    }

    void BeginUIRender() {
        if (m_fboId == 0) InitFBO(1920, 1080);
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &m_prevFBO);
        RealGLES::BindFramebuffer(GL_FRAMEBUFFER, m_fboId);
        RealGLES::Viewport(0, 0, m_uiWidth, m_uiHeight);
        glDisable(GL_SCISSOR_TEST);
        // Must go through the dlsym pointers, NOT the plain glClearColor() symbol.
        //
        // neoLegacy/Minecraft.Client/glWrapper.cpp defines its own `glClearColor` with C
        // linkage, which overrides the real GLES entry point for the whole library and
        // hard-codes alpha=1 ("Force alpha=1 to prevent DWM window transparency"). It only
        // updates RenderManager's cached colour - it never touches GL state.
        //
        // Meanwhile the wrapper's `glClear` is `glClear(int)` (mangled _Z7glCleari), so it
        // does NOT intercept GLES' `glClear(GLbitfield)`. The result was: this clear ran
        // with whatever colour RenderEyeCallback last set through RealGLES::ClearColor
        // (0.065,0.075,0.095,1.0 == RGBA 17,19,24,255), painting the UI layer fully
        // opaque. Because the quad layer blends on source alpha, that opaque slab hid the
        // panorama and the entire 3D world behind the menu - the reported "everything is
        // grey, I can't see anything".
        RealGLES::ClearColor(0.0f, 0.0f, 0.0f, 0.0f);
        RealGLES::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    }

    void EndUIRender() {
        C4JRender::Instance().InvalidateTextureCache();
        RealGLES::BindFramebuffer(GL_FRAMEBUFFER, m_prevFBO);
    }

    void UpdateMenu(int cursorX, int cursorY, bool isClicking, bool isAltClicking = false, bool isQuickMoving = false) {
        m_lastCursorX = cursorX;
        m_lastCursorY = cursorY;
        m_justClicked = (isClicking && !m_prevClicking);
        m_justAltClicked = (isAltClicking && !m_prevAltClicking);
        m_justQuickMoved = (isQuickMoving && !m_prevQuickMoving);
        m_lastClicking = isClicking;
        m_prevClicking = isClicking;
        m_prevAltClicking = isAltClicking;
        m_prevQuickMoving = isQuickMoving;
    }

    GLuint GetUITexture() const { return m_fboTexture; }
    int GetWidth() const { return m_uiWidth; }
    int GetHeight() const { return m_uiHeight; }

    static inline uint32_t MakeRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255) {
        return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
    }

    static inline uint32_t ToBE32(uint32_t val) {
        return ((val & 0xFF) << 24) | ((val & 0xFF00) << 8) | ((val >> 8) & 0xFF00) | ((val >> 24) & 0xFF);
    }

    bool SaveUIScreenshot(const char* filename);

private:
    CRIggyVRBridge()
        : m_fboId(0), m_fboTexture(0), m_rboDepth(0),
          m_uiWidth(1920), m_uiHeight(1080), m_prevFBO(0),
          m_lastCursorX(-1), m_lastCursorY(-1), m_lastClicking(false),
          m_prevClicking(false), m_justClicked(false),
          m_snapTurnAngle(45), m_smoothLocomotion(false) {}

public:
    GLuint m_fboId;
    GLuint m_fboTexture;
    GLuint m_rboDepth;
    int m_uiWidth;
    int m_uiHeight;
    GLint m_prevFBO;

    int m_lastCursorX;
    int m_lastCursorY;
    bool m_lastClicking;
    bool m_prevClicking;
    bool m_justClicked;
    bool m_justAltClicked = false;
    bool m_justQuickMoved = false;
    bool m_prevAltClicking = false;
    bool m_prevQuickMoving = false;

    int m_snapTurnAngle;
    bool m_smoothLocomotion;
};

// Legacy compatibility hook (Scaleform archived to <repo_root>/scaleform_archive/).
// Headless Ruffle renders offscreen and composites directly into CRIggyVRBridge's UI FBO.
extern "C" void GFxVRSetUIRenderTarget();
