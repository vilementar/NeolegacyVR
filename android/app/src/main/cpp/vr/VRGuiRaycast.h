// ==============================================================================
// VRGuiRaycast.h - 3D Curved Quad UI & Laser Pointer Raycasting Math
// Translates 6DoF Controller Aim into Legacy Minecraft Screen Touch/Click Events
// ==============================================================================

#pragma once

#include "../stubs/AndroidMaths.h"
#include <GLES3/gl32.h>
#include <vector>
#include <string>

struct RaycastHitResult {
    bool hasHit;
    float distance;
    Vector3 worldHitPos;
    float u; // [0..1]
    float v; // [0..1]
    int screenX; // Legacy screen coordinate
    int screenY;
};

struct VRHotbarSlot {
    int id = 0;
    int count = 0;
    int aux = 0;
    bool isBlock = false;
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 1.0f;
    float v1 = 1.0f;
    bool isTerrain = true;
    char name[64] = {0};
};

struct ControllerPose;

class VRGuiRaycast {
public:
    static VRGuiRaycast& Instance() {
        static VRGuiRaycast s_instance;
        return s_instance;
    }

    void Initialize(int screenWidth = 1920, int screenHeight = 1080);
    
    // Updates quad placement once, anchoring it in world space
    void UpdateQuadTransform(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp);
    void ForceRecenter(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp);
    void RecenterQuad(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp);

    // Raycast calculation: Controller Ray vs 3D Quad Plane
    RaycastHitResult Raycast(const Vector3& rayOrigin, const Vector3& rayDir);

    // Renders a textured 3D quad from an explicit center/orientation/size into
    // the eye buffer. Used for the in-VR keyboard panel (VRKeyboard).
    void RenderTexturedQuad(GLuint texture,
                            const Vector3& center,
                            const Vector3& right,
                            const Vector3& up,
                            float width, float height,
                            const Matrix4& viewProj);
    // Renders the 3D Quad with the captured UI FBO texture into the eye buffer
    void RenderUIQuad(GLuint fboTexture, const Matrix4& viewProj);

    // Renders the laser pointer beam and reticle (menu UI quad)
    void RenderLaserPointer(const Vector3& rayOrigin, const Vector3& rayDir, const RaycastHitResult& hit, const Matrix4& viewProj);
    void RenderLaserPointerRel(const Vector3& relOrigin, const Vector3& relEnd, bool hasHit, const Matrix4& viewProj);

    // Renders right-hand aim beam into the 3D world (for block targeting during gameplay)
    // ctrlPos/ctrlFwd are in HMD-relative space. maxDist is how far the beam extends.
    void RenderWorldAimBeam(const Vector3& ctrlPos, const Vector3& ctrlFwd,
                            const Vector3& hmdPos,
                            float maxDist, const Matrix4& viewProj);

    // Renders 3D player skin hands, left wrist 9-slot HUD (hearts, hunger, exp, hotbar), right hand 3D item, and right wrist tooltip
    void RenderHandsAndWristHUD(
        const ControllerPose& leftCtrl,
        const ControllerPose& rightCtrl,
        GLuint skinTex,
        GLuint widgetTex,
        GLuint iconsTex,
        GLuint terrainTex,
        GLuint itemsTex,
        const Matrix4& viewProj,
        int selectedSlot,
        const VRHotbarSlot* hotbarSlots,
        float health,
        float maxHealth,
        int hunger,
        int level,
        float expProgress,
        int heldItemId,
        int heldItemCount,
        const char* heldItemName,
        const char* heldItemDesc,
        bool isCreative = false,
        float handBrightness = 1.0f
    );

    // Floating chat window that follows the player, transparent, appears only on new messages or typing
    void RenderFloatingChat(
        const Vector3& headPos,
        const Vector3& headFwd,
        const Vector3& headUp,
        const Matrix4& viewProj,
        GLuint logoTex
    );
    void AddChatMessage(const char* sender, const char* text);
    void ToggleChatInput();
    void SubmitChatInput();
    void SetChatInputActive(bool active) { m_chatInputActive = active; }
    bool IsChatInputActive() const { return m_chatInputActive; }
    void AppendChatInputChar(char c);
    void BackspaceChatInput();
    const char* GetChatInputBuffer() const { return m_chatInputBuffer; }

    // Renders centered 3D player inventory with skin model rotating towards cursor (media_1791292017722.png)
    void Render3DPlayerInventory(
        GLuint skinTex,
        GLuint widgetTex,
        GLuint iconsTex,
        const Matrix4& viewProj,
        float cursorNormX,
        float cursorNormY
    );

    // Right-palm control hints (Vivecraft-style "check the time" gesture on right hand).
    // Shown as floating text above the right palm when the player looks at their palm.
    void RenderPalmHints(
        const ControllerPose& rightCtrl,
        const Vector3& hmdPos,
        const Matrix4& viewProj
    );

    Matrix4 GetQuadWorldMatrix() const;
    Quaternion GetQuadOrientation() const { return m_quadOrientation; }
    float GetQuadWidth() const { return m_quadWidth; }
    float GetQuadHeight() const { return m_quadHeight; }

    bool IsMenuOpen() const { return m_menuOpen; }
    void SetMenuOpen(bool open) { m_menuOpen = open; }

    // VR hand rendering control
    static bool IsHandRenderingEnabled() { return s_handRenderingEnabled; }
    static void SetHandRenderingEnabled(bool enabled) { s_handRenderingEnabled = enabled; }

    static bool s_handRenderingEnabled;
private:
    VRGuiRaycast();

    int m_screenWidth;
    int m_screenHeight;
    bool m_menuOpen;
    bool m_quadAnchored;

    // Chat system state
    bool m_chatInputActive;
    char m_chatInputBuffer[256];
    double m_lastChatMessageTime;
    bool m_chatTextureDirty;
    int m_chatBlinkPhase;

    struct ChatMessage {
        std::string sender;
        std::string text;
        double timestamp;
    };
    std::vector<ChatMessage> m_chatMessages;
    GLuint m_chatTex;
    GLuint m_chatVao;
    GLuint m_chatVbo;

    // Tooltip dynamic texture
    GLuint m_tooltipTex;
    std::string m_lastTooltipText;

    // Wrist HUD item name label dynamic texture
    GLuint m_wristLabelTex;
    std::string m_lastWristLabelText;

    // Right-palm hints state
    GLuint m_palmHintTex;
    std::string m_lastRenderedHint;
    int m_palmHintIndex;
    double m_lastHintRotateTime;
    bool m_palmVisible;
    static const int PALM_HINT_COUNT = 12;
    static const char* s_palmHints[PALM_HINT_COUNT];

    // 3D Quad parameters
    Vector3 m_quadCenter;
    Vector3 m_quadNormal;
    Vector3 m_quadRight;
    Vector3 m_quadUp;
    Quaternion m_quadOrientation;
    float m_quadWidth;
    float m_quadHeight;
    float m_quadDistance; // 1.5 meters

    // Mesh buffers for curved quad
    GLuint m_quadVao;
    GLuint m_quadVbo;
    GLuint m_laserVao;
    GLuint m_laserVbo;
    GLuint m_handsVao;
    GLuint m_handsVbo;
    GLuint m_whiteTex;
    GLuint m_shaderProgram;
    GLuint m_laserProgram;
};
