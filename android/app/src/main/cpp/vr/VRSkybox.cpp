// ==============================================================================
// VRSkybox.cpp - 360-degree Stereoscopic Minecraft Skybox / Cubemap Panorama
// ==============================================================================

#include "VRSkybox.h"
#include "../stubs/RealGL.h"
#include "../stubs/stb_image.h"
#include <android/asset_manager.h>
#include <android/log.h>
#include <vector>
#include <cstdio>
#include <cmath>

#define LOG_TAG "MinecraftVR_Skybox"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

extern AAssetManager* g_AssetManager;

VRSkybox::VRSkybox()
    : m_initialized(false),
      m_vao(0), m_vbo(0), m_shaderProgram(0) {
    for (int i = 0; i < 6; ++i) {
        m_textures[i] = 0;
    }
}

VRSkybox::~VRSkybox() {
    if (m_vao) glDeleteVertexArrays(1, &m_vao);
    if (m_vbo) glDeleteBuffers(1, &m_vbo);
    for (int i = 0; i < 6; ++i) {
        if (m_textures[i]) glDeleteTextures(1, &m_textures[i]);
    }
    if (m_shaderProgram) glDeleteProgram(m_shaderProgram);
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
    }
    return shader;
}

static GLuint LinkProgram(GLuint vs, GLuint fs, const char* name) {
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
    }
    return prog;
}

bool VRSkybox::LoadFaceTexture(int faceIndex, const char* assetName) {
    std::vector<uint8_t> fileBytes;

    char numStr[16];
    snprintf(numStr, sizeof(numStr), "%d", faceIndex);

    std::vector<std::string> candidates = {
        std::string("res/1_2_2/title/bg/panorama") + numStr + ".png",
        std::string("title/bg/panorama") + numStr + ".png",
        std::string("Media/res/1_2_2/title/bg/panorama") + numStr + ".png",
        std::string("panorama") + numStr + ".png",
        std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/panorama") + numStr + ".png"
    };

    bool loaded = false;

    // 1. Try AAssetManager
    if (g_AssetManager) {
        for (const auto& cand : candidates) {
            if (cand[0] == '/') continue;
            AAsset* asset = AAssetManager_open(g_AssetManager, cand.c_str(), AASSET_MODE_BUFFER);
            if (asset) {
                size_t len = AAsset_getLength(asset);
                const void* buf = AAsset_getBuffer(asset);
                if (buf && len > 0) {
                    fileBytes.assign((const uint8_t*)buf, (const uint8_t*)buf + len);
                    loaded = true;
                } else if (len > 0) {
                    fileBytes.resize(len);
                    int readBytes = AAsset_read(asset, fileBytes.data(), len);
                    if (readBytes > 0) {
                        fileBytes.resize(readBytes);
                        loaded = true;
                    }
                }
                AAsset_close(asset);
                if (loaded) {
                    LOGI("Loaded skybox face %d from asset: %s (%zu bytes)", faceIndex, cand.c_str(), fileBytes.size());
                    break;
                }
            }
        }
    }

    // 2. Try file system
    if (!loaded) {
        for (const auto& cand : candidates) {
            FILE* f = fopen(cand.c_str(), "rb");
            if (f) {
                fseek(f, 0, SEEK_END);
                long len = ftell(f);
                fseek(f, 0, SEEK_SET);
                if (len > 0) {
                    fileBytes.resize(len);
                    fread(fileBytes.data(), 1, len, f);
                    loaded = true;
                }
                fclose(f);
                if (loaded) {
                    LOGI("Loaded skybox face %d from file: %s (%zu bytes)", faceIndex, cand.c_str(), fileBytes.size());
                    break;
                }
            }
        }
    }

    int w = 0, h = 0, comp = 0;
    unsigned char* decoded = nullptr;
    if (loaded && !fileBytes.empty()) {
        decoded = stbi_load_from_memory(fileBytes.data(), (int)fileBytes.size(), &w, &h, &comp, 4);
    }

    std::vector<uint32_t> fallbackPixels;
    if (!decoded) {
        LOGE("Failed to decode skybox face %d, generating procedural fallback", faceIndex);
        w = 256;
        h = 256;
        fallbackPixels.resize(w * h);
        uint32_t color = (faceIndex == 4) ? 0xFFC09050 : ((faceIndex == 5) ? 0xFF204010 : 0xFF907040);
        std::fill(fallbackPixels.begin(), fallbackPixels.end(), color);
        decoded = (unsigned char*)fallbackPixels.data();
    }

    RealGLES::GenTextures(1, &m_textures[faceIndex]);
    RealGLES::BindTexture(GL_TEXTURE_2D, m_textures[faceIndex]);
    RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, decoded);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    RealGLES::BindTexture(GL_TEXTURE_2D, 0);

    if (decoded && decoded != (unsigned char*)fallbackPixels.data()) {
        stbi_image_free(decoded);
    }

    return true;
}

bool VRSkybox::Initialize() {
    if (m_initialized) return true;

    RealGLES::Init();

    // 1. Shaders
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
        "out vec4 FragColor;\n"
        "void main() {\n"
        "    FragColor = texture(uTexture, vTexCoord);\n"
        "}\n";

    GLuint vs = CompileShader(GL_VERTEX_SHADER, vsSrc, "Skybox VS");
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fsSrc, "Skybox FS");
    m_shaderProgram = LinkProgram(vs, fs, "Skybox Shader");
    glDeleteShader(vs);
    glDeleteShader(fs);

    // 2. Load 6 Faces of Minecraft title panorama
    for (int i = 0; i < 6; ++i) {
        LoadFaceTexture(i, "panorama");
    }

    // 3. Skybox Geometry (Inverted Cube, radius D = 20 meters)
    // 6 faces * 2 triangles * 3 vertices = 36 vertices * 5 floats (x,y,z,u,v)
    const float D = 20.0f;

    std::vector<float> vertices = {
        // Face 0: Front (-Z)
        -D,  D, -D,  0.0f, 0.0f,
        -D, -D, -D,  0.0f, 1.0f,
         D, -D, -D,  1.0f, 1.0f,
        -D,  D, -D,  0.0f, 0.0f,
         D, -D, -D,  1.0f, 1.0f,
         D,  D, -D,  1.0f, 0.0f,

        // Face 1: Right (+X)
         D,  D, -D,  0.0f, 0.0f,
         D, -D, -D,  0.0f, 1.0f,
         D, -D,  D,  1.0f, 1.0f,
         D,  D, -D,  0.0f, 0.0f,
         D, -D,  D,  1.0f, 1.0f,
         D,  D,  D,  1.0f, 0.0f,

        // Face 2: Back (+Z)
         D,  D,  D,  0.0f, 0.0f,
         D, -D,  D,  0.0f, 1.0f,
        -D, -D,  D,  1.0f, 1.0f,
         D,  D,  D,  0.0f, 0.0f,
        -D, -D,  D,  1.0f, 1.0f,
        -D,  D,  D,  1.0f, 0.0f,

        // Face 3: Left (-X)
        -D,  D,  D,  0.0f, 0.0f,
        -D, -D,  D,  0.0f, 1.0f,
        -D, -D, -D,  1.0f, 1.0f,
        -D,  D,  D,  0.0f, 0.0f,
        -D, -D, -D,  1.0f, 1.0f,
        -D,  D, -D,  1.0f, 0.0f,

        // Face 4: Top (+Y)
        -D,  D,  D,  0.0f, 0.0f,
        -D,  D, -D,  0.0f, 1.0f,
         D,  D, -D,  1.0f, 1.0f,
        -D,  D,  D,  0.0f, 0.0f,
         D,  D, -D,  1.0f, 1.0f,
         D,  D,  D,  1.0f, 0.0f,

        // Face 5: Bottom (-Y)
        -D, -D, -D,  0.0f, 0.0f,
        -D, -D,  D,  0.0f, 1.0f,
         D, -D,  D,  1.0f, 1.0f,
        -D, -D, -D,  0.0f, 0.0f,
         D, -D,  D,  1.0f, 1.0f,
         D, -D, -D,  1.0f, 0.0f,
    };

    RealGLES::GenVertexArrays(1, &m_vao);
    RealGLES::GenBuffers(1, &m_vbo);

    RealGLES::BindVertexArray(m_vao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, m_vbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float), vertices.data(), GL_STATIC_DRAW);

    // aPos (location 0)
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)0);
    glEnableVertexAttribArray(0);

    // aTexCoord (location 1)
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), (void*)(3 * sizeof(float)));
    glEnableVertexAttribArray(1);

    RealGLES::BindVertexArray(0);

    m_initialized = true;
    LOGI("VRSkybox initialized successfully with 6 Minecraft panorama faces.");
    return true;
}

void VRSkybox::Render(const Matrix4& projection, const Matrix4& view) {
    if (!m_initialized || m_shaderProgram == 0 || m_vao == 0) return;

    // The panorama must behave like an infinitely distant sky: rotate with the head but
    // never translate with it. The eye view matrix already carries the tracked head
    // rotation AND the eye offset in app space, so:
    //   * keeping the translation made the cube sit at the world origin (or at the old
    //     camera position) and it visibly slid/swam as soon as the player moved;
    //   * adding a separate yaw rotation on top rotated the image twice per head turn.
    // Using the orientation-only view with the cube centred on the eye origin is the
    // standard skybox formulation: rotation tracks the head, position does not.
    Matrix4 rotationOnlyView = view;
    rotationOnlyView.m[12] = 0.0f;
    rotationOnlyView.m[13] = 0.0f;
    rotationOnlyView.m[14] = 0.0f;
    Matrix4 viewProj = MatrixMultiplyColMajor(projection, rotationOnlyView);
    Matrix4 mvp = viewProj;

    // Snapshot state before touching the shader, VAO, texture unit, or depth state.
    GLint oldProgram = 0;
    GLint oldVertexArray = 0;
    GLint oldActiveTexture = GL_TEXTURE0;
    GLint oldTexture2D = 0;
    GLint oldDepthFunc = GL_LESS;
    GLboolean oldDepthWrite = GL_TRUE;
    const GLboolean oldDepthTest = glIsEnabled(GL_DEPTH_TEST);
    const GLboolean oldCullFace = glIsEnabled(GL_CULL_FACE);
    const GLboolean oldBlend = glIsEnabled(GL_BLEND);
    glGetIntegerv(GL_CURRENT_PROGRAM, &oldProgram);
    glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &oldVertexArray);
    glGetIntegerv(GL_ACTIVE_TEXTURE, &oldActiveTexture);
    glGetBooleanv(GL_DEPTH_WRITEMASK, &oldDepthWrite);
    glGetIntegerv(GL_DEPTH_FUNC, &oldDepthFunc);
    RealGLES::ActiveTexture(GL_TEXTURE0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &oldTexture2D);
    RealGLES::ActiveTexture((GLenum)oldActiveTexture);

    RealGLES::UseProgram(m_shaderProgram);
    RealGLES::UniformMatrix4fv(RealGLES::GetUniformLocation(m_shaderProgram, "uMVP"), 1, GL_FALSE, mvp.m);
    RealGLES::Uniform1i(RealGLES::GetUniformLocation(m_shaderProgram, "uTexture"), 0);
    RealGLES::ActiveTexture(GL_TEXTURE0);

    // Depth-sort the six walls instead of relying on draw order.
    //
    // With depth testing disabled (the previous behaviour) the walls are composited in
    // the fixed order 0..5, so whichever wall is drawn last wins every pixel it covers.
    // Because the cube surrounds the eye, that winner changes with head/body movement —
    // which is exactly the reported "panorama flickers through all sides when I move".
    //
    // Enabling GL_LEQUAL depth test + depth write makes the nearest wall win
    // deterministically. The skybox is drawn first into the freshly cleared eye buffer at
    // radius 20, so anything nearer (world geometry, hands) still draws over it.
    //
    // Face culling stays disabled: the winding of these six quads is only correct when
    // viewed from inside, and culling the "back" faces removed every visible wall,
    // leaving a blank/grey background.
    RealGLES::Enable(GL_DEPTH_TEST);
    RealGLES::DepthFunc(GL_LEQUAL);
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::Disable(GL_CULL_FACE);
    RealGLES::Disable(GL_BLEND);

    RealGLES::BindVertexArray(m_vao);

    // Draw 6 faces (each face = 6 vertices)
    for (int i = 0; i < 6; ++i) {
        RealGLES::BindTexture(GL_TEXTURE_2D, m_textures[i]);
        RealGLES::DrawArrays(GL_TRIANGLES, i * 6, 6);
    }

    RealGLES::BindVertexArray(0);
    RealGLES::BindTexture(GL_TEXTURE_2D, 0);

    // Restore state owned by the caller before the game's UI renderer runs.
    RealGLES::DepthMask(oldDepthWrite);
    RealGLES::DepthFunc((GLenum)oldDepthFunc);
    if (oldDepthTest) RealGLES::Enable(GL_DEPTH_TEST);
    else RealGLES::Disable(GL_DEPTH_TEST);
    if (oldCullFace) RealGLES::Enable(GL_CULL_FACE);
    else RealGLES::Disable(GL_CULL_FACE);
    if (oldBlend) RealGLES::Enable(GL_BLEND);
    else RealGLES::Disable(GL_BLEND);
    RealGLES::ActiveTexture(GL_TEXTURE0);
    RealGLES::BindTexture(GL_TEXTURE_2D, (GLuint)oldTexture2D);
    RealGLES::ActiveTexture((GLenum)oldActiveTexture);
    RealGLES::BindVertexArray((GLuint)oldVertexArray);
    RealGLES::UseProgram((GLuint)oldProgram);
}
