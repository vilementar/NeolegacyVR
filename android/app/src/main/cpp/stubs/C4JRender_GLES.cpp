// ==============================================================================
// C4JRender_GLES.cpp - Real OpenGL ES 3.2 Renderer Implementation for 4J Engine
// ==============================================================================

#define C4J_RENDER_GLES_IMPL
#include "4J_Render_GLES.h"
#include <android/log.h>
#include <vector>
#include <cmath>
#include <fstream>
#include <chrono>
#include <memory>
#include <algorithm>
#include <unordered_set>
using namespace std;
#include "ArrayWithLength.h"
#include "FloatBuffer.h"

void glColor3f(float red, float green, float blue) {
    C4JRender::Instance().SetColor(red, green, blue, 1.0f);
}

void glColor4f(float red, float green, float blue, float alpha) {
    C4JRender::Instance().SetColor(red, green, blue, alpha);
}

void glMatrixMode(int mode) {
    C4JRender::Instance().MatrixMode(mode);
}

void glLoadIdentity() {
    C4JRender::Instance().MatrixSetIdentity();
}

void glTranslatef(float x, float y, float z) {
    C4JRender::Instance().MatrixTranslate(x, y, z);
}

void glRotatef(float angle, float x, float y, float z) {
    C4JRender::Instance().MatrixRotate(angle * (3.14159265358979323846f / 180.0f), x, y, z);
}

void glScalef(float x, float y, float z) {
    C4JRender::Instance().MatrixScale(x, y, z);
}

void glPushMatrix() {
    C4JRender::Instance().MatrixPush();
}

void glPopMatrix() {
    C4JRender::Instance().MatrixPop();
}

void glMultMatrixf(const float *matrix) {
    C4JRender::Instance().MatrixMult(const_cast<float *>(matrix));
}

void glOrtho(float left, float right, float bottom, float top, float nearValue, float farValue) {
    C4JRender::Instance().MatrixOrthogonal(left, right, bottom, top, nearValue, farValue);
}

void glGetFloat(int parameter, FloatBuffer *values) {
    if (!values) return;
    memcpy(values->_getDataPointer(), C4JRender::Instance().MatrixGet(parameter), sizeof(float) * 16);
}

void glNewList(int index, int) {
    C4JRender::Instance().CBuffStart(index, true);
}

void glEndList(int) {
    C4JRender::Instance().CBuffEnd();
}

#define LOG_TAG "MCLegacy"

#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif

static const char* s_vertShaderSource = R"(#version 320 es
precision highp float;
precision highp int;

layout(location = 0) in vec3 a_Position;
layout(location = 1) in vec2 a_TexCoord;
layout(location = 2) in vec4 a_Color;
layout(location = 3) in vec3 a_Normal;
layout(location = 4) in vec2 a_LightCoord;

uniform mat4 u_ModelView;
uniform mat4 u_Projection;
uniform mat4 u_TexMatrix;

out vec2 v_TexCoord;
out vec4 v_Color;
out vec3 v_Normal;
out vec3 v_EyePos;
out vec2 v_LightUV;

void main() {
    v_TexCoord = (u_TexMatrix * vec4(a_TexCoord, 0.0, 1.0)).xy;
    v_Color = a_Color;
    v_LightUV = a_LightCoord;
    v_Normal = mat3(u_ModelView) * a_Normal;
    vec4 eyePos = u_ModelView * vec4(a_Position, 1.0);
    v_EyePos = eyePos.xyz;
    gl_Position = u_Projection * eyePos;
}
)";

static const char* s_fragShaderSource = R"(#version 320 es
precision highp float;
precision highp int;
precision lowp sampler2D;

in vec2 v_TexCoord;
in vec4 v_Color;
in vec3 v_Normal;
in vec3 v_EyePos;
in vec2 v_LightUV;

uniform sampler2D u_Texture;
uniform sampler2D u_Lightmap;
uniform int u_UseLightmap;
uniform vec4 u_GlobalColor;
uniform int u_UseTexture;
uniform float u_AlphaCutoff;

uniform int u_FogEnable;
uniform int u_FogMode;
uniform float u_FogStart;
uniform float u_FogEnd;
uniform float u_FogDensity;
uniform vec4 u_FogColor;
uniform int u_LightingEnable;

out vec4 fragColor;

void main() {
    vec4 col = v_Color * u_GlobalColor;
    if (u_UseTexture != 0) {
        col *= texture(u_Texture, v_TexCoord);
    }
    if (u_UseLightmap != 0) {
        col.rgb *= texture(u_Lightmap, v_LightUV).rgb;
    }
    if (u_AlphaCutoff > 0.0 && col.a < u_AlphaCutoff) {
        discard;
    }

    // Directional Lighting for dynamic entities/mobs — use dot() to avoid sqrt
    if (u_LightingEnable != 0 && dot(v_Normal, v_Normal) > 0.01) {
        vec3 norm = normalize(v_Normal);
        const vec3 lightDir = vec3(0.1826, 0.9129, -0.2739); // pre-normalized
        float diff = max(dot(norm, lightDir), 0.0);
        col.rgb *= (0.6 + 0.4 * diff);
    }

    // Fog Calculation (underwater EXP fog or atmospheric LINEAR distance fog)
    if (u_FogEnable != 0) {
        float d = length(v_EyePos);
        float fogFactor;
        if (u_FogMode == 0) {
            fogFactor = clamp(exp(-u_FogDensity * d), 0.0, 1.0);
        } else {
            float fogRange = max(u_FogEnd - u_FogStart, 0.001);
            fogFactor = clamp((u_FogEnd - d) / fogRange, 0.0, 1.0);
        }
        col.rgb = mix(u_FogColor.rgb, col.rgb, fogFactor);
    }

    fragColor = col;
}
)";

static GLuint CompileShader(GLenum type, const char* src) {
    GLuint shader = glCreateShader(type);
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint status = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &status);
    if (!status) {
        char log[1024];
        glGetShaderInfoLog(shader, sizeof(log), nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[SHADER ERROR] Compile failed: %s", log);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint CreateProgram(const char* vSrc, const char* fSrc) {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, vSrc);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fSrc);
    if (!vs || !fs) return 0;
    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    GLint status = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &status);
    if (!status) {
        char log[1024];
        glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[SHADER ERROR] Link failed: %s", log);
        glDeleteProgram(prog);
        return 0;
    }
    glDeleteShader(vs);
    glDeleteShader(fs);
    return prog;
}

C4JRender::C4JRender()
    : m_program(0),
      m_uModelView(-1),
      m_uProjection(-1),
      m_uTexMatrix(-1),
      m_uTexture(-1),
      m_uGlobalColor(-1),
      m_uUseTexture(-1),
      m_uAlphaCutoff(-1),
      m_uFogEnable(-1),
      m_uFogMode(-1),
      m_uFogStart(-1),
      m_uFogEnd(-1),
      m_uFogDensity(-1),
      m_uFogColor(-1),
      m_uLightingEnable(-1),
      m_uLightmap(-1),
      m_uUseLightmap(-1),
      m_dynamicVBO(0),
      m_dynamicVAO(0),
      m_nextCBuffId(1),
      m_initialized(false),
      m_cameraX(0), m_cameraY(0), m_cameraZ(0) {
    m_eyeProjection[0] = Matrix4::Identity();
    m_eyeProjection[1] = Matrix4::Identity();
    m_eyeView[0] = Matrix4::Identity();
    m_eyeView[1] = Matrix4::Identity();
}

void C4JRender::Initialise() {
    InitialiseContext();
}

void C4JRender::InitialiseContext() {
    if (m_initialized) return;
    m_program = CreateProgram(s_vertShaderSource, s_fragShaderSource);
    if (m_program) {
        m_uModelView = glGetUniformLocation(m_program, "u_ModelView");
        m_uProjection = glGetUniformLocation(m_program, "u_Projection");
        m_uTexMatrix = glGetUniformLocation(m_program, "u_TexMatrix");
        m_uTexture = glGetUniformLocation(m_program, "u_Texture");
        m_uGlobalColor = glGetUniformLocation(m_program, "u_GlobalColor");
        m_uUseTexture = glGetUniformLocation(m_program, "u_UseTexture");
        m_uAlphaCutoff = glGetUniformLocation(m_program, "u_AlphaCutoff");
        m_uFogEnable = glGetUniformLocation(m_program, "u_FogEnable");
        m_uFogMode = glGetUniformLocation(m_program, "u_FogMode");
        m_uFogStart = glGetUniformLocation(m_program, "u_FogStart");
        m_uFogEnd = glGetUniformLocation(m_program, "u_FogEnd");
        m_uFogDensity = glGetUniformLocation(m_program, "u_FogDensity");
        m_uFogColor = glGetUniformLocation(m_program, "u_FogColor");
        m_uLightingEnable = glGetUniformLocation(m_program, "u_LightingEnable");
        m_uLightmap = glGetUniformLocation(m_program, "u_Lightmap");
        m_uUseLightmap = glGetUniformLocation(m_program, "u_UseLightmap");

        glGenBuffers(1, &m_dynamicVBO);
        glGenVertexArrays(1, &m_dynamicVAO);

        // 1x1 solid white fallback texture (from LegacyMCPE/MCLCE-Android) so
        // GLES never samples incomplete texture 0.
        glGenTextures(1, &m_defaultWhiteTex);
        glBindTexture(GL_TEXTURE_2D, m_defaultWhiteTex);
        const uint8_t white[4] = { 255, 255, 255, 255 };
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, white);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glBindTexture(GL_TEXTURE_2D, 0);

        // Query 16x Anisotropic Filtering support (GL_EXT_texture_filter_anisotropic)
        #ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
        #define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
        #endif
        #ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
        #define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
        #endif
        extern float g_maxAnisotropy;
        const char* exts = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
        if (exts && strstr(exts, "GL_EXT_texture_filter_anisotropic")) {
            float maxA = 1.0f;
            glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maxA);
            g_maxAnisotropy = std::min(16.0f, std::max(1.0f, maxA));
        } else {
            g_maxAnisotropy = 1.0f;
        }

        m_initialized = true;
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[RENDER INIT] C4JRender GLES 3.2 shader & buffers initialized successfully (prog=%u, aniso=%.1fx)", m_program, g_maxAnisotropy);
    } else {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[RENDER INIT FAIL] Failed to initialize C4JRender GLES shaders!");
    }
}

void C4JRender::StartFrame() {}
void C4JRender::Present() {}
void C4JRender::Tick() {}
void C4JRender::UpdateGamma(unsigned short usGamma) {}

float g_maxAnisotropy = 1.0f;
static std::unordered_set<GLuint> s_liveTextures;
static std::unordered_set<GLuint> s_mipmappedTextures;
// Per-texture state cache to avoid redundant glTexParameteri driver calls.
// Bit 0 = params initialized, Bit 1 = lightmap (LINEAR + CLAMP)
static std::unordered_map<GLuint, uint8_t> s_texParamCache;
static std::unordered_map<GLuint, std::pair<int, int>> s_gpuTexSize;
static uint64_t s_glStateGen = 1;
static GLuint s_boundTexLayer[4] = {0, 0, 0, 0};

int C4JRender::TextureCreate() {
    GLuint tex = 0;
    glActiveTexture(GL_TEXTURE0);
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    // Minecraft pixel-art: NEAREST mag prevents blurry skins/mobs when magnified
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glBindTexture(GL_TEXTURE_2D, 0);
    s_boundTexLayer[0] = 0;
    if (tex != 0) s_liveTextures.insert(tex);
    return (int)tex;
}

void C4JRender::InvalidateTextureCache() noexcept {
    // Zeros every cached layer so the next TextureBind() call will unconditionally
    // re-issue glBindTexture, preventing stale cache after external bind (e.g. IggyRenderGLES).
    memset(s_boundTexLayer, 0, sizeof(s_boundTexLayer));
    ++s_glStateGen;
}

void C4JRender::TextureFree(int idx) {
    if (idx > 0) {
        GLuint tex = (GLuint)idx;
        s_texParamCache.erase(tex);
        s_mipmappedTextures.erase(tex);
        s_gpuTexSize.erase(tex);
        s_liveTextures.erase(tex);
        for (int i = 0; i < 4; ++i) {
            if (s_boundTexLayer[i] == tex) s_boundTexLayer[i] = 0;
        }
        glDeleteTextures(1, &tex);
    }
}

void* C4JRender::TextureGetTexture(int idx) {
    return idx > 0 && s_liveTextures.find(static_cast<GLuint>(idx)) != s_liveTextures.end()
        ? reinterpret_cast<void*>(static_cast<intptr_t>(idx))
        : nullptr;
}

void C4JRender::TextureBind(int idx) {
    m_currentTexture = idx;
    if (idx > 0) m_lastValidTexture = idx;
    glActiveTexture(GL_TEXTURE0);
    GLuint tex = (idx < 0) ? 0 : (GLuint)idx;
    if (s_boundTexLayer[0] != tex) {
        glBindTexture(GL_TEXTURE_2D, tex);
        s_boundTexLayer[0] = tex;
    }
    if (tex > 0 && (s_texParamCache[tex] & 1) == 0) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        if (g_maxAnisotropy > 1.0f) {
            glTexParameterf(GL_TEXTURE_2D, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY_EXT */, g_maxAnisotropy);
        }
        s_texParamCache[tex] |= 1;
    }
}

void C4JRender::TextureBind(int layer, int idx) {
    if (layer == 0) {
        m_currentTexture = idx;
        if (idx > 0) m_lastValidTexture = idx;
    }
    glActiveTexture(GL_TEXTURE0 + layer);
    GLuint tex = (idx < 0) ? 0 : (GLuint)idx;
    int cl = (layer >= 0 && layer < 4) ? layer : 0;
    if (s_boundTexLayer[cl] != tex) {
        glBindTexture(GL_TEXTURE_2D, tex);
        s_boundTexLayer[cl] = tex;
    }
    glActiveTexture(GL_TEXTURE0);
}

void C4JRender::TextureBindVertex(int idx) {
    m_currentVertexTexture = idx;
    glActiveTexture(GL_TEXTURE1);
    GLuint tex = (idx < 0) ? 0 : (GLuint)idx;
    if (s_boundTexLayer[1] != tex) {
        glBindTexture(GL_TEXTURE_2D, tex);
        s_boundTexLayer[1] = tex;
    }
    if (tex > 0 && (s_texParamCache[tex] & 2) == 0) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        s_texParamCache[tex] |= 2;
    }
    glActiveTexture(GL_TEXTURE0);
}

void C4JRender::TextureSetTextureLevels(int levels) {
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
}
int C4JRender::TextureGetTextureLevels() { return 1; }

unsigned char* C4JRender::TextureData(int width, int height, void *data, int level, eTextureFormat format) {
    if (width > 0 && height > 0 && data) {
        glActiveTexture(GL_TEXTURE0);
        if (m_currentTexture > 0) {
            glBindTexture(GL_TEXTURE_2D, (GLuint)m_currentTexture);
            s_boundTexLayer[0] = (GLuint)m_currentTexture;
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        // [FIX-W1] Single upload path with [TEX ERR] logging
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        GLenum err = glGetError();
        if (err != GL_NO_ERROR) {
            __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[TEX ERR] glTexImage2D failed: error 0x%X (tex=%d, w=%d, h=%d, lvl=%d)", err, m_currentTexture, width, height, level);
            char ebuf[192];
            snprintf(ebuf, sizeof(ebuf), "[TEX ERR] glTexImage2D err=0x%X tex=%d %dx%d lvl=%d", err, m_currentTexture, width, height, level);
            WriteLogToFile("GL", ebuf);
        } else if (level == 0 && m_currentTexture > 0) {
            s_gpuTexSize[(GLuint)m_currentTexture] = { width, height };
        }
        static int s_texUploadLogs = 0;
        if (level == 0 && width >= 64 && height >= 64 && s_texUploadLogs < 20) {
            ++s_texUploadLogs;
            const uint32_t* px = (const uint32_t*)data;
            uint32_t p0 = px[0];
            uint32_t pq = px[(size_t)(height / 4) * (size_t)width + (size_t)(width / 4)];
            uint32_t pm = px[(size_t)(height / 2) * (size_t)width + (size_t)(width / 2)];
            int nonWhite = 0;
            int step = std::max(1, (width * height) / 256);
            for (int i = 0; i < width * height; i += step) {
                if ((px[i] & 0x00FFFFFFu) != 0x00FFFFFFu) { nonWhite = 1; break; }
            }
            char tbuf[256];
            snprintf(tbuf, sizeof(tbuf), "[TEX UPLOAD] #%d tex=%d %dx%d p0=0x%08X pq=0x%08X mid=0x%08X nonWhite=%d err=0x%X",
                s_texUploadLogs, m_currentTexture, width, height, p0, pq, pm, nonWhite, err);
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "%s", tbuf);
            WriteLogToFile("GL", tbuf);
        }

        // Use the tracked current texture (set by TextureBind) rather than querying GL state,
        // because an external bind (e.g. IggyRenderGLES::Flush) may have changed GL_TEXTURE_BINDING_2D
        // after TextureBind() was called, causing params to be tagged to the wrong object.
        GLuint texHandle = (m_currentTexture > 0) ? (GLuint)m_currentTexture : 0;

        // GL_TEXTURE_MAX_ANISOTROPY_EXT = 0x84FE (GL_EXT_texture_filter_anisotropic)
        #define VR_GL_TEXTURE_MAX_ANISOTROPY 0x84FE
        if (level == 0 && width <= 16 && height <= 16) {
            // Lightmap / tiny texture — bilinear, clamp, no mip
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
            if (texHandle) s_texParamCache[texHandle] = 2 | 1;
        } else if (level == 0 && width >= 64 && height >= 64) {
            // Terrain/items/skins — crisp NEAREST mag up close, mipmapped (max level 2 to prevent
            // atlas tile bleeding into water/adjacent blocks) + 16x AF min for smooth oblique faces
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 2);
            glGenerateMipmap(GL_TEXTURE_2D);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST_MIPMAP_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            if (g_maxAnisotropy > 1.0f) {
                glTexParameterf(GL_TEXTURE_2D, VR_GL_TEXTURE_MAX_ANISOTROPY, g_maxAnisotropy);
            }
            if (texHandle) {
                s_mipmappedTextures.insert(texHandle);
                s_texParamCache[texHandle] = 1;
            }
        } else {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
            if (texHandle) s_texParamCache[texHandle] = 1;
        }
    }
    return (unsigned char*)data;
}

void C4JRender::TextureDataUpdate(int xoffset, int yoffset, int width, int height, void *data, int level) {
    if (width > 0 && height > 0 && data) {
        glActiveTexture(GL_TEXTURE0);
        if (m_currentTexture > 0) {
            glBindTexture(GL_TEXTURE_2D, (GLuint)m_currentTexture);
            s_boundTexLayer[0] = (GLuint)m_currentTexture;
        }
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        bool upgraded = false;
        if (level == 0 && m_currentTexture > 0 && xoffset == 0 && yoffset == 0) {
            auto szIt = s_gpuTexSize.find((GLuint)m_currentTexture);
            if (szIt == s_gpuTexSize.end() || szIt->second.first < width || szIt->second.second < height) {
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, (width <= 16 && height <= 16) ? GL_LINEAR : GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, (width <= 16 && height <= 16) ? GL_LINEAR : GL_NEAREST);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, (width <= 16 && height <= 16) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, (width <= 16 && height <= 16) ? GL_CLAMP_TO_EDGE : GL_REPEAT);
                s_gpuTexSize[(GLuint)m_currentTexture] = { width, height };
                upgraded = true;
            }
        }
        if (!upgraded) {
            glTexSubImage2D(GL_TEXTURE_2D, level, xoffset, yoffset, width, height, GL_RGBA, GL_UNSIGNED_BYTE, data);
        }
        // Regenerate mipmaps ONCE after the first animated terrain atlas update so mip levels
        // 1 & 2 replace static red fire placeholders without stalling every frame.
        if (level == 0 && m_currentTexture > 0 && width >= 256 && height >= 512) {
            static std::unordered_set<GLuint> s_animMipRefreshed;
            GLuint texU = (GLuint)m_currentTexture;
            if (s_mipmappedTextures.count(texU) > 0 && s_animMipRefreshed.insert(texU).second) {
                glGenerateMipmap(GL_TEXTURE_2D);
            }
        }
        // Do NOT call glGenerateMipmap() inside TextureDataUpdate: regenerating mipmaps on the
        // 256x512 terrain atlas 10x/sec stalls the Quest 3S GPU and drops FPS from ~45 to ~14.
        GLenum err = glGetError();
        if (err != GL_NO_ERROR || upgraded) {
            char ubuf[224];
            snprintf(ubuf, sizeof(ubuf), "[TEX UPDATE] %s tex=%d x=%d y=%d %dx%d lvl=%d err=0x%X",
                     upgraded ? "UPGRADED_TO_TEXIMAGE2D" : "ERR", m_currentTexture, xoffset, yoffset, width, height, level, err);
            __android_log_print(err != GL_NO_ERROR ? ANDROID_LOG_ERROR : ANDROID_LOG_INFO, LOG_TAG, "%s", ubuf);
            WriteLogToFile("GL", ubuf);
        }
    }
}

void C4JRender::TextureSetParam(int param, int value) {
    if (param == GL_TEXTURE_WRAP_S || param == GL_TEXTURE_WRAP_T) {
        if (value == 0x2900 /* GL_CLAMP */) {
            value = GL_CLAMP_TO_EDGE;
        } else if (value == 0x2901 /* GL_REPEAT */ || value == 0) {
            value = GL_REPEAT;
        }
    } else if (param == GL_TEXTURE_MAG_FILTER) {
        // Enforce authentic Minecraft GL_NEAREST pixel-art magnification! Never allow bilinear blur on blocks
        value = GL_NEAREST;
    } else if (param == GL_TEXTURE_MIN_FILTER) {
        // Preserve mipmapped minification on terrain/atlas textures for 16x anisotropic filtering.
        if (m_currentTexture > 0 && s_mipmappedTextures.count((GLuint)m_currentTexture) > 0) {
            value = GL_NEAREST_MIPMAP_LINEAR;
        } else if (m_currentVertexTexture <= 0) {
            value = GL_NEAREST;
        }
    }
    glTexParameteri(GL_TEXTURE_2D, param, value);
}

void C4JRender::TextureDynamicUpdateStart() {}
void C4JRender::TextureDynamicUpdateEnd() {}

void C4JRender::CBuffLockStaticCreations() {}

// [FIX-W3] 36-byte StandardVertex with 2D light coordinates
struct StandardVertex {
    float x, y, z;        // 12 B (offset 0)
    float u, v;           // 8 B  (offset 12)
    uint8_t r, g, b, a;   // 4 B  (offset 20)
    int8_t nx, ny, nz, nw;// 4 B  (offset 24)
    float lu, lv;         // 8 B  (offset 28) -> Total: 36 B
};

static inline void UnpackVertex(
    const void* dataIn,
    int idx,
    C4JRender::eVertexType vType,
    StandardVertex& outVert
) {
    if (vType == C4JRender::VERTEX_TYPE_COMPRESSED ||
        vType == C4JRender::VERTEX_TYPE_COMPRESSED_FOG_1 ||
        vType == C4JRender::VERTEX_TYPE_COMPRESSED_FOG_2) {

        // 16-byte compressed vertex (8 signed 16-bit integers)
        const int16_t* pShort = (const int16_t*)dataIn + (idx * 8);
        outVert.x = (float)pShort[0] / 1024.0f;
        outVert.y = (float)pShort[1] / 1024.0f;
        outVert.z = (float)pShort[2] / 1024.0f;

        uint16_t packedCol = (uint16_t)(pShort[3] + 32768);
        outVert.r = (uint8_t)((((packedCol >> 11) & 31) * 255) / 31);
        outVert.g = (uint8_t)((((packedCol >> 5) & 63) * 255) / 63);
        outVert.b = (uint8_t)(((packedCol & 31) * 255) / 31);
        outVert.a = 255;

        const uint16_t* pU16 = (const uint16_t*)dataIn + (idx * 8);
        outVert.u = (float)pU16[4] / 8192.0f;
        outVert.v = (float)pU16[5] / 8192.0f;

        outVert.nx = 0;
        outVert.ny = 127;
        outVert.nz = 0;
        outVert.nw = 0;

        int16_t u2 = pShort[6];
        int16_t v2 = pShort[7];
        if (u2 < 0 || v2 < 0) {
            // Sentinel (e.g. 0xfe00) — no lightmap coord provided, default to fullbright
            outVert.lu = 15.5f / 16.0f;
            outVert.lv = 15.5f / 16.0f;
        } else {
            float lu = ((float)u2 + 8.0f) / 256.0f;
            float lv = ((float)v2 + 8.0f) / 256.0f;
            outVert.lu = std::max(0.5f / 16.0f, std::min(15.5f / 16.0f, lu));
            outVert.lv = std::max(0.5f / 16.0f, std::min(15.5f / 16.0f, lv));
        }
    } else {
        // 32-byte standard vertex
        const uint8_t* pBytes = (const uint8_t*)dataIn + (idx * 32);
        const float* pFloats = (const float*)pBytes;
        outVert.x = pFloats[0];
        outVert.y = pFloats[1];
        outVert.z = pFloats[2];
        outVert.u = pFloats[3];
        outVert.v = pFloats[4];

        uint32_t rawCol = *(const uint32_t*)(pBytes + 20);
        // Tesselator packs as col = (r << 24) | (g << 16) | (b << 8) | a
        uint8_t r = (uint8_t)((rawCol >> 24) & 0xFF);
        uint8_t g = (uint8_t)((rawCol >> 16) & 0xFF);
        uint8_t b = (uint8_t)((rawCol >> 8) & 0xFF);
        uint8_t a = (uint8_t)(rawCol & 0xFF);

        if (rawCol == 0) {
            // Uncolored vertex (like in skyList): default to white
            r = 255; g = 255; b = 255; a = 255;
        }

        outVert.r = r;
        outVert.g = g;
        outVert.b = b;
        outVert.a = a;

        outVert.nx = (int8_t)pBytes[24];
        outVert.ny = (int8_t)pBytes[25];
        outVert.nz = (int8_t)pBytes[26];
        outVert.nw = (int8_t)pBytes[27];

        uint32_t rawTex2 = *(const uint32_t*)(pBytes + 28);
        if (rawTex2 != 0) {
            float u = ((float)(rawTex2 & 0xFFFF) + 8.0f) / 256.0f;
            float v = ((float)((rawTex2 >> 16) & 0xFFFF) + 8.0f) / 256.0f;
            outVert.lu = std::max(0.5f / 16.0f, std::min(15.5f / 16.0f, u));
            outVert.lv = std::max(0.5f / 16.0f, std::min(15.5f / 16.0f, v));
        } else {
            outVert.lu = 0.5f / 16.0f;
            outVert.lv = 0.5f / 16.0f;
        }
    }
}

static void ConvertVertices(
    C4JRender::ePrimitiveType PrimitiveType,
    int count,
    const void* dataIn,
    C4JRender::eVertexType vType,
    std::vector<StandardVertex>& outVertices,
    GLenum& outGlMode
) {
    outVertices.clear();
    if (!dataIn || count <= 0) return;

    if (PrimitiveType == C4JRender::PRIMITIVE_TYPE_QUAD_LIST || (int)PrimitiveType == 7) {
        outGlMode = GL_TRIANGLES;
        int numQuads = count / 4;
        outVertices.reserve(numQuads * 6);
        for (int q = 0; q < numQuads; ++q) {
            StandardVertex v0, v1, v2, v3;
            UnpackVertex(dataIn, q * 4 + 0, vType, v0);
            UnpackVertex(dataIn, q * 4 + 1, vType, v1);
            UnpackVertex(dataIn, q * 4 + 2, vType, v2);
            UnpackVertex(dataIn, q * 4 + 3, vType, v3);

            // 4J mipmap disable hack: if any vertex u > 1.0, the whole quad was shifted by +1.0
            if (v0.u > 1.0001f || v1.u > 1.0001f || v2.u > 1.0001f || v3.u > 1.0001f) {
                v0.u -= 1.0f;
                v1.u -= 1.0f;
                v2.u -= 1.0f;
                v3.u -= 1.0f;
            }

            // Quad -> 2 Triangles: (0, 1, 2) and (0, 2, 3)
            outVertices.push_back(v0);
            outVertices.push_back(v1);
            outVertices.push_back(v2);
            outVertices.push_back(v0);
            outVertices.push_back(v2);
            outVertices.push_back(v3);
        }
    } else {
        if (PrimitiveType == C4JRender::PRIMITIVE_TYPE_LINE_LIST) outGlMode = GL_LINES;
        else if (PrimitiveType == C4JRender::PRIMITIVE_TYPE_LINE_STRIP) outGlMode = GL_LINE_STRIP;
        else if (PrimitiveType == C4JRender::PRIMITIVE_TYPE_TRIANGLE_STRIP) outGlMode = GL_TRIANGLE_STRIP;
        else if (PrimitiveType == C4JRender::PRIMITIVE_TYPE_TRIANGLE_FAN) outGlMode = GL_TRIANGLE_FAN;
        else outGlMode = GL_TRIANGLES;

        outVertices.resize(count);
        for (int i = 0; i < count; ++i) {
            UnpackVertex(dataIn, i, vType, outVertices[i]);
            if (outVertices[i].u > 1.0001f) {
                outVertices[i].u -= 1.0f;
            }
        }
    }
}

int C4JRender::CBuffCreate(int count) {
    std::lock_guard<std::mutex> lock(m_cbuffMutex);
    int startId = m_nextCBuffId;
    m_nextCBuffId += count;
    return startId;
}

void C4JRender::CBuffDelete(int first, int count) {
    std::lock_guard<std::mutex> lock(m_cbuffMutex);
    for (int i = first; i < first + count; ++i) {
        auto it = m_cbuffs.find(i);
        if (it != m_cbuffs.end()) {
            if (it->second.vbo) {
                glDeleteBuffers(1, &it->second.vbo);
            }
            if (it->second.vao) {
                glDeleteVertexArrays(1, &it->second.vao);
            }
            m_cbuffs.erase(it);
        }
    }
}

void C4JRender::CBuffStart(int index, bool bClear) {
    ThreadRenderState& ts = GetThreadState();
    ts.recordingCBuff = index;
    while (!ts.cbuffMatrixStack.empty()) ts.cbuffMatrixStack.pop();
    ts.cbuffMatrixStack.push(Matrix4::Identity());

    std::lock_guard<std::mutex> lock(m_cbuffMutex);
    auto& cb = m_cbuffs[index];
    cb.recordedData.clear();
    cb.vertexCount = 0;
    cb.isCompressed = false;
    cb.needsUpload = false;
    cb.modelViewAtRecord = Matrix4::Identity();
}

void C4JRender::CBuffClear(int index) {
    std::lock_guard<std::mutex> lock(m_cbuffMutex);
    auto it = m_cbuffs.find(index);
    if (it != m_cbuffs.end()) {
        it->second.recordedData.clear();
        it->second.vertexCount = 0;
        it->second.uploadedVertexCount = 0;
        it->second.isCompressed = false;
        it->second.uploadedIsCompressed = false;
        it->second.needsUpload = false;
    }
}

int C4JRender::CBuffSize(int index) {
    std::lock_guard<std::mutex> lock(m_cbuffMutex);
    auto it = m_cbuffs.find(index);
    if (it != m_cbuffs.end()) {
        return (int)it->second.recordedData.size();
    }
    return 0;
}

void C4JRender::CBuffEnd() {
    ThreadRenderState& ts = GetThreadState();
    if (ts.recordingCBuff >= 0) {
        std::lock_guard<std::mutex> lock(m_cbuffMutex);
        auto it = m_cbuffs.find(ts.recordingCBuff);
        if (it != m_cbuffs.end()) {
            it->second.needsUpload = true;
        }
    }
    ts.recordingCBuff = -1;
}

bool C4JRender::CBuffCall(int index, bool full) {
    if (index < 0) return false;

    static auto s_lastFrameTime = std::chrono::steady_clock::now();
    static double s_frameUploadMs = 0.0;
    auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double, std::milli>(now - s_lastFrameTime).count() > 10.0) {
        s_frameUploadMs = 0.0;
        s_lastFrameTime = now;
    }

    GLuint vao = 0;
    int drawVertexCount = 0;
    int uploadVertexCount = 0;
    Matrix4 drawModelView = Matrix4::Identity();
    Matrix4 uploadModelView = Matrix4::Identity();
    C4JRender::eVertexType drawVertType = C4JRender::VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1;
    C4JRender::eVertexType uploadVertType = C4JRender::VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1;
    bool drawIsCompressed = false;
    bool uploadIsCompressed = false;
    std::vector<uint8_t> uploadData;
    bool needsUpload = false;
    GLuint existingVbo = 0;
    GLuint existingVao = 0;

    {
        std::lock_guard<std::mutex> lock(m_cbuffMutex);
        auto it = m_cbuffs.find(index);
        if (it == m_cbuffs.end()) return false;
        auto& cb = it->second;

        if (cb.needsUpload && !cb.recordedData.empty() && cb.vertexCount > 0) {
            if (s_frameUploadMs < 2.0 || cb.vao == 0 || cb.uploadedVertexCount == 0) {
                uploadData = std::move(cb.recordedData);
                uploadVertexCount = cb.vertexCount;
                uploadVertType = cb.vertType;
                uploadIsCompressed = cb.isCompressed;
                uploadModelView = cb.modelViewAtRecord;
                needsUpload = true;
                existingVbo = cb.vbo;
                existingVao = cb.vao;
                cb.needsUpload = false;
            }
        }

        // Always pair existing VAO with the metadata from the LAST completed upload!
        vao = cb.vao;
        drawVertexCount = cb.uploadedVertexCount;
        drawVertType = cb.uploadedVertType;
        drawIsCompressed = cb.uploadedIsCompressed;
        drawModelView = cb.uploadedModelView;
    }

    // [FIX-W4] Perform GPU buffer allocation and upload OUTSIDE m_cbuffMutex
    if (needsUpload && !uploadData.empty()) {
        auto t0 = std::chrono::steady_clock::now();
        GLuint newVbo = existingVbo;
        GLuint newVao = existingVao;
        if (!newVbo) glGenBuffers(1, &newVbo);
        if (!newVao) glGenVertexArrays(1, &newVao);

        glBindVertexArray(newVao);
        glBindBuffer(GL_ARRAY_BUFFER, newVbo);
        glBufferData(GL_ARRAY_BUFFER, uploadData.size(), uploadData.data(), GL_STATIC_DRAW);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (const void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 36, (const void*)12);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 36, (const void*)20);
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 3, GL_BYTE, GL_TRUE, 36, (const void*)24);
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, 36, (const void*)28);

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        auto t1 = std::chrono::steady_clock::now();
        s_frameUploadMs += std::chrono::duration<double, std::milli>(t1 - t0).count();

        {
            std::lock_guard<std::mutex> lock(m_cbuffMutex);
            auto it = m_cbuffs.find(index);
            if (it != m_cbuffs.end()) {
                it->second.vbo = newVbo;
                it->second.vao = newVao;
                it->second.uploadedVertexCount = uploadVertexCount;
                it->second.uploadedVertType = uploadVertType;
                it->second.uploadedIsCompressed = uploadIsCompressed;
                it->second.uploadedModelView = uploadModelView;
            }
        }
        vao = newVao;
        drawVertexCount = uploadVertexCount;
        drawVertType = uploadVertType;
        drawIsCompressed = uploadIsCompressed;
        drawModelView = uploadModelView;
    }

    if (vao == 0 || drawVertexCount == 0) return false;

    if (!m_initialized) InitialiseContext();
    if (!m_program) return false;

    bool isCompressedChunk = drawIsCompressed || (drawVertType == VERTEX_TYPE_COMPRESSED || drawVertType == VERTEX_TYPE_COMPRESSED_FOG_1 || drawVertType == VERTEX_TYPE_COMPRESSED_FOG_2);
    // [SMOOTH LIGHTING ARM64] Terrain chunks on Android/VR are identified by either vertex type or active lightmap texture
    bool isTerrainChunk = isCompressedChunk || (m_currentVertexTexture > 0);
    bool isWaterChunk = isTerrainChunk && m_blendEnable;
    bool transparentQueue = isWaterChunk || (!isTerrainChunk && ((m_colour[3] < 0.999f) || m_blendEnable));

    // GL state cache — cuts thousands of redundant driver calls per frame on Adreno 740.
    static uint64_t s_lastGen = 0;
    static GLuint s_cachedProg = 0;
    static int s_cachedDepthTest = -1;
    static int s_cachedDepthMask = -1;
    static int s_cachedCull = -1;
    static int s_cachedBlend = -1;
    static GLenum s_cachedBlendSrc = 0;
    static GLenum s_cachedBlendDst = 0;
    static int s_cachedUseTex = -1;
    static int s_cachedUseLight = -1;
    static float s_cachedAlphaCutoff = -1.0f;
    static float s_cachedColor[4] = {-1,-1,-1,-1};
    static int s_cachedFogEnable = -1;
    static int s_cachedFogMode = -1;
    static float s_cachedFogNear = -1.0f;
    static float s_cachedFogFar = -1.0f;
    static float s_cachedFogDensity = -1.0f;
    static float s_cachedFogColor[4] = {-1,-1,-1,-1};
    static float s_cachedTexMat[16] = {0};
    static bool s_texMatValid = false;
    static int s_cachedLighting = -1;
    static float s_cachedProj[16] = {0};
    static bool s_projValid = false;

    if (s_lastGen != s_glStateGen) {
        s_lastGen = s_glStateGen;
        s_cachedProg = 0;
        s_cachedDepthTest = -1;
        s_cachedDepthMask = -1;
        s_cachedCull = -1;
        s_cachedBlend = -1;
        s_cachedBlendSrc = 0;
        s_cachedBlendDst = 0;
        s_cachedUseTex = -1;
        s_cachedUseLight = -1;
        s_cachedAlphaCutoff = -1.0f;
        s_cachedColor[0] = -1.0f;
        s_cachedFogEnable = -1;
        s_cachedFogMode = -1;
        s_cachedFogNear = -1.0f;
        s_cachedFogFar = -1.0f;
        s_cachedFogDensity = -1.0f;
        s_cachedFogColor[0] = -1.0f;
        s_cachedLighting = -1;
        s_projValid = false;
        s_texMatValid = false;
        glActiveTexture(GL_TEXTURE0);
        glBindSampler(0, 0);
        glActiveTexture(GL_TEXTURE1);
        glBindSampler(1, 0);
        glActiveTexture(GL_TEXTURE0);
    }

    if (s_cachedDepthTest != 1) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        s_cachedDepthTest = 1;
    }
    // Z-only prepass: GameRenderer sets m_blendSrc=GL_ZERO/m_blendDst=GL_ONE to pre-fill the depth buffer
    // for water without writing colour. In that pass we MUST write depth — otherwise the prepass is a no-op.
    bool isZOnlyPass = (m_blendSrc == GL_ZERO && m_blendDst == GL_ONE);
    int wantDepthMask = (((!transparentQueue && (isTerrainChunk || m_depthMask)) || isZOnlyPass) ? 1 : 0);
    if (s_cachedDepthMask != wantDepthMask) {
        glDepthMask(wantDepthMask ? GL_TRUE : GL_FALSE);
        s_cachedDepthMask = wantDepthMask;
    }

    int wantCull = (!transparentQueue && isTerrainChunk) ? 1 : 0;
    if (s_cachedCull != wantCull) {
        if (wantCull) {
            glEnable(GL_CULL_FACE);
            glCullFace(GL_BACK);
            glFrontFace(GL_CCW); // Minecraft chunk quads are emitted in Counter-Clockwise order
        } else {
            glDisable(GL_CULL_FACE);
        }
        s_cachedCull = wantCull;
    }

    if (s_cachedProg != m_program) {
        glUseProgram(m_program);
        glUniform1i(m_uTexture, 0);
        glUniform1i(m_uLightmap, 1);
        s_cachedProg = m_program;
    }

    ThreadRenderState& ts = GetThreadState();
    Matrix4 mv = ts.modelViewStack.top() * drawModelView;
    glUniformMatrix4fv(m_uModelView, 1, GL_FALSE, mv.m);
    const float* projPtr = ts.projectionStack.top().m;
    if (!s_projValid || memcmp(s_cachedProj, projPtr, sizeof(s_cachedProj)) != 0) {
        glUniformMatrix4fv(m_uProjection, 1, GL_FALSE, projPtr);
        memcpy(s_cachedProj, projPtr, sizeof(s_cachedProj));
        s_projValid = true;
    }
    if (m_uTexMatrix >= 0) {
        const float* tmPtr = ts.textureStack.top().m;
        if (!s_texMatValid || memcmp(s_cachedTexMat, tmPtr, sizeof(s_cachedTexMat)) != 0) {
            glUniformMatrix4fv(m_uTexMatrix, 1, GL_FALSE, tmPtr);
            memcpy(s_cachedTexMat, tmPtr, sizeof(s_cachedTexMat));
            s_texMatValid = true;
        }
    }

    int useTex = 0;
    GLuint boundTex0 = m_defaultWhiteTex;
    if (m_currentTexture > 0) {
        boundTex0 = (GLuint)m_currentTexture;
        useTex = 1;
    } else if (isTerrainChunk && m_lastValidTexture > 0) {
        boundTex0 = (GLuint)m_lastValidTexture;
        useTex = 1;
    }
    if (s_boundTexLayer[0] != boundTex0) {
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, boundTex0);
        s_boundTexLayer[0] = boundTex0;
    }
    if (s_cachedUseTex != useTex) {
        glUniform1i(m_uUseTexture, useTex);
        s_cachedUseTex = useTex;
    }

    // [SMOOTH LIGHTING ARM64] Bind lightmap on GL_TEXTURE1 and activate smooth vertex lighting
    int wantUseLight = (m_currentVertexTexture > 0) ? 1 : 0;
    if (s_cachedUseLight != wantUseLight) {
        glUniform1i(m_uUseLightmap, wantUseLight);
        s_cachedUseLight = wantUseLight;
    }
    GLuint boundTex1 = (m_currentVertexTexture > 0) ? (GLuint)m_currentVertexTexture : m_defaultWhiteTex;
    if (s_boundTexLayer[1] != boundTex1) {
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, boundTex1);
        s_boundTexLayer[1] = boundTex1;
        glActiveTexture(GL_TEXTURE0);
    }

    // 1. Blending & Alpha Cutoff
    int wantBlend = m_blendEnable ? 1 : 0;
    if (s_cachedBlend != wantBlend) {
        if (wantBlend) glEnable(GL_BLEND); else glDisable(GL_BLEND);
        s_cachedBlend = wantBlend;
    }
    float wantCutoff;
    if (m_blendEnable) {
        if (s_cachedBlendSrc != (GLenum)m_blendSrc || s_cachedBlendDst != (GLenum)m_blendDst) {
            glBlendFunc(m_blendSrc, m_blendDst);
            s_cachedBlendSrc = m_blendSrc;
            s_cachedBlendDst = m_blendDst;
        }
        wantCutoff = 0.01f;
    } else if (isTerrainChunk) {
        wantCutoff = 0.1f;
    } else {
        wantCutoff = m_alphaTestEnable ? (m_alphaCutoff > 0.0f ? m_alphaCutoff : 0.1f) : 0.0f;
    }
    if (s_cachedAlphaCutoff != wantCutoff) {
        glUniform1f(m_uAlphaCutoff, wantCutoff);
        s_cachedAlphaCutoff = wantCutoff;
    }

    static const float s_whiteColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    float gcol[4];
    if (isTerrainChunk) {
        memcpy(gcol, s_whiteColor, sizeof(gcol));
    } else if (transparentQueue) {
        gcol[0] = 1.0f; gcol[1] = 1.0f; gcol[2] = 1.0f; gcol[3] = m_colour[3];
    } else {
        memcpy(gcol, m_colour, sizeof(gcol));
    }
    if (memcmp(s_cachedColor, gcol, sizeof(gcol)) != 0) {
        glUniform4fv(m_uGlobalColor, 1, gcol);
        memcpy(s_cachedColor, gcol, sizeof(gcol));
    }

    // Fog & Lighting uniforms
    int wantFog = m_fogEnable ? 1 : 0;
    if (s_cachedFogEnable != wantFog) { glUniform1i(m_uFogEnable, wantFog); s_cachedFogEnable = wantFog; }
    if (s_cachedFogMode != m_fogMode) { glUniform1i(m_uFogMode, m_fogMode); s_cachedFogMode = m_fogMode; }
    if (s_cachedFogNear != m_fogNear) { glUniform1f(m_uFogStart, m_fogNear); s_cachedFogNear = m_fogNear; }
    if (s_cachedFogFar != m_fogFar) { glUniform1f(m_uFogEnd, m_fogFar); s_cachedFogFar = m_fogFar; }
    if (s_cachedFogDensity != m_fogDensity) { glUniform1f(m_uFogDensity, m_fogDensity); s_cachedFogDensity = m_fogDensity; }
    if (memcmp(s_cachedFogColor, m_fogColor, sizeof(s_cachedFogColor)) != 0) {
        glUniform4fv(m_uFogColor, 1, m_fogColor);
        memcpy(s_cachedFogColor, m_fogColor, sizeof(s_cachedFogColor));
    }
    int wantLight = m_lightingEnable ? 1 : 0;
    if (s_cachedLighting != wantLight) { glUniform1i(m_uLightingEnable, wantLight); s_cachedLighting = wantLight; }

    static int s_waterDiagLogs = 0;
    if (isWaterChunk && !isZOnlyPass && s_waterDiagLogs < 4) {
        ++s_waterDiagLogs;
        char wbuf[256];
        snprintf(wbuf, sizeof(wbuf),
            "[WATER DIAG] #%d idx=%d vCnt=%d tex0=%u cur=%d useTex=%d blend=%d src=0x%X dst=0x%X col=(%.2f,%.2f,%.2f,%.2f) err=0x%X",
            s_waterDiagLogs, index, drawVertexCount, boundTex0, m_currentTexture, useTex,
            (int)m_blendEnable, m_blendSrc, m_blendDst, m_colour[0], m_colour[1], m_colour[2], m_colour[3], glGetError());
        WriteLogToFile("GL", wbuf);
    }

    static int s_cbuffDiagLogs = 0;
    if (isTerrainChunk && needsUpload && !uploadData.empty() && s_cbuffDiagLogs < 8) {
        ++s_cbuffDiagLogs;
        const StandardVertex* sv = reinterpret_cast<const StandardVertex*>(uploadData.data());
        GLint tw = 0, th = 0;
        if (boundTex0 > 0) {
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
            glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
        }
        char cbuf[320];
        snprintf(cbuf, sizeof(cbuf),
            "[CBUFF DIAG] #%d idx=%d vao=%u vCnt=%d comp=%d tex0=%u(%dx%d) cur=%d useTex=%d light=%u v0=(%.2f,%.2f,%.2f uv=%.4f,%.4f rgb=%u,%u,%u luv=%.3f,%.3f) err=0x%X",
            s_cbuffDiagLogs, index, vao, drawVertexCount, (int)isCompressedChunk,
            boundTex0, tw, th, m_currentTexture, useTex, boundTex1,
            sv[0].x, sv[0].y, sv[0].z, sv[0].u, sv[0].v,
            sv[0].r, sv[0].g, sv[0].b, sv[0].lu, sv[0].lv, glGetError());
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "%s", cbuf);
        WriteLogToFile("GL", cbuf);
    }

    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, drawVertexCount);

    return true;
}

void C4JRender::CBuffCallMultiple(int *pListArray, int count) {
    if (!pListArray || count <= 0) return;
    for (int i = 0; i < count; ++i) {
        CBuffCall(pListArray[i], true);
    }
    glBindVertexArray(0);
}

bool C4JRender::CBuffCallCutOut(int index, bool full) {
    if (index < 0) return false;

    GLuint vao = 0;
    int drawVertexCount = 0;
    int uploadVertexCount = 0;
    Matrix4 drawModelView = Matrix4::Identity();
    Matrix4 uploadModelView = Matrix4::Identity();
    std::vector<uint8_t> uploadData;
    bool needsUpload = false;
    GLuint existingVbo = 0;
    GLuint existingVao = 0;

    {
        std::lock_guard<std::mutex> lock(m_cbuffMutex);
        auto it = m_cbuffs.find(index);
        if (it == m_cbuffs.end()) return false;
        auto& cb = it->second;

        if (cb.needsUpload && !cb.recordedData.empty() && cb.vertexCount > 0) {
            uploadData = std::move(cb.recordedData);
            uploadVertexCount = cb.vertexCount;
            uploadModelView = cb.modelViewAtRecord;
            needsUpload = true;
            existingVbo = cb.vbo;
            existingVao = cb.vao;
            cb.needsUpload = false;
        }

        vao = cb.vao;
        drawVertexCount = cb.uploadedVertexCount;
        drawModelView = cb.uploadedModelView;
    }

    // [FIX-W4] Upload GPU buffer OUTSIDE m_cbuffMutex
    if (needsUpload && !uploadData.empty()) {
        GLuint newVbo = existingVbo;
        GLuint newVao = existingVao;
        if (!newVbo) glGenBuffers(1, &newVbo);
        if (!newVao) glGenVertexArrays(1, &newVao);

        glBindVertexArray(newVao);
        glBindBuffer(GL_ARRAY_BUFFER, newVbo);
        glBufferData(GL_ARRAY_BUFFER, uploadData.size(), uploadData.data(), GL_STATIC_DRAW);

        glEnableVertexAttribArray(0);
        glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (const void*)0);
        glEnableVertexAttribArray(1);
        glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 36, (const void*)12);
        glEnableVertexAttribArray(2);
        glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 36, (const void*)20);
        glEnableVertexAttribArray(3);
        glVertexAttribPointer(3, 3, GL_BYTE, GL_TRUE, 36, (const void*)24);
        glEnableVertexAttribArray(4);
        glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, 36, (const void*)28);

        glBindVertexArray(0);
        glBindBuffer(GL_ARRAY_BUFFER, 0);

        {
            std::lock_guard<std::mutex> lock(m_cbuffMutex);
            auto it = m_cbuffs.find(index);
            if (it != m_cbuffs.end()) {
                it->second.vbo = newVbo;
                it->second.vao = newVao;
                it->second.uploadedVertexCount = uploadVertexCount;
                it->second.uploadedModelView = uploadModelView;
            }
        }
        vao = newVao;
        drawVertexCount = uploadVertexCount;
        drawModelView = uploadModelView;
    }

    if (vao == 0 || drawVertexCount == 0) return false;

    if (!m_initialized) InitialiseContext();
    if (!m_program) return false;

    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(m_depthMask ? GL_TRUE : GL_FALSE); // pass: cutout foliage depth write ON
    glEnable(GL_CULL_FACE); // pass: alpha-cutout liscie culling GL_BACK
    glCullFace(GL_BACK);
    glFrontFace(GL_CCW);

    glUseProgram(m_program);

    ThreadRenderState& ts = GetThreadState();
    Matrix4 mv = ts.modelViewStack.top() * drawModelView;
    glUniformMatrix4fv(m_uModelView, 1, GL_FALSE, mv.m);
    glUniformMatrix4fv(m_uProjection, 1, GL_FALSE, ts.projectionStack.top().m);
    if (m_uTexMatrix >= 0) glUniformMatrix4fv(m_uTexMatrix, 1, GL_FALSE, ts.textureStack.top().m);

    int activeTex = (m_currentTexture > 0) ? m_currentTexture : m_lastValidTexture;
    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    GLuint boundTex0 = (activeTex > 0) ? (GLuint)activeTex : m_defaultWhiteTex;
    glBindTexture(GL_TEXTURE_2D, boundTex0);
    s_boundTexLayer[0] = boundTex0;
    glUniform1i(m_uUseTexture, activeTex > 0 ? 1 : 0);
    glUniform1i(m_uTexture, 0);

    // [FIX-W3] bind: u_Lightmap on GL_TEXTURE1
    glUniform1i(m_uLightmap, 1);
    glUniform1i(m_uUseLightmap, (m_currentVertexTexture > 0) ? 1 : 0);
    glActiveTexture(GL_TEXTURE1);
    glBindSampler(1, 0);
    GLuint boundTex1 = (m_currentVertexTexture > 0) ? (GLuint)m_currentVertexTexture : m_defaultWhiteTex;
    glBindTexture(GL_TEXTURE_2D, boundTex1);
    s_boundTexLayer[1] = boundTex1;
    glActiveTexture(GL_TEXTURE0);

    static const float s_whiteColor[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
    glUniform4fv(m_uGlobalColor, 1, s_whiteColor);
    glUniform1f(m_uAlphaCutoff, 0.5f); // Cutout threshold

    // Fog & Lighting uniforms
    glUniform1i(m_uFogEnable, m_fogEnable ? 1 : 0);
    glUniform1i(m_uFogMode, m_fogMode);
    glUniform1f(m_uFogStart, m_fogNear);
    glUniform1f(m_uFogEnd, m_fogFar);
    glUniform1f(m_uFogDensity, m_fogDensity);
    glUniform4fv(m_uFogColor, 1, m_fogColor);
    glUniform1i(m_uLightingEnable, m_lightingEnable ? 1 : 0);

    glBindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, drawVertexCount);
    glBindVertexArray(0);

    // CBuffCallCutOut mutates GL state directly; invalidate CBuffCall cache.
    ++s_glStateGen;
    return true;
}

void C4JRender::CBuffTick() {}
void C4JRender::CBuffDeferredModeStart() {}
void C4JRender::CBuffDeferredModeEnd() {}

void C4JRender::DrawVertices(ePrimitiveType PrimitiveType, int count, void *dataIn, eVertexType vType, ePixelShaderType psType) {
    if (!dataIn || count <= 0) return;

    ThreadRenderState& ts = GetThreadState();

    thread_local std::vector<StandardVertex> s_converted;
    GLenum glMode = GL_TRIANGLES;
    ConvertVertices(PrimitiveType, count, dataIn, vType, s_converted, glMode);
    if (s_converted.empty()) return;

    if (ts.recordingCBuff >= 0) {
        std::lock_guard<std::mutex> lock(m_cbuffMutex);
        auto& cb = m_cbuffs[ts.recordingCBuff];
        cb.vertexCount += (int)s_converted.size();
        cb.primType = PRIMITIVE_TYPE_TRIANGLE_LIST;
        cb.vertType = VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1;
        if (vType == VERTEX_TYPE_COMPRESSED || vType == VERTEX_TYPE_COMPRESSED_FOG_1 || vType == VERTEX_TYPE_COMPRESSED_FOG_2) {
            cb.isCompressed = true;
        }

        if (!ts.cbuffMatrixStack.empty()) {
            cb.modelViewAtRecord = ts.cbuffMatrixStack.top();
        } else {
            cb.modelViewAtRecord = Matrix4::Identity();
        }

        size_t bytes = s_converted.size() * sizeof(StandardVertex);
        const uint8_t* src = (const uint8_t*)s_converted.data();
        cb.recordedData.insert(cb.recordedData.end(), src, src + bytes);
        return;
    }

    // Immediate draw on active thread (requires active GL context)
    if (!m_initialized) InitialiseContext();
    if (!m_program) return;

    // Respect active pipeline state:
    // 1. Blending (critical for mob shadows, particles, clouds, water)
    if (m_blendEnable) {
        glEnable(GL_BLEND);
        glBlendFunc(m_blendSrc, m_blendDst);
    } else {
        glDisable(GL_BLEND);
    }

    bool transparentDraw = (m_colour[3] < 0.999f) || m_blendEnable;

    // 2. Depth Test & Mask
    if (m_depthTestEnable) {
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(m_depthFunc ? (GLenum)m_depthFunc : GL_LEQUAL);
    } else {
        glDisable(GL_DEPTH_TEST);
    }
    glDepthMask((m_depthMask && !transparentDraw) ? GL_TRUE : GL_FALSE); // pass: immediate draw

    // 3. Face Culling
    if (transparentDraw) {
        glDisable(GL_CULL_FACE);
    } else if (m_faceCull) {
        glEnable(GL_CULL_FACE);
    } else {
        glDisable(GL_CULL_FACE);
    }

    glUseProgram(m_program);
    glUniformMatrix4fv(m_uModelView, 1, GL_FALSE, ts.modelViewStack.top().m);
    glUniformMatrix4fv(m_uProjection, 1, GL_FALSE, ts.projectionStack.top().m);
    if (m_uTexMatrix >= 0) glUniformMatrix4fv(m_uTexMatrix, 1, GL_FALSE, ts.textureStack.top().m);

    glActiveTexture(GL_TEXTURE0);
    glBindSampler(0, 0);
    GLuint boundTex0 = (m_currentTexture > 0) ? (GLuint)m_currentTexture : m_defaultWhiteTex;
    glBindTexture(GL_TEXTURE_2D, boundTex0);
    s_boundTexLayer[0] = boundTex0;
    glUniform1i(m_uUseTexture, m_currentTexture > 0 ? 1 : 0);
    glUniform1i(m_uTexture, 0);
    glActiveTexture(GL_TEXTURE1);
    glBindSampler(1, 0);
    glBindTexture(GL_TEXTURE_2D, m_defaultWhiteTex);
    s_boundTexLayer[1] = m_defaultWhiteTex;
    glActiveTexture(GL_TEXTURE0);
    glUniform4fv(m_uGlobalColor, 1, m_colour);

    float alphaCutoff = 0.0f;
    if (m_alphaTestEnable) {
        alphaCutoff = (m_alphaCutoff > 0.0f) ? m_alphaCutoff : 0.1f;
    } else if (!m_blendEnable && m_currentTexture > 0) {
        alphaCutoff = 0.1f;
    }
    glUniform1f(m_uAlphaCutoff, alphaCutoff);

    // Fog & Lighting uniforms
    glUniform1i(m_uFogEnable, m_fogEnable ? 1 : 0);
    glUniform1i(m_uFogMode, m_fogMode);
    glUniform1f(m_uFogStart, m_fogNear);
    glUniform1f(m_uFogEnd, m_fogFar);
    glUniform1f(m_uFogDensity, m_fogDensity);
    glUniform4fv(m_uFogColor, 1, m_fogColor);
    glUniform1i(m_uLightingEnable, m_lightingEnable ? 1 : 0);

    glBindVertexArray(m_dynamicVAO);
    glBindBuffer(GL_ARRAY_BUFFER, m_dynamicVBO);
    glBufferData(GL_ARRAY_BUFFER, s_converted.size() * sizeof(StandardVertex), s_converted.data(), GL_DYNAMIC_DRAW);

    glUniform1i(m_uLightmap, 1);
    glUniform1i(m_uUseLightmap, 0);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 36, (const void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 36, (const void*)12);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, 36, (const void*)20);
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 3, GL_BYTE, GL_TRUE, 36, (const void*)24);
    glEnableVertexAttribArray(4);
    glVertexAttribPointer(4, 2, GL_FLOAT, GL_FALSE, 36, (const void*)28);

    glDrawArrays(glMode, 0, (GLsizei)s_converted.size());

    // Mark CBuffCall GL state cache dirty after immediate draws.
    ++s_glStateGen;

    static int s_drawDiagLogs = 0;
    if (s_drawDiagLogs < 12 && (int)s_converted.size() >= 12) {
        ++s_drawDiagLogs;
        GLint tw = 0, th = 0;
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
        glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
        const StandardVertex& v0 = s_converted[0];
        char dbuf[288];
        snprintf(dbuf, sizeof(dbuf),
            "[DRAW DIAG] #%d cnt=%zu curTex=%d bound=%u(%dx%d) white=%u v0=(%.2f,%.2f,%.2f uv=%.3f,%.3f rgb=%u,%u,%u)",
            s_drawDiagLogs, s_converted.size(), m_currentTexture, boundTex0, tw, th, m_defaultWhiteTex,
            v0.x, v0.y, v0.z, v0.u, v0.v, v0.r, v0.g, v0.b);
        WriteLogToFile("GL", dbuf);
    }

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void C4JRender::DrawVertexBuffer(ePrimitiveType PrimitiveType, int count, void *buffer, eVertexType vType, ePixelShaderType psType) {
    DrawVertices(PrimitiveType, count, buffer, vType, psType);
}

void C4JRender::DrawVerticesCutOut(ePrimitiveType PrimitiveType, int count, void *dataIn, eVertexType vType, ePixelShaderType psType) {
    bool prevAlphaTest = m_alphaTestEnable;
    float prevCutoff = m_alphaCutoff;
    m_alphaTestEnable = true;
    m_alphaCutoff = 0.5f;
    DrawVertices(PrimitiveType, count, dataIn, vType, psType);
    m_alphaTestEnable = prevAlphaTest;
    m_alphaCutoff = prevCutoff;
}

void C4JRender::SetCameraPosition(float x, float y, float z) {
    m_cameraX = x;
    m_cameraY = y;
    m_cameraZ = z;
}

// Screenshot function: writes uncompressed 32-bit BMP
void C4JRender::SaveScreenshotBMP(const char* filepath, int width, int height) {
    if (!filepath || width <= 0 || height <= 0) return;

    std::vector<uint8_t> pixels(width * height * 4);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());

    FILE* fp = fopen(filepath, "wb");
    if (!fp) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[SCREENSHOT] Failed to open %s for writing", filepath);
        return;
    }

    uint32_t fileSize = 54 + (width * height * 4);
    uint32_t dataOffset = 54;
    uint32_t headerSize = 40;
    uint16_t planes = 1;
    uint16_t bpp = 32;

    uint8_t bmpHeader[14] = {
        'B', 'M',
        (uint8_t)(fileSize), (uint8_t)(fileSize >> 8), (uint8_t)(fileSize >> 16), (uint8_t)(fileSize >> 24),
        0, 0, 0, 0,
        (uint8_t)(dataOffset), (uint8_t)(dataOffset >> 8), (uint8_t)(dataOffset >> 16), (uint8_t)(dataOffset >> 24)
    };
    fwrite(bmpHeader, 1, 14, fp);

    uint8_t dibHeader[40] = {
        (uint8_t)(headerSize), (uint8_t)(headerSize >> 8), 0, 0,
        (uint8_t)(width), (uint8_t)(width >> 8), (uint8_t)(width >> 16), (uint8_t)(width >> 24),
        (uint8_t)(height), (uint8_t)(height >> 8), (uint8_t)(height >> 16), (uint8_t)(height >> 24),
        (uint8_t)(planes), (uint8_t)(planes >> 8),
        (uint8_t)(bpp), (uint8_t)(bpp >> 8),
        0, 0, 0, 0, // no compression
        0, 0, 0, 0, // image size
        0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
    };
    fwrite(dibHeader, 1, 40, fp);

    // Convert RGBA to BGRA
    std::vector<uint8_t> bgra(width * height * 4);
    for (int i = 0; i < width * height; ++i) {
        bgra[i * 4 + 0] = pixels[i * 4 + 2]; // B
        bgra[i * 4 + 1] = pixels[i * 4 + 1]; // G
        bgra[i * 4 + 2] = pixels[i * 4 + 0]; // R
        bgra[i * 4 + 3] = pixels[i * 4 + 3]; // A
    }
    fwrite(bgra.data(), 1, bgra.size(), fp);
    fclose(fp);

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[SCREENSHOT OK] Captured %dx%d terrain frame to %s (%u bytes)", width, height, filepath, fileSize);
}
