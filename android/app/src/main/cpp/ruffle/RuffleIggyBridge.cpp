// =============================================================================
// RuffleIggyBridge.cpp — Iggy API implementation backed by headless Ruffle (wgpu/Vulkan)
// Replaces Scaleform GFx (archived in scaleform_archive/).
// Pipeline: 4J Engine -> Iggy API -> libruffle_vr.a (Vulkan offscreen) -> GL quad -> OpenXR UI FBO
// =============================================================================

#define REAL_GL_DIRECT
#include "../stubs/IggyShim.h"
#include "../stubs/IggyStubs.h"
#include "../stubs/RealGL.h"
#include "../ruffle_vr/include/ruffle_vr.h"

#include <android/asset_manager.h>
#include <android/log.h>
#include <GLES3/gl3.h>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <initializer_list>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "RuffleBridge", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "RuffleBridge", __VA_ARGS__)

extern bool AndroidLoadArchiveFile(const std::wstring& name, std::vector<uint8_t>& out);
extern AAssetManager* g_AssetManager;
extern GDrawFunctions* g_gdrawFuncs;
extern bool UISceneHasInputFocus(Iggy* player);

// Globals consumed by main.cpp / UIScene.cpp
int  g_pendingUIScene    = -1;
bool g_pendingUISceneSet = false;
std::string g_currentLoadingMovieName;

// ---------------------------------------------------------------------------
// Callbacks registered by 4J UIController
// ---------------------------------------------------------------------------
static Iggy_AS3ExternalFunctionUTF16*          g_as3ExtCallback  = nullptr;
static void*                                   g_as3ExtUserData  = nullptr;
static Iggy_CustomDrawCallback*                g_customDrawCb    = nullptr;
static void*                                   g_customDrawData  = nullptr;
static Iggy_TextureSubstitutionCreateCallback* g_texCreateCb     = nullptr;
static Iggy_TextureSubstitutionDestroyCallback* g_texDestroyCb   = nullptr;
static void*                                   g_texCbUserData   = nullptr;

// ---------------------------------------------------------------------------
// FastName bidirectional table
// ---------------------------------------------------------------------------
static std::unordered_map<std::string, IggyName> g_strToFastName;
static std::unordered_map<IggyName, std::string> g_fastNameToStr;
static IggyName g_nextFastName = 1000;
static std::vector<std::unique_ptr<IggyValuePath>> g_valuePaths;

static IggyName RegisterFastName(const std::string& str) {
    auto it = g_strToFastName.find(str);
    if (it != g_strToFastName.end()) return it->second;
    IggyName id = ++g_nextFastName;
    g_strToFastName[str] = id;
    g_fastNameToStr[id] = str;
    return id;
}

static const std::string& FastNameStr(IggyName id) {
    static const std::string s_empty;
    auto it = g_fastNameToStr.find(id);
    return (it != g_fastNameToStr.end()) ? it->second : s_empty;
}

static std::string ResolvePath(IggyValuePath* path) {
    if (!path) return "";
    std::vector<const std::string*> parts;
    for (IggyValuePath* cur = path; cur && cur->parent; cur = cur->parent) {
        const std::string& n = FastNameStr(cur->name);
        if (!n.empty()) parts.push_back(&n);
    }
    std::string out;
    for (int i = (int)parts.size() - 1; i >= 0; --i) {
        if (!out.empty()) out += '.';
        out += *parts[i];
    }
    return out;
}

// ---------------------------------------------------------------------------
// UTF conversions (wchar_t is UTF-32 on Android ARM64)
// ---------------------------------------------------------------------------
static void AppendUTF8(std::string& out, uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    if (cp < 0x80) {
        out.push_back((char)cp);
    } else if (cp < 0x800) {
        out.push_back((char)(0xC0 | (cp >> 6)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back((char)(0xE0 | (cp >> 12)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    } else {
        out.push_back((char)(0xF0 | (cp >> 18)));
        out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back((char)(0x80 | (cp & 0x3F)));
    }
}

static std::string UTF32toUTF8(const wchar_t* s, size_t len) {
    if (!s) return "";
    std::string out;
    out.reserve(len);
    for (size_t i = 0; i < len && s[i] != 0; ++i) {
        AppendUTF8(out, (uint32_t)s[i]);
    }
    return out;
}

static std::string UTF16toUTF8(const IggyUTF16* s, S32 len) {
    if (!s) return "";
    std::string out;
    for (S32 i = 0; (len < 0 || i < len) && s[i] != 0; ++i) {
        uint32_t cp = s[i];
        if (cp >= 0xD800 && cp <= 0xDBFF && (len < 0 || i + 1 < len)) {
            uint32_t lo = s[i + 1];
            if (lo >= 0xDC00 && lo <= 0xDFFF) {
                cp = 0x10000 + (((cp - 0xD800) << 10) | (lo - 0xDC00));
                ++i;
            }
        }
        AppendUTF8(out, cp);
    }
    return out;
}

static std::vector<wchar_t> UTF8toWide(const char* s, size_t len) {
    std::vector<wchar_t> out;
    if (!s) { out.push_back(0); return out; }
    out.reserve(len + 1);
    size_t i = 0;
    while (i < len) {
        uint8_t c = (uint8_t)s[i];
        if (c == 0) break;
        uint32_t cp = 0;
        if (c < 0x80) { cp = c; i += 1; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < len) {
            cp = ((c & 0x1F) << 6) | ((uint8_t)s[i + 1] & 0x3F); i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < len) {
            cp = ((c & 0x0F) << 12) | (((uint8_t)s[i + 1] & 0x3F) << 6) | ((uint8_t)s[i + 2] & 0x3F); i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < len) {
            cp = ((c & 0x07) << 18) | (((uint8_t)s[i + 1] & 0x3F) << 12) | (((uint8_t)s[i + 2] & 0x3F) << 6) | ((uint8_t)s[i + 3] & 0x3F); i += 4;
        } else {
            cp = 0xFFFD; i += 1;
        }
        out.push_back((wchar_t)cp);
    }
    out.push_back(0);
    return out;
}

static const IggyUTF16* RegionNameUTF16(const std::string& name) {
    static std::unordered_map<std::string, std::vector<char16_t>> s_names;
    auto it = s_names.find(name);
    if (it == s_names.end()) {
        auto wide = UTF8toWide(name.c_str(), name.size());
        std::vector<char16_t> u16;
        u16.reserve(wide.size());
        for (wchar_t w : wide) u16.push_back((char16_t)(w & 0xFFFF));
        it = s_names.emplace(name, std::move(u16)).first;
    }
    return it->second.data();
}

static double GetTimeSec() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

// ---------------------------------------------------------------------------
// GL fullscreen quad blitter (premultiplied alpha composite into UI FBO)
// ---------------------------------------------------------------------------
static GLuint g_quadProg = 0;
static GLuint g_quadVao  = 0;
static GLuint g_quadVbo  = 0;
static GLint  g_uQuadTex = -1;

static void EnsureQuadBlitter() {
    if (g_quadProg != 0) return;
    static const char* kVs =
        "#version 300 es\n"
        "layout(location=0) in vec2 aPos;\n"
        "layout(location=1) in vec2 aUV;\n"
        "out vec2 vUV;\n"
        "void main() {\n"
        "    vUV = aUV;\n"
        "    gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "}\n";
    static const char* kFs =
        "#version 300 es\n"
        "precision highp float;\n"
        "in vec2 vUV;\n"
        "uniform sampler2D uTex;\n"
        "out vec4 oColor;\n"
        "void main() {\n"
        "    oColor = texture(uTex, vUV);\n"
        "}\n";

    auto compile = [](GLenum type, const char* src) -> GLuint {
        GLuint s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        GLint ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[512];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            LOGE("Quad shader compile error: %s", log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };

    GLuint vs = compile(GL_VERTEX_SHADER, kVs);
    GLuint fs = compile(GL_FRAGMENT_SHADER, kFs);
    if (!vs || !fs) return;
    g_quadProg = glCreateProgram();
    glAttachShader(g_quadProg, vs);
    glAttachShader(g_quadProg, fs);
    glLinkProgram(g_quadProg);
    glDeleteShader(vs);
    glDeleteShader(fs);
    g_uQuadTex = glGetUniformLocation(g_quadProg, "uTex");

    // Flip V so Ruffle top-left origin lands upright inside OpenXR bottom-left UI FBO.
    static const float kVerts[] = {
        -1.0f, -1.0f,  0.0f, 1.0f,
         1.0f, -1.0f,  1.0f, 1.0f,
         1.0f,  1.0f,  1.0f, 0.0f,
        -1.0f, -1.0f,  0.0f, 1.0f,
         1.0f,  1.0f,  1.0f, 0.0f,
        -1.0f,  1.0f,  0.0f, 0.0f,
    };
    RealGLES::GenVertexArrays(1, &g_quadVao);
    RealGLES::GenBuffers(1, &g_quadVbo);
    RealGLES::BindVertexArray(g_quadVao);
    RealGLES::BindBuffer(GL_ARRAY_BUFFER, g_quadVbo);
    RealGLES::BufferData(GL_ARRAY_BUFFER, sizeof(kVerts), kVerts, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, (void*)0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, (void*)8);
    RealGLES::BindVertexArray(0);
}

// ---------------------------------------------------------------------------
// Ruffle state & font loading
// ---------------------------------------------------------------------------
static bool g_ruffleInited = false;
static std::unordered_map<std::string, std::vector<uint8_t>> g_fontStore;
static std::unordered_map<IggyLibrary, std::string> g_libraries;
static IggyLibrary g_nextLibId = 1;

struct RuffleMovieEntry {
    RuffleVrPlayer* player = nullptr;
    std::string swfName;
    int width = 1920;
    int height = 1080;
    double lastAdvanceTime = 0.0;
    bool prevMouseDown = false;
    GLuint glTex = 0;
    int glTexW = 0;
    int glTexH = 0;
    std::vector<uint8_t> rgbaBuf;
    std::unordered_map<std::string, bool> hiddenPlaceholders;
    std::vector<std::string> hiddenClipNames;
    double lastRenderTime = 0.0;
    int lastRenderCursorX = -999;
    int lastRenderCursorY = -999;
    bool lastRenderClicking = false;
    RuffleVrCustomDrawRegion cachedRegions[128];
    int cachedRegionCount = 0;
    int cachedOutW = 0;
    int cachedOutH = 0;
};

extern "C" bool VR_GetMenuCursorPos(int* outX, int* outY) {
    auto& bridge = CRIggyVRBridge::Instance();
    if (bridge.m_lastCursorX >= 0 && bridge.m_lastCursorY >= 0) {
        if (outX) *outX = bridge.m_lastCursorX;
        if (outY) *outY = bridge.m_lastCursorY;
        return true;
    }
    return false;
}

static std::unordered_map<void*, RuffleMovieEntry*> g_movies;

static void RuffleLogCallback(int isError, const char* msg) {
    if (!msg) return;
    if (isError) {
        static int s_errLogCount = 0;
        if (s_errLogCount < 40) {
            ++s_errLogCount;
            LOGE("[ruffle] %s", msg);
            WriteLogToFile("RuffleErr", msg);
        }
    } else {
        LOGI("[ruffle] %s", msg);
    }
}

static void OnExtInterface(
    void* userData,
    const char* methodName, size_t methodLen,
    const int* argsKinds, const double* argsNums,
    const char* const* argsStrs, const size_t* argsStrLens,
    size_t argCount)
{
    if (!g_as3ExtCallback || !userData || !methodName) return;
    Iggy* iggy = static_cast<Iggy*>(userData);

    auto nameWide = UTF8toWide(methodName, methodLen);
    S32 nameLen = (S32)(nameWide.size() - 1);

    size_t allocSize = sizeof(IggyExternalFunctionCallUTF16) +
                       (argCount > 0 ? (argCount - 1) * sizeof(IggyDataValue) : 0);
    std::vector<uint8_t> callBuf(allocSize, 0);
    auto* call = reinterpret_cast<IggyExternalFunctionCallUTF16*>(callBuf.data());
    call->function_name.string = (IggyUTF16*)nameWide.data();
    call->function_name.length = nameLen;
    call->num_arguments = (S32)argCount;

    std::vector<std::vector<wchar_t>> wideArgs;
    wideArgs.reserve(argCount);
    for (size_t i = 0; i < argCount; ++i) {
        IggyDataValue& dst = call->arguments[i];
        int kind = argsKinds ? argsKinds[i] : RUFFLE_VR_ARG_NULL;
        if (kind == RUFFLE_VR_ARG_BOOL) {
            dst.type = IGGY_DATATYPE_boolean;
            dst.boolval = (argsNums && argsNums[i] != 0.0) ? 1 : 0;
        } else if (kind == RUFFLE_VR_ARG_NUMBER) {
            dst.type = IGGY_DATATYPE_number;
            dst.number = argsNums ? argsNums[i] : 0.0;
        } else if (kind == RUFFLE_VR_ARG_STRING && argsStrs && argsStrs[i]) {
            wideArgs.push_back(UTF8toWide(argsStrs[i], argsStrLens ? argsStrLens[i] : strlen(argsStrs[i])));
            dst.type = IGGY_DATATYPE_string_UTF16;
            dst.string16.string = (IggyUTF16*)wideArgs.back().data();
            dst.string16.length = (S32)(wideArgs.back().size() - 1);
        } else {
            dst.type = IGGY_DATATYPE_null;
        }
    }
    g_as3ExtCallback(g_as3ExtUserData, iggy, call);
}

static bool LoadFontBytes(std::initializer_list<const wchar_t*> candidates, std::vector<uint8_t>& out) {
    for (const wchar_t* cand : candidates) {
        if (AndroidLoadArchiveFile(cand, out) && !out.empty()) return true;
    }
    if (g_AssetManager) {
        for (const wchar_t* cand : candidates) {
            std::string path;
            for (wchar_t ch : std::wstring(cand)) {
                if (ch == L'\\') path.push_back('/');
                else if (ch <= 0x7f) path.push_back((char)ch);
            }
            AAsset* asset = AAssetManager_open(g_AssetManager, path.c_str(), AASSET_MODE_BUFFER);
            if (!asset && path.rfind('/') != std::string::npos) {
                std::string base = path.substr(path.rfind('/') + 1);
                asset = AAssetManager_open(g_AssetManager, ("font/" + base).c_str(), AASSET_MODE_BUFFER);
            }
            if (asset) {
                off_t len = AAsset_getLength(asset);
                if (len > 0) {
                    out.resize((size_t)len);
                    int got = AAsset_read(asset, out.data(), (size_t)len);
                    AAsset_close(asset);
                    if (got == len) return true;
                } else {
                    AAsset_close(asset);
                }
            }
        }
    }
    return false;
}

static bool InitRuffle() {
    if (g_ruffleInited) return true;
    ruffle_vr_set_log_cb(RuffleLogCallback);
    if (!ruffle_vr_init()) {
        LOGE("ruffle_vr_init FAILED — Vulkan/wgpu UI backend unavailable");
        return false;
    }

    std::vector<uint8_t> moj7, moj11;
    if (LoadFontBytes({
            L"font\\Mojangles.ttf", L"font/Mojangles.ttf",
            L"font\\Mojang Font_7.ttf", L"font/Mojang Font_7.ttf",
            L"Common/Media/font/Mojang Font_7.ttf" }, moj7)) {
        g_fontStore["Mojangles7"] = moj7;
        const char* aliases[] = {
            "Mojangles7", "Mojangles", "Mojang Font", "Mojang Font_7",
            "Minecraft", "Default", "Arial", "_sans", "_serif", "_typewriter",
            "Mojangles_Unicode_Bitmap", "Mojangles_Unicode", "Mojangles Bitmap"
        };
        for (const char* a : aliases) {
            ruffle_vr_stage_device_font(a, strlen(a), moj7.data(), moj7.size(), 0, 0);
        }
        LOGI("[Ruffle] Staged authentic Mojangles7 (%zu bytes) + aliases", moj7.size());
        WriteLogToFile("Ruffle", "Staged authentic Mojangles7 + RobotoFallback via Ruffle FontSet fallback");
    } else {
        LOGE("[Ruffle] Mojangles7 TTF missing!");
    }

    if (LoadFontBytes({
            L"font\\Mojang Font_11.ttf", L"font/Mojang Font_11.ttf",
            L"Common/Media/font/Mojang Font_11.ttf" }, moj11)) {
        g_fontStore["Mojangles11"] = moj11;
        ruffle_vr_stage_device_font("Mojangles11", 11, moj11.data(), moj11.size(), 0, 0);
        ruffle_vr_stage_device_font("Mojang Font_11", 14, moj11.data(), moj11.size(), 0, 0);
        LOGI("[Ruffle] Staged authentic Mojangles11 (%zu bytes)", moj11.size());
    }

    // Load Android/Quest system fallback font for Polish diacritics (ą ć ę ń ś ź ż / Ą Ć Ę Ń Ś Ź Ż)
    const char* kFallbackPaths[] = { "/system/fonts/Roboto-Regular.ttf", "/system/fonts/DroidSans.ttf" };
    for (const char* fpPath : kFallbackPaths) {
        FILE* fp = fopen(fpPath, "rb");
        if (!fp) continue;
        fseek(fp, 0, SEEK_END);
        long sz = ftell(fp);
        fseek(fp, 0, SEEK_SET);
        if (sz > 0 && sz < 16 * 1024 * 1024) {
            std::vector<uint8_t> fb((size_t)sz);
            size_t got = fread(fb.data(), 1, (size_t)sz, fp);
            fclose(fp);
            if (got == (size_t)sz) {
                g_fontStore["RobotoFallback"] = fb;
                ruffle_vr_stage_device_font("RobotoFallback", 14, fb.data(), fb.size(), 0, 0);
                LOGI("[Ruffle] Staged Unicode fallback font: %s (%zu bytes)", fpPath, fb.size());
                break;
            }
        } else {
            fclose(fp);
        }
    }

    const char* kDefaultCsv = "Mojangles7,RobotoFallback";
    ruffle_vr_set_default_fonts(kDefaultCsv, strlen(kDefaultCsv));

    g_ruffleInited = true;
    LOGI("[Ruffle] Headless Vulkan/wgpu UI engine ready");
    return true;
}

static size_t TtfDataSize(const uint8_t* d) {
    if (!d) return 0;
    auto be16 = [&](const uint8_t* p) { return (uint32_t)((p[0] << 8) | p[1]); };
    auto be32 = [&](const uint8_t* p) { return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3]; };
    uint32_t tag = be32(d);
    uint32_t maxEnd = 0;
    if (tag == 0x74746366) {
        uint32_t n = be32(d + 8);
        for (uint32_t f = 0; f < n; ++f) {
            const uint8_t* face = d + be32(d + 12 + f * 4);
            uint32_t nt = be16(face + 4);
            for (uint32_t t = 0; t < nt; ++t) {
                const uint8_t* rec = face + 12 + t * 16;
                uint32_t end = be32(rec + 8) + be32(rec + 12);
                if (end > maxEnd) maxEnd = end;
            }
        }
    } else {
        uint32_t nt = be16(d + 4);
        for (uint32_t t = 0; t < nt; ++t) {
            const uint8_t* rec = d + 12 + t * 16;
            uint32_t end = be32(rec + 8) + be32(rec + 12);
            if (end > maxEnd) maxEnd = end;
        }
    }
    return maxEnd;
}

static std::string SwfShortName(const std::string& raw) {
    std::string n = raw;
    auto s = n.rfind('/'); if (s != std::string::npos) n = n.substr(s + 1);
    auto b = n.rfind('\\'); if (b != std::string::npos) n = n.substr(b + 1);
    return n;
}

// Kept as a no-op symbol for main.cpp compatibility (Scaleform archived).
extern "C" void GFxVRSetUIRenderTarget() {}

// ===========================================================================
// IGGY API — System
// ===========================================================================
extern "C" RADEXPFUNC void RADEXPLINK IggyInit(IggyAllocator*) {
    InitRuffle();
}
extern "C" RADEXPFUNC void RADEXPLINK IggyShutdown(void) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyConfigureBool(IggyConfigureBoolName, rrbool) {}
extern "C" RADEXPFUNC void RADEXPLINK IggySetGDraw(GDrawFunctions* gdraw) { g_gdrawFuncs = gdraw; }
extern "C" RADEXPFUNC void RADEXPLINK IggySetWarningCallback(Iggy_WarningFunction*, void*) {}
extern "C" RADEXPFUNC void RADEXPLINK IggySetTraceCallbackUTF8(Iggy_TraceFunctionUTF8*, void*) {}
extern "C" RADEXPFUNC void RADEXPLINK IggySetCustomDrawCallback(Iggy_CustomDrawCallback* cb, void* ud) {
    g_customDrawCb = cb;
    g_customDrawData = ud;
}
extern "C" RADEXPFUNC void RADEXPLINK IggySetAS3ExternalFunctionCallbackUTF16(Iggy_AS3ExternalFunctionUTF16* cb, void* ud) {
    g_as3ExtCallback = cb;
    g_as3ExtUserData = ud;
}
extern "C" RADEXPFUNC void RADEXPLINK IggySetTextureSubstitutionCallbacks(
    Iggy_TextureSubstitutionCreateCallback* tc, Iggy_TextureSubstitutionDestroyCallback* td, void* ud) {
    g_texCreateCb = tc;
    g_texDestroyCb = td;
    g_texCbUserData = ud;
}
extern "C" RADEXPFUNC void RADEXPLINK IggySetFontCachingCalculationBuffer(S32, void*, S32) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyAudioUseDefault(void) {}
extern "C" RADEXPFUNC void RADEXPLINK IggySetDoubleClickTime(S32) {}
extern "C" RADEXPFUNC void RADEXPLINK IggySetTextCursorFlash(U32, U32) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyFlushInstalledFonts(void) {}

// ===========================================================================
// IGGY API — Fonts
// ===========================================================================
extern "C" RADEXPFUNC void RADEXPLINK IggyFontInstallTruetypeUTF8(
    const void* storage, S32, const char* fontname, S32 namelen, U32 fontflags) {
    if (!storage || !fontname) return;
    if (!InitRuffle()) return;
    std::string fname(fontname, (namelen > 0) ? (size_t)namelen : strlen(fontname));
    size_t sz = TtfDataSize((const uint8_t*)storage);
    if (sz == 0) return;
    ruffle_vr_stage_device_font(fname.c_str(), fname.size(), (const uint8_t*)storage, sz,
                                (fontflags & IGGY_FONTFLAG_bold) ? 1 : 0,
                                (fontflags & IGGY_FONTFLAG_italic) ? 1 : 0);
}
extern "C" RADEXPFUNC void RADEXPLINK IggyFontInstallTruetypeFallbackCodepointUTF8(const char*, S32, U32, S32) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyFontInstallBitmapUTF8(
    const IggyBitmapFontProvider*, const char* fontname, S32 namelen, U32) {
    if (!fontname) return;
    if (!InitRuffle()) return;
    std::string fname(fontname, (namelen > 0) ? (size_t)namelen : strlen(fontname));
    auto it = g_fontStore.find("Mojangles7");
    if (it != g_fontStore.end() && !it->second.empty()) {
        ruffle_vr_stage_device_font(fname.c_str(), fname.size(), it->second.data(), it->second.size(), 0, 0);
    }
}
extern "C" RADEXPFUNC void RADEXPLINK IggyFontRemoveUTF8(const char*, S32, U32) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyFontSetIndirectUTF8(const char*, S32, U32, const char*, S32, U32) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyFontSetFallbackFontUTF8(const char*, S32, U32) {}

// ===========================================================================
// IGGY API — Libraries (skinHD.swf, platformskinHD.swf, etc.)
// ===========================================================================
extern "C" RADEXPFUNC IggyLibrary RADEXPLINK IggyLibraryCreateFromMemoryUTF16(
    IggyUTF16 const* url, void const* data, U32 size, IggyPlayerConfig*) {
    if (!InitRuffle() || !data || size < 8) return IGGY_INVALID_LIBRARY;
    std::string name = "skin.swf";
    if (url) {
#if __SIZEOF_WCHAR_T__ == 4
        const wchar_t* wcs = reinterpret_cast<const wchar_t*>(url);
        name = SwfShortName(UTF32toUTF8(wcs, wcslen(wcs)));
#else
        name = SwfShortName(UTF16toUTF8(url, 256));
#endif
    }
    ruffle_vr_cache_import_global(name.c_str(), name.size(), (const uint8_t*)data, size);
    if (name == "platformskinHD.swf") {
        const char* alias = "platformskin.swf";
        ruffle_vr_cache_import_global(alias, strlen(alias), (const uint8_t*)data, size);
    }
    for (auto& kv : g_movies) {
        if (kv.second && kv.second->player) {
            ruffle_vr_cache_import(kv.second->player, name.c_str(), name.size(), (const uint8_t*)data, size);
            if (name == "platformskinHD.swf") {
                const char* alias = "platformskin.swf";
                ruffle_vr_cache_import(kv.second->player, alias, strlen(alias), (const uint8_t*)data, size);
            }
        }
    }
    IggyLibrary id = g_nextLibId++;
    g_libraries[id] = name;
    LOGI("[Ruffle] Library cached: %s (%u bytes)", name.c_str(), size);
    return id;
}

extern "C" RADEXPFUNC IggyLibrary RADEXPLINK IggyLibraryCreateFromMemory(
    char const* url, void const* data, U32 size, IggyPlayerConfig*) {
    if (!InitRuffle() || !data || size < 8) return IGGY_INVALID_LIBRARY;
    std::string name = SwfShortName(url ? url : "skin.swf");
    ruffle_vr_cache_import_global(name.c_str(), name.size(), (const uint8_t*)data, size);
    IggyLibrary id = g_nextLibId++;
    g_libraries[id] = name;
    LOGI("[Ruffle] Library cached: %s (%u bytes)", name.c_str(), size);
    return id;
}

extern "C" RADEXPFUNC void RADEXPLINK IggyLibraryDestroy(IggyLibrary lib) {
    g_libraries.erase(lib);
}

// ===========================================================================
// IGGY API — Player lifecycle
// ===========================================================================
extern "C" RADEXPFUNC Iggy* RADEXPLINK IggyPlayerCreateFromMemory(
    void const* data, U32 size, IggyPlayerConfig*) {
    if (!InitRuffle() || !data || size < 8) return nullptr;

    std::string swfName = g_currentLoadingMovieName;
    g_currentLoadingMovieName.clear();
    std::string url = swfName.empty() ? "file://mcle.swf" : ("file://" + SwfShortName(swfName));

    RuffleVrPlayer* rp = ruffle_vr_player_create(
        1920, 1080, (const uint8_t*)data, size, url.c_str(),
        "/sdcard/Android/data/com.minecraft.legacy.vr/files");
    if (!rp) {
        LOGE("[Ruffle] Player create FAILED for %s (%u bytes)", swfName.c_str(), size);
        return nullptr;
    }

    int mw = ruffle_vr_player_movie_width(rp);
    int mh = ruffle_vr_player_movie_height(rp);
    if (mw <= 0) mw = 1920;
    if (mh <= 0) mh = 1080;
    float fps = ruffle_vr_player_frame_rate(rp);
    if (fps <= 0.0f) fps = 60.0f;

    Iggy* iggy = new Iggy();
    iggy->displayWidth = mw;
    iggy->displayHeight = mh;
    iggy->properties.movie_width_in_pixels = mw;
    iggy->properties.movie_height_in_pixels = mh;
    iggy->properties.movie_frame_rate_from_file_in_fps = fps;
    iggy->properties.movie_frame_rate_current_in_fps = fps;
    iggy->frameDurationSeconds = 1.0 / (double)fps;
    iggy->needsInitialTick = true;
    iggy->rootPath.f = iggy;
    iggy->rootPath.parent = nullptr;
    iggy->rootPath.name = 0;
    iggy->swfName = swfName;

    ruffle_vr_player_set_ext_interface_cb(rp, OnExtInterface, iggy);

    auto* entry = new RuffleMovieEntry();
    entry->player = rp;
    entry->swfName = swfName;
    entry->width = mw;
    entry->height = mh;
    entry->lastAdvanceTime = GetTimeSec();
    g_movies[iggy] = entry;

    LOGI("[Ruffle] Movie created: %s (%dx%d @ %.1f fps, %u bytes)",
         swfName.empty() ? "<unnamed>" : swfName.c_str(), mw, mh, fps, size);
    return iggy;
}

extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerDestroy(Iggy* player) {
    if (!player) return;
    auto it = g_movies.find(player);
    if (it != g_movies.end()) {
        auto* e = it->second;
        if (e->glTex) RealGLES::DeleteTextures(1, &e->glTex);
        if (e->player) ruffle_vr_player_destroy(e->player);
        delete e;
        g_movies.erase(it);
    }
    delete player;
}

extern "C" RADEXPFUNC IggyProperties* RADEXPLINK IggyPlayerProperties(Iggy* player) {
    return player ? &player->properties : nullptr;
}
extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerSetUserdata(Iggy* p, void* d) { if (p) p->userdata = d; }
extern "C" RADEXPFUNC void* RADEXPLINK IggyPlayerGetUserdata(Iggy* p) { return p ? p->userdata : nullptr; }

extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerSetDisplaySize(Iggy* f, S32 w, S32 h) {
    if (!f || w <= 0 || h <= 0) return;
    f->displayWidth = w;
    f->displayHeight = h;
    auto it = g_movies.find(f);
    if (it != g_movies.end() && it->second->player) {
        it->second->width = w;
        it->second->height = h;
        ruffle_vr_player_set_viewport(it->second->player, w, h);
    }
}

extern "C" RADEXPFUNC rrbool RADEXPLINK IggyPlayerReadyToTick(Iggy* p) {
    if (!p) return false;
    auto it = g_movies.find(p);
    if (it == g_movies.end()) return false;
    if (p->needsInitialTick) return true;
    return (GetTimeSec() - it->second->lastAdvanceTime) >= p->frameDurationSeconds;
}

extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerInitializeAndTickRS(Iggy* player) {
    if (!player) return;
    auto it = g_movies.find(player);
    if (it == g_movies.end() || !it->second->player) return;
    ruffle_vr_player_tick(it->second->player, 1.0f / 60.0f);
    it->second->lastAdvanceTime = GetTimeSec();
    player->needsInitialTick = false;
}

extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerTickRS(Iggy* player) {
    if (!player) return;
    auto it = g_movies.find(player);
    if (it == g_movies.end() || !it->second->player) return;
    double now = GetTimeSec();
    double dt = now - it->second->lastAdvanceTime;
    if (dt < 0.001) dt = 1.0 / 60.0;
    if (dt > 0.1) dt = 0.1;
    ruffle_vr_player_tick(it->second->player, (float)dt);
    it->second->lastAdvanceTime = now;
    player->needsInitialTick = false;
}

extern "C" RADEXPFUNC rrbool RADEXPLINK IggyPlayerGetValid(Iggy* f) {
    return f && g_movies.find(f) != g_movies.end();
}

// ===========================================================================
// IGGY API — Rendering (headless Ruffle RGBA -> OpenXR GLES UI FBO)
// ===========================================================================
extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerDraw(Iggy* f) {
    if (!f || !g_ruffleInited) return;
    auto it = g_movies.find(f);
    if (it == g_movies.end() || !it->second->player) return;
    RuffleMovieEntry* e = it->second;

    auto isPanorama = [](const std::string& s) {
        std::string lo = s;
        for (char& c : lo) c = (char)tolower(c);
        return lo.find("panorama") != std::string::npos;
    };
    if (isPanorama(e->swfName) || isPanorama(f->swfName)) return;

    auto& bridge = CRIggyVRBridge::Instance();
    if (UISceneHasInputFocus(f) && bridge.m_lastCursorX >= 0 && bridge.m_lastCursorY >= 0) {
        double mx = (double)bridge.m_lastCursorX;
        double my = (double)bridge.m_lastCursorY;
        ruffle_vr_player_mouse_move(e->player, mx, my);
        if (bridge.m_lastClicking != e->prevMouseDown) {
            ruffle_vr_player_mouse_button(e->player, mx, my, 0, bridge.m_lastClicking ? 1 : 0);
            e->prevMouseDown = bridge.m_lastClicking;
        }
    }

    // Collect custom-draw regions from Ruffle and hide placeholder clips before rendering.
    // Note: ruffle_core::Player::custom_draw_regions() strips the "iggy_" prefix from clip names,
    // so we must hide "iggy_" + name (falling back to name itself).
    // Throttle expensive 1920x1080 wgpu->CPU readback to ~30 Hz when cursor state hasn't changed,
    // reusing e->glTex and cachedRegions in between to keep VR framerate smooth in Creative/menus.
    double nowSec = GetTimeSec();
    bool cursorChanged = (bridge.m_lastCursorX != e->lastRenderCursorX) ||
                         (bridge.m_lastCursorY != e->lastRenderCursorY) ||
                         (bridge.m_lastClicking != e->lastRenderClicking);
    bool needRuffleRender = (e->glTex == 0) || cursorChanged || ((nowSec - e->lastRenderTime) >= 0.066);

    RuffleVrCustomDrawRegion* regions = e->cachedRegions;
    int regionCount = e->cachedRegionCount;
    int outW = e->cachedOutW;
    int outH = e->cachedOutH;

    if (needRuffleRender) {
        if (g_customDrawCb) {
            // ruffle_core::Player::custom_draw_regions() skips nodes with visible==false.
            // Because we hide iggy_* placeholders before ruffle_vr_player_render(), calling
            // custom_draw_regions() on frame 2+ returned 0 and wiped out every item icon,
            // the 3D player paperdoll, skin previews, and the Splash text after 1 frame!
            // Temporarily unhide our previously hidden clips to query live bounds (moving
            // pointerIcon, scrolled slots, tab switches), then re-hide them before render().
            for (const std::string& clipName : e->hiddenClipNames) {
                ruffle_vr_player_set_visible(e->player, clipName.c_str(), clipName.size(), 1);
            }
            int newCount = ruffle_vr_player_custom_draw_regions(e->player, regions, 128);
            if (newCount > 128) newCount = 128;
            if (newCount > 0) {
                for (int i = 0; i < newCount; ++i) {
                    std::string rn(regions[i].name);
                    if (rn.empty()) continue;
                    std::string iggyName = "iggy_" + rn;
                    std::string usedName;
                    if (ruffle_vr_player_set_visible(e->player, iggyName.c_str(), iggyName.size(), 0) > 0) {
                        usedName = iggyName;
                    } else if (ruffle_vr_player_set_visible(e->player, rn.c_str(), rn.size(), 0) > 0) {
                        usedName = rn;
                    }
                    if (!usedName.empty() && !e->hiddenPlaceholders[rn]) {
                        e->hiddenPlaceholders[rn] = true;
                        e->hiddenClipNames.push_back(usedName);
                        LOGI("[Ruffle] Hid custom-draw placeholder '%s' (region '%s')", usedName.c_str(), rn.c_str());
                    }
                }
                e->cachedRegionCount = newCount;
                regionCount = newCount;
            } else {
                // Re-hide even if no regions returned (safety) and keep previous cachedRegions.
                for (const std::string& clipName : e->hiddenClipNames) {
                    ruffle_vr_player_set_visible(e->player, clipName.c_str(), clipName.size(), 0);
                }
                regionCount = e->cachedRegionCount;
            }
        }

        int rw = e->width > 0 ? e->width : 1920;
        int rh = e->height > 0 ? e->height : 1080;
        size_t need = (size_t)rw * (size_t)rh * 4;
        if (e->rgbaBuf.size() < need) e->rgbaBuf.resize(need);

        if (!ruffle_vr_player_render(e->player, e->rgbaBuf.data(), e->rgbaBuf.size(), &outW, &outH)) {
            return;
        }
        e->cachedOutW = outW;
        e->cachedOutH = outH;
        e->lastRenderTime = nowSec;
        e->lastRenderCursorX = bridge.m_lastCursorX;
        e->lastRenderCursorY = bridge.m_lastCursorY;
        e->lastRenderClicking = bridge.m_lastClicking;
    }

    GLint prevFBO = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFBO);
    RealGLES::BindFramebuffer(GL_FRAMEBUFFER, bridge.m_fboId);
    RealGLES::Viewport(0, 0, bridge.m_uiWidth, bridge.m_uiHeight);

    EnsureQuadBlitter();
    if (g_quadProg != 0 && outW > 0 && outH > 0) {
        if (e->glTex == 0) {
            RealGLES::GenTextures(1, &e->glTex);
            RealGLES::BindTexture(GL_TEXTURE_2D, e->glTex);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            RealGLES::TexParam(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            e->glTexW = 0;
            e->glTexH = 0;
        }
        RealGLES::ActiveTexture(GL_TEXTURE0);
        glBindSampler(0, 0);
        RealGLES::BindTexture(GL_TEXTURE_2D, e->glTex);
        if (needRuffleRender) {
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            if (e->glTexW != outW || e->glTexH != outH) {
                RealGLES::TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, outW, outH, 0, GL_RGBA, GL_UNSIGNED_BYTE, e->rgbaBuf.data());
                e->glTexW = outW;
                e->glTexH = outH;
            } else {
                RealGLES::TexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, outW, outH, GL_RGBA, GL_UNSIGNED_BYTE, e->rgbaBuf.data());
            }
        }

        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glDisable(GL_SCISSOR_TEST);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
        RealGLES::UseProgram(g_quadProg);
        RealGLES::Uniform1i(g_uQuadTex, 0);
        RealGLES::BindVertexArray(g_quadVao);
        RealGLES::DrawArrays(GL_TRIANGLES, 0, 6);
        RealGLES::BindVertexArray(0);
    }

    C4JRender::Instance().InvalidateTextureCache();

    // Engine custom draw (3D items, player paperdoll, skin previews, splash text) on top of the SWF layer.
    // Disable VR camera matrix override so UI custom draw uses orthographic/UI matrices instead of
    // sticking models to the HMD view, and clear depth so stale depth never hides 3D previews.
    if (g_customDrawCb && regionCount > 0) {
        const bool prevVR = C4JRender::Instance().IsVRActive();
        C4JRender::Instance().SetVRActive(false);
        // Disable world fog during UI custom draw! Items are positioned at Z = -2000 in
        // UIController::setupCustomDrawMatrices(), so active world fog (far ~100) fogs every
        // Creative/Inventory item 100% into flat u_FogColor (invisible on the grey panel).
        C4JRender::Instance().StateSetFogEnable(false);
        C4JRender::Instance().StateSetFaceCull(false);
        C4JRender::Instance().StateSetDepthFunc(GL_LEQUAL);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glDisable(GL_SCISSOR_TEST);
        glDepthRangef(0.0f, 1.0f);
        glClearDepthf(1.0f);
        glDepthFunc(GL_LEQUAL);
        RealGLES::DepthMask(GL_TRUE);
        RealGLES::Clear(GL_DEPTH_BUFFER_BIT);
        float sx = (outW > 0) ? (float)bridge.m_uiWidth / (float)outW : 1.0f;
        float sy = (outH > 0) ? (float)bridge.m_uiHeight / (float)outH : 1.0f;
        for (int i = 0; i < regionCount; ++i) {
            if (regions[i].x1 <= regions[i].x0 || regions[i].y1 <= regions[i].y0) continue;
            IggyCustomDrawCallbackRegion reg;
            memset(&reg, 0, sizeof(reg));
            reg.name = RegionNameUTF16(regions[i].name);
            reg.x0 = regions[i].x0 * sx;
            reg.y0 = regions[i].y0 * sy;
            reg.x1 = regions[i].x1 * sx;
            reg.y1 = regions[i].y1 * sy;
            reg.rgba_mul[0] = reg.rgba_mul[1] = reg.rgba_mul[2] = reg.rgba_mul[3] = 1.0f;
            g_customDrawCb(g_customDrawData, f, &reg);
        }
        C4JRender::Instance().SetVRActive(prevVR);
        C4JRender::Instance().InvalidateTextureCache();
    }

    RealGLES::BindFramebuffer(GL_FRAMEBUFFER, prevFBO);
}

extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerDrawTilesStart(Iggy*) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerDrawTile(Iggy* f, S32, S32, S32, S32, S32) { IggyPlayerDraw(f); }
extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerDrawTilesEnd(Iggy*) {}

// ===========================================================================
// IGGY API — ValuePath & Properties
// ===========================================================================
extern "C" RADEXPFUNC IggyValuePath* RADEXPLINK IggyPlayerRootPath(Iggy* f) {
    return f ? &f->rootPath : nullptr;
}

extern "C" RADEXPFUNC rrbool RADEXPLINK IggyValuePathMakeNameRef(
    IggyValuePath* result, IggyValuePath* parent, char const* name) {
    if (!result || !parent || !name) return false;
    result->f = parent->f;
    result->parent = parent;
    result->name = RegisterFastName(name);
    result->ref = nullptr;
    result->index = 0;
    result->type = 0;
    return true;
}

extern "C" RADEXPFUNC IggyName RADEXPLINK IggyPlayerCreateFastName(Iggy*, IggyUTF16 const* name, S32 len) {
    if (!name) return 0;
#if __SIZEOF_WCHAR_T__ == 4
    const wchar_t* wcs = reinterpret_cast<const wchar_t*>(name);
    size_t wlen = (len >= 0) ? (size_t)len : wcslen(wcs);
    return RegisterFastName(UTF32toUTF8(wcs, wlen));
#else
    return RegisterFastName(UTF16toUTF8(name, len));
#endif
}

extern "C" RADEXPFUNC IggyName RADEXPLINK IggyPlayerCreateFastNameUTF8(Iggy*, char const* name, S32 len) {
    if (!name) return 0;
    return RegisterFastName(len >= 0 ? std::string(name, (size_t)len) : std::string(name));
}

extern "C" RADEXPFUNC IggyResult RADEXPLINK IggyValueGetF64RS(
    IggyValuePath* var, IggyName sub_name, char const* sub_name_utf8, F64* result) {
    if (!var || !result || !var->f) return IGGY_RESULT_Error_InvalidArgument;
    *result = 0.0;
    auto it = g_movies.find(var->f);
    if (it == g_movies.end() || !it->second->player) return IGGY_RESULT_Error_InvalidIggy;
    std::string path = ResolvePath(var);
    std::string prop = sub_name_utf8 ? sub_name_utf8 : FastNameStr(sub_name);
    float rect[4] = {};
    if (!path.empty() && ruffle_vr_player_get_rect(it->second->player, path.c_str(), path.size(), rect)) {
        if (prop == "x") *result = rect[0];
        else if (prop == "y") *result = rect[1];
        else if (prop == "width") *result = rect[2];
        else if (prop == "height") *result = rect[3];
    }
    return IGGY_RESULT_SUCCESS;
}

extern "C" RADEXPFUNC IggyResult RADEXPLINK IggyValueGetBooleanRS(
    IggyValuePath*, IggyName, char const*, rrbool* result) {
    if (!result) return IGGY_RESULT_Error_InvalidArgument;
    *result = 0;
    return IGGY_RESULT_SUCCESS;
}

extern "C" RADEXPFUNC rrbool RADEXPLINK IggyValueSetBooleanRS(
    IggyValuePath* var, IggyName sub_name, char const* sub_name_utf8, rrbool value) {
    if (!var || !var->f) return false;
    auto it = g_movies.find(var->f);
    if (it == g_movies.end() || !it->second->player) return false;
    std::string path = ResolvePath(var);
    std::string prop = sub_name_utf8 ? sub_name_utf8 : FastNameStr(sub_name);
    if (prop == "visible" && !path.empty()) {
        return ruffle_vr_player_set_visible(it->second->player, path.c_str(), path.size(), value ? 1 : 0) > 0;
    }
    return false;
}

extern "C" RADEXPFUNC rrbool RADEXPLINK IggyValueSetF64RS(
    IggyValuePath*, IggyName, char const*, F64) {
    return false;
}

extern "C" RADEXPFUNC IggyResult RADEXPLINK IggyValueGetTypeRS(
    IggyValuePath* var, IggyName sub_name, char const* sub_name_utf8, IggyDatatype* result) {
    if (!result || !var || !var->f) return IGGY_RESULT_Error_InvalidArgument;
    *result = IGGY_DATATYPE_undefined;
    auto it = g_movies.find(var->f);
    if (it == g_movies.end() || !it->second->player) return IGGY_RESULT_Error_InvalidIggy;
    std::string path = ResolvePath(var);
    std::string prop = sub_name_utf8 ? sub_name_utf8 : FastNameStr(sub_name);
    std::string full = path.empty() ? prop : (prop.empty() ? path : (path + "." + prop));
    float rect[4] = {};
    if (!full.empty() && ruffle_vr_player_get_rect(it->second->player, full.c_str(), full.size(), rect)) {
        *result = IGGY_DATATYPE_object;
    }
    return IGGY_RESULT_SUCCESS;
}

// ===========================================================================
// IGGY API — AS3 Method Calls
// ===========================================================================
extern "C" RADEXPFUNC IggyResult RADEXPLINK IggyPlayerCallMethodRS(
    Iggy* f, IggyDataValue* result, IggyValuePath* target,
    IggyName methodname, S32 numargs, IggyDataValue* args) {
    if (!f) return IGGY_RESULT_Error_InvalidIggy;
    auto it = g_movies.find(f);
    if (it == g_movies.end() || !it->second->player) return IGGY_RESULT_Error_InvalidIggy;
    RuffleVrPlayer* rp = it->second->player;

    std::string path = ResolvePath(target);
    const std::string& method = FastNameStr(methodname);

    // Zero-arg string getter fast path (e.g. getLabel)
    if (result && numargs == 0 && (method == "getLabel" || method == "GetLabel")) {
        char buf[1024] = {};
        int n = ruffle_vr_player_call_method_string(
            rp, path.c_str(), path.size(), method.c_str(), method.size(), buf, sizeof(buf));
        if (n >= 0) {
            static std::vector<wchar_t> s_retWide;
            s_retWide = UTF8toWide(buf, (size_t)n);
            result->type = IGGY_DATATYPE_string_UTF16;
            result->string16.string = (IggyUTF16*)s_retWide.data();
            result->string16.length = (S32)(s_retWide.size() - 1);
            return IGGY_RESULT_SUCCESS;
        }
    }

    std::vector<int> kinds((size_t)(numargs > 0 ? numargs : 0), RUFFLE_VR_ARG_NULL);
    std::vector<double> nums((size_t)(numargs > 0 ? numargs : 0), 0.0);
    std::vector<std::string> strStorage;
    std::vector<const char*> strPtrs((size_t)(numargs > 0 ? numargs : 0), nullptr);
    std::vector<size_t> strLens((size_t)(numargs > 0 ? numargs : 0), 0);
    strStorage.reserve((size_t)(numargs > 0 ? numargs : 0));

    for (S32 i = 0; i < numargs && args; ++i) {
        switch (args[i].type) {
        case IGGY_DATATYPE_boolean:
            kinds[i] = RUFFLE_VR_ARG_BOOL;
            nums[i] = args[i].boolval ? 1.0 : 0.0;
            break;
        case IGGY_DATATYPE_number:
            kinds[i] = RUFFLE_VR_ARG_NUMBER;
            nums[i] = args[i].number;
            break;
        case IGGY_DATATYPE_string_UTF8:
            kinds[i] = RUFFLE_VR_ARG_STRING;
            if (args[i].string8.string) {
                strStorage.emplace_back(args[i].string8.string);
                strPtrs[i] = strStorage.back().c_str();
                strLens[i] = strStorage.back().size();
            } else {
                strStorage.emplace_back("");
                strPtrs[i] = "";
                strLens[i] = 0;
            }
            break;
        case IGGY_DATATYPE_string_UTF16:
            kinds[i] = RUFFLE_VR_ARG_STRING;
            if (args[i].string16.string) {
#if __SIZEOF_WCHAR_T__ == 4
                const wchar_t* wcs = reinterpret_cast<const wchar_t*>(args[i].string16.string);
                size_t wlen = args[i].string16.length > 0 ? (size_t)args[i].string16.length : wcslen(wcs);
                strStorage.push_back(UTF32toUTF8(wcs, wlen));
#else
                strStorage.push_back(UTF16toUTF8(args[i].string16.string, args[i].string16.length));
#endif
                strPtrs[i] = strStorage.back().c_str();
                strLens[i] = strStorage.back().size();
            } else {
                strStorage.emplace_back("");
                strPtrs[i] = "";
                strLens[i] = 0;
            }
            break;
        case IGGY_DATATYPE_fastname:
            kinds[i] = RUFFLE_VR_ARG_STRING;
            strStorage.push_back(FastNameStr(args[i].fastname));
            strPtrs[i] = strStorage.back().c_str();
            strLens[i] = strStorage.back().size();
            break;
        default:
            kinds[i] = RUFFLE_VR_ARG_NUMBER;
            nums[i] = 0.0;
            break;
        }
    }

    int rc = ruffle_vr_player_call_method(
        rp, path.c_str(), path.size(), method.c_str(), method.size(),
        kinds.empty() ? nullptr : kinds.data(),
        nums.empty() ? nullptr : nums.data(),
        strPtrs.empty() ? nullptr : strPtrs.data(),
        strLens.empty() ? nullptr : strLens.data(),
        (size_t)(numargs > 0 ? numargs : 0));

    // Several SWFs (fourj.Base::FJ_Label, FJ_HtmlText, FJ_Label_Blink, FJ_LabelOutline)
    // declare Init(label) with 1 arg instead of Init(label, id) — retry with 1 arg on failure.
    if (rc < 0 && method == "Init" && numargs == 2) {
        rc = ruffle_vr_player_call_method(
            rp, path.c_str(), path.size(), method.c_str(), method.size(),
            kinds.data(), nums.data(), strPtrs.data(), strLens.data(), 1);
    }

    static int s_failLogs = 0;
    if (rc < 0 && s_failLogs < 40) {
        ++s_failLogs;
        LOGE("[Ruffle] call_method FAIL #%d: path='%s' method='%s' argc=%d rc=%d",
             s_failLogs, path.c_str(), method.c_str(), numargs, rc);
        char msg[256];
        snprintf(msg, sizeof(msg), "call_method FAIL #%d: path='%s' method='%s' argc=%d rc=%d",
                 s_failLogs, path.c_str(), method.c_str(), numargs, rc);
        WriteLogToFile("RuffleErr", msg);
    }

    if (result) {
        result->type = IGGY_DATATYPE_boolean;
        result->boolval = (rc > 0) ? 1 : 0;
    }
    return (rc >= 0) ? IGGY_RESULT_SUCCESS : IGGY_RESULT_Error_Actionscript;
}

// ===========================================================================
// IGGY API — Events
// ===========================================================================
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventNone(IggyEvent* e) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_None; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventResize(IggyEvent* e) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_Resize; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventActivate(IggyEvent* e, IggyActivestate s) { if (e) { memset(e, 0, sizeof(*e)); e->type = s; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventMouseLeave(IggyEvent* e) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_MouseLeave; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventMouseMove(IggyEvent* e, S32 x, S32 y) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_MouseMove; e->x = x; e->y = y; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventMouseButton(IggyEvent* e, IggyMousebutton btn) { if (e) { memset(e, 0, sizeof(*e)); e->type = btn; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventMouseWheel(IggyEvent* e, S16 delta) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_MouseWheel; e->x = delta; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventKey(IggyEvent* e, IggyKeyevent evt, IggyKeycode key, IggyKeyloc loc) { if (e) { memset(e, 0, sizeof(*e)); e->type = evt; e->keycode = key; e->keyloc = loc; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventChar(IggyEvent* e, S32 charcode) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_Char; e->keycode = charcode; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventFocusLost(IggyEvent* e) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_FocusLost; } }
extern "C" RADEXPFUNC void RADEXPLINK IggyMakeEventFocusGained(IggyEvent* e, S32 dir) { if (e) { memset(e, 0, sizeof(*e)); e->type = IGGY_EVENTTYPE_Activate; e->keycode = dir; } }

extern "C" RADEXPFUNC rrbool RADEXPLINK IggyPlayerDispatchEventRS(
    Iggy* player, IggyEvent* event, IggyEventResult* result) {
    if (!player || !event) return false;
    auto it = g_movies.find(player);
    if (it == g_movies.end() || !it->second->player) return false;
    RuffleVrPlayer* rp = it->second->player;
    if (result) { result->new_flags = 0; result->focus_change = 0; result->focus_direction = 0; }

    switch (event->type) {
    case IGGY_EVENTTYPE_KeyDown:
    case IGGY_EVENTTYPE_KeyUp:
        ruffle_vr_player_key(rp, event->keycode, event->type == IGGY_EVENTTYPE_KeyDown ? 1 : 0);
        break;
    case IGGY_EVENTTYPE_Char:
        if (event->keycode > 0) ruffle_vr_player_char(rp, (uint32_t)event->keycode);
        break;
    case IGGY_EVENTTYPE_MouseMove: {
        // Keep the in-SWF pointer locked to the right-controller raycast when active so
        // UIScene_AbstractContainerMenu::tick()'s stale stick m_pointerPos never pulls it off-center.
        auto& bridge = CRIggyVRBridge::Instance();
        double mx = (bridge.m_lastCursorX >= 0 && bridge.m_lastCursorY >= 0) ? (double)bridge.m_lastCursorX : (double)event->x;
        double my = (bridge.m_lastCursorX >= 0 && bridge.m_lastCursorY >= 0) ? (double)bridge.m_lastCursorY : (double)event->y;
        ruffle_vr_player_mouse_move(rp, mx, my);
        break;
    }
    case IGGY_EVENTTYPE_MouseLeftDown:
        ruffle_vr_player_mouse_button(rp, (double)event->x, (double)event->y, 0, 1);
        break;
    case IGGY_EVENTTYPE_MouseLeftUp:
        ruffle_vr_player_mouse_button(rp, (double)event->x, (double)event->y, 0, 0);
        break;
    case IGGY_EVENTTYPE_MouseRightDown:
        ruffle_vr_player_mouse_button(rp, (double)event->x, (double)event->y, 1, 1);
        break;
    case IGGY_EVENTTYPE_MouseRightUp:
        ruffle_vr_player_mouse_button(rp, (double)event->x, (double)event->y, 1, 0);
        break;
    case IGGY_EVENTTYPE_MouseWheel:
        ruffle_vr_player_mouse_wheel(rp, event->x);
        break;
    default:
        break;
    }
    return true;
}

extern "C" RADEXPFUNC void RADEXPLINK IggyPlayerSetShiftState(Iggy*, rrbool, rrbool, rrbool, rrbool) {}
extern "C" RADEXPFUNC rrbool RADEXPLINK IggyPlayerHasFocusedEditableTextfield(Iggy*) { return false; }
extern "C" RADEXPFUNC rrbool RADEXPLINK IggyDebugGetMemoryUseInfo(Iggy*, IggyLibrary, char const*, S32, S32, IggyMemoryUseInfo*) { return false; }
extern "C" RADEXPFUNC HIGGYPERFMON RADEXPLINK IggyPerfmonCreate(iggyperfmon_malloc*, iggyperfmon_free*, void*) { return nullptr; }
extern "C" RADEXPFUNC void RADEXPLINK IggyInstallPerfmon(void*) {}
extern "C" RADEXPFUNC void RADEXPLINK IggyPerfmonTickAndDraw(HIGGYPERFMON, GDrawFunctions*, const IggyPerfmonPad*, int, int, int, int) {}
extern "C" RADEXPFUNC HIGGYEXP RADEXPLINK IggyExpCreate(char*, S32, void*, S32) { return nullptr; }
extern "C" RADEXPFUNC void RADEXPLINK IggyUseExplorer(Iggy*, void*) {}
extern "C" RADEXPFUNC rrbool RADEXPLINK IggyValueRefCheck(IggyValueRef) { return false; }
extern "C" RADEXPFUNC void RADEXPLINK IggyValueRefFree(Iggy*, IggyValueRef) {}
extern "C" RADEXPFUNC IggyValueRef RADEXPLINK IggyValueRefFromPath(IggyValuePath*, IggyValueRefType) { return nullptr; }
extern "C" RADEXPFUNC rrbool RADEXPLINK IggyIsValueRefSameObjectAsTempRef(IggyValueRef, IggyTempRef) { return false; }
extern "C" RADEXPFUNC rrbool RADEXPLINK IggyIsValueRefSameObjectAsValuePath(IggyValueRef, IggyValuePath*, IggyName, char const*) { return false; }
extern "C" RADEXPFUNC void RADEXPLINK IggySetValueRefLimit(Iggy*, S32) {}
extern "C" RADEXPFUNC S32 RADEXPLINK IggyDebugGetNumValueRef(Iggy*) { return 0; }
extern "C" RADEXPFUNC IggyValueRef RADEXPLINK IggyValueRefCreateArray(Iggy*, S32) { return nullptr; }
