// ==============================================================================
// 4J_Render_GLES.h - OpenGL ES 3.2 / OpenXR Graphics Pipeline for 4J Studios Engine
// ==============================================================================

#pragma once

#include "AndroidTypes.h"
#include "AndroidMaths.h"
#include "RealGL.h"
#include "stb_image.h"
#include <GLES3/gl32.h>
#include <vector>
#include <stack>
#include <string>
#include <mutex>
#include <unordered_map>
#include <android/asset_manager.h>
#include <android/log.h>

extern bool AndroidLoadArchiveFile(const std::wstring& name, std::vector<uint8_t>& out);


class ImageFileBuffer {
public:
    enum EImageType { e_typePNG, e_typeJPG };
    EImageType m_type;
    void* m_pBuffer;
    int m_bufferSize;
    int GetType() { return m_type; }
    void* GetBufferPointer() { return m_pBuffer; }
    int GetBufferSize() { return m_bufferSize; }
    void Release() { if (m_pBuffer) free(m_pBuffer); m_pBuffer = nullptr; }
    bool Allocated() { return m_pBuffer != nullptr; }
};

enum MatrixModeType {
    MATRIX_MODELVIEW = 0,
    MATRIX_PROJECTION = 1,
    MATRIX_TEXTURE = 2,
    MATRIX_MODE_COUNT = 3
};

const int GL_S = 0;
const int GL_T = 1;
const int GL_R = 2;
const int GL_Q = 3;

const int GL_TEXTURE_GEN_S = 0;
const int GL_TEXTURE_GEN_T = 1;
const int GL_TEXTURE_GEN_Q = 2;
const int GL_TEXTURE_GEN_R = 3;

const int GL_TEXTURE_GEN_MODE = 0;
const int GL_OBJECT_LINEAR = 0;
const int GL_EYE_LINEAR = 1;
const int GL_OBJECT_PLANE = 0;
const int GL_EYE_PLANE = 1;

#ifndef GL_FOG
const int GL_FOG = 6;
#endif
#ifndef GL_EXP
const int GL_EXP = 2;
#endif
#ifndef GL_FOG_START
const int GL_FOG_START = 1;
#endif
#ifndef GL_FOG_END
const int GL_FOG_END = 2;
#endif
#ifndef GL_FOG_MODE
const int GL_FOG_MODE = 3;
#endif
#ifndef GL_FOG_DENSITY
const int GL_FOG_DENSITY = 4;
#endif
#ifndef GL_FOG_COLOR
const int GL_FOG_COLOR = 5;
#endif

#ifndef GL_POSITION
const int GL_POSITION = 1;
#endif
#ifndef GL_AMBIENT
const int GL_AMBIENT = 2;
#endif
#ifndef GL_DIFFUSE
const int GL_DIFFUSE = 3;
#endif
#ifndef GL_SPECULAR
const int GL_SPECULAR = 4;
#endif
#ifndef GL_LIGHT_MODEL_AMBIENT
const int GL_LIGHT_MODEL_AMBIENT = 1;
#endif

#ifndef GL_LIGHTING
const int GL_LIGHTING = 7;
#endif
#ifndef GL_LIGHT0
const int GL_LIGHT0 = 8;
#endif
#ifndef GL_LIGHT1
const int GL_LIGHT1 = 9;
#endif

class C4JRender {
public:
    typedef enum {
        VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1,
        VERTEX_TYPE_COMPRESSED,
        VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1_LIT,
        VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1_TEXGEN,
        VERTEX_TYPE_COMPRESSED_FOG_1,
        VERTEX_TYPE_COMPRESSED_FOG_2,
        VERTEX_TYPE_COUNT
    } eVertexType;

    typedef enum {
        PIXEL_SHADER_TYPE_STANDARD,
        PIXEL_SHADER_TYPE_STANDARD2,
        PIXEL_SHADER_TYPE_STANDARD3,
        PIXEL_SHADER_TYPE_STANDARD4,
        PIXEL_SHADER_TYPE_PROJECTION,
        PIXEL_SHADER_COUNT
    } ePixelShaderType;

    typedef enum {
        VIEWPORT_TYPE_FULLSCREEN,
        VIEWPORT_TYPE_SPLIT_TOP,
        VIEWPORT_TYPE_SPLIT_BOTTOM,
        VIEWPORT_TYPE_SPLIT_LEFT,
        VIEWPORT_TYPE_SPLIT_RIGHT,
        VIEWPORT_TYPE_QUADRANT_TOP_LEFT,
        VIEWPORT_TYPE_QUADRANT_TOP_RIGHT,
        VIEWPORT_TYPE_QUADRANT_BOTTOM_LEFT,
        VIEWPORT_TYPE_QUADRANT_BOTTOM_RIGHT,
    } eViewportType;

    typedef enum {
        PRIMITIVE_TYPE_TRIANGLE_LIST,
        PRIMITIVE_TYPE_TRIANGLE_STRIP,
        PRIMITIVE_TYPE_TRIANGLE_FAN,
        PRIMITIVE_TYPE_QUAD_LIST,
        PRIMITIVE_TYPE_LINE_LIST,
        PRIMITIVE_TYPE_LINE_STRIP,
        PRIMITIVE_TYPE_COUNT
    } ePrimitiveType;

#ifndef GL_QUADS
#define GL_QUADS 7
#endif

    typedef enum {
        TEXTURE_FORMAT_RxGyBzAw,
        TEXTURE_FORMAT_R0G0B0Ax,
        TEXTURE_FORMAT_R1G1B1Ax,
        TEXTURE_FORMAT_RxGxBxAx,
        MAX_TEXTURE_FORMATS
    } eTextureFormat;

    static C4JRender& Instance() {
        static C4JRender s_render;
        return s_render;
    }

    struct CBuffEntry {
        GLuint vbo = 0;
        GLuint vao = 0;
        int vertexCount = 0;
        int uploadedVertexCount = 0;
        ePrimitiveType primType = PRIMITIVE_TYPE_TRIANGLE_LIST;
        eVertexType vertType = VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1;
        eVertexType uploadedVertType = VERTEX_TYPE_PF3_TF2_CB4_NB4_XW1;
        bool isCompressed = false;
        bool uploadedIsCompressed = false;
        Matrix4 modelViewAtRecord = Matrix4::Identity();
        Matrix4 uploadedModelView = Matrix4::Identity();
        Matrix4 baseMatrixAtStart = Matrix4::Identity();
        std::vector<uint8_t> recordedData;
        bool needsUpload = false;
    };

    struct ThreadRenderState {
        int recordingCBuff = -1;
        MatrixModeType currentMode = MATRIX_MODELVIEW;
        bool matrixDirty = true;
        std::stack<Matrix4> modelViewStack;
        std::stack<Matrix4> projectionStack;
        std::stack<Matrix4> textureStack;
        std::stack<Matrix4> cbuffMatrixStack;

        ThreadRenderState() {
            modelViewStack.push(Matrix4::Identity());
            projectionStack.push(Matrix4::Identity());
            textureStack.push(Matrix4::Identity());
            cbuffMatrixStack.push(Matrix4::Identity());
        }
    };

    static ThreadRenderState& GetThreadState() {
        static thread_local ThreadRenderState s_threadState;
        return s_threadState;
    }

    C4JRender();

    void Initialise();
    void InitialiseContext();
    void StartFrame();
    void Present();
    void Tick();
    void UpdateGamma(unsigned short usGamma);

    int  TextureCreate();
    void TextureFree(int idx);
    void* TextureGetTexture(int idx);
    void TextureBind(int idx);
    void TextureBind(int layer, int idx);
    void TextureBindVertex(int idx);
    void TextureSetTextureLevels(int levels);
    int  TextureGetTextureLevels();
    unsigned char* TextureData(int width, int height, void *data, int level, eTextureFormat format = TEXTURE_FORMAT_RxGyBzAw);
    void TextureDataUpdate(int xoffset, int yoffset, int width, int height, void *data, int level);
    void TextureSetParam(int param, int value);
    void TextureDynamicUpdateStart();
    void TextureDynamicUpdateEnd();

    // [FIX] Invalidate the per-layer texture bind cache.
    // Call after any code (e.g. IggyRenderGLES) that calls glBindTexture() directly,
    // so the next C4JRender::TextureBind() call will issue the real glBindTexture.
    void InvalidateTextureCache() noexcept;

    void CBuffLockStaticCreations();
    int  CBuffCreate(int count);
    void CBuffDelete(int first, int count);
    void CBuffStart(int index, bool bClear = false);
    void CBuffClear(int index);
    int  CBuffSize(int index);
    void CBuffEnd();
    bool CBuffCall(int index, bool full = true);
    void CBuffCallMultiple(int *pListArray, int count);
    bool CBuffCallCutOut(int index, bool full = true);
    void CBuffTick();
    void CBuffDeferredModeStart();
    void CBuffDeferredModeEnd();

    void DrawVertices(ePrimitiveType PrimitiveType, int count, void *dataIn, eVertexType vType, ePixelShaderType psType);
    void DrawVertexBuffer(ePrimitiveType PrimitiveType, int count, void *buffer, eVertexType vType, ePixelShaderType psType);
    void DrawVerticesCutOut(ePrimitiveType PrimitiveType, int count, void *dataIn, eVertexType vType, ePixelShaderType psType);
    void SetCameraPosition(float x, float y, float z);
    void SetColor(float red, float green, float blue, float alpha) {
        m_colour[0] = red; m_colour[1] = green; m_colour[2] = blue; m_colour[3] = alpha;
    }

    static void SaveScreenshotBMP(const char* filepath, int width, int height);
    HRESULT LoadTextureData(BYTE *pbData, DWORD dwBytes, D3DXIMAGE_INFO *pSrcInfo, int **ppDataOut) {
        if (!pbData || dwBytes == 0 || !ppDataOut) {
            __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[FAIL] LoadTextureData: invalid buffer params (%p, %u)", pbData, dwBytes);
            return (HRESULT)0x80004005L; // E_FAIL
        }
        int w = 0, h = 0, channels = 0;
        unsigned char *decoded = stbi_load_from_memory((const stbi_uc*)pbData, (int)dwBytes, &w, &h, &channels, 4);
        if (!decoded) {
            __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[FAIL] stbi_load_from_memory failed: %s", stbi_failure_reason());
            return (HRESULT)0x80004005L; // E_FAIL
        }

        if (pSrcInfo) {
            pSrcInfo->Width = (UINT)w;
            pSrcInfo->Height = (UINT)h;
            pSrcInfo->Depth = 1;
            pSrcInfo->MipLevels = 1;
            pSrcInfo->Format = 0;
            pSrcInfo->ResourceType = 0;
            pSrcInfo->ImageFileFormat = 0;
        }

        int *pOut = new int[w * h];
        for (int i = 0; i < w * h; i++) {
            uint8_t r = decoded[i * 4 + 0];
            uint8_t g = decoded[i * 4 + 1];
            uint8_t b = decoded[i * 4 + 2];
            uint8_t a = decoded[i * 4 + 3];
            pOut[i] = ((uint32_t)a << 24) | ((uint32_t)r << 16) | ((uint32_t)g << 8) | (uint32_t)b;
        }

        stbi_image_free(decoded);
        *ppDataOut = pOut;
        return S_OK;
    }

    HRESULT LoadTextureData(const char *szFilename, D3DXIMAGE_INFO *pSrcInfo, int **ppDataOut) {
        if (!szFilename || !ppDataOut) {
            return (HRESULT)0x80004005L; // E_FAIL
        }

        std::string norm = szFilename;
        for (char &c : norm) {
            if (c == '\\') c = '/';
        }
        while (!norm.empty() && norm[0] == '/') norm.erase(0, 1);
        while (norm.rfind("./", 0) == 0) norm.erase(0, 2);

        if (norm.rfind("Common/", 0) == 0) {
            norm.erase(0, 7);
        }
        if (norm.rfind("assets/", 0) == 0) {
            norm.erase(0, 7);
        }

        std::vector<std::string> candidates;
        candidates.push_back(norm);

        if (norm.rfind("res/", 0) != 0 && norm.rfind("Media/", 0) != 0) {
            candidates.push_back("res/" + norm);
            candidates.push_back("res/1_2_2/" + norm);
            candidates.push_back("res/TitleUpdate/res/" + norm);
            candidates.push_back("Media/" + norm);
            candidates.push_back("Graphics/" + norm);
            candidates.push_back("Media/Graphics/" + norm);
        }

        if (norm.rfind("res/TitleUpdate/res/", 0) == 0) {
            candidates.push_back("res/" + norm.substr(19));
        }

        if (norm.rfind("res/", 0) == 0) {
            std::string sub = norm.substr(4);
            candidates.push_back("res/1_2_2/" + sub);
            candidates.push_back("res/TitleUpdate/res/" + sub);
        }

        if (norm.rfind("Media/", 0) == 0) {
            candidates.push_back(norm.substr(6));
        }

        // 1. Try AAssetManager
        if (g_AssetManager) {
            for (const auto &cand : candidates) {
                AAsset *asset = AAssetManager_open(g_AssetManager, cand.c_str(), AASSET_MODE_BUFFER);
                if (asset) {
                    size_t length = AAsset_getLength(asset);
                    const void *buf = AAsset_getBuffer(asset);
                    HRESULT hr = (HRESULT)0x80004005L;
                    if (buf) {
                        hr = LoadTextureData((BYTE*)buf, (DWORD)length, pSrcInfo, ppDataOut);
                    } else {
                        std::vector<uint8_t> temp(length);
                        int bytesRead = AAsset_read(asset, temp.data(), length);
                        if (bytesRead > 0) {
                            hr = LoadTextureData((BYTE*)temp.data(), (DWORD)bytesRead, pSrcInfo, ppDataOut);
                        }
                    }
                    AAsset_close(asset);
                    if (hr == S_OK) {
                        UINT w = pSrcInfo ? pSrcInfo->Width : 0;
                        UINT h = pSrcInfo ? pSrcInfo->Height : 0;
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[TEXTURE OK] %s (as %s, %ux%u, %zu bytes)",
                            szFilename, cand.c_str(), w, h, (size_t)(w * h * 4));
                        return S_OK;
                    }
                }
            }
        }

        // 2. Try MediaWindows64 archive
        std::wstring wNorm(norm.begin(), norm.end());
        std::vector<uint8_t> arcData;
        if (AndroidLoadArchiveFile(wNorm, arcData) && !arcData.empty()) {
            HRESULT hr = LoadTextureData((BYTE*)arcData.data(), (DWORD)arcData.size(), pSrcInfo, ppDataOut);
            if (hr == S_OK) {
                UINT w = pSrcInfo ? pSrcInfo->Width : 0;
                UINT h = pSrcInfo ? pSrcInfo->Height : 0;
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[TEXTURE OK] %s (from archive, %ux%u, %zu bytes)",
                    szFilename, w, h, (size_t)(w * h * 4));
                return S_OK;
            }
        }
        std::string baseName = norm;
        size_t lastSlash = baseName.find_last_of('/');
        if (lastSlash != std::string::npos) baseName = baseName.substr(lastSlash + 1);
        std::wstring wBase(baseName.begin(), baseName.end());
        if (AndroidLoadArchiveFile(wBase, arcData) && !arcData.empty()) {
            HRESULT hr = LoadTextureData((BYTE*)arcData.data(), (DWORD)arcData.size(), pSrcInfo, ppDataOut);
            if (hr == S_OK) {
                UINT w = pSrcInfo ? pSrcInfo->Width : 0;
                UINT h = pSrcInfo ? pSrcInfo->Height : 0;
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[TEXTURE OK] %s (from archive as %s, %ux%u, %zu bytes)",
                    szFilename, baseName.c_str(), w, h, (size_t)(w * h * 4));
                return S_OK;
            }
        }

        // 3. Try Local Filesystem
        for (const auto &cand : candidates) {
            std::string fullPath = "/sdcard/Android/data/com.minecraft.legacy.vr/files/" + cand;
            FILE *fp = fopen(fullPath.c_str(), "rb");
            if (fp) {
                fseek(fp, 0, SEEK_END);
                long sz = ftell(fp);
                fseek(fp, 0, SEEK_SET);
                if (sz > 0) {
                    std::vector<uint8_t> fileBuf(sz);
                    fread(fileBuf.data(), 1, sz, fp);
                    fclose(fp);
                    HRESULT hr = LoadTextureData((BYTE*)fileBuf.data(), (DWORD)sz, pSrcInfo, ppDataOut);
                    if (hr == S_OK) {
                        UINT w = pSrcInfo ? pSrcInfo->Width : 0;
                        UINT h = pSrcInfo ? pSrcInfo->Height : 0;
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[TEXTURE OK] %s (from fs %s, %ux%u, %zu bytes)",
                            szFilename, fullPath.c_str(), w, h, (size_t)(w * h * 4));
                        return S_OK;
                    }
                } else {
                    fclose(fp);
                }
            }
        }

        // Not found
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[FAIL] %s not found / decode failed", szFilename);
        return (HRESULT)0x80004005L; // E_FAIL
    }

    HRESULT SaveTextureData(const char *szFilename, D3DXIMAGE_INFO *pSrcInfo, int *ppDataOut) { return S_OK; }

    void StateSetColour(float r, float g, float b, float a) { m_colour[0]=r; m_colour[1]=g; m_colour[2]=b; m_colour[3]=a; }
    void StateSetDepthMask(bool enable) {
        m_depthMask = enable;
        RealGLES::Init();
        if (RealGLES::DepthMask) RealGLES::DepthMask(enable ? GL_TRUE : GL_FALSE);
    }
    void StateSetBlendEnable(bool enable) {
        m_blendEnable = enable;
        RealGLES::Init();
        if (enable) { if (RealGLES::Enable) RealGLES::Enable(GL_BLEND); }
        else { if (RealGLES::Disable) RealGLES::Disable(GL_BLEND); }
    }
    void StateSetBlendFunc(int src, int dst) {
        m_blendSrc = src; m_blendDst = dst;
        RealGLES::Init();
        if (RealGLES::BlendFunc) RealGLES::BlendFunc((GLenum)src, (GLenum)dst);
    }
    void StateSetBlendFactor(unsigned int colour) {}
    void StateSetAlphaFunc(int func, float param) {
        m_alphaFunc = func;
        m_alphaCutoff = param;
    }
    void StateSetDepthFunc(int func) {
        m_depthFunc = func;
        RealGLES::Init();
        if (RealGLES::DepthFunc) RealGLES::DepthFunc((GLenum)func);
    }
    void StateSetFaceCull(bool enable) {
        m_faceCull = enable;
        RealGLES::Init();
        if (enable) { if (RealGLES::Enable) RealGLES::Enable(GL_CULL_FACE); }
        else { if (RealGLES::Disable) RealGLES::Disable(GL_CULL_FACE); }
    }
    void StateSetFaceCullCW(bool enable) {
        RealGLES::Init();
        if (RealGLES::FrontFace) RealGLES::FrontFace(enable ? GL_CW : GL_CCW);
    }
    void StateSetLineWidth(float width) {
        m_lineWidth = width;
        RealGLES::Init();
        if (RealGLES::LineWidth) RealGLES::LineWidth(width);
    }
    void StateSetWriteEnable(bool red, bool green, bool blue, bool alpha) {
        m_writeRed = red; m_writeGreen = green; m_writeBlue = blue; m_writeAlpha = alpha;
        RealGLES::Init();
        if (RealGLES::ColorMask) RealGLES::ColorMask(red ? GL_TRUE : GL_FALSE, green ? GL_TRUE : GL_FALSE, blue ? GL_TRUE : GL_FALSE, alpha ? GL_TRUE : GL_FALSE);
    }
    void StateSetDepthTestEnable(bool enable) {
        m_depthTestEnable = enable;
        RealGLES::Init();
        if (enable) { if (RealGLES::Enable) RealGLES::Enable(GL_DEPTH_TEST); }
        else { if (RealGLES::Disable) RealGLES::Disable(GL_DEPTH_TEST); }
    }
    void StateSetAlphaTestEnable(bool enable) {
        m_alphaTestEnable = enable;
    }
    void StateSetDepthSlopeAndBias(float slope, float bias) {
        RealGLES::Init();
        if (RealGLES::PolygonOffset) RealGLES::PolygonOffset(slope, bias);
    }
    void StateSetFogEnable(bool enable) { m_fogEnable = enable; }
    void StateSetFogMode(int mode) { m_fogMode = (mode == 0x0800 /* GL_EXP */) ? 0 : 1; }
    void StateSetFogNearDistance(float dist) { m_fogNear = dist; }
    void StateSetFogFarDistance(float dist) { m_fogFar = dist; }
    void StateSetFogDensity(float density) { m_fogDensity = density; }
    void StateSetFogColour(float red, float green, float blue) {
        m_fogColor[0] = red; m_fogColor[1] = green; m_fogColor[2] = blue; m_fogColor[3] = 1.0f;
    }
    void StateSetLightingEnable(bool enable) { m_lightingEnable = enable; }
    void StateSetVertexTextureUV(float u, float v) {}
    void StateSetLightColour(int light, float red, float green, float blue) {}
    void StateSetLightAmbientColour(float red, float green, float blue) {}
    void StateSetLightDirection(int light, float x, float y, float z) {}
    void StateSetLightEnable(int light, bool enable) {}
    void StateSetViewport(eViewportType viewportType) {}
    void StateSetEnableViewportClipPlanes(bool enable) {}
    void StateSetTexGenCol(int col, float x, float y, float z, float w, bool eyeSpace) {}
    void StateSetForceLOD(int LOD) {}
    void StateSetStencil(int func, int ref, int mask, int writeMask = 0xFF) {
        RealGLES::Init();
        if (RealGLES::StencilFunc) RealGLES::StencilFunc((GLenum)func, (GLint)ref, (GLuint)mask);
        if (RealGLES::StencilMask) RealGLES::StencilMask((GLuint)writeMask);
    }

    void BeginEvent(LPCWSTR eventName) {}
    void EndEvent() {}
    int GetLastValidTexture() const { return m_lastValidTexture; }

    void MatrixMode(int type) {
        if (type == 0x1700 /* GL_MODELVIEW */ || type == MATRIX_MODELVIEW) {
            GetThreadState().currentMode = MATRIX_MODELVIEW;
        } else if (type == 0x1701 /* GL_PROJECTION */ || type == MATRIX_PROJECTION) {
            GetThreadState().currentMode = MATRIX_PROJECTION;
        } else if (type == 0x1702 /* GL_TEXTURE */ || type == MATRIX_TEXTURE) {
            GetThreadState().currentMode = MATRIX_TEXTURE;
        }
    }

    void MatrixSetIdentity() {
        ThreadRenderState& ts = GetThreadState();
        if (m_isVRActive && ts.currentMode == MATRIX_PROJECTION) {
            CurrentStack().top() = m_eyeProjection[m_currentEye];
        } else if (m_isVRActive && ts.currentMode == MATRIX_MODELVIEW) {
            CurrentStack().top() = m_eyeView[m_currentEye];
        } else {
            CurrentStack().top().SetIdentity();
        }
        ts.matrixDirty = true;
    }

    void MatrixTranslate(float x, float y, float z) {
        ThreadRenderState& ts = GetThreadState();
        if (ts.recordingCBuff >= 0 && !ts.cbuffMatrixStack.empty()) {
            ts.cbuffMatrixStack.top() = ts.cbuffMatrixStack.top() * Matrix4::Translation(x, y, z);
        }
        CurrentStack().top() = CurrentStack().top() * Matrix4::Translation(x, y, z);
        ts.matrixDirty = true;
    }

    void MatrixRotate(float angleRad, float x, float y, float z) {
        float rad = angleRad;
        Matrix4 rot;
        if (y == 1.0f && x == 0.0f && z == 0.0f) {
            rot = Matrix4::RotationY(rad);
        } else {
            float c = cosf(rad), s = sinf(rad);
            rot.m[0] = x*x*(1-c) + c;     rot.m[1] = x*y*(1-c) + z*s; rot.m[2] = x*z*(1-c) - y*s;
            rot.m[4] = x*y*(1-c) - z*s; rot.m[5] = y*y*(1-c) + c;     rot.m[6] = y*z*(1-c) + x*s;
            rot.m[8] = x*z*(1-c) + y*s; rot.m[9] = y*z*(1-c) - x*s; rot.m[10] = z*z*(1-c) + c;
        }
        ThreadRenderState& ts = GetThreadState();
        if (ts.recordingCBuff >= 0 && !ts.cbuffMatrixStack.empty()) {
            ts.cbuffMatrixStack.top() = ts.cbuffMatrixStack.top() * rot;
        }
        CurrentStack().top() = CurrentStack().top() * rot;
        ts.matrixDirty = true;
    }

    void MatrixScale(float x, float y, float z) {
        Matrix4 s;
        s.m[0] = x; s.m[5] = y; s.m[10] = z;
        ThreadRenderState& ts = GetThreadState();
        if (ts.recordingCBuff >= 0 && !ts.cbuffMatrixStack.empty()) {
            ts.cbuffMatrixStack.top() = ts.cbuffMatrixStack.top() * s;
        }
        CurrentStack().top() = CurrentStack().top() * s;
        ts.matrixDirty = true;
    }

    void MatrixPerspective(float fovy, float aspect, float zNear, float zFar) {
        if (m_isVRActive) {
            // Keep the OpenXR stereoscopic eye projection matrix
            CurrentStack().top() = m_eyeProjection[m_currentEye];
            GetThreadState().matrixDirty = true;
            return;
        }
        float fovRad = fovy * (3.1415926535f / 180.0f);
        CurrentStack().top() = Matrix4::PerspectiveFov(fovRad, aspect, zNear, zFar);
        GetThreadState().matrixDirty = true;
    }

    void MatrixOrthogonal(float left, float right, float bottom, float top, float zNear, float zFar) {
        Matrix4 ortho;
        ortho.m[0] = 2.0f / (right - left);
        ortho.m[5] = 2.0f / (top - bottom);
        ortho.m[10] = -2.0f / (zFar - zNear);
        ortho.m[12] = -(right + left) / (right - left);
        ortho.m[13] = -(top + bottom) / (top - bottom);
        ortho.m[14] = -(zFar + zNear) / (zFar - zNear);
        ortho.m[15] = 1.0f;
        CurrentStack().top() = ortho;
        GetThreadState().matrixDirty = true;
    }

    void MatrixPush() {
        ThreadRenderState& ts = GetThreadState();
        if (ts.recordingCBuff >= 0 && !ts.cbuffMatrixStack.empty()) {
            ts.cbuffMatrixStack.push(ts.cbuffMatrixStack.top());
        }
        CurrentStack().push(CurrentStack().top());
    }

    void MatrixPop() {
        ThreadRenderState& ts = GetThreadState();
        if (ts.recordingCBuff >= 0 && ts.cbuffMatrixStack.size() > 1) {
            ts.cbuffMatrixStack.pop();
        }
        if (CurrentStack().size() > 1) {
            CurrentStack().pop();
            ts.matrixDirty = true;
        }
    }

    void MatrixMult(float *mat) {
        Matrix4 m;
        memcpy(m.m, mat, sizeof(float)*16);
        ThreadRenderState& ts = GetThreadState();
        if (ts.recordingCBuff >= 0 && !ts.cbuffMatrixStack.empty()) {
            ts.cbuffMatrixStack.top() = ts.cbuffMatrixStack.top() * m;
        }
        CurrentStack().top() = CurrentStack().top() * m;
        ts.matrixDirty = true;
    }

    const float* MatrixGet(int type) {
        ThreadRenderState& ts = GetThreadState();
        if (type == 0x0BA6 /* GL_MODELVIEW_MATRIX */ || type == MATRIX_MODELVIEW || type == 0x1700) {
            return ts.modelViewStack.top().m;
        }
        if (type == 0x0BA7 /* GL_PROJECTION_MATRIX */ || type == MATRIX_PROJECTION || type == 0x1701) {
            return ts.projectionStack.top().m;
        }
        return ts.textureStack.top().m;
    }

    void Set_matrixDirty() { GetThreadState().matrixDirty = true; }

    float m_clearColor[4] = {0.1f, 0.15f, 0.25f, 1.0f};

    void Clear(int flags, D3D11_RECT *pRect = nullptr) {
        GLbitfield mask = 0;
        if (flags & 0x4000 /* GL_COLOR_BUFFER_BIT */) mask |= GL_COLOR_BUFFER_BIT;
        if (flags & 0x0100 /* GL_DEPTH_BUFFER_BIT */) mask |= GL_DEPTH_BUFFER_BIT;
        if (mask != 0) {
            RealGLES::Init();
            if (RealGLES::ClearColor) RealGLES::ClearColor(m_clearColor[0], m_clearColor[1], m_clearColor[2], m_clearColor[3]);
            if (RealGLES::Clear) RealGLES::Clear(mask);
        }
    }

    void GetFogColor(float out[4]) const {
        if (out) {
            out[0] = m_fogColor[0];
            out[1] = m_fogColor[1];
            out[2] = m_fogColor[2];
            out[3] = 1.0f;
        }
    }
    void SetClearColour(const float colourRGBA[4]) {
        if (colourRGBA) {
            m_clearColor[0] = colourRGBA[0];
            m_clearColor[1] = colourRGBA[1];
            m_clearColor[2] = colourRGBA[2];
            m_clearColor[3] = colourRGBA[3];
        }
    }

    bool IsWidescreen() { return true; }
    bool IsHiDef() { return true; }

    void SetEyeMatrices(int eyeIndex, const Matrix4& proj, const Matrix4& view, int width = 0, int height = 0) {
        m_eyeProjection[eyeIndex] = proj;
        m_eyeView[eyeIndex] = view;
        if (width > 0 && height > 0) {
            m_eyeWidth = width;
            m_eyeHeight = height;
        }
    }

    void ApplyEye(int eyeIndex) {
        m_currentEye = eyeIndex;
        m_isVRActive = true;
        ThreadRenderState& ts = GetThreadState();
        ts.projectionStack.top() = m_eyeProjection[eyeIndex];
        ts.modelViewStack.top() = m_eyeView[eyeIndex];
        ts.matrixDirty = true;
    }

    bool IsVRActive() const { return m_isVRActive; }
    void SetVRActive(bool active) { m_isVRActive = active; }
    const float* GetEyeProjectionMatrix() const { return m_eyeProjection[m_currentEye].m; }
    const float* GetEyeViewMatrix() const { return m_eyeView[m_currentEye].m; }
    int GetEyeWidth() const { return m_eyeWidth; }
    int GetEyeHeight() const { return m_eyeHeight; }
    int GetCurrentEye() const { return m_currentEye; }
    float GetVRBodyYaw() const { return m_vrBodyYaw; }
    void SetVRBodyYaw(float yaw) { m_vrBodyYaw = yaw; }

    std::stack<Matrix4>& CurrentStack() {
        ThreadRenderState& ts = GetThreadState();
        if (ts.currentMode == MATRIX_MODELVIEW) return ts.modelViewStack;
        if (ts.currentMode == MATRIX_PROJECTION) return ts.projectionStack;
        return ts.textureStack;
    }

private:
    Matrix4 m_eyeProjection[2];
    Matrix4 m_eyeView[2];
    bool m_isVRActive{ true };
    float m_vrBodyYaw{ 0.0f };
    int m_currentEye{ 0 };
    int m_eyeWidth{ 2064 };
    int m_eyeHeight{ 2208 };

    GLuint m_program;
    GLint m_uModelView;
    GLint m_uProjection;
    GLint m_uTexMatrix;
    GLint m_uTexture;
    GLint m_uGlobalColor;
    GLint m_uUseTexture;
    GLint m_uAlphaCutoff;
    GLint m_uFogEnable;
    GLint m_uFogMode;
    GLint m_uFogStart;
    GLint m_uFogEnd;
    GLint m_uFogDensity;
    GLint m_uFogColor;
    GLint m_uLightingEnable;
    GLint m_uLightmap;
    GLint m_uUseLightmap;

    bool m_fogEnable{ false };
    int m_fogMode{ 1 };
    float m_fogNear{ 0.0f };
    float m_fogFar{ 100.0f };
    float m_fogDensity{ 0.1f };
    float m_fogColor[4]{ 0.5f, 0.6f, 0.8f, 1.0f };
    bool m_lightingEnable{ false };

    GLuint m_dynamicVBO;
    GLuint m_dynamicVAO;
    GLuint m_defaultWhiteTex{ 0 };

    std::mutex m_cbuffMutex;
    std::unordered_map<int, CBuffEntry> m_cbuffs;
    int m_nextCBuffId;
    bool m_initialized;

    float m_cameraX;
    float m_cameraY;
    float m_cameraZ;

    float m_colour[4]{ 1.0f, 1.0f, 1.0f, 1.0f };
    float m_lineWidth{ 1.0f };
    bool m_depthMask{ true };
    bool m_blendEnable{ false };
    int m_blendSrc{ GL_SRC_ALPHA };
    int m_blendDst{ GL_ONE_MINUS_SRC_ALPHA };
    int m_currentTexture{ -1 };
    int m_lastValidTexture{ -1 };
    int m_currentVertexTexture{ -1 };
    int m_depthFunc{ GL_LEQUAL };
    bool m_faceCull{ false };
    bool m_writeRed{ true };
    bool m_writeGreen{ true };
    bool m_writeBlue{ true };
    bool m_writeAlpha{ true };
    bool m_depthTestEnable{ true };
    bool m_alphaTestEnable{ false };
    int m_alphaFunc{ 0x0204 /* GL_GREATER */ };
    float m_alphaCutoff{ 0.1f };
};

#define RenderManager (C4JRender::Instance())

// On Android ARM64, <GLES3/gl32.h> declares extern "C" glBindTexture(GLenum, GLuint),
// glTexParameteri, glEnable, and glDisable. Those silently win overload resolution over
// glWrapper.cpp's (int, int) wrappers, bypassing C4JRender::TextureBind completely
// (leaving m_currentTexture == -1 everywhere and flooding GL with 0x500 errors).
#if defined(__ANDROID__) && !defined(C4J_RENDER_GLES_IMPL) && !defined(REAL_GL_DIRECT)
inline void C4J_glBindTexture(int target, int texture) {
    (void)target;
    C4JRender::Instance().TextureBind(texture);
}
inline void C4J_glTexParameteri(int target, int param, int value) {
    (void)target;
    C4JRender::Instance().TextureSetParam(param, value);
}
inline void C4J_glTexParameterf(int target, int param, float value) {
    (void)target;
    C4JRender::Instance().TextureSetParam(param, (int)value);
}
inline void C4J_glEnable(int state) {
    switch (state) {
        case GL_TEXTURE_2D: break; // handled by shader u_UseTexture
        case GL_BLEND:      C4JRender::Instance().StateSetBlendEnable(true); break;
        case GL_CULL_FACE:  C4JRender::Instance().StateSetFaceCull(true); break;
        case GL_DEPTH_TEST: C4JRender::Instance().StateSetDepthTestEnable(true); break;
        case GL_ALPHA_TEST: C4JRender::Instance().StateSetAlphaTestEnable(true); break;
        case GL_FOG:        C4JRender::Instance().StateSetFogEnable(true); break;
        case GL_LIGHTING:   C4JRender::Instance().StateSetLightingEnable(true); break;
        case GL_LIGHT0:     C4JRender::Instance().StateSetLightEnable(0, true); break;
        case GL_LIGHT1:     C4JRender::Instance().StateSetLightEnable(1, true); break;
        default:            break;
    }
}
inline void C4J_glDisable(int state) {
    switch (state) {
        case GL_TEXTURE_2D: C4JRender::Instance().TextureBind(-1); break;
        case GL_BLEND:      C4JRender::Instance().StateSetBlendEnable(false); break;
        case GL_CULL_FACE:  C4JRender::Instance().StateSetFaceCull(false); break;
        case GL_DEPTH_TEST: C4JRender::Instance().StateSetDepthTestEnable(false); break;
        case GL_ALPHA_TEST: C4JRender::Instance().StateSetAlphaTestEnable(false); break;
        case GL_FOG:        C4JRender::Instance().StateSetFogEnable(false); break;
        case GL_LIGHTING:   C4JRender::Instance().StateSetLightingEnable(false); break;
        case GL_LIGHT0:     C4JRender::Instance().StateSetLightEnable(0, false); break;
        case GL_LIGHT1:     C4JRender::Instance().StateSetLightEnable(1, false); break;
        default:            break;
    }
}
inline void C4J_glBlendFunc(int src, int dst) {
    C4JRender::Instance().StateSetBlendFunc(src, dst);
}
inline void C4J_glDepthFunc(int func) {
    C4JRender::Instance().StateSetDepthFunc(func);
}
inline void C4J_glDepthMask(int flag) {
    C4JRender::Instance().StateSetDepthMask(flag != 0);
}
inline void C4J_glColorMask(int r, int g, int b, int a) {
    C4JRender::Instance().StateSetWriteEnable(r != 0, g != 0, b != 0, a != 0);
}
inline void C4J_glFrontFace(int mode) {
    C4JRender::Instance().StateSetFaceCullCW(mode == 0x0900 /* GL_CW */);
}
#define glBindTexture(target, tex) C4J_glBindTexture((int)(target), (int)(tex))
#define glTexParameteri(t, p, v)   C4J_glTexParameteri((int)(t), (int)(p), (int)(v))
#define glTexParameterf(t, p, v)   C4J_glTexParameterf((int)(t), (int)(p), (float)(v))
#define glEnable(state)            C4J_glEnable((int)(state))
#define glDisable(state)           C4J_glDisable((int)(state))
#define glBlendFunc(s, d)          C4J_glBlendFunc((int)(s), (int)(d))
#define glDepthFunc(f)             C4J_glDepthFunc((int)(f))
#define glDepthMask(flag)          C4J_glDepthMask((int)(flag))
#define glColorMask(r, g, b, a)    C4J_glColorMask((int)(r), (int)(g), (int)(b), (int)(a))
#define glFrontFace(mode)          C4J_glFrontFace((int)(mode))
#endif
