// ==============================================================================
// VRGuiRaycast.cpp - Implementation of Ray-Plane Math & Vivecraft-Style Pointer
// ==============================================================================

#include "VRGuiRaycast.h"
#include "../openxr/OpenXRContext.h"
#include "../stubs/RealGL.h"
#include "../stubs/VRFont8x8.h"
#include "../stubs/MenuTitle_RGBA.h"
#include "../stubs/IggyStubs.h"
#include <vector>
#include <string>
#include <cmath>
#include <cstring>
#include <time.h>
#include <algorithm>
#include <android/log.h>

#define LOG_TAG "MinecraftVR_Raycast"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

// Right-palm VR control hints (shown when player looks at right palm like checking a watch)
// Meta Quest 3 control hints — shown when player looks at right palm ("check the watch")
const char* VRGuiRaycast::s_palmHints[VRGuiRaycast::PALM_HINT_COUNT] = {
    "RIGHT TRIGGER - Break / Attack",
    "LEFT TRIGGER - Place / Use Item",
    "A (Right) - Jump / Fly Up",
    "B (Right) - Drop Item / Back",
    "X (Left) - Open Crafting",
    "Y (Left) - Open Inventory",
    "LEFT STICK - Move",
    "RIGHT STICK X - Turn",
    "RIGHT STICK Y - Hotbar Prev/Next",
    "LEFT GRIP - Sneak / Fly Down",
    "LEFT GRIP + X - Open Chat",
    "LEFT MENU - Pause / Resume",
};

// VR hand rendering control
bool VRGuiRaycast::s_handRenderingEnabled = true;

VRGuiRaycast::VRGuiRaycast()
    : m_screenWidth(1920), m_screenHeight(1080), m_menuOpen(true),
      m_quadAnchored(false),
      m_chatInputActive(false),
      m_lastChatMessageTime(0.0),
      m_chatTextureDirty(true), m_chatBlinkPhase(-1),
      m_quadDistance(1.15f), m_quadWidth(1.60f), m_quadHeight(0.90f),
      m_quadVao(0), m_quadVbo(0), m_laserVao(0), m_laserVbo(0),
      m_handsVao(0), m_handsVbo(0),
      m_chatTex(0), m_chatVao(0), m_chatVbo(0),
      m_tooltipTex(0), m_wristLabelTex(0),
      m_palmHintTex(0), m_palmHintIndex(0),
      m_lastHintRotateTime(0.0), m_palmVisible(false),
      m_shaderProgram(0), m_laserProgram(0) {
    m_quadNormal = Vector3(0.0f, 0.0f, 1.0f);
    m_quadRight = Vector3(1.0f, 0.0f, 0.0f);
    m_quadUp = Vector3(0.0f, 1.0f, 0.0f);
    m_quadCenter = Vector3(0.0f, 0.0f, -m_quadDistance);
    m_quadOrientation = Quaternion(0.0f, 0.0f, 0.0f, 1.0f);
    memset(m_chatInputBuffer, 0, sizeof(m_chatInputBuffer));
}

static GLuint CompileShader(GLenum type, const char* src, const char* name) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);

    GLint success = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
    if (!success) {
        char infoLog[512];
        glGetShaderInfoLog(shader, sizeof(infoLog), nullptr, infoLog);
        LOGE("Failed to compile %s shader: %s", name, infoLog);
        glDeleteShader(shader);
        return 0; // caller must check before calling LinkProgram
    }
    return shader;
}

static GLuint LinkProgram(GLuint vs, GLuint fs, const char* name) {
    if (!vs || !fs) return 0; // skip link if either shader failed to compile
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);

    GLint success = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &success);
    if (!success) {
        char infoLog[512];
        glGetProgramInfoLog(prog, sizeof(infoLog), nullptr, infoLog);
        LOGE("Failed to link %s program: %s", name, infoLog);
        glDeleteProgram(prog);
        return 0; // m_shaderProgram stays 0 → all Render* functions early-out cleanly
    }
    return prog;
}

void VRGuiRaycast::Initialize(int screenWidth, int screenHeight) {
    RealGLES::Init();
    m_screenWidth = screenWidth;
    m_screenHeight = screenHeight;

    // 1. Create shader for textured 3D quad
    const char* vsSrc = 
        "#version 300 es\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 1) in vec2 aTexCoord;\n"
        "uniform mat4 uMVP;\n"
        "out vec2 vTexCoord;\n"
        "void main() {\n"
        "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
        "    vTexCoord = aTexCoord;\n"
        "}\n";

    const char* fsSrc = 
        "#version 300 es\n"
        "precision mediump float;\n"
        "in vec2 vTexCoord;\n"
        "uniform sampler2D uTexture;\n"
        "uniform vec3 uTint;\n"
        "uniform int uCutout;\n"
        "out vec4 FragColor;\n"
        "void main() {\n"
        "    vec4 c = texture(uTexture, vTexCoord);\n"
        "    if (uCutout != 0 && c.a < 0.1) discard;\n"
        "    FragColor = vec4(c.rgb * uTint, c.a);\n"
        "}\n";

    GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc, "Quad VS");
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc, "Quad FS");
    m_shaderProgram = LinkProgram(vs, fs, "Quad Shader");
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (m_shaderProgram) {
        RealGLES::UseProgram(m_shaderProgram);
        glUniform3f(RealGLES::GetUniformLocation(m_shaderProgram, "uTint"), 1.0f, 1.0f, 1.0f);
        RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uCutout"), 0);
    }

    // 2. Create shader for 3D laser pointer
    const char* laserVs = 
        "#version 300 es\n"
        "layout(location = 0) in vec3 aPos;\n"
        "layout(location = 1) in vec4 aColor;\n"
        "uniform mat4 uMVP;\n"
        "out vec4 vColor;\n"
        "void main() {\n"
        "    gl_Position = uMVP * vec4(aPos, 1.0);\n"
        "    vColor = aColor;\n"
        "}\n";

    const char* laserFs = 
        "#version 300 es\n"
        "precision mediump float;\n"
        "in vec4 vColor;\n"
        "out vec4 FragColor;\n"
        "void main() {\n"
        "    FragColor = vColor;\n"
        "}\n";

    GLuint lvs = CompileShader(GL_VERTEX_SHADER, laserVs, "Laser VS");
    GLuint lfs = CompileShader(GL_FRAGMENT_SHADER, laserFs, "Laser FS");
    m_laserProgram = LinkProgram(lvs, lfs, "Laser Shader");
    glDeleteShader(lvs);
    glDeleteShader(lfs);

    // 3. Quad geometry: 16:9 Cinema Quad centered at (0,0,0)
    float halfW = m_quadWidth * 0.5f;
    float halfH = m_quadHeight * 0.5f;

    std::vector<float> vertices = {
        // Front face (visible from player looking towards quad)
        // pos.x, pos.y, pos.z, u, v
        -halfW,  halfH, 0.0f,  0.0f, 0.0f, // Top-Left
        -halfW, -halfH, 0.0f,  0.0f, 1.0f, // Bottom-Left
         halfW, -halfH, 0.0f,  1.0f, 1.0f, // Bottom-Right

        -halfW,  halfH, 0.0f,  0.0f, 0.0f, // Top-Left
         halfW, -halfH, 0.0f,  1.0f, 1.0f, // Bottom-Right
         halfW,  halfH, 0.0f,  1.0f, 0.0f  // Top-Right
    };

    RealGLES::GenVertexArrays(1, &m_quadVao);
    RealGLES::GenBuffers(1, &m_quadVbo);

    RealGLES::BindVertexArray(m_quadVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_quadVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float), vertices.data(), GL_STATIC_DRAW);

    // aPos (location 0)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    // aTexCoord (location 1)
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    RealGLES::BindVertexArray(0);

    // 4. Laser buffers (dynamic draw)
    RealGLES::GenVertexArrays(1, &m_laserVao);
    RealGLES::GenBuffers(1, &m_laserVbo);

    RealGLES::BindVertexArray(m_laserVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_laserVbo);

    // aPos (location 0)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    // aColor (location 1)
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    RealGLES::BindVertexArray(0);

    // 5. Hands & Wrist HUD buffers (dynamic draw)
    RealGLES::GenVertexArrays(1, &m_handsVao);
    RealGLES::GenBuffers(1, &m_handsVbo);

    RealGLES::BindVertexArray(m_handsVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);

    // aPos (location 0)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    // aTexCoord (location 1)
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    RealGLES::BindVertexArray(0);

    // 6. Chat texture and quad buffers (512x256 RGBA)
    RealGLES::GenTextures(1, &m_chatTex);
    RealGLES::BindTexture(GL_TEXTURE_2D, m_chatTex);
    std::vector<uint32_t> blankChat(512 * 256, 0);
    RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 512, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, blankChat.data());
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    RealGLES::GenVertexArrays(1, &m_chatVao);
    RealGLES::GenBuffers(1, &m_chatVbo);
    RealGLES::BindVertexArray(m_chatVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_chatVbo);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);
    RealGLES::BindVertexArray(0);

    // 7. Tooltip dynamic texture (256x128 RGBA)
    RealGLES::GenTextures(1, &m_tooltipTex);
    RealGLES::BindTexture(GL_TEXTURE_2D, m_tooltipTex);
    std::vector<uint32_t> blankTip(256 * 128, 0);
    RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, blankTip.data());
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 8. Wrist HUD item name label dynamic texture (256x64 RGBA)
    RealGLES::GenTextures(1, &m_wristLabelTex);
    RealGLES::BindTexture(GL_TEXTURE_2D, m_wristLabelTex);
    std::vector<uint32_t> blankLabel(256 * 64, 0);
    RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 256, 64, 0, GL_RGBA, GL_UNSIGNED_BYTE, blankLabel.data());
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    // 9. Right-palm hint texture (320x128 RGBA)
    RealGLES::GenTextures(1, &m_palmHintTex);
    RealGLES::BindTexture(GL_TEXTURE_2D, m_palmHintTex);
    std::vector<uint32_t> blankPalm(320 * 128, 0);
    RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 320, 128, 0, GL_RGBA, GL_UNSIGNED_BYTE, blankPalm.data());
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    m_palmHintIndex = 0;
    m_lastHintRotateTime = 0.0;
    m_palmVisible = false;

    LOGI("VR UI Quad, Laser Pointer, Hands, Chat, Tooltip, Wrist Label & Palm Hints initialized successfully.");
}

void VRGuiRaycast::UpdateQuadTransform(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp) {
    if (!m_quadAnchored) {
        RecenterQuad(camPos, camForward, camUp);
        m_quadAnchored = true;
        LOGI("VR UI Quad anchored in front of player at eye level (%.2f, %.2f, %.2f)", m_quadCenter.x, m_quadCenter.y, m_quadCenter.z);
        return;
    }

    // Lazy follow: the panel stays anchored in the world (it does NOT track the head).
    // Only when the user looks more than ~25 degrees away from the panel center does
    // the panel glide back in front of them — smoothed per frame so it never feels
    // rigidly glued to the head and never jitters with micro head movements.
    Vector3 flatFwd = Vector3(camForward.x, 0.0f, camForward.z);
    if (flatFwd.LengthSq() < 1e-4f) return;
    flatFwd = flatFwd.Normalized();

    Vector3 toQuad = Vector3(m_quadCenter.x - camPos.x, 0.0f, m_quadCenter.z - camPos.z);
    if (toQuad.LengthSq() < 1e-4f) return;
    toQuad = toQuad.Normalized();

    if (toQuad.Dot(flatFwd) > 0.9063f) return; // within ~25 deg — hold position

    // Glide towards directly-in-front (~15% per frame at 72 Hz).
    Vector3 target = camPos + flatFwd * m_quadDistance + Vector3(0.0f, -0.10f, 0.0f);
    m_quadCenter = m_quadCenter + (target - m_quadCenter) * 0.15f;

    // Re-face the user after moving.
    Vector3 dir = Vector3(m_quadCenter.x - camPos.x, 0.0f, m_quadCenter.z - camPos.z);
    if (dir.LengthSq() < 1e-4f) return;
    dir = dir.Normalized();
    m_quadNormal = dir * -1.0f;
    m_quadRight = dir.Cross(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
    m_quadUp = Vector3(0.0f, 1.0f, 0.0f);
    float yaw = atan2f(-dir.x, -dir.z);
    m_quadOrientation = Quaternion(0.0f, sinf(yaw * 0.5f), 0.0f, cosf(yaw * 0.5f));
}

void VRGuiRaycast::ForceRecenter(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp) {
    RecenterQuad(camPos, camForward, camUp);
    m_quadAnchored = true;
    LOGI("VR UI Quad re-centered straight in front to (%.2f, %.2f, %.2f)", m_quadCenter.x, m_quadCenter.y, m_quadCenter.z);
}

void VRGuiRaycast::RecenterQuad(const Vector3& camPos, const Vector3& camForward, const Vector3& camUp) {
    // VR UI quad dimensions for comfortable reading on Meta Quest 3.
    // At 1.20m with 2.40m wide quad: text scale 5.0 produces ~1.6 deg/char (well above 1.0 deg threshold).
    // At 2.40m (old), scale 2.0 produced only 0.32 deg/char — 5x below minimum readable.
    // 2.133x1.20m at 1.60m fills ~67 deg of the ~96 deg FOV: large and readable
    // (text scale 5.0 = ~1.6 deg/char) without the panel edges leaving the FOV or
    // being viewed at an oblique angle (2.40m at 1.20m spanned 90 deg -> stretched,
    // clipped edges). Exact 16:9 matches the 1920x1080 UI texture — no aspect stretch.
    m_quadDistance = 1.60f;
    m_quadWidth    = 2.1333f;
    m_quadHeight   = 1.20f;

    Vector3 flatFwd = Vector3(camForward.x, 0.0f, camForward.z).Normalized();
    if (flatFwd.LengthSq() < 1e-4f) flatFwd = Vector3(0.0f, 0.0f, -1.0f);

    Vector3 worldUp = Vector3(0.0f, 1.0f, 0.0f);
    Vector3 right = flatFwd.Cross(worldUp).Normalized();

    // Center quad at eye level (no downward offset — larger quad fills FOV well)
    m_quadCenter = camPos + flatFwd * m_quadDistance + Vector3(0.0f, -0.10f, 0.0f);

    // Normal points directly back towards the camera (quad faces player straight on)
    m_quadNormal = flatFwd * -1.0f;
    m_quadRight = right;
    m_quadUp = worldUp;

    float yaw = atan2f(-flatFwd.x, -flatFwd.z);
    m_quadOrientation = Quaternion(0.0f, sinf(yaw * 0.5f), 0.0f, cosf(yaw * 0.5f));
}

Matrix4 VRGuiRaycast::GetQuadWorldMatrix() const {
    Matrix4 mat;
    mat.m[0] = m_quadRight.x;  mat.m[1] = m_quadRight.y;  mat.m[2] = m_quadRight.z;  mat.m[3] = 0.0f;
    mat.m[4] = m_quadUp.x;     mat.m[5] = m_quadUp.y;     mat.m[6] = m_quadUp.z;     mat.m[7] = 0.0f;
    mat.m[8] = m_quadNormal.x; mat.m[9] = m_quadNormal.y; mat.m[10] = m_quadNormal.z; mat.m[11] = 0.0f;
    mat.m[12] = m_quadCenter.x; mat.m[13] = m_quadCenter.y; mat.m[14] = m_quadCenter.z; mat.m[15] = 1.0f;
    return mat;
}

RaycastHitResult VRGuiRaycast::Raycast(const Vector3& rayOrigin, const Vector3& rayDir) {
    RaycastHitResult result;
    result.hasHit = false;

    float denom = rayDir.Dot(m_quadNormal);
    if (fabsf(denom) < 1e-5f) {
        return result;
    }

    float t = (m_quadCenter - rayOrigin).Dot(m_quadNormal) / denom;
    if (t < 0.05f || t > 10.0f) {
        return result;
    }

    Vector3 hitPos = rayOrigin + rayDir * t;
    Vector3 rel = hitPos - m_quadCenter;

    float localX = rel.Dot(m_quadRight);
    float localY = rel.Dot(m_quadUp);

    float halfW = m_quadWidth * 0.5f;
    float halfH = m_quadHeight * 0.5f;

    if (localX >= -halfW && localX <= halfW && localY >= -halfH && localY <= halfH) {
        result.hasHit = true;
        result.distance = t;
        result.worldHitPos = hitPos;

        // Un-mirrored UV calculation: localX in [-halfW, halfW] maps linearly to u in [0, 1]
        result.u = 0.5f + (localX / m_quadWidth);
        result.v = 0.5f - (localY / m_quadHeight);

        result.screenX = (int)(result.u * (float)m_screenWidth);
        result.screenY = (int)(result.v * (float)m_screenHeight);
    }

    return result;
}

void VRGuiRaycast::RenderUIQuad(GLuint fboTexture, const Matrix4& viewProj) {
    if (!m_menuOpen || fboTexture == 0 || m_shaderProgram == 0) return;

    Matrix4 model = GetQuadWorldMatrix();
    Matrix4 mvp = MatrixMultiplyColMajor(viewProj, model);

    RealGLES::UseProgram(m_shaderProgram);
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_shaderProgram, "uMVP"), 1, GL_FALSE, mvp.m);
    RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uTexture"), 0);

    RealGLES::ActiveTexture(GL_TEXTURE0);
    RealGLES::BindTexture(GL_TEXTURE_2D, fboTexture);

    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Disable(GL_CULL_FACE);
    RealGLES::Disable(GL_DEPTH_TEST);

    RealGLES::BindVertexArray(m_quadVao);
    RealGLES::DrawArrays(GL_TRIANGLES, 0, 6);
    RealGLES::BindVertexArray(0);

    RealGLES::Enable(GL_DEPTH_TEST);
}

void VRGuiRaycast::RenderLaserPointer(const Vector3& rayOrigin, const Vector3& rayDir, const RaycastHitResult& hit, const Matrix4& viewProj) {
    if (m_laserProgram == 0) return;

    Vector3 dir = rayDir.Normalized();
    Vector3 endPos = hit.hasHit ? hit.worldHitPos : (rayOrigin + dir * 3.0f);

    static thread_local std::vector<float> laserVerts;
    laserVerts.clear();
    if (laserVerts.capacity() < 448) laserVerts.reserve(448);

    // Laser beam ray: bright cyan with glowing thickness
    float thickness = 0.003f; // 3mm thick beam
    Vector3 perp1 = m_quadUp * thickness;
    Vector3 perp2 = m_quadRight * thickness;

    // Core beam (Bright White/Cyan)
    laserVerts.insert(laserVerts.end(), { rayOrigin.x, rayOrigin.y, rayOrigin.z, 0.9f, 1.0f, 1.0f, 1.0f });
    laserVerts.insert(laserVerts.end(), { endPos.x, endPos.y, endPos.z, 0.2f, 0.8f, 1.0f, 0.9f });

    // Beam glow lines
    laserVerts.insert(laserVerts.end(), { rayOrigin.x + perp1.x, rayOrigin.y + perp1.y, rayOrigin.z + perp1.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { endPos.x, endPos.y, endPos.z, 0.0f, 0.5f, 1.0f, 0.6f });

    laserVerts.insert(laserVerts.end(), { rayOrigin.x - perp1.x, rayOrigin.y - perp1.y, rayOrigin.z - perp1.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { endPos.x, endPos.y, endPos.z, 0.0f, 0.5f, 1.0f, 0.6f });

    laserVerts.insert(laserVerts.end(), { rayOrigin.x + perp2.x, rayOrigin.y + perp2.y, rayOrigin.z + perp2.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { endPos.x, endPos.y, endPos.z, 0.0f, 0.5f, 1.0f, 0.6f });

    laserVerts.insert(laserVerts.end(), { rayOrigin.x - perp2.x, rayOrigin.y - perp2.y, rayOrigin.z - perp2.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { endPos.x, endPos.y, endPos.z, 0.0f, 0.5f, 1.0f, 0.6f });

    // Reticle cursor circle on UI quad
    if (hit.hasHit) {
        float r = 0.03f; // 3cm reticle circle
        const int ringSegments = 24;
        for (int i = 0; i < ringSegments; ++i) {
            float a0 = (float)i / ringSegments * 6.2831853f;
            float a1 = (float)(i + 1) / ringSegments * 6.2831853f;

            Vector3 p0 = endPos + (m_quadRight * cosf(a0) + m_quadUp * sinf(a0)) * r;
            Vector3 p1 = endPos + (m_quadRight * cosf(a1) + m_quadUp * sinf(a1)) * r;

            laserVerts.insert(laserVerts.end(), { p0.x, p0.y, p0.z, 1.0f, 0.95f, 0.2f, 1.0f });
            laserVerts.insert(laserVerts.end(), { p1.x, p1.y, p1.z, 1.0f, 0.95f, 0.2f, 1.0f });
        }

        // Center crosshair dot
        float cr = 0.008f;
        laserVerts.insert(laserVerts.end(), { endPos.x - cr * m_quadRight.x, endPos.y - cr * m_quadRight.y, endPos.z - cr * m_quadRight.z, 1.0f, 1.0f, 1.0f, 1.0f });
        laserVerts.insert(laserVerts.end(), { endPos.x + cr * m_quadRight.x, endPos.y + cr * m_quadRight.y, endPos.z + cr * m_quadRight.z, 1.0f, 1.0f, 1.0f, 1.0f });
        laserVerts.insert(laserVerts.end(), { endPos.x - cr * m_quadUp.x, endPos.y - cr * m_quadUp.y, endPos.z - cr * m_quadUp.z, 1.0f, 1.0f, 1.0f, 1.0f });
        laserVerts.insert(laserVerts.end(), { endPos.x + cr * m_quadUp.x, endPos.y + cr * m_quadUp.y, endPos.z + cr * m_quadUp.z, 1.0f, 1.0f, 1.0f, 1.0f });
    }

    RealGLES::UseProgram(m_laserProgram);
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_laserProgram, "uMVP"), 1, GL_FALSE, viewProj.m);

    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE); // Additive glowing laser
    RealGLES::Disable(GL_DEPTH_TEST);

    RealGLES::BindVertexArray(m_laserVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_laserVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, laserVerts.size() * sizeof(float), laserVerts.data(), GL_DYNAMIC_DRAW);

    RealGLES::DrawArrays(GL_LINES, 0, (GLsizei)(laserVerts.size() / 7));
    RealGLES::BindVertexArray(0);

    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Enable(GL_DEPTH_TEST);
}

void VRGuiRaycast::RenderLaserPointerRel(const Vector3& relOrigin, const Vector3& relEnd, bool hasHit, const Matrix4& viewProj) {
    if (m_laserProgram == 0) return;

    static thread_local std::vector<float> laserVerts;
    laserVerts.clear();
    if (laserVerts.capacity() < 448) laserVerts.reserve(448);

    float thickness = 0.003f;
    Vector3 perp1 = m_quadUp * thickness;
    Vector3 perp2 = m_quadRight * thickness;

    // Core beam
    laserVerts.insert(laserVerts.end(), { relOrigin.x, relOrigin.y, relOrigin.z, 0.9f, 1.0f, 1.0f, 1.0f });
    laserVerts.insert(laserVerts.end(), { relEnd.x, relEnd.y, relEnd.z, 0.2f, 0.8f, 1.0f, 0.9f });

    // Beam glow lines
    laserVerts.insert(laserVerts.end(), { relOrigin.x + perp1.x, relOrigin.y + perp1.y, relOrigin.z + perp1.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { relEnd.x, relEnd.y, relEnd.z, 0.0f, 0.5f, 1.0f, 0.6f });

    laserVerts.insert(laserVerts.end(), { relOrigin.x - perp1.x, relOrigin.y - perp1.y, relOrigin.z - perp1.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { relEnd.x, relEnd.y, relEnd.z, 0.0f, 0.5f, 1.0f, 0.6f });

    laserVerts.insert(laserVerts.end(), { relOrigin.x + perp2.x, relOrigin.y + perp2.y, relOrigin.z + perp2.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { relEnd.x, relEnd.y, relEnd.z, 0.0f, 0.5f, 1.0f, 0.6f });

    laserVerts.insert(laserVerts.end(), { relOrigin.x - perp2.x, relOrigin.y - perp2.y, relOrigin.z - perp2.z, 0.1f, 0.7f, 1.0f, 0.8f });
    laserVerts.insert(laserVerts.end(), { relEnd.x, relEnd.y, relEnd.z, 0.0f, 0.5f, 1.0f, 0.6f });

    // Precise centered crosshair at the exact raycast hit point on the UI quad.
    if (hasHit) {
        float r = 0.012f;
        const int ringSegments = 16;
        for (int i = 0; i < ringSegments; ++i) {
            float a0 = (float)i / ringSegments * 6.2831853f;
            float a1 = (float)(i + 1) / ringSegments * 6.2831853f;

            Vector3 p0 = relEnd + (m_quadRight * cosf(a0) + m_quadUp * sinf(a0)) * r;
            Vector3 p1 = relEnd + (m_quadRight * cosf(a1) + m_quadUp * sinf(a1)) * r;

            laserVerts.insert(laserVerts.end(), { p0.x, p0.y, p0.z, 0.85f, 0.95f, 1.0f, 0.85f });
            laserVerts.insert(laserVerts.end(), { p1.x, p1.y, p1.z, 0.85f, 0.95f, 1.0f, 0.85f });
        }

        // Exact center '+' crosshair
        float cr = 0.006f;
        laserVerts.insert(laserVerts.end(), { relEnd.x - cr * m_quadRight.x, relEnd.y - cr * m_quadRight.y, relEnd.z - cr * m_quadRight.z, 1.0f, 1.0f, 1.0f, 1.0f });
        laserVerts.insert(laserVerts.end(), { relEnd.x + cr * m_quadRight.x, relEnd.y + cr * m_quadRight.y, relEnd.z + cr * m_quadRight.z, 1.0f, 1.0f, 1.0f, 1.0f });
        laserVerts.insert(laserVerts.end(), { relEnd.x - cr * m_quadUp.x, relEnd.y - cr * m_quadUp.y, relEnd.z - cr * m_quadUp.z, 1.0f, 1.0f, 1.0f, 1.0f });
        laserVerts.insert(laserVerts.end(), { relEnd.x + cr * m_quadUp.x, relEnd.y + cr * m_quadUp.y, relEnd.z + cr * m_quadUp.z, 1.0f, 1.0f, 1.0f, 1.0f });
    }

    RealGLES::UseProgram(m_laserProgram);
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_laserProgram, "uMVP"), 1, GL_FALSE, viewProj.m);

    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE);
    RealGLES::Disable(GL_DEPTH_TEST);

    RealGLES::BindVertexArray(m_laserVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_laserVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, laserVerts.size() * sizeof(float), laserVerts.data(), GL_DYNAMIC_DRAW);

    RealGLES::DrawArrays(GL_LINES, 0, (GLsizei)(laserVerts.size() / 7));
    RealGLES::BindVertexArray(0);

    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Enable(GL_DEPTH_TEST);
}

struct ArmVertex {
    float x, y, z;
    float u, v;
};

static inline uint32_t VRMakeRGBA(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return ((uint32_t)a << 24) | ((uint32_t)b << 16) | ((uint32_t)g << 8) | (uint32_t)r;
}

static double VRGetTimeSeconds() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static inline int ChatGetCharWidth(char c) {
    if (c == ' ' || c == 'I' || c == 't' || c == '!' || c == ':' || c == '.' || c == ';' || c == '\'') return 4;
    if (c == 'i' || c == 'l') return 3;
    if (c == 'f' || c == 'k' || c == 'r') return 5;
    if (c >= 'A' && c <= 'Z') return 6;
    if (c == 'm' || c == 'w' || c == 'M' || c == 'W' || c == '@' || c == '%') return 7;
    return 6;
}

static void ChatDrawChar(uint32_t* pixels, int texW, int texH, int px, int py, char c, uint32_t color, int scale = 1) {
    if (c < 32 || c > 126) return;
    const uint8_t* glyph = s_vrFont8x8[c - 32];
    for (int row = 0; row < 8; ++row) {
        uint8_t bits = glyph[row];
        for (int col = 0; col < 8; ++col) {
            if (bits & (1 << (7 - col))) {
                for (int sy = 0; sy < scale; ++sy) {
                    for (int sx = 0; sx < scale; ++sx) {
                        int x = px + col * scale + sx;
                        int y = py + row * scale + sy;
                        if (x >= 0 && x < texW && y >= 0 && y < texH) {
                            pixels[y * texW + x] = color;
                        }
                    }
                }
            }
        }
    }
}

static void ChatDrawString(uint32_t* pixels, int texW, int texH, int px, int py, const char* str, uint32_t color, int scale = 1, bool shadow = true) {
    if (!str) return;
    int curX = px;
    uint32_t shadowColor = VRMakeRGBA(16, 16, 16, (color >> 24) & 0xFF);
    while (*str) {
        if (*str == '\n') {
            curX = px;
            py += 10 * scale;
        } else {
            int cw = ChatGetCharWidth(*str);
            if (shadow) {
                ChatDrawChar(pixels, texW, texH, curX + 1, py + 1, *str, shadowColor, scale);
            }
            ChatDrawChar(pixels, texW, texH, curX, py, *str, color, scale);
            curX += (cw + 1) * scale;
        }
        str++;
    }
}

static void ChatDrawRect(uint32_t* pixels, int texW, int texH, int x, int y, int w, int h, uint32_t color) {
    int x0 = (x < 0) ? 0 : x;
    int y0 = (y < 0) ? 0 : y;
    int x1 = (x + w > texW) ? texW : x + w;
    int y1 = (y + h > texH) ? texH : y + h;
    for (int py = y0; py < y1; ++py) {
        uint32_t* row = &pixels[py * texW];
        for (int px = x0; px < x1; ++px) {
            row[px] = color;
        }
    }
}

static void BuildArmMesh(std::vector<ArmVertex>& outVerts, const ControllerPose& ctrl, bool isLeft, int skinH) {
    if (!ctrl.isActive) return;

    Vector3 fwd = ctrl.forward.Normalized();
    Vector3 up = ctrl.orientation.TransformDirection(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
    Vector3 right = ctrl.orientation.TransformDirection(Vector3(1.0f, 0.0f, 0.0f)).Normalized();

    // Minecraft player arm proportions: 11cm wide, 11cm deep, 36cm long
    float hw = 0.055f;
    float hd = 0.055f;
    Vector3 handPos = ctrl.position + fwd * 0.04f;
    Vector3 elbowPos = ctrl.position - fwd * 0.32f;

    Vector3 H0 = handPos - right * hw - up * hd;
    Vector3 H1 = handPos + right * hw - up * hd;
    Vector3 H2 = handPos + right * hw + up * hd;
    Vector3 H3 = handPos - right * hw + up * hd;

    Vector3 E0 = elbowPos - right * hw - up * hd;
    Vector3 E1 = elbowPos + right * hw - up * hd;
    Vector3 E2 = elbowPos + right * hw + up * hd;
    Vector3 E3 = elbowPos - right * hw + up * hd;

    auto addQuad = [&](const Vector3& p0, const Vector3& p1, const Vector3& p2, const Vector3& p3,
                       float u0, float v0, float u1, float v1) {
        outVerts.push_back({ p0.x, p0.y, p0.z, u0, v1 });
        outVerts.push_back({ p1.x, p1.y, p1.z, u1, v1 });
        outVerts.push_back({ p2.x, p2.y, p2.z, u1, v0 });
        outVerts.push_back({ p0.x, p0.y, p0.z, u0, v1 });
        outVerts.push_back({ p2.x, p2.y, p2.z, u1, v0 });
        outVerts.push_back({ p3.x, p3.y, p3.z, u0, v0 });
    };

    const float fh = (skinH >= 64) ? 64.0f : 32.0f;
    if (isLeft && skinH >= 64) {
        // Modern 64x64 left-arm UV region at (32, 48)
        addQuad(H0, H1, H2, H3, 36.0f/64.0f, 48.0f/fh, 40.0f/64.0f, 52.0f/fh); // Hand cap
        addQuad(E1, E0, E3, E2, 40.0f/64.0f, 48.0f/fh, 44.0f/64.0f, 52.0f/fh); // Elbow cap
        addQuad(H3, H2, E2, E3, 36.0f/64.0f, 52.0f/fh, 40.0f/64.0f, 64.0f/fh); // Top face
        addQuad(H0, E0, E1, H1, 44.0f/64.0f, 52.0f/fh, 48.0f/64.0f, 64.0f/fh); // Bottom face
        addQuad(H1, E1, E2, H2, 40.0f/64.0f, 52.0f/fh, 44.0f/64.0f, 64.0f/fh); // Inner face
        addQuad(E0, H0, H3, E3, 32.0f/64.0f, 52.0f/fh, 36.0f/64.0f, 64.0f/fh); // Outer face
    } else if (isLeft) {
        // Legacy 64x32 skin: mirror right-arm UVs horizontally
        addQuad(H0, H1, H2, H3, 48.0f/64.0f, 16.0f/fh, 44.0f/64.0f, 20.0f/fh); // Hand cap
        addQuad(E1, E0, E3, E2, 52.0f/64.0f, 16.0f/fh, 48.0f/64.0f, 20.0f/fh); // Elbow cap
        addQuad(H3, H2, E2, E3, 48.0f/64.0f, 20.0f/fh, 44.0f/64.0f, 32.0f/fh); // Top face
        addQuad(H0, E0, E1, H1, 56.0f/64.0f, 20.0f/fh, 52.0f/64.0f, 32.0f/fh); // Bottom face
        addQuad(H1, E1, E2, H2, 52.0f/64.0f, 20.0f/fh, 48.0f/64.0f, 32.0f/fh); // Inner face
        addQuad(E0, H0, H3, E3, 44.0f/64.0f, 20.0f/fh, 40.0f/64.0f, 32.0f/fh); // Outer face
    } else {
        // Right-arm UV region at (40, 16)
        addQuad(H0, H1, H2, H3, 44.0f/64.0f, 16.0f/fh, 48.0f/64.0f, 20.0f/fh); // Hand cap
        addQuad(E1, E0, E3, E2, 48.0f/64.0f, 16.0f/fh, 52.0f/64.0f, 20.0f/fh); // Elbow cap
        addQuad(H3, H2, E2, E3, 44.0f/64.0f, 20.0f/fh, 48.0f/64.0f, 32.0f/fh); // Top face
        addQuad(H0, E0, E1, H1, 52.0f/64.0f, 20.0f/fh, 56.0f/64.0f, 32.0f/fh); // Bottom face
        addQuad(H1, E1, E2, H2, 40.0f/64.0f, 20.0f/fh, 44.0f/64.0f, 32.0f/fh); // Outer face
        addQuad(E0, H0, H3, E3, 48.0f/64.0f, 20.0f/fh, 52.0f/64.0f, 32.0f/fh); // Inner face
    }
}

void VRGuiRaycast::RenderHandsAndWristHUD(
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
    bool isCreative,
    float handBrightness
) {
    // Ręce i wrist HUD rysują się bezpośrednio do bufora oka — nie zależą od FBO Iggy ani od m_menuOpen.
    // Kod wywołujący w main.cpp (showHands) już obsługuje całą logikę kiedy rysować (gra aktywna,
    // gracz żyje, brak menu pauzy). Usunięcie tego guardu naprawia niewidoczność rąk w grze.
    RealGLES::UseProgram(m_shaderProgram);
    GLint locTint = RealGLES::GetUniformLocation(m_shaderProgram, "uTint");
    GLint locCutout = RealGLES::GetUniformLocation(m_shaderProgram, "uCutout");
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_shaderProgram, "uMVP"), 1, GL_FALSE, viewProj.m);
    RealGLES::ActiveTexture(GL_TEXTURE0);
    RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uTexture"), 0);
    glUniform3f(locTint, handBrightness, handBrightness, handBrightness);
    RealGLES::Uniform1i(locCutout, 0);

    // 1. Steve Skin Arms (Left and Right)
    if (skinTex > 0) {
        static GLuint s_cachedSkinTex = 0;
        static int s_cachedSkinH = 64;
        RealGLES::BindTexture(GL_TEXTURE_2D, skinTex);
        if (s_cachedSkinTex != skinTex) {
            GLint texH = 64;
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &texH);
            s_cachedSkinTex = skinTex;
            s_cachedSkinH = (texH == 32) ? 32 : 64;
        }

        std::vector<ArmVertex> armVerts;
        armVerts.reserve(72);
        if (leftCtrl.isActive) BuildArmMesh(armVerts, leftCtrl, true, s_cachedSkinH);
        if (rightCtrl.isActive) BuildArmMesh(armVerts, rightCtrl, false, s_cachedSkinH);

        if (!armVerts.empty()) {
            RealGLES::Enable(GL_DEPTH_TEST);
            RealGLES::DepthMask(GL_TRUE);
            RealGLES::Disable(GL_CULL_FACE);
            RealGLES::Disable(GL_BLEND);

            // Minecraft skins are pixel art — keep GL_NEAREST filtering (matches C4JRender).
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            RealGLES::BindVertexArray(m_handsVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);
            RealGLES::BufferData(GL_ARRAY_BUFFER, armVerts.size() * sizeof(ArmVertex), armVerts.data(), GL_DYNAMIC_DRAW);
            RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)armVerts.size());
        }
    }

    // 2. Left Wrist HUD (Hotbar, Active Selection, Exp Bar, Hearts & Hunger, Item Textures & Name)
    // Keep wrist HUD full-bright (readable in caves and at night).
    glUniform3f(locTint, 1.0f, 1.0f, 1.0f);
    RealGLES::Uniform1i(locCutout, 0);
    if (leftCtrl.isActive) {
        Vector3 fwd = leftCtrl.forward.Normalized();
        Vector3 up = leftCtrl.orientation.TransformDirection(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
        Vector3 right = leftCtrl.orientation.TransformDirection(Vector3(1.0f, 0.0f, 0.0f)).Normalized();

        Vector3 wristHUDPos = leftCtrl.position + up * 0.075f - fwd * 0.04f;
        Vector3 hudRight = right;
        Vector3 hudUp = (up * 0.65f + fwd * 0.75f).Normalized();
        Vector3 hudNorm = (hudRight.Cross(hudUp)).Normalized();

        float w = 0.22f;  // 22 cm width
        float h = 0.032f; // 3.2 cm height
        float slotStep = w / 9.0f;

        auto makeQuadVerts = [&](const Vector3& center, float qw, float qh, float u0, float v0, float u1, float v1, std::vector<ArmVertex>& out) {
            Vector3 P0 = center - hudRight * (qw * 0.5f) - hudUp * (qh * 0.5f);
            Vector3 P1 = center + hudRight * (qw * 0.5f) - hudUp * (qh * 0.5f);
            Vector3 P2 = center + hudRight * (qw * 0.5f) + hudUp * (qh * 0.5f);
            Vector3 P3 = center - hudRight * (qw * 0.5f) + hudUp * (qh * 0.5f);
            out.push_back({ P0.x, P0.y, P0.z, u0, v1 });
            out.push_back({ P1.x, P1.y, P1.z, u1, v1 });
            out.push_back({ P2.x, P2.y, P2.z, u1, v0 });
            out.push_back({ P0.x, P0.y, P0.z, u0, v1 });
            out.push_back({ P2.x, P2.y, P2.z, u1, v0 });
            out.push_back({ P3.x, P3.y, P3.z, u0, v0 });
        };

        // A. 9-slot Hotbar background (widgetTex / gui.png)
        if (widgetTex > 0) {
            std::vector<ArmVertex> widgetVerts;
            widgetVerts.reserve(12);

            // Hotbar background (182x22 in gui.png)
            makeQuadVerts(wristHUDPos, w, h, 0.0f, 0.0f, 182.0f / 256.0f, 22.0f / 256.0f, widgetVerts);

            // Active slot selection box (24x24 in gui.png)
            int slot = (selectedSlot >= 0 && selectedSlot < 9) ? selectedSlot : 0;
            float slotCenterX = -w * 0.5f + (slot + 0.5f) * slotStep;
            float selW = slotStep * (24.0f / 20.0f);
            float selH = h * (24.0f / 22.0f);
            Vector3 selCenter = wristHUDPos + hudRight * slotCenterX + hudNorm * 0.002f;
            makeQuadVerts(selCenter, selW, selH, 0.0f, 22.0f / 256.0f, 24.0f / 256.0f, 44.0f / 256.0f, widgetVerts);

            RealGLES::Enable(GL_BLEND);
            RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            RealGLES::Disable(GL_DEPTH_TEST);
            RealGLES::BindTexture(GL_TEXTURE_2D, widgetTex);
            RealGLES::BindVertexArray(m_handsVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);
            RealGLES::BufferData(GL_ARRAY_BUFFER, widgetVerts.size() * sizeof(ArmVertex), widgetVerts.data(), GL_DYNAMIC_DRAW);
            RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)widgetVerts.size());
        }

        // B. 9-slot Item Icons inside Hotbar (terrainTex / itemsTex)
        if (hotbarSlots) {
            std::vector<ArmVertex> terrainItemVerts;
            std::vector<ArmVertex> itemsItemVerts;
            terrainItemVerts.reserve(54);
            itemsItemVerts.reserve(54);

            float itemIconSize = slotStep * 0.72f;

            for (int i = 0; i < 9; ++i) {
                if (hotbarSlots[i].id > 0) {
                    float slotCenterX = -w * 0.5f + (i + 0.5f) * slotStep;
                    Vector3 itemCenter = wristHUDPos + hudRight * slotCenterX + hudNorm * 0.003f;
                    if (hotbarSlots[i].isTerrain) {
                        makeQuadVerts(itemCenter, itemIconSize, itemIconSize,
                            hotbarSlots[i].u0, hotbarSlots[i].v0, hotbarSlots[i].u1, hotbarSlots[i].v1, terrainItemVerts);
                    } else {
                        makeQuadVerts(itemCenter, itemIconSize, itemIconSize,
                            hotbarSlots[i].u0, hotbarSlots[i].v0, hotbarSlots[i].u1, hotbarSlots[i].v1, itemsItemVerts);
                    }
                }
            }

            RealGLES::Enable(GL_BLEND);
            RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            RealGLES::Disable(GL_DEPTH_TEST);
            RealGLES::BindVertexArray(m_handsVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);

            if (!terrainItemVerts.empty() && terrainTex > 0) {
                RealGLES::BindTexture(GL_TEXTURE_2D, terrainTex);
                RealGLES::BufferData(GL_ARRAY_BUFFER, terrainItemVerts.size() * sizeof(ArmVertex), terrainItemVerts.data(), GL_DYNAMIC_DRAW);
                RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)terrainItemVerts.size());
            }

            if (!itemsItemVerts.empty() && itemsTex > 0) {
                RealGLES::BindTexture(GL_TEXTURE_2D, itemsTex);
                RealGLES::BufferData(GL_ARRAY_BUFFER, itemsItemVerts.size() * sizeof(ArmVertex), itemsItemVerts.data(), GL_DYNAMIC_DRAW);
                RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)itemsItemVerts.size());
            }
        }

        // C. Exp Bar, Hearts and Hunger (iconsTex / icons.png) — hidden in Creative mode (authentic Minecraft)
        float statusYOffset = 0.0f;
        float iconSize = 0.011f;
        if (iconsTex > 0 && !isCreative) {
            std::vector<ArmVertex> iconVerts;
            iconVerts.reserve(120);

            // 1. Exp Bar (182x5)
            float expYOffset = h * 0.5f + 0.004f;
            Vector3 expCenter = wristHUDPos + hudUp * expYOffset;
            float expW = w;
            float expH = 0.006f;
            // Empty exp bar
            makeQuadVerts(expCenter, expW, expH, 0.0f, 64.0f / 256.0f, 182.0f / 256.0f, 69.0f / 256.0f, iconVerts);
            // Filled exp bar
            float clampedExp = std::max(0.0f, std::min(1.0f, expProgress));
            if (clampedExp > 0.01f) {
                float fillW = expW * clampedExp;
                Vector3 fillCenter = expCenter - hudRight * (expW * (1.0f - clampedExp) * 0.5f) + hudNorm * 0.001f;
                makeQuadVerts(fillCenter, fillW, expH, 0.0f, 69.0f / 256.0f, (182.0f * clampedExp) / 256.0f, 74.0f / 256.0f, iconVerts);
            }

            // 2. Health (10 Hearts) on Left side above Exp bar
            statusYOffset = expYOffset + expH * 0.5f + 0.008f;
            Vector3 statusRowCenter = wristHUDPos + hudUp * statusYOffset;

            for (int i = 0; i < 10; ++i) {
                float hx = -0.012f - (9 - i) * (iconSize * 0.95f);
                Vector3 heartPos = statusRowCenter + hudRight * hx;
                // Empty heart background (u 16..25, v 0..9)
                makeQuadVerts(heartPos, iconSize, iconSize, 16.0f / 256.0f, 0.0f, 25.0f / 256.0f, 9.0f / 256.0f, iconVerts);

                int heartVal = (int)health - i * 2;
                if (heartVal >= 2) {
                    // Full heart (u 52..61, v 0..9)
                    Vector3 fPos = heartPos + hudNorm * 0.001f;
                    makeQuadVerts(fPos, iconSize, iconSize, 52.0f / 256.0f, 0.0f, 61.0f / 256.0f, 9.0f / 256.0f, iconVerts);
                } else if (heartVal == 1) {
                    // Half heart (u 61..70, v 0..9)
                    Vector3 fPos = heartPos + hudNorm * 0.001f;
                    makeQuadVerts(fPos, iconSize, iconSize, 61.0f / 256.0f, 0.0f, 70.0f / 256.0f, 9.0f / 256.0f, iconVerts);
                }
            }

            // 3. Hunger (10 Drumsticks) on Right side above Exp bar
            for (int i = 0; i < 10; ++i) {
                float fx = 0.012f + (9 - i) * (iconSize * 0.95f);
                Vector3 foodPos = statusRowCenter + hudRight * fx;
                // Empty drumstick background (u 16..25, v 27..36)
                makeQuadVerts(foodPos, iconSize, iconSize, 16.0f / 256.0f, 27.0f / 256.0f, 25.0f / 256.0f, 36.0f / 256.0f, iconVerts);

                int foodVal = hunger - i * 2;
                if (foodVal >= 2) {
                    // Full drumstick (u 52..61, v 27..36)
                    Vector3 fPos = foodPos + hudNorm * 0.001f;
                    makeQuadVerts(fPos, iconSize, iconSize, 52.0f / 256.0f, 27.0f / 256.0f, 61.0f / 256.0f, 36.0f / 256.0f, iconVerts);
                } else if (foodVal == 1) {
                    // Half drumstick (u 61..70, v 27..36)
                    Vector3 fPos = foodPos + hudNorm * 0.001f;
                    makeQuadVerts(fPos, iconSize, iconSize, 61.0f / 256.0f, 27.0f / 256.0f, 70.0f / 256.0f, 36.0f / 256.0f, iconVerts);
                }
            }

            RealGLES::Enable(GL_BLEND);
            RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            RealGLES::Disable(GL_DEPTH_TEST);
            RealGLES::BindTexture(GL_TEXTURE_2D, iconsTex);
            RealGLES::BindVertexArray(m_handsVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);
            RealGLES::BufferData(GL_ARRAY_BUFFER, iconVerts.size() * sizeof(ArmVertex), iconVerts.data(), GL_DYNAMIC_DRAW);
            RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)iconVerts.size());
        }

        // D. Subtle single-line item name above Left Wrist Hotbar (authentic Minecraft HUD style)
        if (heldItemName != nullptr && heldItemName[0] != '\0' && m_wristLabelTex > 0) {
            std::string labelText = heldItemName;
            if (heldItemCount > 1) {
                labelText += " x" + std::to_string(heldItemCount);
            }
            if (labelText.length() > 38) labelText = labelText.substr(0, 35) + "...";

            if (m_lastWristLabelText != labelText) {
                m_lastWristLabelText = labelText;
                std::vector<uint32_t> labelPixels(256 * 64, 0);

                int strW = 0;
                for (char c : labelText) strW += (ChatGetCharWidth(c) + 1);
                int padX = 8;
                int boxW = std::min(248, strW + padX * 2);
                int boxX = (256 - boxW) / 2;
                ChatDrawRect(labelPixels.data(), 256, 64, boxX, 22, boxW, 20, VRMakeRGBA(0, 0, 0, 145));

                int startX = std::max(boxX + 4, (256 - strW) / 2);
                ChatDrawString(labelPixels.data(), 256, 64, startX, 28, labelText.c_str(), VRMakeRGBA(255, 255, 255, 240), 1, true);

                RealGLES::BindTexture(GL_TEXTURE_2D, m_wristLabelTex);
                RealGLES::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 64, GL_RGBA, GL_UNSIGNED_BYTE, labelPixels.data());
            }

            float labelW = 0.16f; // 16 cm wide
            float labelH = 0.04f; // 4 cm tall
            float labelYOffset = (statusYOffset > 0.0f) ? (statusYOffset + iconSize * 0.5f + 0.022f) : (h * 0.5f + 0.035f);
            Vector3 labelCenter = wristHUDPos + hudUp * labelYOffset + hudNorm * 0.003f;

            std::vector<ArmVertex> labelVerts;
            makeQuadVerts(labelCenter, labelW, labelH, 0.0f, 0.0f, 1.0f, 1.0f, labelVerts);

            RealGLES::Enable(GL_BLEND);
            RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            RealGLES::Disable(GL_DEPTH_TEST);
            RealGLES::BindTexture(GL_TEXTURE_2D, m_wristLabelTex);
            RealGLES::BindVertexArray(m_handsVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);
            RealGLES::BufferData(GL_ARRAY_BUFFER, labelVerts.size() * sizeof(ArmVertex), labelVerts.data(), GL_DYNAMIC_DRAW);
            RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)labelVerts.size());
        }

        // Chat history strip — small bar above the wrist HUD (intuitive like checking a watch)
        // Shows last 3 chat messages. Expands to center when chat is active (see RenderFloatingChat).
        if (!m_chatMessages.empty()) {
            static GLuint s_wristChatTex = 0;
            static std::string s_lastWristChatHash;

            // Build a hash from the last 3 messages to detect changes
            std::string chatHash;
            int nShow = std::min((int)m_chatMessages.size(), 3);
            for (int i = (int)m_chatMessages.size() - nShow; i < (int)m_chatMessages.size(); ++i) {
                chatHash += m_chatMessages[i].sender + ":" + m_chatMessages[i].text + ";";
            }
            if (m_chatInputActive) chatHash += "INPUT";

            if (chatHash != s_lastWristChatHash) {
                s_lastWristChatHash = chatHash;
                const int CW = 384, CH = 80;
                std::vector<uint32_t> px(CW * CH, 0);
                // Background — semi-transparent dark strip
                ChatDrawRect(px.data(), CW, CH, 0, 0, CW, CH, VRMakeRGBA(0, 0, 0, 160));
                ChatDrawRect(px.data(), CW, CH, 0, 0, CW, 2, VRMakeRGBA(100, 200, 255, 200));

                // Draw last 3 messages, newest at bottom
                int baseY = CH - 4;
                const int lineH = 22;
                for (int i = (int)m_chatMessages.size() - 1, row = 0; i >= 0 && row < 3; --i, ++row) {
                    baseY -= lineH;
                    const ChatMessage& msg = m_chatMessages[i];
                    std::string line = "<" + msg.sender + "> " + msg.text;
                    if (line.length() > 40) line = line.substr(0, 37) + "...";
                    ChatDrawString(px.data(), CW, CH, 4, baseY, line.c_str(), VRMakeRGBA(255, 255, 255, 230), 1, true);
                }

                if (m_chatInputActive) {
                    std::string inputLine = "> " + std::string(m_chatInputBuffer) + "_";
                    ChatDrawRect(px.data(), CW, CH, 0, CH - 20, CW, 20, VRMakeRGBA(0, 80, 140, 200));
                    ChatDrawString(px.data(), CW, CH, 4, CH - 18, inputLine.c_str(), VRMakeRGBA(255, 255, 100, 255), 1, false);
                }

                if (s_wristChatTex == 0) {
                    RealGLES::GenTextures(1, &s_wristChatTex);
                    RealGLES::BindTexture(GL_TEXTURE_2D, s_wristChatTex);
                    RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, CW, CH, 0, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                } else {
                    RealGLES::BindTexture(GL_TEXTURE_2D, s_wristChatTex);
                    RealGLES::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, CW, CH, GL_RGBA, GL_UNSIGNED_BYTE, px.data());
                }
            }

            // Position: above wrist HUD slots, anchored to left wrist plane
            float chatStripW = 0.22f;
            float chatStripH = 0.045f;
            float chatYAboveHUD = (h * 0.5f) + 0.08f; // above the hotbar
            Vector3 chatStripCenter = wristHUDPos + hudUp * chatYAboveHUD + hudNorm * 0.004f;

            std::vector<ArmVertex> chatVerts;
            makeQuadVerts(chatStripCenter, chatStripW, chatStripH, 0.0f, 0.0f, 1.0f, 1.0f, chatVerts);

            RealGLES::Enable(GL_BLEND);
            RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            RealGLES::Disable(GL_DEPTH_TEST);
            RealGLES::BindTexture(GL_TEXTURE_2D, s_wristChatTex);
            RealGLES::BindVertexArray(m_chatVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_chatVbo);
            RealGLES::BufferData(GL_ARRAY_BUFFER, chatVerts.size() * sizeof(ArmVertex), chatVerts.data(), GL_DYNAMIC_DRAW);
            RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)chatVerts.size());
        }
    }

    // 3. 3D Held Item in Right Hand (tilted 45 degrees, authentic block cube or tool)
    if (rightCtrl.isActive && heldItemId > 0) {
        std::vector<ArmVertex> itemVerts;
        itemVerts.reserve(36);

        Vector3 fwd = rightCtrl.forward.Normalized();
        Vector3 up = rightCtrl.orientation.TransformDirection(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
        Vector3 right = rightCtrl.orientation.TransformDirection(Vector3(1.0f, 0.0f, 0.0f)).Normalized();

        Vector3 itemPos = rightCtrl.position + fwd * 0.12f + up * 0.075f + right * 0.01f;
        Vector3 iRight = right;
        Vector3 iUp = (up * 0.86f + fwd * 0.50f).Normalized();
        Vector3 iFwd = (iRight.Cross(iUp)).Normalized();

        float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f / 16.0f, v1 = 1.0f / 16.0f;
        bool isBlock = (heldItemId < 256);
        GLuint heldTex = terrainTex;

        if (hotbarSlots && selectedSlot >= 0 && selectedSlot < 9 && hotbarSlots[selectedSlot].id > 0) {
            u0 = hotbarSlots[selectedSlot].u0;
            v0 = hotbarSlots[selectedSlot].v0;
            u1 = hotbarSlots[selectedSlot].u1;
            v1 = hotbarSlots[selectedSlot].v1;
            isBlock = hotbarSlots[selectedSlot].isBlock;
            heldTex = hotbarSlots[selectedSlot].isTerrain ? terrainTex : itemsTex;
        } else {
            int tile = heldItemId;
            float tx = (float)(tile % 16) / 16.0f;
            float ty = (float)(tile / 16) / 16.0f;
            u0 = tx; v0 = ty; u1 = tx + 1.0f / 16.0f; v1 = ty + 1.0f / 16.0f;
        }
        if (heldTex == 0) heldTex = terrainTex;

        if (heldTex > 0) {
            if (!isBlock) {
                // 2D Item (sword, pickaxe, food, torch) upright in right hand with alpha cutout.
                float iw = 0.11f, ih = 0.11f;
                Vector3 P0 = itemPos - iRight * (iw * 0.5f) - iUp * (ih * 0.5f);
                Vector3 P1 = itemPos + iRight * (iw * 0.5f) - iUp * (ih * 0.5f);
                Vector3 P2 = itemPos + iRight * (iw * 0.5f) + iUp * (ih * 0.5f);
                Vector3 P3 = itemPos - iRight * (iw * 0.5f) + iUp * (ih * 0.5f);
                itemVerts.push_back({ P0.x, P0.y, P0.z, u0, v1 });
                itemVerts.push_back({ P1.x, P1.y, P1.z, u1, v1 });
                itemVerts.push_back({ P2.x, P2.y, P2.z, u1, v0 });
                itemVerts.push_back({ P0.x, P0.y, P0.z, u0, v1 });
                itemVerts.push_back({ P2.x, P2.y, P2.z, u1, v0 });
                itemVerts.push_back({ P3.x, P3.y, P3.z, u0, v0 });
            } else {
                // 3D Block cube rotated gently forward for authentic VR readability
                Vector3 bRight = (right * 0.85f + fwd * 0.52f).Normalized();
                Vector3 bUp = up;
                Vector3 bFwd = (bRight.Cross(bUp)).Normalized();
                float s = 0.045f; // 9cm block
                auto addFace = [&](const Vector3& p0, const Vector3& p1, const Vector3& p2, const Vector3& p3) {
                    itemVerts.push_back({ p0.x, p0.y, p0.z, u0, v1 });
                    itemVerts.push_back({ p1.x, p1.y, p1.z, u1, v1 });
                    itemVerts.push_back({ p2.x, p2.y, p2.z, u1, v0 });
                    itemVerts.push_back({ p0.x, p0.y, p0.z, u0, v1 });
                    itemVerts.push_back({ p2.x, p2.y, p2.z, u1, v0 });
                    itemVerts.push_back({ p3.x, p3.y, p3.z, u0, v0 });
                };

                Vector3 c000 = itemPos - bRight * s - bUp * s - bFwd * s;
                Vector3 c100 = itemPos + bRight * s - bUp * s - bFwd * s;
                Vector3 c110 = itemPos + bRight * s + bUp * s - bFwd * s;
                Vector3 c010 = itemPos - bRight * s + bUp * s - bFwd * s;
                Vector3 c001 = itemPos - bRight * s - bUp * s + bFwd * s;
                Vector3 c101 = itemPos + bRight * s - bUp * s + bFwd * s;
                Vector3 c111 = itemPos + bRight * s + bUp * s + bFwd * s;
                Vector3 c011 = itemPos - bRight * s + bUp * s + bFwd * s;

                addFace(c010, c110, c111, c011); // Top
                addFace(c001, c101, c100, c000); // Bottom
                addFace(c001, c011, c111, c101); // Front
                addFace(c100, c110, c010, c000); // Back
                addFace(c100, c101, c111, c110); // Right
                addFace(c000, c010, c011, c001); // Left
            }

            RealGLES::Enable(GL_DEPTH_TEST);
            RealGLES::DepthMask(GL_TRUE);
            RealGLES::Disable(GL_CULL_FACE);
            RealGLES::Enable(GL_BLEND);
            RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glUniform3f(locTint, handBrightness, handBrightness, handBrightness);
            RealGLES::Uniform1i(locCutout, 1);
            RealGLES::BindTexture(GL_TEXTURE_2D, heldTex);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            RealGLES::BindVertexArray(m_handsVao);
            RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_handsVbo);
            RealGLES::BufferData(GL_ARRAY_BUFFER, itemVerts.size() * sizeof(ArmVertex), itemVerts.data(), GL_DYNAMIC_DRAW);
            RealGLES::DrawArrays(GL_TRIANGLES, 0, (GLsizei)itemVerts.size());
            glUniform3f(locTint, 1.0f, 1.0f, 1.0f);
            RealGLES::Uniform1i(locCutout, 0);
        }
    }

    // 4. Custom floating purple tooltip panel removed per user request (clean authentic wrist HUD only).
    (void)heldItemDesc;

    // Przywróć znany stan GL po całej funkcji — zapobiega zanieczyszczeniu dla kolejnych renderów.
    RealGLES::BindVertexArray(0);
    RealGLES::Enable(GL_DEPTH_TEST);
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::Disable(GL_BLEND);
    RealGLES::Enable(GL_CULL_FACE);
}

// Generic textured quad renderer for auxiliary VR panels (e.g. the keyboard).
// Reuses the shared quad shader/program so it composites like other UI quads.
void VRGuiRaycast::RenderTexturedQuad(
    GLuint texture,
    const Vector3& center,
    const Vector3& right,
    const Vector3& up,
    float width, float height,
    const Matrix4& viewProj
) {
    if (texture == 0 || m_shaderProgram == 0) return;

    const Vector3 C0 = center - right * (width * 0.5f) - up * (height * 0.5f);
    const Vector3 C1 = center + right * (width * 0.5f) - up * (height * 0.5f);
    const Vector3 C2 = center + right * (width * 0.5f) + up * (height * 0.5f);
    const Vector3 C3 = center - right * (width * 0.5f) + up * (height * 0.5f);

    ArmVertex verts[6] = {
        { C0.x, C0.y, C0.z, 0.0f, 1.0f },
        { C1.x, C1.y, C1.z, 1.0f, 1.0f },
        { C2.x, C2.y, C2.z, 1.0f, 0.0f },
        { C0.x, C0.y, C0.z, 0.0f, 1.0f },
        { C2.x, C2.y, C2.z, 1.0f, 0.0f },
        { C3.x, C3.y, C3.z, 0.0f, 0.0f }
    };

    RealGLES::UseProgram(m_shaderProgram);
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_shaderProgram, "uMVP"), 1, GL_FALSE, viewProj.m);
    RealGLES::ActiveTexture(GL_TEXTURE0);
    RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uTexture"), 0);

    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Disable(GL_DEPTH_TEST);
    RealGLES::Disable(GL_CULL_FACE);

    RealGLES::BindTexture(GL_TEXTURE_2D, texture);
    RealGLES::BindVertexArray(m_chatVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_chatVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, sizeof(verts), verts, GL_DYNAMIC_DRAW);
    RealGLES::DrawArrays(GL_TRIANGLES, 0, 6);
    RealGLES::BindVertexArray(0);

    RealGLES::Enable(GL_DEPTH_TEST);
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::Disable(GL_BLEND);
    RealGLES::Enable(GL_CULL_FACE);
}
void VRGuiRaycast::RenderFloatingChat(
    const Vector3& headPos,
    const Vector3& headFwd,
    const Vector3& headUp,
    const Matrix4& viewProj,
    GLuint logoTex
) {
    double now = VRGetTimeSeconds();
    bool isVisible = m_chatInputActive || ((now - m_lastChatMessageTime) < 7.0);
    if (!isVisible || m_chatTex == 0) return;

    // 1. Update 512x256 Chat dynamic texture (reuse persistent buffer to eliminate GC / heap lag)
    static std::vector<uint32_t> s_chatPixels(512 * 256, 0);
    const int blinkPhase = m_chatInputActive ? static_cast<int>(now * 2.0) % 2 : -1;
    if (blinkPhase != m_chatBlinkPhase) {
        m_chatTextureDirty = true;
        m_chatBlinkPhase = blinkPhase;
    }
    if (m_chatTextureDirty) {
    std::fill(s_chatPixels.begin(), s_chatPixels.end(), 0);

    // Minecraft-style clean, semi-transparent dark background
    ChatDrawRect(s_chatPixels.data(), 512, 256, 4, 4, 504, 248, VRMakeRGBA(0, 0, 0, 135));
    ChatDrawRect(s_chatPixels.data(), 512, 256, 4, 4, 504, 1, VRMakeRGBA(60, 60, 60, 180));
    ChatDrawRect(s_chatPixels.data(), 512, 256, 4, 251, 504, 1, VRMakeRGBA(60, 60, 60, 180));
    ChatDrawRect(s_chatPixels.data(), 512, 256, 4, 4, 1, 248, VRMakeRGBA(60, 60, 60, 180));
    ChatDrawRect(s_chatPixels.data(), 512, 256, 507, 4, 1, 248, VRMakeRGBA(60, 60, 60, 180));

    int maxLines = m_chatInputActive ? 7 : 8;
    int startIdx = (m_chatMessages.size() > (size_t)maxLines) ? (int)m_chatMessages.size() - maxLines : 0;
    int curY = 14;

    if (m_chatMessages.empty()) {
        ChatDrawString(s_chatPixels.data(), 512, 256, 14, curY, "<System> Minecraft VR Chat", VRMakeRGBA(255, 255, 85, 255), 1, true);
        curY += 22;
        ChatDrawString(s_chatPixels.data(), 512, 256, 14, curY, "<Tip> DPAD Right / Left Stick Click opens Quest Keyboard", VRMakeRGBA(180, 180, 180, 255), 1, true);
    } else {
        for (size_t i = startIdx; i < m_chatMessages.size(); ++i) {
            std::string line = "<" + m_chatMessages[i].sender + "> " + m_chatMessages[i].text;
            uint32_t textColor = VRMakeRGBA(240, 240, 240, 255);
            if (m_chatMessages[i].sender == "System" || m_chatMessages[i].sender == "Minecraft") {
                textColor = VRMakeRGBA(255, 255, 85, 255);
            }
            ChatDrawString(s_chatPixels.data(), 512, 256, 14, curY, line.c_str(), textColor, 1, true);
            curY += 22;
        }
    }

    if (m_chatInputActive) {
        ChatDrawRect(s_chatPixels.data(), 512, 256, 8, 204, 496, 42, VRMakeRGBA(10, 10, 10, 220));
        ChatDrawRect(s_chatPixels.data(), 512, 256, 8, 204, 496, 1, VRMakeRGBA(120, 120, 120, 255));
        ChatDrawRect(s_chatPixels.data(), 512, 256, 8, 245, 496, 1, VRMakeRGBA(120, 120, 120, 255));

        bool blink = ((int)(now * 2.0) % 2) == 0;
        std::string inputLine = "> " + std::string(m_chatInputBuffer) + (blink ? "_" : " ");
        ChatDrawString(s_chatPixels.data(), 512, 256, 16, 212, inputLine.c_str(), VRMakeRGBA(255, 255, 255, 255), 1, true);
        ChatDrawString(s_chatPixels.data(), 512, 256, 16, 230, "[Quest Keyboard Open - Enter = Send, Back = Cancel]", VRMakeRGBA(140, 180, 255, 220), 1, true);
    }

    RealGLES::BindTexture(GL_TEXTURE_2D, m_chatTex);
    RealGLES::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 512, 256, GL_RGBA, GL_UNSIGNED_BYTE, s_chatPixels.data());
    m_chatTextureDirty = false;
    }

    // 2. Render Chat Quad in 3D space: DIRECTLY IN HORIZONTAL CENTER IN FRONT OF PLAYER!
    Vector3 flatFwd = Vector3(headFwd.x, 0.0f, headFwd.z).Normalized();
    if (flatFwd.LengthSq() < 1e-4f) flatFwd = Vector3(0.0f, 0.0f, -1.0f);
    Vector3 headRight = flatFwd.Cross(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
    Vector3 chatUp = Vector3(0.0f, 1.0f, 0.0f);

    // Centered horizontally (NO headRight offset!), comfortable distance 1.15m, eye level slightly down -0.12m
    Vector3 chatPos = headPos + flatFwd * 1.65f - chatUp * 0.38f;
    Vector3 chatRight = headRight;

    float cw = 0.68f;
    float ch = 0.34f;

    Vector3 C0 = chatPos - chatRight * (cw * 0.5f) - chatUp * (ch * 0.5f);
    Vector3 C1 = chatPos + chatRight * (cw * 0.5f) - chatUp * (ch * 0.5f);
    Vector3 C2 = chatPos + chatRight * (cw * 0.5f) + chatUp * (ch * 0.5f);
    Vector3 C3 = chatPos - chatRight * (cw * 0.5f) + chatUp * (ch * 0.5f);

    ArmVertex chatVerts[6] = {
        { C0.x, C0.y, C0.z, 0.0f, 1.0f },
        { C1.x, C1.y, C1.z, 1.0f, 1.0f },
        { C2.x, C2.y, C2.z, 1.0f, 0.0f },
        { C0.x, C0.y, C0.z, 0.0f, 1.0f },
        { C2.x, C2.y, C2.z, 1.0f, 0.0f },
        { C3.x, C3.y, C3.z, 0.0f, 0.0f }
    };

    RealGLES::UseProgram(m_shaderProgram);
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_shaderProgram, "uMVP"), 1, GL_FALSE, viewProj.m);
    RealGLES::ActiveTexture(GL_TEXTURE0);
    RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uTexture"), 0);

    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Disable(GL_DEPTH_TEST);
    RealGLES::Disable(GL_CULL_FACE);

    RealGLES::BindTexture(GL_TEXTURE_2D, m_chatTex);
    RealGLES::BindVertexArray(m_chatVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_chatVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, sizeof(chatVerts), chatVerts, GL_DYNAMIC_DRAW);
    RealGLES::DrawArrays(GL_TRIANGLES, 0, 6);
    RealGLES::BindVertexArray(0);

    RealGLES::Enable(GL_DEPTH_TEST);
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::Disable(GL_BLEND);
    RealGLES::Enable(GL_CULL_FACE);
}

void VRGuiRaycast::AddChatMessage(const char* sender, const char* text) {
    if (!sender || !text) return;
    ChatMessage msg;
    msg.sender = sender;
    msg.text = text;
    msg.timestamp = VRGetTimeSeconds();
    m_chatMessages.push_back(msg);
    if (m_chatMessages.size() > 20) {
        m_chatMessages.erase(m_chatMessages.begin());
    }
    m_lastChatMessageTime = msg.timestamp;
    m_chatTextureDirty = true;
}

void VRGuiRaycast::ToggleChatInput() {
    m_chatInputActive = !m_chatInputActive;
    m_chatTextureDirty = true;
    m_chatBlinkPhase = -1;
    if (m_chatInputActive) {
        m_lastChatMessageTime = VRGetTimeSeconds();
    }
}

void VRGuiRaycast::SubmitChatInput() {
    if (m_chatInputBuffer[0] != '\0') {
        AddChatMessage("Player", m_chatInputBuffer);
        m_chatInputBuffer[0] = '\0';
    }
    m_chatInputActive = false;
    m_chatTextureDirty = true;
    m_chatBlinkPhase = -1;
}

void VRGuiRaycast::AppendChatInputChar(char c) {
    size_t len = strlen(m_chatInputBuffer);
    if (len + 1 < sizeof(m_chatInputBuffer)) {
        m_chatInputBuffer[len] = c;
        m_chatInputBuffer[len + 1] = '\0';
        m_chatTextureDirty = true;
        m_lastChatMessageTime = VRGetTimeSeconds();
    }
}

void VRGuiRaycast::BackspaceChatInput() {
    size_t len = strlen(m_chatInputBuffer);
    if (len > 0) {
        // Remove the complete final UTF-8 code point.
        do { --len; } while (len > 0 && (static_cast<unsigned char>(m_chatInputBuffer[len]) & 0xC0) == 0x80);
        m_chatInputBuffer[len] = '\0';
        m_chatTextureDirty = true;
        m_lastChatMessageTime = VRGetTimeSeconds();
    }
}

void VRGuiRaycast::Render3DPlayerInventory(
    GLuint skinTex,
    GLuint widgetTex,
    GLuint iconsTex,
    const Matrix4& viewProj,
    float cursorNormX,
    float cursorNormY
) {
    // 3D Player Inventory preview helper
}

// ============================================================================
// RenderPalmHints — Vivecraft-style "check the time" right-hand control hints.
//
// Gesture detection: when the right controller's palm normal (controller's "up"
// vector, pointing out of the back of the hand) faces toward the HMD, the
// player is looking at their palm. Show cycling control hints floating above it.
// ============================================================================
void VRGuiRaycast::RenderPalmHints(
    const ControllerPose& rightCtrl,
    const Vector3& hmdPos,
    const Matrix4& viewProj
) {
    if (!rightCtrl.isActive || m_palmHintTex == 0) return;

    // Palm-facing gesture: right-controller "up" = the back-of-hand normal.
    // When the player holds palm up toward their face, this vector points ~toward HMD.
    Vector3 controllerUp = rightCtrl.orientation.TransformDirection(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
    Vector3 toHmd = (hmdPos - rightCtrl.position).Normalized();
    float palmDot = controllerUp.Dot(toHmd);

    // Also require hand to be raised above waist (avoid false positives when crouching)
    bool isLookingAtPalm = (palmDot > 0.55f) && (rightCtrl.position.y > hmdPos.y - 0.5f);

    // Cycle hint every 5 seconds while palm is visible
    double now = VRGetTimeSeconds();
    if (isLookingAtPalm && !m_palmVisible) {
        // Just became visible — start timer
        m_lastHintRotateTime = now;
    }
    m_palmVisible = isLookingAtPalm;

    if (!isLookingAtPalm) return;

    if (now - m_lastHintRotateTime > 5.0) {
        m_palmHintIndex = (m_palmHintIndex + 1) % PALM_HINT_COUNT;
        m_lastHintRotateTime = now;
        m_lastRenderedHint.clear(); // Force texture regen
    }

    const char* hint = s_palmHints[m_palmHintIndex];
    char pageStr[24];
    snprintf(pageStr, sizeof(pageStr), "%d / %d", m_palmHintIndex + 1, PALM_HINT_COUNT);

    // Regenerate texture only when hint content changes
    if (m_lastRenderedHint != hint) {
        m_lastRenderedHint = hint;
        std::vector<uint32_t> pixels(320 * 128, 0);

        // Dark translucent background panel
        ChatDrawRect(pixels.data(), 320, 128, 0, 0, 320, 128, VRMakeRGBA(10, 10, 20, 200));
        // Cyan top accent bar
        ChatDrawRect(pixels.data(), 320, 128, 0, 0, 320, 3, VRMakeRGBA(0, 200, 220, 255));
        // Bottom bar
        ChatDrawRect(pixels.data(), 320, 128, 0, 125, 320, 3, VRMakeRGBA(0, 200, 220, 255));

        // "CONTROLS" header
        ChatDrawString(pixels.data(), 320, 128, 10, 8, "CONTROLS", VRMakeRGBA(0, 220, 255, 255), 1, false);
        // Page counter (top-right)
        ChatDrawString(pixels.data(), 320, 128, 270, 8, pageStr, VRMakeRGBA(160, 160, 160, 255), 1, false);

        // Hint text — split at '-' into action (yellow) and key (white)
        const char* dash = strchr(hint, '-');
        if (dash) {
            // "ACTION - Key" split
            char actionBuf[64]; char keyBuf[64];
            int actionLen = (int)(dash - hint);
            if (actionLen > 63) actionLen = 63;
            strncpy(actionBuf, hint, actionLen);
            actionBuf[actionLen] = '\0';
            // Trim trailing space
            while (actionLen > 0 && actionBuf[actionLen - 1] == ' ') actionBuf[--actionLen] = '\0';

            strncpy(keyBuf, dash + 1, 63); keyBuf[63] = '\0';
            // Trim leading space
            const char* keyTrimmed = keyBuf;
            while (*keyTrimmed == ' ') ++keyTrimmed;

            ChatDrawString(pixels.data(), 320, 128, 10, 45, keyTrimmed, VRMakeRGBA(255, 220, 80, 255), 2, false);
            ChatDrawString(pixels.data(), 320, 128, 10, 98, actionBuf, VRMakeRGBA(200, 200, 200, 255), 1, false);
        } else {
            ChatDrawString(pixels.data(), 320, 128, 10, 55, hint, VRMakeRGBA(255, 220, 80, 255), 2, false);
        }

        RealGLES::BindTexture(GL_TEXTURE_2D, m_palmHintTex);
        RealGLES::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 320, 128, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
    }

    // Position hint quad floating above the palm, tilted to face the player
    Vector3 fwd = rightCtrl.forward.Normalized();
    Vector3 up = controllerUp;
    Vector3 right = fwd.Cross(up).Normalized();

    // Float 12 cm above palm center, lean slightly toward HMD
    Vector3 hintPos = rightCtrl.position + up * 0.12f + fwd * 0.02f;
    // Tilt normal toward HMD so the text is legible
    Vector3 hintNorm = (hmdPos - hintPos).Normalized();
    Vector3 hintUp = up;
    Vector3 hintRight = hintNorm.Cross(hintUp).Normalized();
    // Reorthogonalize up
    hintUp = hintRight.Cross(hintNorm).Normalized();

    const float hw = 0.18f; // 18 cm wide
    const float hh = 0.072f; // 7.2 cm tall (320:128 = 2.5:1)

    Vector3 H0 = hintPos - hintRight * hw * 0.5f - hintUp * hh * 0.5f;
    Vector3 H1 = hintPos + hintRight * hw * 0.5f - hintUp * hh * 0.5f;
    Vector3 H2 = hintPos + hintRight * hw * 0.5f + hintUp * hh * 0.5f;
    Vector3 H3 = hintPos - hintRight * hw * 0.5f + hintUp * hh * 0.5f;

    struct HintVert { float x, y, z, u, v; };
    HintVert hintVerts[6] = {
        { H0.x, H0.y, H0.z, 0.0f, 1.0f },
        { H1.x, H1.y, H1.z, 1.0f, 1.0f },
        { H2.x, H2.y, H2.z, 1.0f, 0.0f },
        { H0.x, H0.y, H0.z, 0.0f, 1.0f },
        { H2.x, H2.y, H2.z, 1.0f, 0.0f },
        { H3.x, H3.y, H3.z, 0.0f, 0.0f },
    };

    // Compute MVP and draw
    float mvp[16];
    const float* vp = viewProj.m;
    // Identity model; MVP = VP * I = VP
    for (int i = 0; i < 16; ++i) mvp[i] = vp[i];

    RealGLES::UseProgram(m_shaderProgram);
    GLint uMVP = RealGLES::GetUniformLocation(m_shaderProgram, "uMVP");
    RealGLES::UniformMatrix4fv(uMVP, 1, GL_FALSE, mvp);

    RealGLES::ActiveTexture(GL_TEXTURE0);
    RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uTexture"), 0);
    RealGLES::BindTexture(GL_TEXTURE_2D, m_palmHintTex);

    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Disable(GL_DEPTH_TEST);
    RealGLES::Disable(GL_CULL_FACE);

    // Re-use the chat VAO/VBO since it has the same 5-float vertex layout
    RealGLES::BindVertexArray(m_chatVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_chatVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, sizeof(hintVerts), hintVerts, GL_DYNAMIC_DRAW);
    RealGLES::DrawArrays(GL_TRIANGLES, 0, 6);
    RealGLES::BindVertexArray(0);

    RealGLES::Enable(GL_DEPTH_TEST);
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::Disable(GL_BLEND);
    RealGLES::Enable(GL_CULL_FACE);
}

// Right-hand world aim beam — orange beam + crosshair, depth-tested (stops at blocks)
void VRGuiRaycast::RenderWorldAimBeam(const Vector3& ctrlPos, const Vector3& ctrlFwd,
                                       const Vector3& hmdPos,
                                       float maxDist, const Matrix4& viewProj) {
    if (m_laserProgram == 0) return;

    Vector3 fwdN  = ctrlFwd.Normalized();
    Vector3 wUp(0.0f, 1.0f, 0.0f);
    Vector3 rght  = fwdN.Cross(wUp).Normalized();
    Vector3 up2   = rght.Cross(fwdN).Normalized();

    Vector3 relO = ctrlPos - hmdPos;
    Vector3 relE = (ctrlPos + fwdN * maxDist) - hmdPos;

    float thick = 0.004f;
    Vector3 ru = up2  * thick;
    Vector3 rr = rght * thick;

    std::vector<float> v;
    v.insert(v.end(), {relO.x, relO.y, relO.z, 1.0f,0.55f,0.05f,0.95f});
    v.insert(v.end(), {relE.x, relE.y, relE.z, 1.0f,0.75f,0.05f,0.20f});
    v.insert(v.end(), {relO.x+ru.x, relO.y+ru.y, relO.z+ru.z, 0.9f,0.35f,0.0f,0.6f});
    v.insert(v.end(), {relE.x,      relE.y,      relE.z,       0.0f,0.0f, 0.0f,0.0f});
    v.insert(v.end(), {relO.x-ru.x, relO.y-ru.y, relO.z-ru.z, 0.9f,0.35f,0.0f,0.6f});
    v.insert(v.end(), {relE.x,      relE.y,      relE.z,       0.0f,0.0f, 0.0f,0.0f});
    float cr = 0.028f;
    v.insert(v.end(), {relE.x-cr*rght.x, relE.y-cr*rght.y, relE.z-cr*rght.z, 1.0f,1.0f,0.2f,1.0f});
    v.insert(v.end(), {relE.x+cr*rght.x, relE.y+cr*rght.y, relE.z+cr*rght.z, 1.0f,1.0f,0.2f,1.0f});
    v.insert(v.end(), {relE.x-cr*up2.x,  relE.y-cr*up2.y,  relE.z-cr*up2.z,  1.0f,1.0f,0.2f,1.0f});
    v.insert(v.end(), {relE.x+cr*up2.x,  relE.y+cr*up2.y,  relE.z+cr*up2.z,  1.0f,1.0f,0.2f,1.0f});

    RealGLES::UseProgram(m_laserProgram);
    RealGLES::UniformMatrix4fv(
        RealGLES::GetUniformLocation(m_laserProgram, "uMVP"), 1, GL_FALSE, viewProj.m);
    RealGLES::Enable(GL_BLEND);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE);
    RealGLES::Enable(GL_DEPTH_TEST);
    RealGLES::DepthMask(GL_FALSE);
    RealGLES::BindVertexArray(m_laserVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_laserVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER,
        (GLsizeiptr)(v.size() * sizeof(float)), v.data(), GL_DYNAMIC_DRAW);
    RealGLES::DrawArrays(GL_LINES, 0, (GLsizei)(v.size() / 7));
    RealGLES::BindVertexArray(0);
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::BlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    RealGLES::Disable(GL_BLEND);
}

