// ==============================================================================
// main.cpp - Android NativeActivity & OpenXR VR Main Loop for Quest 3
// Minecraft: Legacy Console Edition (Native 4J Studios C++ Port)
// ==============================================================================

#define REAL_GL_DIRECT
#include "stdafx.h"

#include <android_native_app_glue.h>
#include <android/log.h>
#include <android/input.h>
#include <android/configuration.h>
#include <unistd.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <cstdio>
#include <fstream>
#include <ctime>
#include <cmath>
#include <algorithm>
#include <atomic>
#include <mutex>
#include <dirent.h>
#include <jni.h>

#include <android/asset_manager.h>

#define LOG_TAG "MCLegacy"

extern void WriteLogToFile(const char* tag, const char* str);
static void EnsureDirectory(const std::string& path);
static std::string s_storagePath;
static bool s_hasSavedLanguagePreference = false;
static DWORD s_savedLanguagePreference = MINECRAFT_LANGUAGE_DEFAULT;
static DWORD s_savedLocalePreference = MINECRAFT_LANGUAGE_DEFAULT;

static bool LoadAndroidLanguagePreference(DWORD& language, DWORD& locale) {
    if (s_storagePath.empty()) return false;

    std::ifstream config(s_storagePath + "/language.cfg");
    unsigned int storedLanguage = 0;
    unsigned int storedLocale = 0;
    if (!(config >> storedLanguage >> storedLocale) || storedLanguage > 0xff || storedLocale > 0xff)
        return false;

    language = static_cast<DWORD>(storedLanguage);
    locale = static_cast<DWORD>(storedLocale);
    return true;
}

void AndroidSaveLanguagePreference(DWORD language, DWORD locale) {
    if (s_storagePath.empty() || language > 0xff || locale > 0xff) return;

    const std::string path = s_storagePath + "/language.cfg";
    const std::string tempPath = path + ".tmp";
    std::ofstream config(tempPath, std::ios::trunc);
    if (!config) return;
    config << static_cast<unsigned int>(language) << ' '
           << static_cast<unsigned int>(locale) << '\n';
    config.close();
    if (!config || std::rename(tempPath.c_str(), path.c_str()) != 0) {
        __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "Could not save language preference");
        return;
    }

    s_hasSavedLanguagePreference = true;
    s_savedLanguagePreference = language;
    s_savedLocalePreference = locale;
}

static void LogBootMessage(int priority, const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    char buf[1024];
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);

    // 1. Android Logcat (always at ERROR priority so it is never filtered or silenced)
    __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "%s", buf);

    // 2. Synchronous stderr with flush
    fprintf(stderr, "[%s] %s\n", LOG_TAG, buf);
    fflush(stderr);

    // 3. Persistent log file on disk with flush & fsync
    WriteLogToFile("Boot", buf);
}

#define LOG_STAGE_START(stage)     LogBootMessage(ANDROID_LOG_ERROR, "[STAGE START] %s", stage)
#define LOG_STAGE_OK(stage)        LogBootMessage(ANDROID_LOG_ERROR, "[STAGE OK]    %s", stage)
#define LOG_STAGE_FAIL(stage, err) LogBootMessage(ANDROID_LOG_ERROR, "[STAGE FAIL]  %s - %s", stage, err)

// ==============================================================================
// Fatal-signal diagnostics
// ------------------------------------------------------------------------------
// The "Play Game" flow leaves the UI thread: UIScene_CreateWorldMenu::CreateGame
// navigates to eUIScene_FullscreenProgress, whose constructor spawns a C4JThread
// running CGameNetworkManager::RunNetworkGameThreadProc -> _RunNetworkGame ->
// StartNetworkGame (level + MinecraftServer construction). A fault on that worker
// used to surface only as an Android tombstone, which cannot be correlated with
// logcat because debuggerd's symbolization needs the unstripped .so on the host.
//
// This handler emits the signal, faulting address, crashing thread name, tid and
// a module-relative backtrace, then restores SIG_DFL and re-raises so debuggerd
// still produces a full tombstone.
//
// Output goes to stderr (which logd mirrors into logcat) and to a dedicated
// crash_latest.log fd, using only write(2). It deliberately does NOT reuse
// LogBootMessage()/WriteLogToFile(): see the note above Emit().
//
// The handler is allocation-free apart from dladdr, and every buffer is static or
// on the (per-thread) alternate signal stack.
//
// Symbolize the result with:  tools\symbolize_crash.ps1 -FromDevice
// ==============================================================================
#include <signal.h>
#include <unwind.h>
#include <ucontext.h>
#include <sys/syscall.h>
#include <string.h>
#include <stdint.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/prctl.h>

namespace CrashDiag {

static const int      kMaxFrames    = 96;
static const size_t   kAltStackSize = 64 * 1024;
static const int      kLineMax      = 512;
static const char* const kCrashLogPath =
    "/sdcard/Android/data/com.minecraft.legacy.vr/files/logs/crash_latest.log";

// Crash output goes to stderr plus a dedicated append-only fd.
//
// It must NOT go through LogBootMessage()/OutputDebugStringA(): both end up in
// fprintf(stderr) and WriteLogToFile(), which take libc stdio locks. The
// [PLAYGAME] milestone traces added to UIScene_CreateWorldMenu.cpp and
// GameNetworkManager.cpp run on those very paths, so a fault landing anywhere
// near them - or on a second thread while the first is mid-fprintf - would leave
// the lock held and deadlock this handler, capturing nothing at all.
//
// write(2) is async-signal-safe and still reaches logcat, because an Android
// app's stderr is a pipe drained by the logd writer thread.
static int g_crashFd = -1;

static void RawWrite(int fd, const char* s, size_t n) {
    while (n > 0) {
        ssize_t w = write(fd, s, n);
        if (w <= 0) return;   // give up rather than spin inside a fatal handler
        s += w;
        n -= static_cast<size_t>(w);
    }
}

static void Emit(const char* s) {
    size_t n = strlen(s);
    RawWrite(STDERR_FILENO, s, n);
    if (g_crashFd >= 0) RawWrite(g_crashFd, s, n);
}

// Fixed-capacity, allocation-free line builder. vsnprintf is not
// async-signal-safe (it can take malloc/locale locks), so the formatting that
// the symbolizer script depends on is hand-rolled here.
struct Line {
    char b[kLineMax];
    int  n;

    Line() : n(0) { b[0] = '\0'; }

    void Str(const char* s) {
        if (!s) return;
        while (*s != '\0' && n < kLineMax - 1) b[n++] = *s++;
        b[n] = '\0';
    }

    void Hex(uint64_t v) {
        static const char kDigits[] = "0123456789abcdef";
        char tmp[17];
        int  t = 0;
        if (v == 0) tmp[t++] = '0';
        while (v != 0 && t < 16) { tmp[t++] = kDigits[v & 0xF]; v >>= 4; }
        Str("0x");
        while (t > 0 && n < kLineMax - 1) b[n++] = tmp[--t];
        b[n] = '\0';
    }

    void Dec(long v) {
        char tmp[24];
        int  t = 0;
        const bool neg = (v < 0);
        // Negate via +1/-1 so LONG_MIN does not overflow.
        uint64_t u = neg ? (static_cast<uint64_t>(-(v + 1)) + 1)
                         : static_cast<uint64_t>(v);
        if (u == 0) tmp[t++] = '0';
        while (u != 0 && t < 20) { tmp[t++] = static_cast<char>('0' + static_cast<int>(u % 10)); u /= 10; }
        if (neg) Str("-");
        while (t > 0 && n < kLineMax - 1) b[n++] = tmp[--t];
        b[n] = '\0';
    }

    void Flush() {
        Str("\n");
        Emit(b);
        n = 0;
        b[0] = '\0';
    }
};

struct BacktraceState {
    void** current;
    void** end;
};

inline _Unwind_Reason_Code UnwindStep(_Unwind_Context* ctx, void* arg) {
    BacktraceState* st = static_cast<BacktraceState*>(arg);
    uintptr_t pc = _Unwind_GetIP(ctx);
    if (pc != 0 && st->current < st->end) {
        *st->current++ = reinterpret_cast<void*>(pc);
    }
    return _URC_NO_REASON;
}

inline int CaptureBacktrace(void** buf, int maxDepth) {
    BacktraceState st = { buf, buf + maxDepth };
    _Unwind_Backtrace(UnwindStep, &st);
    return static_cast<int>(st.current - buf);
}

inline const char* SignalName(int sig) {
    switch (sig) {
        case SIGSEGV: return "SIGSEGV";
        case SIGABRT: return "SIGABRT";
        case SIGBUS:  return "SIGBUS";
        case SIGILL:  return "SIGILL";
        case SIGFPE:  return "SIGFPE";
        case SIGTRAP: return "SIGTRAP";
        default:      return "SIG?";
    }
}

inline void Handler(int sig, siginfo_t* info, void* uctx) {
    // Only the first thread to fault gets to write the report. "Play Game" spreads
    // work across several threads that share state, so a single root-cause fault
    // can easily cascade into secondary faults elsewhere. Without this guard both
    // threads would interleave [CRASH] lines into the same fd and produce one
    // unreadable merged stack. Losers die immediately via SIG_DFL (the disposition
    // is already default thanks to SA_RESETHAND), so debuggerd still sees them.
    static volatile sig_atomic_t s_reportInProgress = 0;
    if (s_reportInProgress != 0) {
        signal(sig, SIG_DFL);
        raise(sig);
        return;
    }
    s_reportInProgress = 1;

    const long tid = static_cast<long>(syscall(__NR_gettid));

    // The thread name is the single most useful discriminator here: "Play Game"
    // fans out across the UI thread, the C4JThread network worker spawned by
    // UIScene_FullscreenProgress, and the "(4J) Server" C4JThread spawned by
    // StartNetworkGame. prctl(PR_GET_NAME) is a bare syscall, so it is safe in a
    // signal handler. The kernel caps comm at 16 bytes including the NUL; the
    // slack here just guards against a future longer PR_GET_NAME contract.
    char threadName[32];
    memset(threadName, 0, sizeof(threadName));
    if (prctl(PR_GET_NAME, reinterpret_cast<unsigned long>(threadName), 0, 0, 0) != 0) {
        threadName[0] = '\0';
    }
    threadName[31] = '\0';

    {
        Line l;
        l.Str("[CRASH] ===== fatal signal ");
        l.Dec(sig);
        l.Str(" (");
        l.Str(SignalName(sig));
        l.Str(") tid=");
        l.Dec(tid);
        l.Str(" thread='");
        l.Str(threadName);
        l.Str("' faultAddr=");
        l.Hex(info ? reinterpret_cast<uint64_t>(reinterpret_cast<uintptr_t>(info->si_addr)) : 0);
        l.Str(" si_code=");
        l.Dec(info ? info->si_code : 0);
        l.Str(" =====");
        l.Flush();
    }

    // Exact faulting PC, taken from the interrupted context rather than inferred
    // from a stack walk. This matters because _Unwind_Backtrace() starts at *its
    // own* caller, so frames[0] here is libunwind internals, not the fault site:
    //   #0 _Unwind_Backtrace / UnwindStep
    //   #1 CaptureBacktrace
    //   #2 Handler
    //   #3 libc sigchain signal trampoline
    //   #4 <-- the real faulting PC, and everything above it the real callers
    // The exact PC below is authoritative and needs no return-address bias.
    uintptr_t faultPc = 0;
    uintptr_t faultLr = 0;
    if (uctx != nullptr) {
#if defined(__aarch64__)
        ucontext_t* uc = static_cast<ucontext_t*>(uctx);
        faultPc = static_cast<uintptr_t>(uc->uc_mcontext.pc);
        faultLr = static_cast<uintptr_t>(uc->uc_mcontext.regs[30]);
#elif defined(__arm__)
        ucontext_t* uc = static_cast<ucontext_t*>(uctx);
        faultPc = static_cast<uintptr_t>(uc->uc_mcontext.arm_pc);
        faultLr = static_cast<uintptr_t>(uc->uc_mcontext.arm_lr);
#endif
    }

    {
        Line l;
        l.Str("[CRASH] exact faultPc=");
        l.Hex(faultPc);
        l.Str(" lr=");
        l.Hex(faultLr);
        l.Flush();
    }

    // Emitted in the same "[CRASH] #NN ... module=X+0xOFFSET" shape as the walked
    // frames so symbolize_crash.ps1 resolves it with no special-casing. These two
    // are the highest-value lines in the whole report: faultPc is where the fault
    // happened, lr is who called it.
    for (int i = 0; i < 2; ++i) {
        const uintptr_t pc = (i == 0) ? faultPc : faultLr;
        if (pc == 0) continue;

        Dl_info dl;
        memset(&dl, 0, sizeof(dl));
        const char* module = "<unknown>";
        uintptr_t   base   = 0;
        if (dladdr(reinterpret_cast<void*>(pc), &dl) != 0) {
            if (dl.dli_fname) module = dl.dli_fname;
            base = reinterpret_cast<uintptr_t>(dl.dli_fbase);
        }

        Line l;
        l.Str("[CRASH] ");
        l.Str(i == 0 ? "->pc" : "->lr");
        l.Str(" #");
        l.Dec(i);
        l.Str(" pc=");
        l.Hex(pc);
        l.Str(" module=");
        l.Str(module);
        l.Str("+");
        if (base != 0 && pc >= base) l.Hex(pc - base);
        else                         l.Hex(pc);
        l.Flush();
    }

    void* frames[kMaxFrames];
    const int n = CaptureBacktrace(frames, kMaxFrames);

    {
        Line l;
        l.Str("[CRASH] native backtrace (");
        l.Dec(n);
        l.Str(" frames):");
        l.Flush();
    }

    for (int i = 0; i < n; ++i) {
        const uintptr_t pc = reinterpret_cast<uintptr_t>(frames[i]);

        // _Unwind_GetIP() returns the instruction pointer of the *resumption*
        // point for each frame, i.e. a return address pointing just past the call.
        // Bias back one AArch64 instruction so the symbolizer reports the calling
        // line rather than the following one. Every frame in this walk gets the
        // bias - including frame 0, which is inside libunwind itself, not the
        // fault site. Use the "->pc"/"->lr" lines above for the actual fault.
        const uintptr_t symPc = (pc >= 4) ? (pc - 4) : pc;

        Dl_info dl;
        memset(&dl, 0, sizeof(dl));
        const char* module = "<unknown>";
        const char* symbol = "";
        uintptr_t   base   = 0;
        // dladdr takes the dynamic linker's rwlock, which is only a deadlock risk
        // if the fault happened inside dlopen/dlsym. Accept that (it is what every
        // in-process Android crash reporter does) in exchange for getting module
        // names and the load bias without parsing /proc/self/maps here.
        if (dladdr(frames[i], &dl) != 0) {
            if (dl.dli_fname) module = dl.dli_fname;
            if (dl.dli_sname) symbol = dl.dli_sname;
            base = reinterpret_cast<uintptr_t>(dl.dli_fbase);
        }

        Line l;
        l.Str("[CRASH]   #");
        if (i < 10) l.Str("0");
        l.Dec(i);
        l.Str(" pc=");
        l.Hex(pc);
        l.Str(" module=");
        l.Str(module);
        l.Str("+");
        // Module-relative offset: feed straight to tools/symbolize_crash.ps1, or
        // manually to  llvm-symbolizer --obj=libminecraft.so <offset>
        if (base != 0 && symPc >= base) l.Hex(symPc - base);
        else                            l.Hex(symPc);
        l.Str(" sym=");
        l.Str(symbol);
        l.Flush();
    }

    // Push the report to storage before debuggerd tears the process down.
    if (g_crashFd >= 0) fsync(g_crashFd);

    {
        Line l;
        l.Str("[CRASH] re-raising signal ");
        l.Dec(sig);
        l.Str(" with SIG_DFL so debuggerd still writes a tombstone");
        l.Flush();
    }

    signal(sig, SIG_DFL);
    raise(sig);
}

static bool g_installed = false;

inline void Install() {
    if (g_installed) return;

    // Open the crash sink up front. Doing it inside the handler would mean calling
    // open()/mkdir() while another thread may hold a libc lock for the same state,
    // which is exactly the deadlock this design is avoiding. Truncating here gives
    // one file per launch, matching the app_latest.log convention.
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr", 0777);
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files", 0777);
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files/logs", 0777);
    // O_APPEND as well as O_TRUNC: truncate gives one file per launch (matching
    // the app_latest.log convention), while append makes every subsequent write(2)
    // position itself atomically at the end. Without it, two threads faulting at
    // once would share one file offset and could overwrite each other's lines.
    g_crashFd = open(kCrashLogPath,
                     O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0666);

    // An alternate stack lets the handler run even when the fault was a stack
    // overflow on the crashing thread.
    static unsigned char altStack[kAltStackSize];
    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp    = altStack;
    ss.ss_size  = sizeof(altStack);
    ss.ss_flags = 0;
    sigaltstack(&ss, nullptr);

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_sigaction = &Handler;
    sa.sa_flags     = SA_SIGINFO | SA_ONSTACK | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);

    sigaction(SIGSEGV, &sa, nullptr);
    sigaction(SIGBUS,  &sa, nullptr);
    sigaction(SIGILL,  &sa, nullptr);
    sigaction(SIGFPE,  &sa, nullptr);
    sigaction(SIGABRT, &sa, nullptr);
    sigaction(SIGTRAP, &sa, nullptr);

    g_installed = true;
    LogBootMessage(ANDROID_LOG_INFO,
        "[CRASH] fatal-signal diagnostics installed (SIGSEGV/BUS/ILL/FPE/ABRT/TRAP), crashLog=%s fd=%d",
        kCrashLogPath, g_crashFd);
}

} // namespace CrashDiag

#include "stubs/AndroidStubs.h"
#include "stubs/4J_Render_GLES.h"
#include "stubs/4J_Input_OpenXR.h"
#include "stubs/4J_Storage_Android.h"
#include "stubs/4J_Profile_Android.h"
#include "stubs/4J_UIController_Android.h"
#include "stubs/4J_App_Android.h"
#include "stubs/IggyStubs.h"
#include "gdraw/gdraw_gl.h"   // portable-lce gdraw GLES3 renderer (has gdraw_GL_* declarations)
#include "Common/App_enums.h"
#include "Common/UI/UIEnums.h"
#include "Common/UI/UIScene.h"
#include "openxr/OpenXRContext.h"
#include "vr/VRCameraBridge.h"
#include "vr/VRGuiRaycast.h"
#include "vr/VRLauncher.h"
#include "vr/VRKeyboard.h"
#include "vr/VRSkybox.h"
#include "network/AndroidNetLayer.h"
#include "audio/VRAudioPlayer.h"
#include "Common/Network/GameNetworkManager.h"
#include "Common/GameRules/LevelGenerationOptions.h"
#include "extraX64.h"  // IQNet (ClientJoinGame) for LAN join
// NetworkGameInitData lives here. It must be the engine's own definition: the
// server thread reinterpret_casts the pointer handed to RunNetworkGameThreadProc
// straight back to NetworkGameInitData*, so a locally declared look-alike struct
// with missing fields (levelName) makes initServer read past the allocation.
#include "MinecraftServer.h"
#include "Common/Network/NetworkPlayerInterface.h"
#include "Common/UI/UIStructs.h"
#include "Minecraft.h"
#include "ChatScreen.h"
#include "MultiPlayerLocalPlayer.h"
#include "MultiPlayerLevel.h"
#include "Vec3.h"
#include "GameRenderer.h"
#include "Timer.h"
#include "TexturePackRepository.h"
#include "Textures.h"
#include "Inventory.h"
#include "ItemInstance.h"
#include "Icon.h"
#include "Tile.h"
#include "Material.h"
#include "stubs/RealGL.h"

static void RealGLInit() {
    RealGLES::Init();
}

// ==============================================================================
// VR Comfort Vignette — reduces peripheral vision during fast movement/elytra
// Prevents motion sickness by darkening screen edges proportional to velocity
// ==============================================================================
static GLuint s_vignetteProgram = 0;
static GLint s_vignetteIntensityLoc = -1;
static GLint s_vignetteRadiusLoc = -1;
static GLint s_vignetteResolutionLoc = -1;
static GLuint s_vignetteVAO = 0;
static float s_vignetteIntensity = 0.0f;

static void InitVignetteShader() {
    const char* vs =
        "#version 300 es\n"
        "void main() {\n"
        "    vec2 pos = vec2((gl_VertexID & 1) * 4 - 1, (gl_VertexID & 2) * 2 - 1);\n"
        "    gl_Position = vec4(pos, 0.0, 1.0);\n"
        "}\n";

    const char* fs2 =
        "#version 300 es\n"
        "precision mediump float;\n"
        "uniform float u_Intensity;\n"
        "uniform float u_Radius;\n"
        "uniform vec2 u_Resolution;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "    vec2 uv = gl_FragCoord.xy / u_Resolution;\n"
        "    vec2 center = uv - 0.5;\n"
        "    float dist = length(center) * 2.0;\n"
        "    float vig = smoothstep(u_Radius, u_Radius + 0.45, dist);\n"
        "    fragColor = vec4(0.0, 0.0, 0.0, vig * u_Intensity);\n"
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
            __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[VIGNETTE] Shader compile fail: %s", log);
            glDeleteShader(s);
            return 0;
        }
        return s;
    };

    GLuint vShader = compile(GL_VERTEX_SHADER, vs);
    GLuint fShader = compile(GL_FRAGMENT_SHADER, fs2);
    if (!vShader || !fShader) return;

    s_vignetteProgram = glCreateProgram();
    glAttachShader(s_vignetteProgram, vShader);
    glAttachShader(s_vignetteProgram, fShader);
    glLinkProgram(s_vignetteProgram);
    glDeleteShader(vShader);
    glDeleteShader(fShader);

    GLint linked = 0;
    glGetProgramiv(s_vignetteProgram, GL_LINK_STATUS, &linked);
    if (!linked) {
        char log[512];
        glGetProgramInfoLog(s_vignetteProgram, sizeof(log), nullptr, log);
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, "[VIGNETTE] Program link fail: %s", log);
        glDeleteProgram(s_vignetteProgram);
        s_vignetteProgram = 0;
        return;
    }

    s_vignetteIntensityLoc = glGetUniformLocation(s_vignetteProgram, "u_Intensity");
    s_vignetteRadiusLoc    = glGetUniformLocation(s_vignetteProgram, "u_Radius");
    s_vignetteResolutionLoc = glGetUniformLocation(s_vignetteProgram, "u_Resolution");

    glGenVertexArrays(1, &s_vignetteVAO);

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[VIGNETTE] VR comfort vignette shader initialized");
}

static void DrawVRVignette(float intensity, uint32_t viewWidth, uint32_t viewHeight) {
    if (intensity <= 0.005f) return;
    if (s_vignetteProgram == 0) {
        InitVignetteShader();
        if (s_vignetteProgram == 0) return;
    }

    glUseProgram(s_vignetteProgram);
    glUniform1f(s_vignetteIntensityLoc, intensity);
    glUniform1f(s_vignetteRadiusLoc, 0.35f + (1.0f - intensity) * 0.25f);
    glUniform2f(s_vignetteResolutionLoc, (float)viewWidth, (float)viewHeight);

    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDisable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);

    glBindVertexArray(s_vignetteVAO);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);

    // Restore to known-good state for subsequent VR overlays (hands, laser, chat).
    // These all set their own program/blend/depth, so we just need a clean baseline.
    glUseProgram(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_TRUE);
}

static void UpdateVignetteIntensity(Minecraft* pMinecraft) {
    if (!pMinecraft || !pMinecraft->player) {
        s_vignetteIntensity *= 0.9f;
        return;
    }

    double vx = pMinecraft->player->xd;
    double vy = pMinecraft->player->yd;
    double vz = pMinecraft->player->zd;
    double horizontalSpeed = sqrt(vx * vx + vz * vz);
    double totalSpeed = sqrt(vx * vx + vy * vy + vz * vz);

    float targetIntensity = 0.0f;

    // Creative flight or any fast horizontal movement (elytra-like)
    if (pMinecraft->player->abilities.flying) {
        if (horizontalSpeed > 0.3) {
            targetIntensity = std::min(0.7f, (float)(horizontalSpeed - 0.3) * 0.9f);
        }
    }

    // Very fast movement (elytra gliding, launched by trident, etc.)
    if (totalSpeed > 0.8) {
        float elytraVig = std::min(0.85f, (float)(totalSpeed - 0.8) / 1.5f * 0.85f);
        targetIntensity = std::max(targetIntensity, elytraVig);
    }

    // Fast falling with horizontal velocity (elytra descent)
    if (vy < -0.5 && horizontalSpeed > 0.4) {
        float divingVig = std::min(0.75f, (float)((-vy - 0.5) + (horizontalSpeed - 0.4)) * 0.5f);
        targetIntensity = std::max(targetIntensity, divingVig);
    }

    // Smooth interpolation (fast ramp-up, slower fade-out)
    float lerpSpeed = (targetIntensity > s_vignetteIntensity) ? 0.2f : 0.08f;
    s_vignetteIntensity += (targetIntensity - s_vignetteIntensity) * lerpSpeed;

    if (s_vignetteIntensity < 0.005f) s_vignetteIntensity = 0.0f;
}

// Convert Android key code to ASCII character for launcher nickname input
static char AndroidKeycodeToChar(int32_t keyCode, AInputEvent* event) {
    // Check for meta keys (Shift, CapsLock)
    int32_t metaState = AKeyEvent_getMetaState(event);
    bool shiftPressed = (metaState & AMETA_SHIFT_ON) || (metaState & AMETA_SHIFT_LEFT_ON) || (metaState & AMETA_SHIFT_RIGHT_ON);
    
    switch (keyCode) {
        case AKEYCODE_SPACE: return ' ';
        case AKEYCODE_0: return shiftPressed ? ')' : '0';
        case AKEYCODE_1: return shiftPressed ? '!' : '1';
        case AKEYCODE_2: return shiftPressed ? '@' : '2';
        case AKEYCODE_3: return shiftPressed ? '#' : '3';
        case AKEYCODE_4: return shiftPressed ? '$' : '4';
        case AKEYCODE_5: return shiftPressed ? '%' : '5';
        case AKEYCODE_6: return shiftPressed ? '^' : '6';
        case AKEYCODE_7: return shiftPressed ? '&' : '7';
        case AKEYCODE_8: return shiftPressed ? '*' : '8';
        case AKEYCODE_9: return shiftPressed ? '(' : '9';
        case AKEYCODE_A: return shiftPressed ? 'A' : 'a';
        case AKEYCODE_B: return shiftPressed ? 'B' : 'b';
        case AKEYCODE_C: return shiftPressed ? 'C' : 'c';
        case AKEYCODE_D: return shiftPressed ? 'D' : 'd';
        case AKEYCODE_E: return shiftPressed ? 'E' : 'e';
        case AKEYCODE_F: return shiftPressed ? 'F' : 'f';
        case AKEYCODE_G: return shiftPressed ? 'G' : 'g';
        case AKEYCODE_H: return shiftPressed ? 'H' : 'h';
        case AKEYCODE_I: return shiftPressed ? 'I' : 'i';
        case AKEYCODE_J: return shiftPressed ? 'J' : 'j';
        case AKEYCODE_K: return shiftPressed ? 'K' : 'k';
        case AKEYCODE_L: return shiftPressed ? 'L' : 'l';
        case AKEYCODE_M: return shiftPressed ? 'M' : 'm';
        case AKEYCODE_N: return shiftPressed ? 'N' : 'n';
        case AKEYCODE_O: return shiftPressed ? 'O' : 'o';
        case AKEYCODE_P: return shiftPressed ? 'P' : 'p';
        case AKEYCODE_Q: return shiftPressed ? 'Q' : 'q';
        case AKEYCODE_R: return shiftPressed ? 'R' : 'r';
        case AKEYCODE_S: return shiftPressed ? 'S' : 's';
        case AKEYCODE_T: return shiftPressed ? 'T' : 't';
        case AKEYCODE_U: return shiftPressed ? 'U' : 'u';
        case AKEYCODE_V: return shiftPressed ? 'V' : 'v';
        case AKEYCODE_W: return shiftPressed ? 'W' : 'w';
        case AKEYCODE_X: return shiftPressed ? 'X' : 'x';
        case AKEYCODE_Y: return shiftPressed ? 'Y' : 'y';
        case AKEYCODE_Z: return shiftPressed ? 'Z' : 'z';
        case AKEYCODE_FORWARD_DEL:
        case AKEYCODE_DEL: return '\b';
        case AKEYCODE_MINUS: return shiftPressed ? '_' : '-';
        case AKEYCODE_EQUALS: return shiftPressed ? '+' : '=';
        case AKEYCODE_SLASH: return shiftPressed ? '?' : '/';
        case AKEYCODE_PERIOD: return shiftPressed ? '>' : '.';
        case AKEYCODE_COMMA: return shiftPressed ? '<' : ',';
        case AKEYCODE_SEMICOLON: return shiftPressed ? ':' : ';';
        default: return 0;
    }
}

extern void MinecraftWorld_RunStaticCtors();
extern "C" void MinecraftClient_RunStaticCtors();

// NOTE: this used to be a local `struct VRNetworkGameInitData` that mirrored the
// engine struct but omitted `dedicatedNoLocalHostPlayer`, `levelName` and used
// `int savePlatform`. CGameNetworkManager::RunNetworkGameThreadProc casts its
// LPVOID back to NetworkGameInitData*, so the server read `levelName` (a wstring)
// from past the end of the allocation and set hellScale to 108 instead of 3.
// That is what crashed the Tutorial world (and any launch through this helper)
// inside MinecraftServer::initServer. Always use the real struct.
// Pending create-world options — set by the native Create World menu on click.
int g_pendingCreateSeed = 0;
int g_pendingCreateGameMode = 0;       // 0=Survival 1=Creative 2=Adventure
unsigned int g_pendingCreateWorldXZ = 862; // 862=Classic 1536=Medium 3072=Large

// LAN multiplayer state shared with the UI shim (declared extern in IggyStubs.h)
std::vector<VRLanSessionInfo> g_lanSessions;
int g_lanJoinState = 0;                // 0=idle 1=connecting 2=failed
bool g_pendingLanJoin = false;         // set by UI shim, consumed below in the frame loop
char g_pendingLanJoinIP[64] = {0};
int g_pendingLanJoinPort = 0;

static void LaunchVRWorld(int seed = 0, int gameMode = 0, unsigned int xzOverride = 0,
                          LevelGenerationOptions* levelGen = nullptr,
                          const wchar_t* levelName = L"VR World") {
    if (levelName == nullptr || levelName[0] == L'\0') levelName = L"VR World";

    StorageManager.ResetSaveData();
    StorageManager.SetSaveTitle(levelName);

    // The engine struct, not a look-alike: the server thread reads levelName,
    // hellScale and savePlatform straight out of this allocation.
    NetworkGameInitData *param = new NetworkGameInitData();
    if (seed == 0) {
        seed = 101348499; // Good balanced seed (classic Console Edition), avoids findSeed freeze!
    }
    param->seed = seed;
    param->findSeed = false; // NEVER run findSeed search loop on Android VR!
    param->levelName = levelName;
    param->dedicatedNoLocalHostPlayer = false;
    param->savePlatform = SAVE_FILE_PLATFORM_LOCAL;
    param->hellScale = HELL_LEVEL_LEGACY_SCALE;
    if (xzOverride > 0) param->xzSize = xzOverride;
    if (levelGen) param->levelGen = levelGen; // tutorial / custom generator support

    app.SetGameHostOption(eGameHostOption_GameType, gameMode);
    app.SetGameHostOption(eGameHostOption_Difficulty, 1);
    app.SetGameHostOption(eGameHostOption_Structures, 1);
    app.SetGameHostOption(eGameHostOption_MobGriefing, 1);
    app.SetGameHostOption(eGameHostOption_DoMobSpawning, 1);
    app.SetGameHostOption(eGameHostOption_DoMobLoot, 1);
    app.SetGameHostOption(eGameHostOption_DoTileDrops, 1);
    app.SetGameHostOption(eGameHostOption_NaturalRegeneration, 1);
    app.SetGameHostOption(eGameHostOption_DoDaylightCycle, 1);

    g_NetworkManager.HostGame(1, false, false, 4, 0);
    param->settings = app.GetGameHostOption(eGameHostOption_All);
    g_NetworkManager.FakeLocalPlayerJoined();

    // Start LAN hosting and advertising for multiplayer
    AndroidNetLayer::HostGame(ANDROID_NET_DEFAULT_PORT);
    AndroidNetLayer::StartAdvertising(ANDROID_NET_DEFAULT_PORT,
        ProfileManager.GetDisplayName(0).c_str(), param->settings, 0, 0, 1);

    LoadingInputParams *loadingParams = new LoadingInputParams();
    loadingParams->func = &CGameNetworkManager::RunNetworkGameThreadProc;
    loadingParams->lpParam = (LPVOID)param;

    UIFullscreenProgressCompletionData *completionData = new UIFullscreenProgressCompletionData();
    completionData->bShowBackground = TRUE;
    completionData->bShowLogo = TRUE;
    completionData->bShowTips = TRUE;
    completionData->type = e_ProgressCompletion_CloseAllPlayersUIScenes;
    completionData->iPad = DEFAULT_XUI_MENU_USER;
    loadingParams->completionData = completionData;

    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[LAUNCH WORLD] Launching world (seed=%d, gameMode=%d, findSeed=false)", seed, gameMode);
    if (!ui.NavigateToScene(0, eUIScene_FullscreenProgress, loadingParams)) {
        // NavigateToScene refused (e.g. a progress scene already active).
        // Free our allocations to avoid a permanent leak.
        delete completionData;
        delete loadingParams;
        __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[LAUNCH WORLD] NavigateToScene rejected — params freed");
    }
}

// Launch the bundled Tutorial world (original LCE "Play Tutorial" flow):
// find the tutorial LevelGenerationOptions from the game rules, enable tutorial
// mode, and host it locally like a normal world.
static void LaunchVRTutorial() {
    LevelGenerationOptions* tutorial = nullptr;
    std::vector<LevelGenerationOptions*>* gens = app.getLevelGenerators();
    if (gens) {
        for (LevelGenerationOptions* lg : *gens) {
            if (lg && lg->isTutorial()) { tutorial = lg; break; }
        }
    }
    if (!tutorial) {
        __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[TUTORIAL] No tutorial level generator in game rules — falling back to a normal world");
        LaunchVRWorld(0, 0, 862);
        return;
    }
    app.SetTutorialMode(true);
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[TUTORIAL] Launching tutorial world");
    LaunchVRWorld(0, 0, 862, tutorial, L"Tutorial");
}

static bool CheckDebugAutostart(int& outSeed, int& outGameMode) {
    const char* path = "/sdcard/Android/data/com.minecraft.legacy.vr/files/autostart.txt";
    FILE* fp = fopen(path, "r");
    if (!fp) return false;
    int seed = 101348499;
    int mode = 0;
    if (fscanf(fp, "%d %d", &seed, &mode) >= 1) {
        outSeed = seed;
        outGameMode = mode;
    } else {
        outSeed = 101348499;
        outGameMode = 0;
    }
    fclose(fp);
    remove(path); // Consume marker file so future boots enter the authentic UI menu flow
    LogBootMessage(ANDROID_LOG_INFO, "[AUTOSTART] Marker file detected and consumed: %s (seed=%d, gamemode=%d)", path, outSeed, outGameMode);
    return true;
}

AAssetManager* g_AssetManager = nullptr;

// gdraw — portable-lce GLES3 Flash renderer (set up at UI init)
GDrawFunctions* g_gdrawFuncs = nullptr;

static void InitGDraw() {
    if (g_gdrawFuncs) return;
    g_gdrawFuncs = gdraw_GL_CreateContext(1920, 1080, 0);
    if (g_gdrawFuncs) {
        gdraw_GL_SetResourceLimits(GDRAW_GL_RESOURCE_vertexbuffer, 1000, 4 * 1024 * 1024);
        gdraw_GL_SetResourceLimits(GDRAW_GL_RESOURCE_texture,      2000, 64 * 1024 * 1024);
        gdraw_GL_SetResourceLimits(GDRAW_GL_RESOURCE_rendertarget,   10,  16 * 1024 * 1024);
        IggySetGDraw(g_gdrawFuncs);
        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[GDRAW] Initialized GLES3 Flash renderer, IggySetGDraw complete");
    } else {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[GDRAW] gdraw_GL_CreateContext failed");
    }
}

// RenderManager is managed via C4JRender::Instance() macro
C4JStorage StorageManager;
C_4JProfile ProfileManager;
C_4JInput InputManager;
ConsoleUIController ui;

void ConsoleUIController::render() {
    // Initialize gdraw on first render call (GL context is available by now)
    InitGDraw();

    CRIggyVRBridge::Instance().BeginUIRender();

    // Tell gdraw which framebuffer we're targeting (our FBO)
    if (g_gdrawFuncs) {
        GLint currentFBO = 0;
        glGetIntegerv(GL_FRAMEBUFFER_BINDING, &currentFBO);
        gdraw_GL_SetTileOrigin(0, 0, (unsigned int)currentFBO);
    }

    renderScenes();

    // Flush gdraw batch and restore GL state after Iggy rendering
    if (g_gdrawFuncs) {
        gdraw_GL_NoMoreGDrawThisFrame();
    }

    CRIggyVRBridge::Instance().EndUIRender();

}

CConsoleMinecraftApp app;
static bool g_appActive = true;
static bool s_firstFrameRendered = false;

static void EnsureDirectory(const std::string& path) {
    struct stat st;
    if (stat(path.c_str(), &st) != 0) {
        mkdir(path.c_str(), 0777);
    }
}

static void InitializeStorageDirectories(android_app* appState) {
    std::string basePath = "";
    if (appState && appState->activity && appState->activity->externalDataPath) {
        basePath = appState->activity->externalDataPath;
    }
    if (basePath.empty()) {
        basePath = "/sdcard/Android/data/com.minecraft.legacy.vr/files";
    }
    s_storagePath = basePath;

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "Base storage directory: %s", basePath.c_str());
    EnsureDirectory("/sdcard/Android/data/com.minecraft.legacy.vr");
    EnsureDirectory(basePath);
    EnsureDirectory(basePath + "/saves");
    EnsureDirectory(basePath + "/screenshots");
    EnsureDirectory(basePath + "/resourcepacks");
    EnsureDirectory(basePath + "/logs");
    EnsureDirectory(basePath + "/skins");

    std::string optionsPath = basePath + "/options.txt";
    struct stat st;
    if (stat(optionsPath.c_str(), &st) != 0) {
        std::ofstream opt(optionsPath);
        if (opt.is_open()) {
            opt << "# Minecraft: Legacy Console VR Edition (Meta Quest 3 / Quest 3S)\n";
            opt << "music:0.7\n";
            opt << "sound:1.0\n";
            opt << "fov:90.0\n";
            opt << "difficulty:1\n";
            opt << "vr_snap_turning:true\n";
            opt << "vr_snap_angle:45\n";
            opt << "vr_render_distance:12\n";
            opt.close();
        }
    }
}

static void OnAppCmd(android_app* appState, int32_t cmd) {
    switch (cmd) {
        case APP_CMD_START:
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "AppCmd: START");
            break;
        case APP_CMD_RESUME:
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "AppCmd: RESUME");
            g_appActive = true;
            break;
        case APP_CMD_PAUSE:
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "AppCmd: PAUSE");
            g_appActive = false;
            break;
        case APP_CMD_STOP:
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "AppCmd: STOP");
            break;
        case APP_CMD_DESTROY:
            __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "AppCmd: DESTROY");
            AndroidNetLayer::Shutdown();
            OpenXRContext::Instance().Shutdown();
            break;
    }
}

// Helper to safely teleport player or mobs to ground, resetting all velocities, interpolation history, and fall distance
template<typename T>
static void TeleportToGround(T entity, double x, double y, double z) {
    if (!entity) return;
    entity->setPos(x, y, z);
    entity->xOld = entity->xo = entity->x = x;
    entity->yOld = entity->yo = entity->y = y;
    entity->zOld = entity->zo = entity->z = z;
    entity->xd = 0.0;
    entity->yd = 0.0;
    entity->zd = 0.0;
    entity->fallDistance = 0.0f;
    entity->onGround = true;
    entity->invulnerableTime = 100;
}

static int FindSafeSpawnY(Level* level, int px, int pz) {
    if (!level) return -1;
    // Scan downwards to find solid ground with 2 clear air blocks above it (no leaves / solid intersections)
    for (int y = 120; y >= 2; --y) {
        int floorTile = level->getTile(px, y - 1, pz);
        if (floorTile <= 0 || !Tile::tiles[floorTile] || !Tile::tiles[floorTile]->material) continue;
        if (!Tile::tiles[floorTile]->material->blocksMotion() || Tile::tiles[floorTile]->material == Material::leaves) continue;

        int air1 = level->getTile(px, y, pz);
        int air2 = level->getTile(px, y + 1, pz);
        bool air1Free = (air1 == 0 || (Tile::tiles[air1] && !Tile::tiles[air1]->material->blocksMotion() && Tile::tiles[air1]->material != Material::leaves));
        bool air2Free = (air2 == 0 || (Tile::tiles[air2] && !Tile::tiles[air2]->material->blocksMotion() && Tile::tiles[air2]->material != Material::leaves));

        if (air1Free && air2Free) {
            return y; // feet stand at block Y, eyes will be at Y + 1.62
        }
    }
    return -1;
}

static android_app* s_appState = nullptr;

static std::mutex s_pendingChatMutex;
static std::u16string s_pendingChatText;
static bool s_pendingChatTextReady = false;
static bool s_pendingChatSubmit = false;
static bool s_pendingChatCancelled = false;
static bool s_chatImeActive = false;

static std::mutex s_pendingPlatformKeyboardMutex;
static std::u16string s_pendingPlatformKeyboardText;
static bool s_pendingPlatformKeyboardTextReady = false;
static bool s_pendingPlatformKeyboardSubmit = false;
static bool s_pendingPlatformKeyboardCancelled = false;
static std::atomic<bool> s_platformKeyboardActive{false};

static std::mutex s_pendingNicknameMutex;
static std::string s_pendingNicknameText;
static bool s_pendingNicknameReady = false;
static bool s_pendingNicknameDone = false;
static bool s_pendingNicknameCancelled = false;

static std::mutex s_pendingImeFallbackMutex;
static bool s_pendingImeFallbackReady = false;
static int s_pendingImeFallbackMode = 0;
static bool s_nicknameImeFallback = false;
static bool s_nicknameImeRequested = false;

enum AndroidKeyboardMode {
    ANDROID_KEYBOARD_NONE = 0,
    ANDROID_KEYBOARD_NICKNAME = 1,
    ANDROID_KEYBOARD_CHAT = 2,
    ANDROID_KEYBOARD_PLATFORM = 3,
};

static void QueueImeFallback(int mode) {
    std::lock_guard<std::mutex> lock(s_pendingImeFallbackMutex);
    s_pendingImeFallbackMode = mode;
    s_pendingImeFallbackReady = true;
}

static void AppendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7f) out.push_back(static_cast<char>(cp));
    else if (cp <= 0x7ff) {
        out.push_back(static_cast<char>(0xc0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp <= 0xffff) {
        out.push_back(static_cast<char>(0xe0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    } else if (cp <= 0x10ffff) {
        out.push_back(static_cast<char>(0xf0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3f)));
    }
}

static std::string WideToUtf8(const wchar_t* text) {
    std::string out;
    if (!text) return out;
    for (const wchar_t* p = text; *p; ++p) {
        uint32_t cp = static_cast<uint32_t>(*p);
        if (cp >= 0xd800 && cp <= 0xdbff && p[1] >= 0xdc00 && p[1] <= 0xdfff) {
            cp = 0x10000 + ((cp - 0xd800) << 10) + (static_cast<uint32_t>(p[1]) - 0xdc00);
            ++p;
        }
        AppendUtf8(out, cp);
    }
    return out;
}

static std::string Utf16ToUtf8(const std::u16string& text) {
    std::string out;
    for (size_t i = 0; i < text.size(); ++i) {
        uint32_t cp = text[i];
        if (cp >= 0xd800 && cp <= 0xdbff && i + 1 < text.size()) {
            const uint32_t low = text[i + 1];
            if (low >= 0xdc00 && low <= 0xdfff) {
                cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                ++i;
            }
        }
        AppendUtf8(out, cp);
    }
    return out;
}

static std::u16string Utf8ToUtf16(const std::string& text) {
    std::u16string out;
    for (size_t i = 0; i < text.size();) {
        const unsigned char first = static_cast<unsigned char>(text[i++]);
        uint32_t cp = first;
        size_t remaining = 0;
        if ((first & 0xe0) == 0xc0) { cp = first & 0x1f; remaining = 1; }
        else if ((first & 0xf0) == 0xe0) { cp = first & 0x0f; remaining = 2; }
        else if ((first & 0xf8) == 0xf0) { cp = first & 0x07; remaining = 3; }
        for (size_t n = 0; n < remaining && i < text.size(); ++n)
            cp = (cp << 6) | (static_cast<unsigned char>(text[i++]) & 0x3f);
        if (cp <= 0xffff) out.push_back(static_cast<char16_t>(cp));
        else if (cp <= 0x10ffff) {
            cp -= 0x10000;
            out.push_back(static_cast<char16_t>(0xd800 + (cp >> 10)));
            out.push_back(static_cast<char16_t>(0xdc00 + (cp & 0x3ff)));
        }
    }
    return out;
}

static std::wstring Utf8ToWide(const std::string& text) {
    const std::u16string utf16 = Utf8ToUtf16(text);
    std::wstring out;
    out.reserve(utf16.size());
    for (size_t i = 0; i < utf16.size(); ++i) {
        uint32_t cp = utf16[i];
        if (cp >= 0xd800 && cp <= 0xdbff && i + 1 < utf16.size()) {
            const uint32_t low = utf16[i + 1];
            if (low >= 0xdc00 && low <= 0xdfff) {
                cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                ++i;
            }
        }
        out.push_back(static_cast<wchar_t>(cp));
    }
    return out;
}

static std::string GetPendingPlatformKeyboardTextUtf8() {
    uint16_t text[1024] = {};
    InputManager.GetText(text);
    std::u16string value;
    value.reserve(InputManager.GetKeyboardLength());
    for (unsigned int i = 0; i < InputManager.GetKeyboardLength(); ++i)
        value.push_back(static_cast<char16_t>(text[i]));
    return Utf16ToUtf8(value);
}

static void CallActivityStringMethod(const char* methodName, const char* value) {
    if (!s_appState || !s_appState->activity || !s_appState->activity->vm) return;
    JavaVM* vm = s_appState->activity->vm;
    JNIEnv* env = nullptr;
    const bool attached = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK;
    if (attached && vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
    jobject activity = s_appState->activity->clazz;
    jclass cls = env->GetObjectClass(activity);
    jmethodID method = cls ? env->GetMethodID(cls, methodName, "(Ljava/lang/String;)V") : nullptr;
    if (env->ExceptionCheck()) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "[JNI] Activity method lookup failed: %s", methodName);
        env->ExceptionClear();
        method = nullptr;
    }
    if (method) {
        jstring text = env->NewStringUTF(value ? value : "");
        env->CallVoidMethod(activity, method, text);
        env->DeleteLocalRef(text);
        if (env->ExceptionCheck()) {
            __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                                "[JNI] Activity method call failed: %s", methodName);
            env->ExceptionClear();
        }
    }
    if (cls) env->DeleteLocalRef(cls);
    if (attached) vm->DetachCurrentThread();
}

static bool CallActivityStringIntMethod(const char* methodName, const char* value, int number) {
    if (!s_appState || !s_appState->activity || !s_appState->activity->vm) return false;
    JavaVM* vm = s_appState->activity->vm;
    JNIEnv* env = nullptr;
    const bool attached = vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK;
    if (attached && vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return false;
    jobject activity = s_appState->activity->clazz;
    jclass cls = env->GetObjectClass(activity);
    jmethodID method = cls ? env->GetMethodID(cls, methodName, "(Ljava/lang/String;I)V") : nullptr;
    if (env->ExceptionCheck()) {
        __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                            "[JNI] Activity method lookup failed: %s", methodName);
        env->ExceptionClear();
        method = nullptr;
    }
    bool called = false;
    if (method) {
        jstring text = env->NewStringUTF(value ? value : "");
        env->CallVoidMethod(activity, method, text, static_cast<jint>(number));
        env->DeleteLocalRef(text);
        if (env->ExceptionCheck()) {
            __android_log_print(ANDROID_LOG_ERROR, LOG_TAG,
                                "[JNI] Activity method call failed: %s", methodName);
            env->ExceptionClear();
        } else {
            called = true;
        }
    }
    if (cls) env->DeleteLocalRef(cls);
    if (attached) vm->DetachCurrentThread();
    return called;
}

void OpenQuestKeyboard() {
    if (s_appState && s_appState->activity) {
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[KEYBOARD] Showing Quest virtual keyboard");
        s_nicknameImeRequested = true;
        CallActivityStringMethod("showNicknameKeyboard", VRLauncher::Instance().GetNickname());
    }
}

void AndroidShowKeyboard(const wchar_t *initialText, UINT maxChars) {
    s_platformKeyboardActive.store(true);
    const std::string utf8 = WideToUtf8(initialText);
    const int limit = maxChars > 0 ? static_cast<int>(std::min<UINT>(maxChars, 1023)) : 1023;
    {
        std::lock_guard<std::mutex> lock(s_pendingPlatformKeyboardMutex);
        s_pendingPlatformKeyboardText = Utf8ToUtf16(utf8);
        s_pendingPlatformKeyboardTextReady = true;
        s_pendingPlatformKeyboardSubmit = false;
        s_pendingPlatformKeyboardCancelled = false;
    }
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[KEYBOARD] Requesting Android IME for platform field (limit=%d)", limit);
    {
        char kbuf[192];
        snprintf(kbuf, sizeof(kbuf), "Requesting Quest IME for platform field (limit=%d, initial='%s')", limit, utf8.c_str());
        WriteLogToFile("IME", kbuf);
    }
    if (!CallActivityStringIntMethod("showPlatformKeyboard", utf8.c_str(), limit)) {
        WriteLogToFile("IME", "showPlatformKeyboard JNI call failed -> fallback VRKeyboard");
        QueueImeFallback(ANDROID_KEYBOARD_PLATFORM);
    }
}

void AndroidShowChatKeyboard(const wchar_t *initialText, UINT maxChars) {
    const std::string utf8 = WideToUtf8(initialText);
    const int limit = maxChars > 0 ? static_cast<int>(std::min<UINT>(maxChars, 1023)) : 1023;
    if (!CallActivityStringIntMethod("showTextKeyboard", utf8.c_str(), limit))
        QueueImeFallback(ANDROID_KEYBOARD_CHAT);
}

void CloseQuestKeyboard() {
    if (s_appState && s_appState->activity) {
        __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[KEYBOARD] Hiding Quest virtual keyboard");
        CallActivityStringMethod("hideNicknameKeyboard", "");
    }
}

// World import/export. The heavy lifting (zipping / extracting) lives on the
// Java side where android's ZipInputStream/ZipOutputStream are available; the
// native side only asks and then polls for a status string to show in the UI.
static std::mutex s_worldOpMutex;
static std::string s_worldOpStatus;
static bool s_worldOpStatusReady = false;

void RequestWorldImport() { CallActivityStringMethod("importWorld", ""); }
void RequestWorldExport() { CallActivityStringMethod("exportWorld", ""); }

extern "C" JNIEXPORT void JNICALL
Java_com_minecraft_legacy_vr_VRActivity_nativeWorldOpResult(JNIEnv* env, jclass, jstring status) {
    const char* text = status ? env->GetStringUTFChars(status, nullptr) : nullptr;
    if (text) {
        std::lock_guard<std::mutex> lock(s_worldOpMutex);
        s_worldOpStatus = text;
        s_worldOpStatusReady = true;
        env->ReleaseStringUTFChars(status, text);
    }
}

static void PollWorldOpStatus() {
    std::string status;
    {
        std::lock_guard<std::mutex> lock(s_worldOpMutex);
        if (!s_worldOpStatusReady) return;
        status.swap(s_worldOpStatus);
        s_worldOpStatusReady = false;
    }
    if (!status.empty()) VRLauncher::Instance().SetStatus(status.c_str());
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "[WORLD OP] %s", status.c_str());
}

extern "C" JNIEXPORT void JNICALL
Java_com_minecraft_legacy_vr_VRActivity_nativeNicknameChanged(JNIEnv* env, jclass, jstring value, jboolean done) {
    const char* text = value ? env->GetStringUTFChars(value, nullptr) : nullptr;
    {
        std::lock_guard<std::mutex> lock(s_pendingNicknameMutex);
        s_pendingNicknameText = text ? text : "";
        s_pendingNicknameReady = true;
        s_pendingNicknameDone = done == JNI_TRUE;
        s_pendingNicknameCancelled = false;
    }
    if (text) env->ReleaseStringUTFChars(value, text);
}

extern "C" JNIEXPORT void JNICALL
Java_com_minecraft_legacy_vr_VRActivity_nativeTextKeyboardChanged(JNIEnv* env, jclass, jstring value, jboolean done) {
    std::u16string text;
    if (value) {
        const jchar *chars = env->GetStringChars(value, nullptr);
        const jsize length = env->GetStringLength(value);
        text.reserve(static_cast<size_t>(length));
        for (jsize i = 0; i < length; ++i)
            text.push_back(static_cast<char16_t>(chars[i]));
        env->ReleaseStringChars(value, chars);
    }
    std::lock_guard<std::mutex> lock(s_pendingChatMutex);
    s_pendingChatText = std::move(text);
    s_pendingChatTextReady = true;
    s_pendingChatSubmit = done == JNI_TRUE;
    s_pendingChatCancelled = false;
}

extern "C" JNIEXPORT void JNICALL
Java_com_minecraft_legacy_vr_VRActivity_nativePlatformKeyboardChanged(JNIEnv* env, jclass, jstring value, jboolean done) {
    if (!s_platformKeyboardActive.load()) return;
    std::u16string text;
    if (value) {
        const jchar *chars = env->GetStringChars(value, nullptr);
        const jsize length = env->GetStringLength(value);
        text.reserve(static_cast<size_t>(length));
        for (jsize i = 0; i < length; ++i)
            text.push_back(static_cast<char16_t>(chars[i]));
        env->ReleaseStringChars(value, chars);
    }
    std::lock_guard<std::mutex> lock(s_pendingPlatformKeyboardMutex);
    s_pendingPlatformKeyboardText = std::move(text);
    s_pendingPlatformKeyboardTextReady = true;
    s_pendingPlatformKeyboardSubmit = done == JNI_TRUE;
    s_pendingPlatformKeyboardCancelled = false;
}

extern "C" JNIEXPORT void JNICALL
Java_com_minecraft_legacy_vr_VRActivity_nativeSystemImeUnavailable(JNIEnv*, jclass, jint mode) {
    QueueImeFallback(mode);
}

extern "C" JNIEXPORT void JNICALL
Java_com_minecraft_legacy_vr_VRActivity_nativeKeyboardCancelled(JNIEnv*, jclass, jint mode) {
    if (mode == ANDROID_KEYBOARD_NICKNAME) {
        std::lock_guard<std::mutex> lock(s_pendingNicknameMutex);
        s_pendingNicknameCancelled = true;
    } else if (mode == ANDROID_KEYBOARD_CHAT) {
        std::lock_guard<std::mutex> lock(s_pendingChatMutex);
        s_pendingChatCancelled = true;
    } else if (mode == ANDROID_KEYBOARD_PLATFORM) {
        std::lock_guard<std::mutex> lock(s_pendingPlatformKeyboardMutex);
        s_pendingPlatformKeyboardTextReady = true;
        s_pendingPlatformKeyboardSubmit = false;
        s_pendingPlatformKeyboardCancelled = true;
    }
}


static int32_t OnInputEvent(android_app* appState, AInputEvent* event) {
    if (AInputEvent_getType(event) == AINPUT_EVENT_TYPE_KEY) {
        int32_t action = AKeyEvent_getAction(event);
        if (action == AKEY_EVENT_ACTION_DOWN) {
            int32_t keyCode = AKeyEvent_getKeyCode(event);
            int32_t metaState = AKeyEvent_getMetaState(event);

            // Launcher text is delivered by the focused Android EditText through
            // JNI; do not also route the same key events through gameplay input.
            if (VRLauncher::Instance().IsActive()) {
                return 1;
            }

            // Catch left/right Shift individually — AMETA_SHIFT_MASK is Java-only, not in NDK.
            bool isShift = (metaState & (AMETA_SHIFT_ON | AMETA_SHIFT_LEFT_ON | AMETA_SHIFT_RIGHT_ON)) != 0;

            if (keyCode == AKEYCODE_ENTER) {
                const char* msg = VRGuiRaycast::Instance().GetChatInputBuffer();
                if (msg && msg[0] != '\0') {
                    Minecraft* pMinecraft = Minecraft::GetInstance();
                    if (pMinecraft && pMinecraft->player) {
                        std::string smsg(msg);
                        std::wstring wmsg(smsg.begin(), smsg.end());
                        pMinecraft->player->chat(wmsg);
                    }
                    VRGuiRaycast::Instance().SubmitChatInput();
                } else {
                    VRGuiRaycast::Instance().SetChatInputActive(false);
                }
                CloseQuestKeyboard();
                s_chatImeActive = false;
                return 1;
            } else if (keyCode == AKEYCODE_DEL) {
                VRGuiRaycast::Instance().BackspaceChatInput();
                return 1;
            } else if (keyCode == AKEYCODE_ESCAPE || keyCode == AKEYCODE_BACK) {
                VRGuiRaycast::Instance().SetChatInputActive(false);
                CloseQuestKeyboard();
                s_chatImeActive = false;
                return 1;
            } else {
                char c = 0;
                if (keyCode >= AKEYCODE_A && keyCode <= AKEYCODE_Z) {
                    c = (char)('a' + (keyCode - AKEYCODE_A));
                    if (isShift) c = (char)toupper(c);
                } else if (keyCode >= AKEYCODE_0 && keyCode <= AKEYCODE_9) {
                    if (isShift) {
                        const char shiftNums[] = ")!@#$%^&*(";
                        c = shiftNums[keyCode - AKEYCODE_0];
                    } else {
                        c = (char)('0' + (keyCode - AKEYCODE_0));
                    }
                } else if (keyCode == AKEYCODE_SPACE) {
                    c = ' ';
                } else if (keyCode == AKEYCODE_SLASH) {
                    c = isShift ? '?' : '/';
                } else if (keyCode == AKEYCODE_PERIOD) {
                    c = isShift ? '>' : '.';
                } else if (keyCode == AKEYCODE_COMMA) {
                    c = isShift ? '<' : ',';
                } else if (keyCode == AKEYCODE_MINUS) {
                    c = isShift ? '_' : '-';
                } else if (keyCode == AKEYCODE_EQUALS) {
                    c = isShift ? '+' : '=';
                } else if (keyCode == AKEYCODE_SEMICOLON) {
                    c = isShift ? ':' : ';';
                }
                if (c != 0) {
                    VRGuiRaycast::Instance().AppendChatInputChar(c);
                    return 1;
                }
            }
        }
    }
    return 0;
}

// Decoupled VR hand-aim state (right controller aims/breaks/places; HMD gaze controls walking)
bool g_vrHandAimActive = false;
bool g_vrHandAimInPick = false;
float g_vrHandAimDir[3] = { 0.0f, 0.0f, -1.0f };
float g_vrHandAimOff[3] = { 0.0f, 0.0f, 0.0f };

// Stereoscopic Eye Rendering Callback (called once for Left Eye, once for Right Eye)
static void RenderEyeCallback(int eyeIndex, const VREyeView& eyeView) {
    if (!s_firstFrameRendered && eyeIndex == 0) {
        s_firstFrameRendered = true;
        LOG_STAGE_START("First Frame Rendering");
        LOG_STAGE_OK("First Frame Rendering (Stereoscopic OpenXR VR pipeline ready)");
    }

    // 0. Solid uniform background color (Minecraft dark slate void: #101216)
    // Always clear the eye swapchain framebuffer to prevent controller smearing & ghosting!
    // glClear respects depth/color write masks and scissor state left by prior passes.
    RealGLES::DepthMask(GL_TRUE);
    RealGLES::ColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_SCISSOR_TEST);
    {
        static float s_lastClearCol[4] = { 0.065f, 0.075f, 0.095f, 1.0f };
        if (eyeIndex == 0) {
            if (app.GetGameStarted()) {
                C4JRender::Instance().GetFogColor(s_lastClearCol);
            } else {
                s_lastClearCol[0] = 0.065f; s_lastClearCol[1] = 0.075f; s_lastClearCol[2] = 0.095f; s_lastClearCol[3] = 1.0f;
            }
        }
        RealGLES::ClearColor(s_lastClearCol[0], s_lastClearCol[1], s_lastClearCol[2], 1.0f);
    }
    RealGLES::Clear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    // 1. Apply OpenXR eye projection and view matrix into 4J Render Context
    C4JRender::Instance().SetEyeMatrices(eyeIndex, eyeView.projectionMatrix, eyeView.viewMatrix, eyeView.width, eyeView.height);
    C4JRender::Instance().ApplyEye(eyeIndex);

    // 2. Render authentic 4J world terrain & entities per eye
    // Latch world-active state on eye 0 so left & right eye always share the same sky/scene mode
    // even if app.GetGameStarted() flips mid-frame when exiting or taking a screenshot.
    Minecraft* pMinecraft = Minecraft::GetInstance();
    static bool s_frameGameStarted = false;
    if (eyeIndex == 0) {
        s_frameGameStarted = (pMinecraft && app.GetGameStarted() && pMinecraft->gameRenderer && pMinecraft->level);
    }
    if (s_frameGameStarted && pMinecraft && pMinecraft->gameRenderer && pMinecraft->level) {
        pMinecraft->setLocalPlayerIdx(0);
        pMinecraft->width = eyeView.width;
        pMinecraft->height = eyeView.height;
        pMinecraft->width_phys = eyeView.width;
        pMinecraft->height_phys = eyeView.height;
        pMinecraft->noRender = false;
        RealGLES::Viewport(0, 0, eyeView.width, eyeView.height);

        Timer* gameTimer = pMinecraft->getTimer();
        float partialTicks = gameTimer ? gameTimer->a : 1.0f;
        C4JRender::Instance().SetVRActive(true);
        C4JRender::Instance().InvalidateTextureCache();
        pMinecraft->gameRenderer->render(partialTicks, eyeIndex == 0);

        // VR comfort vignette overlay (reduces peripheral vision during fast flight)
        if (s_vignetteIntensity > 0.005f) {
            DrawVRVignette(s_vignetteIntensity, eyeView.width, eyeView.height);
        }

    } else {
        // UI Menu rendered via 4J UIController & IggyPlayerDraw on Floating UI Quad
        static uint32_t s_menuLogCounter = 0;
        if (eyeIndex == 0 && (++s_menuLogCounter % 144 == 1)) {
            LogBootMessage(ANDROID_LOG_INFO, "[MENU] UI active, rendering via IggyPlayerDraw");
        }
    }

    // 3. Compute View-Projection Matrices (Column-Major)
    // viewProj    = world space (includes bodyYaw snap turn) - for terrain, entities, skybox
    // appViewProj = OpenXR app space (hmdPos-relative, NO bodyYaw) - for UI laser, hands, chat, keyboard
    Matrix4 viewProj = MatrixMultiplyColMajor(eyeView.projectionMatrix, eyeView.viewMatrix);
    Matrix4 appViewProj = MatrixMultiplyColMajor(eyeView.projectionMatrix, eyeView.appViewMatrix);

    // Track world start transition to cleanly dismiss all residual menu scenes (eye 0 only)
    static bool s_wasGameStarted = false;
    if (eyeIndex == 0) {
        if (s_frameGameStarted && !s_wasGameStarted) {
            __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR WORLD] World started! Closing menu scenes and resetting menu displayed state.");
            ui.CloseAllPlayersScenes();
            ui.SetMenuDisplayed(0, false);
        }
        s_wasGameStarted = s_frameGameStarted;
    }

    // Determine whether a menu / UI is currently active (latched on eye 0 for both eyes)
    static bool s_frameIsMenuScene = true;
    bool isMenuScene = s_frameIsMenuScene;
    if (eyeIndex == 0) {
        isMenuScene = false;
        if (!s_frameGameStarted) {
            isMenuScene = true;
        } else {
        UIScene* padScene = ui.GetTopScene(0, eUILayer_Scene, eUIGroup_PAD);
        if (!padScene) padScene = ui.GetTopScene(0, eUILayer_Popup, eUIGroup_PAD);
        if (!padScene) padScene = ui.GetTopScene(0, eUILayer_Alert, eUIGroup_Fullscreen);
        if (!padScene) padScene = ui.GetTopScene(0, eUILayer_Error, eUIGroup_Fullscreen);
        if (padScene != nullptr || ui.IsPauseMenuDisplayed(0) || ui.IsContainerMenuDisplayed(0) || ui.GetMenuDisplayed(0)) {
            isMenuScene = true;
        }
        // crafting menu is a Popup menu with eUIGroup_Fullscreen
        if (!isMenuScene) {
            UIScene* popupScene = ui.GetTopScene(0, eUILayer_Popup, eUIGroup_Fullscreen);
            if (popupScene) {
                isMenuScene = true;
            }
        }
        if (!isMenuScene && pMinecraft && pMinecraft->screen != nullptr) {
            isMenuScene = true;
        }
        if (!isMenuScene && pMinecraft && pMinecraft->player && (pMinecraft->player->getHealth() <= 0.0f || !pMinecraft->player->isAlive())) {
            isMenuScene = true;
        }
        }
        s_frameIsMenuScene = isMenuScene;
    }
    isMenuScene = s_frameIsMenuScene;

    // The title panorama is a menu background. In-game menus such as crafting
    // and enchanting must leave the rendered world visible behind their UI.
    if (!s_frameGameStarted) {
        // The skybox uses an orientation-only view so head rotation is tracked while
        // positional movement never translates the panorama.
        VRSkybox::Instance().Render(eyeView.projectionMatrix, eyeView.viewMatrix);
    }

    // Initialize to true so the very first frame does NOT trigger ForceRecenter before HMD
    // tracking is valid (position at 0,0,0 would anchor the UI quad at world origin).
    // ForceRecenter fires on the first real menu→not-menu→menu transition instead.
    static bool s_wasMenuScene = true;
    if (eyeIndex == 0 && isMenuScene && !s_wasMenuScene) {
        // Re-center UI Quad directly in front of the player's current view
        Vector3 hmdPos = OpenXRContext::Instance().GetHmdPosition();
        Quaternion hmdRot = OpenXRContext::Instance().GetHmdOrientation();
        Vector3 hmdFwd = hmdRot.TransformDirection(Vector3(0.0f, 0.0f, -1.0f));
        Vector3 hmdUp = hmdRot.TransformDirection(Vector3(0.0f, 1.0f, 0.0f));
        VRGuiRaycast::Instance().ForceRecenter(hmdPos, hmdFwd, hmdUp);
    }
    if (eyeIndex == 0) s_wasMenuScene = isMenuScene;
    VRGuiRaycast::Instance().SetMenuOpen(isMenuScene);

    // 4. UI Quad is submitted to OpenXR compositor as a native Quad Layer (hardware timewarped)
    // RenderUIQuad is omitted here to avoid duplicate rendering and coordinate offset conflicts.

    // 5. Render Laser Pointer from Right Controller (only when a UI menu is open)
    if (isMenuScene) {
        ControllerPose rightCtrl = OpenXRContext::Instance().GetController(1);
        if (rightCtrl.isActive) {
            Vector3 hmdPos = OpenXRContext::Instance().GetHmdPosition();
            RaycastHitResult hit = VRGuiRaycast::Instance().Raycast(rightCtrl.position, rightCtrl.forward);
            Vector3 relOrigin = rightCtrl.position - hmdPos;
            Vector3 relEnd = (hit.hasHit ? hit.worldHitPos : (rightCtrl.position + rightCtrl.forward * 3.0f)) - hmdPos;
            VRGuiRaycast::Instance().RenderLaserPointerRel(relOrigin, relEnd, hit.hasHit, appViewProj);
        }
    }

    // 6. Render 3D Player Skin Hands & Left Wrist 9-slot Inventory Hotbar HUD, 3D Held Item & Tooltip
    ControllerPose leftCtrl = OpenXRContext::Instance().GetController(0);
    ControllerPose rightCtrl = OpenXRContext::Instance().GetController(1);
    bool showHands = app.GetGameStarted() && pMinecraft && pMinecraft->player
                     && pMinecraft->player->isAlive() && pMinecraft->player->getHealth() > 0.0f
                     && !ui.IsPauseMenuDisplayed(0) && (leftCtrl.isActive || rightCtrl.isActive);
    if (showHands) {
        // Cache hotbar data as statics — only recalculate on the left eye (eyeIndex==0).
        // The right eye reuses the same data, halving wstring/texture-lookup work per frame.
        static GLuint s_skinTex = 0, s_widgetTex = 0, s_iconsTex = 0, s_terrainTex = 0, s_itemsTex = 0;
        static int s_selectedSlot = 0;
        static float s_health = 20.0f, s_maxHealth = 20.0f;
        static int s_hunger = 20, s_level = 0;
        static float s_expProgress = 0.0f;
        static bool s_isCreative = false;
        static float s_handBrightness = 1.0f;
        static int s_heldItemId = 0, s_heldItemCount = 0;
        static char s_heldItemNameBuf[64] = {};
        static const char* s_heldItemName = nullptr;
        static VRHotbarSlot s_hotbarSlots[9] = {};

        if (eyeIndex == 0) {
            s_skinTex = 0; s_widgetTex = 0; s_iconsTex = 0; s_terrainTex = 0; s_itemsTex = 0;
            s_heldItemId = 0; s_heldItemCount = 0; s_heldItemName = nullptr;

            Minecraft* pMinecraft = Minecraft::GetInstance();
            if (pMinecraft) {
                if (pMinecraft->textures) {
                    // Hands must use the player's SELECTED skin (launcher), not always default Steve.
                    int skinIdx = ProfileManager.GetSkinIndex();
                    if (skinIdx < 0 || skinIdx > 7) skinIdx = 0;
                    s_skinTex    = (GLuint)pMinecraft->textures->loadTexture((TEXTURE_NAME)(TN_MOB_CHAR + skinIdx));
                    s_widgetTex  = (GLuint)pMinecraft->textures->loadTexture(TN_GUI_GUI);
                    s_iconsTex   = (GLuint)pMinecraft->textures->loadTexture(TN_GUI_ICONS);
                    s_terrainTex = (GLuint)pMinecraft->textures->loadTexture(TN_TERRAIN);
                    s_itemsTex   = (GLuint)pMinecraft->textures->loadTexture(TN_GUI_ITEMS);
                    if (s_terrainTex == 0) s_terrainTex = (GLuint)C4JRender::Instance().GetLastValidTexture();
                }
                if (pMinecraft->player) {
                    s_health      = pMinecraft->player->getHealth();
                    s_maxHealth   = (float)pMinecraft->player->getMaxHealth();
                    if (pMinecraft->player->getFoodData()) s_hunger = pMinecraft->player->getFoodData()->getFoodLevel();
                    s_level       = pMinecraft->player->experienceLevel;
                    s_expProgress = pMinecraft->player->experienceProgress;
                    s_isCreative = pMinecraft->player->abilities.instabuild;
                    if (pMinecraft->level) {
                        int bx = (int)floorf((float)pMinecraft->player->x);
                        int by = (int)floorf((float)pMinecraft->player->y);
                        int bz = (int)floorf((float)pMinecraft->player->z);
                        int rawLight = pMinecraft->level->getRawBrightness(bx, by, bz);
                        if (rawLight < 0) rawLight = 0;
                        if (rawLight > 15) rawLight = 15;
                        s_handBrightness = 0.18f + 0.82f * powf((float)rawLight / 15.0f, 1.35f);
                    } else {
                        s_handBrightness = 1.0f;
                    }

                    if (pMinecraft->player->inventory) {
                        s_selectedSlot = pMinecraft->player->inventory->selected;
                        memset(s_hotbarSlots, 0, sizeof(s_hotbarSlots));

                        static const char* s_fallbackNames[] = {
                            "Air", "Stone", "Grass Block", "Dirt", "Cobblestone", "Oak Wood Planks", "Sapling", "Bedrock",
                            "Water", "Stationary Water", "Lava", "Stationary Lava", "Sand", "Gravel", "Gold Ore", "Iron Ore",
                            "Coal Ore", "Oak Wood", "Oak Leaves", "Sponge", "Glass", "Lapis Lazuli Ore", "Lapis Lazuli Block", "Dispenser",
                            "Sandstone", "Note Block", "Bed", "Powered Rail", "Detector Rail", "Sticky Piston", "Cobweb", "Dead Bush",
                            "Piston", "Piston Head", "Wool", "Dandelion", "Poppy", "Brown Mushroom", "Red Mushroom", "Block of Gold",
                            "Block of Iron", "Double Stone Slab", "Stone Slab", "Bricks", "TNT", "Bookshelf", "Moss Stone", "Obsidian",
                            "Torch", "Fire", "Monster Spawner", "Oak Wood Stairs", "Chest", "Redstone Wire", "Diamond Ore", "Block of Diamond",
                            "Crafting Table", "Wheat Crops", "Farmland", "Furnace", "Burning Furnace", "Sign Post", "Wooden Door", "Ladders"
                        };

                        for (int i = 0; i < 9; ++i) {
                            shared_ptr<ItemInstance> slotItem = pMinecraft->player->inventory->getItem(i);
                            if (slotItem && slotItem->id > 0) {
                                s_hotbarSlots[i].id    = slotItem->id;
                                s_hotbarSlots[i].count = slotItem->count;
                                s_hotbarSlots[i].aux   = slotItem->getAuxValue();
                                s_hotbarSlots[i].isBlock = (slotItem->id < 256);
                                Icon* icon = slotItem->getIcon();
                                if (icon && (icon->getU1() > icon->getU0()) && (icon->getV1() > icon->getV0())) {
                                    s_hotbarSlots[i].u0 = icon->getU0(); s_hotbarSlots[i].v0 = icon->getV0();
                                    s_hotbarSlots[i].u1 = icon->getU1(); s_hotbarSlots[i].v1 = icon->getV1();
                                    s_hotbarSlots[i].isTerrain = (slotItem->getIconType() == Icon::TYPE_TERRAIN);
                                } else {
                                    int tx = (slotItem->id < 256) ? slotItem->id : 0;
                                    s_hotbarSlots[i].u0 = (float)(tx % 16) / 16.0f;
                                    s_hotbarSlots[i].v0 = (float)(tx / 16) / 16.0f;
                                    s_hotbarSlots[i].u1 = s_hotbarSlots[i].u0 + 1.0f / 16.0f;
                                    s_hotbarSlots[i].v1 = s_hotbarSlots[i].v0 + 1.0f / 16.0f;
                                    s_hotbarSlots[i].isTerrain = (slotItem->id < 256);
                                }
                                std::wstring wname = slotItem->getHoverName();
                                if (wname.empty() && slotItem->id >= 0 && slotItem->id < 64) {
                                    strncpy(s_hotbarSlots[i].name, s_fallbackNames[slotItem->id], sizeof(s_hotbarSlots[i].name) - 1);
                                } else {
                                    auto polishToAscii = [](wchar_t ch) -> char {
                                        if (ch < 128) return (char)ch;
                                        switch (ch) {
                                            case 0x0104: return 'A'; case 0x0105: return 'a';
                                            case 0x0106: return 'C'; case 0x0107: return 'c';
                                            case 0x0118: return 'E'; case 0x0119: return 'e';
                                            case 0x0141: return 'L'; case 0x0142: return 'l';
                                            case 0x0143: return 'N'; case 0x0144: return 'n';
                                            case 0x00D3: return 'O'; case 0x00F3: return 'o';
                                            case 0x015A: return 'S'; case 0x015B: return 's';
                                            case 0x0179: return 'Z'; case 0x017A: return 'z';
                                            case 0x017B: return 'Z'; case 0x017C: return 'z';
                                            default: return ' ';
                                        }
                                    };
                                    for (size_t c = 0; c < wname.length() && c < 63; ++c)
                                        s_hotbarSlots[i].name[c] = polishToAscii(wname[c]);
                                    s_hotbarSlots[i].name[std::min((size_t)63, wname.length())] = '\0';
                                }
                            }
                        }

                        shared_ptr<ItemInstance> curItem = pMinecraft->player->inventory->getSelected();
                        if (curItem) {
                            s_heldItemId    = curItem->id;
                            s_heldItemCount = curItem->count;
                            std::wstring wHover = curItem->getHoverName();
                            if (!wHover.empty()) {
                                for (size_t c = 0; c < wHover.length() && c < 63; ++c) {
                                    wchar_t ch = wHover[c];
                                    if (ch < 128) s_heldItemNameBuf[c] = (char)ch;
                                    else if (ch == 0x0104) s_heldItemNameBuf[c] = 'A'; else if (ch == 0x0105) s_heldItemNameBuf[c] = 'a';
                                    else if (ch == 0x0106) s_heldItemNameBuf[c] = 'C'; else if (ch == 0x0107) s_heldItemNameBuf[c] = 'c';
                                    else if (ch == 0x0118) s_heldItemNameBuf[c] = 'E'; else if (ch == 0x0119) s_heldItemNameBuf[c] = 'e';
                                    else if (ch == 0x0141) s_heldItemNameBuf[c] = 'L'; else if (ch == 0x0142) s_heldItemNameBuf[c] = 'l';
                                    else if (ch == 0x0143) s_heldItemNameBuf[c] = 'N'; else if (ch == 0x0144) s_heldItemNameBuf[c] = 'n';
                                    else if (ch == 0x00D3) s_heldItemNameBuf[c] = 'O'; else if (ch == 0x00F3) s_heldItemNameBuf[c] = 'o';
                                    else if (ch == 0x015A) s_heldItemNameBuf[c] = 'S'; else if (ch == 0x015B) s_heldItemNameBuf[c] = 's';
                                    else if (ch == 0x0179 || ch == 0x017B) s_heldItemNameBuf[c] = 'Z';
                                    else if (ch == 0x017A || ch == 0x017C) s_heldItemNameBuf[c] = 'z';
                                    else s_heldItemNameBuf[c] = ' ';
                                }
                                s_heldItemNameBuf[std::min((size_t)63, wHover.length())] = '\0';
                                s_heldItemName = s_heldItemNameBuf;
                            } else {
                                static const char* s_knownNames[] = {
                                    "Air", "Stone", "Grass Block", "Dirt", "Cobblestone", "Oak Wood Planks", "Sapling", "Bedrock",
                                    "Water", "Stationary Water", "Lava", "Stationary Lava", "Sand", "Gravel", "Gold Ore", "Iron Ore",
                                    "Coal Ore", "Oak Wood", "Oak Leaves", "Sponge", "Glass", "Lapis Lazuli Ore", "Lapis Lazuli Block", "Dispenser",
                                    "Sandstone", "Note Block", "Bed", "Powered Rail", "Detector Rail", "Sticky Piston", "Cobweb", "Dead Bush",
                                    "Piston", "Piston Head", "Wool", "Dandelion", "Poppy", "Brown Mushroom", "Red Mushroom", "Block of Gold",
                                    "Block of Iron", "Double Stone Slab", "Stone Slab", "Bricks", "TNT", "Bookshelf", "Moss Stone", "Obsidian",
                                    "Torch", "Fire", "Monster Spawner", "Oak Wood Stairs", "Chest", "Redstone Wire", "Diamond Ore", "Block of Diamond",
                                    "Crafting Table", "Wheat Crops", "Farmland", "Furnace", "Burning Furnace", "Sign Post", "Wooden Door", "Ladders"
                                };
                                if (s_heldItemId >= 0 && s_heldItemId < (int)(sizeof(s_knownNames)/sizeof(s_knownNames[0])))
                                    s_heldItemName = s_knownNames[s_heldItemId];
                                else {
                                    const unsigned int descId = curItem->getDescriptionId();
                                    const wchar_t* locStr = app.GetString((int)descId);
                                    std::wstring descW = locStr ? locStr : L"Item";
                                    size_t nlen = std::min((size_t)63, descW.length());
                                    for (size_t c = 0; c < nlen; ++c) {
                                        wchar_t ch = descW[c];
                                        if (ch < 128) s_heldItemNameBuf[c] = (char)ch;
                                        else if (ch == 0x0104) s_heldItemNameBuf[c] = 'A'; else if (ch == 0x0105) s_heldItemNameBuf[c] = 'a';
                                        else if (ch == 0x0106) s_heldItemNameBuf[c] = 'C'; else if (ch == 0x0107) s_heldItemNameBuf[c] = 'c';
                                        else if (ch == 0x0118) s_heldItemNameBuf[c] = 'E'; else if (ch == 0x0119) s_heldItemNameBuf[c] = 'e';
                                        else if (ch == 0x0141) s_heldItemNameBuf[c] = 'L'; else if (ch == 0x0142) s_heldItemNameBuf[c] = 'l';
                                        else if (ch == 0x0143) s_heldItemNameBuf[c] = 'N'; else if (ch == 0x0144) s_heldItemNameBuf[c] = 'n';
                                        else if (ch == 0x00D3) s_heldItemNameBuf[c] = 'O'; else if (ch == 0x00F3) s_heldItemNameBuf[c] = 'o';
                                        else if (ch == 0x015A) s_heldItemNameBuf[c] = 'S'; else if (ch == 0x015B) s_heldItemNameBuf[c] = 's';
                                        else if (ch == 0x0179 || ch == 0x017B) s_heldItemNameBuf[c] = 'Z';
                                        else if (ch == 0x017A || ch == 0x017C) s_heldItemNameBuf[c] = 'z';
                                        else s_heldItemNameBuf[c] = ' ';
                                    }
                                    s_heldItemNameBuf[nlen] = '\0';
                                    s_heldItemName = (nlen > 0) ? s_heldItemNameBuf : "Item";
                                }
                            }
                        }
                    }
                }
            }
        } // end eyeIndex == 0

        Vector3 hmdPos = OpenXRContext::Instance().GetHmdPosition();
        ControllerPose relLeftCtrl = leftCtrl;
        ControllerPose relRightCtrl = rightCtrl;
        relLeftCtrl.position = relLeftCtrl.position - hmdPos;
        relRightCtrl.position = relRightCtrl.position - hmdPos;
        VRGuiRaycast::Instance().RenderHandsAndWristHUD(
            relLeftCtrl, relRightCtrl, s_skinTex, s_widgetTex, s_iconsTex, s_terrainTex, s_itemsTex, appViewProj,
            s_selectedSlot, s_hotbarSlots, s_health, s_maxHealth, s_hunger, s_level, s_expProgress,
            s_heldItemId, s_heldItemCount, s_heldItemName, nullptr, s_isCreative, s_handBrightness
        );

        // Right-palm control hints removed per user request.

        // Right-hand world aim beam — orange laser from controller pointing at blocks
        // (like Vivecraft: the right hand IS the crosshair/aim direction)
        if (rightCtrl.isActive && !isMenuScene) {
            VRGuiRaycast::Instance().RenderWorldAimBeam(
                rightCtrl.position, rightCtrl.forward,
                hmdPos, 5.0f, appViewProj);
        }
    }

    // 7. Render Centered Minecraft-Style Floating Chat (directly in front of player, clean Minecraft aesthetic)
    {
        Quaternion headRot = OpenXRContext::Instance().GetHmdOrientation();
        Vector3 headFwd = headRot.TransformDirection(Vector3(0.0f, 0.0f, -1.0f)).Normalized();
        Vector3 headUp = headRot.TransformDirection(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
        VRGuiRaycast::Instance().RenderFloatingChat(Vector3(0.0f, 0.0f, 0.0f), headFwd, headUp, appViewProj, 0);
    }

    // 8. Render the in-VR Minecraft keyboard panel when active. Drawn last so it
    // sits on top of the chat window, matching the console "keyboard in front" feel.
    if (VRKeyboard::Instance().IsVisible()) {
        Quaternion kbRot = OpenXRContext::Instance().GetHmdOrientation();
        Vector3 kbFwd = kbRot.TransformDirection(Vector3(0.0f, 0.0f, -1.0f));
        Vector3 kbUp  = kbRot.TransformDirection(Vector3(0.0f, 1.0f, 0.0f));
        Vector3 kbPos = OpenXRContext::Instance().GetHmdPosition();
        VRKeyboard::Instance().UpdateTransform(kbPos, kbFwd, kbUp);

        Vector3 flatFwd = Vector3(kbFwd.x, 0.0f, kbFwd.z);
        if (flatFwd.LengthSq() < 1e-4f) flatFwd = Vector3(0.0f, 0.0f, -1.0f);
        flatFwd = flatFwd.Normalized();
        Vector3 quadRight = flatFwd.Cross(Vector3(0.0f, 1.0f, 0.0f)).Normalized();
        Vector3 quadUp = Vector3(0.0f, 1.0f, 0.0f);
        Vector3 quadCenter = kbPos + flatFwd * 1.05f - quadUp * 0.28f;

        VRGuiRaycast::Instance().RenderTexturedQuad(
            VRKeyboard::Instance().GetTexture(),
            quadCenter - kbPos, quadRight, quadUp,
            VRKeyboard::Instance().GetWidthMeters(),
            VRKeyboard::Instance().GetHeightMeters(),
            appViewProj);

        const ControllerPose controllers[2] = {
            OpenXRContext::Instance().GetController(0),
            OpenXRContext::Instance().GetController(1)
        };
        const Vector3 hmdPos = OpenXRContext::Instance().GetHmdPosition();
        for (const ControllerPose& controller : controllers) {
            if (!controller.isActive) continue;
            float u = 0.0f, v = 0.0f, distance = 0.0f;
            const bool hit = VRKeyboard::Instance().Raycast(
                controller.position, controller.forward, u, v, &distance);
            const Vector3 end = hit
                ? controller.position + controller.forward.Normalized() * distance
                : controller.position + controller.forward.Normalized() * 2.0f;
            VRGuiRaycast::Instance().RenderLaserPointerRel(
                controller.position - hmdPos, end - hmdPos, hit, appViewProj);
        }
    }

    C4JRender::Instance().InvalidateTextureCache();
}

bool AndroidLoadArchiveFile(const std::wstring& name, std::vector<uint8_t>& out) {
    if (app.hasArchiveFile(name)) {
        byteArray ba = app.getArchiveFile(name);
        if (ba.data && ba.length > 0) {
            out.assign((uint8_t*)ba.data, (uint8_t*)ba.data + ba.length);
            return true;
        }
    }
    return false;
}

// Helper for ScaleformBridge — avoids Minecraft.h include-order issues in stubs/
GLuint UI_GetEngineGuiTexture() {
    Minecraft* pMC = Minecraft::GetInstance();
    if (pMC && pMC->textures)
        return (GLuint)pMC->textures->loadTexture(TN_GUI_GUI);
    return 0;
}


void android_main(android_app* appState) {
    InitAppLogFile();
    // Install fatal-signal diagnostics first so every later stage - including the
    // "Play Game" worker thread - is covered by an in-app backtrace.
    CrashDiag::Install();
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "==================================================");
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, " Minecraft: Legacy Console Edition - Quest 3 Port");
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, " Native 4J Studios C++ Engine Startup");
    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "==================================================");

    g_AssetManager = appState->activity ? appState->activity->assetManager : nullptr;
    RealGLInit();
    s_appState = appState;
    char systemLanguage[2] = {0, 0};
    char systemCountry[2] = {0, 0};
    if (appState->config) {
        AConfiguration_getLanguage(appState->config, systemLanguage);
        AConfiguration_getCountry(appState->config, systemCountry);
    }
    extern void AndroidSetSystemLocale(const char*, const char*);
    AndroidSetSystemLocale(systemLanguage, systemCountry);
    appState->onAppCmd = OnAppCmd;
    appState->onInputEvent = OnInputEvent;

    // Stage 1: Platform Init
    LOG_STAGE_START("Stage 1: Platform Init");
    InitializeStorageDirectories(appState);
    DWORD savedLanguage = MINECRAFT_LANGUAGE_DEFAULT;
    DWORD savedLocale = MINECRAFT_LANGUAGE_DEFAULT;
    if (LoadAndroidLanguagePreference(savedLanguage, savedLocale)) {
        s_hasSavedLanguagePreference = true;
        s_savedLanguagePreference = savedLanguage;
        s_savedLocalePreference = savedLocale;
        extern void AndroidSetLanguageOverride(DWORD, DWORD);
        AndroidSetLanguageOverride(savedLanguage, savedLocale);
        LogBootMessage(ANDROID_LOG_INFO, "Loaded saved language preference: %u/%u",
                       static_cast<unsigned>(savedLanguage), static_cast<unsigned>(savedLocale));
    }
    LOG_STAGE_OK("Stage 1: Platform Init");

    // Stage 2: OpenXR & EGL Context Init
    LOG_STAGE_START("Stage 2: OpenXR & EGL Context Init");
    if (!OpenXRContext::Instance().Initialize(appState)) {
        LOG_STAGE_FAIL("Stage 2: OpenXR & EGL Context Init", "Failed to initialize OpenXR Context on Quest 3");
        return;
    }
    LOG_STAGE_OK("Stage 2: OpenXR & EGL Context Init");

    // Stage 3: RenderManager.Initialise
    LOG_STAGE_START("Stage 3: RenderManager.Initialise");
    RenderManager.Initialise();
    RenderManager.InitialiseContext();
    LOG_STAGE_OK("Stage 3: RenderManager.Initialise");

    // Stage 4: StorageManager & ProfileManager Init
    LOG_STAGE_START("Stage 4: StorageManager & ProfileManager Init");
    StorageManager.Init(0, L"savegame.dat", (char*)"savePackName", 51000000, nullptr, (LPVOID)&app, nullptr);
    StorageManager.ResetSaveData();
    StorageManager.SetSaveTitle(L"Default Save");
    ProfileManager.Initialise(0, 0, 1, 5, 4, nullptr, 0, nullptr);
    LOG_STAGE_OK("Stage 4: StorageManager & ProfileManager Init");

    // Stage 5: InputManager Init
    LOG_STAGE_START("Stage 5: InputManager Init");
    InputManager.Initialise(1, 3, 32, 16);
    LOG_STAGE_OK("Stage 5: InputManager Init");

    // Stage 5.5: NetworkManager Init
    LOG_STAGE_START("Stage 5.5: NetworkManager Init");
    g_NetworkManager.Initialise();
    g_NetworkManager.SetLocalGame(true);
    LOG_STAGE_OK("Stage 5.5: NetworkManager Init");

    // Stage 5.5.1: AndroidNetLayer Init (LAN multiplayer transport)
    LOG_STAGE_START("Stage 5.5.1: AndroidNetLayer Init");
    AndroidNetLayer::Initialize();
    if (appState && appState->activity && appState->activity->externalDataPath) {
        std::string srvPath = std::string(appState->activity->externalDataPath) + "/server.cfg";
        FILE* sf = fopen(srvPath.c_str(), "r");
        if (sf) {
            char sline[128] = {0};
            if (fgets(sline, sizeof(sline), sf)) {
                std::string addr(sline);
                while (!addr.empty() && (addr.back() == '\r' || addr.back() == '\n' || addr.back() == ' ')) addr.pop_back();
                if (!addr.empty()) {
                    std::string host = addr;
                    int port = ANDROID_NET_DEFAULT_PORT;
                    size_t colon = addr.rfind(':');
                    if (colon != std::string::npos) {
                        host = addr.substr(0, colon);
                        int parsed = atoi(addr.substr(colon + 1).c_str());
                        if (parsed > 0 && parsed < 65536) port = parsed;
                    }
                    strncpy(g_pendingLanJoinIP, host.c_str(), sizeof(g_pendingLanJoinIP) - 1);
                    g_pendingLanJoinPort = port;
                    g_pendingLanJoin = true;
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[ONLINE] Queued Direct Connect to %s:%d", g_pendingLanJoinIP, g_pendingLanJoinPort);
                }
            }
            fclose(sf);
            remove(srvPath.c_str());
        }
    }
    LOG_STAGE_OK("Stage 5.5.1: AndroidNetLayer Init");

    // Stage 5.5.5: Main Thread TLS Init (Must happen before ANY models/blocks use Vec3/Tesselator)
    LOG_STAGE_START("Stage 5.5.5: Main Thread TLS Init");
    extern void MainThreadTLSInit();
    MainThreadTLSInit();
    LOG_STAGE_OK("Stage 5.5.5: Main Thread TLS Init");

    // Stage 5.6: World and Client Static Constructors
    LOG_STAGE_START("Stage 5.6: World Static Constructors");
    MinecraftWorld_RunStaticCtors();
    LOG_STAGE_OK("Stage 5.6: World Static Constructors");

    // Stage 5.6.1: Client Static Constructors
    LOG_STAGE_START("Stage 5.6.1: Client Static Constructors");
    MinecraftClient_RunStaticCtors();
    LOG_STAGE_OK("Stage 5.6.1: Client Static Constructors");

    // Stage 5.8: Minecraft Instance Init
    OpenXRContext::Instance().SetAndroidAppState(appState);
    LOG_STAGE_START("Stage 5.8: Minecraft Instance Init");

    // The Android port must construct the Minecraft instance itself. On the
    // console builds this is done by Minecraft::main() from the platform entry
    // point (PS3_Minecraft.cpp, PSVita_Minecraft.cpp, ...), which the Android
    // entry never called, leaving Minecraft::GetInstance() null. That null then
    // crashed UIComponent_Panorama::tick() when a menu was pushed (e.g. PLAY).
    // Minecraft::start() creates the instance and calls run() to init all
    // subsystems. We call start() (not main()) because main.cpp already ran the
    // static constructors above, and main() would run them a second time.
    Minecraft::start(L"Player", L"-");

    Minecraft *pMC = Minecraft::GetInstance();
    if (pMC && pMC->skins && pMC->skins->getSelected()) {
        pMC->skins->getSelected()->loadColourTable();
    }
    LOG_STAGE_OK("Stage 5.8: Minecraft Instance Init");

    // Stage 6: app.Init
    LOG_STAGE_START("Stage 6: app.Init");
    app.InitTime();

    LOG_STAGE_START("Stage 6.1: loadMediaArchive");
    app.loadMediaArchive();
    LOG_STAGE_OK("Stage 6.1: loadMediaArchive");

    LOG_STAGE_START("Stage 6.2: LocaleAndLanguageInit");
    app.LocaleAndLanguageInit();
    LOG_STAGE_OK("Stage 6.2: LocaleAndLanguageInit");

    LOG_STAGE_START("Stage 6.3: loadStringTable");
    app.loadStringTable();
    LOG_STAGE_OK("Stage 6.3: loadStringTable");

    // Stage 7: UI Init (must precede InitGameSettings so tooltip groups are ready)
    LOG_STAGE_START("Stage 7: UI Init");
    int uiW = OpenXRContext::Instance().GetUIWidth();
    int uiH = OpenXRContext::Instance().GetUIHeight();
    // Create the UI framebuffer BEFORE ui.init(). ui.init() brings the Scaleform HAL
    // up (IggyLoadLibrary / IggyPlayerCreate -> InitGFx -> GL::HAL::InitHAL), and
    // InitHAL adopts whatever framebuffer is bound at that moment as its base render
    // target - framebuffer 0 on this headless OpenXR context. Every later
    // PopRenderTarget() (masks, filters) and beginDisplay()'s full-scene blend
    // copy-back would then draw off-target, leaving the UI texture the quad layer
    // samples blank (the reported gray screen).
    CRIggyVRBridge::Instance().InitFBO(uiW, uiH);
    ui.init(uiW, uiH);
    InitGDraw();   // must be before launcher — ScaleformBridge needs gdraw context
    // Bind Scaleform's base render target to the UI FBO. InitGFx() already does this
    // when the FBO exists; the explicit call also covers the case where the HAL came
    // up earlier than Stage 7 (e.g. from a previous boot attempt or context reset).
    GFxVRSetUIRenderTarget();
    VRGuiRaycast::Instance().Initialize(uiW, uiH);
    VRAudioPlayer::Instance().Initialize(appState);
    VRAudioPlayer::Instance().PlayMenuMusic("music/menu1.ogg");
    
    // Initialize VR Panorama Skybox (6-face Minecraft title panorama)
    VRSkybox::Instance().Initialize();
    if (VRSkybox::Instance().IsInitialized()) {
        LogBootMessage(ANDROID_LOG_INFO, "[VR SKYBOX] Panorama initialized with 6 faces");
    } else {
        LogBootMessage(ANDROID_LOG_ERROR, "[VR SKYBOX] Failed to initialize panorama (using fallback)");
    }
    
    LOG_STAGE_OK("Stage 7: UI Init (VRAudioPlayer started authentic menu music)");

    LOG_STAGE_START("Stage 6.4: InitGameSettings");
    app.InitGameSettings();
    extern void AndroidSetLanguageOverride(DWORD, DWORD);
    if (s_hasSavedLanguagePreference) {
        app.SetMinecraftLanguage(ProfileManager.GetPrimaryPad(),
                                 static_cast<unsigned char>(s_savedLanguagePreference));
        app.SetMinecraftLocale(ProfileManager.GetPrimaryPad(),
                               static_cast<unsigned char>(s_savedLocalePreference));
        AndroidSetLanguageOverride(s_savedLanguagePreference, s_savedLocalePreference);
    } else {
        AndroidSetLanguageOverride(app.GetMinecraftLanguage(ProfileManager.GetPrimaryPad()),
                                   app.GetMinecraftLocale(ProfileManager.GetPrimaryPad()));
    }
    app.EnableMashupPackWorlds(ProfileManager.GetPrimaryPad());
    LOG_STAGE_OK("Stage 6.4: InitGameSettings");

    LOG_STAGE_START("Stage 6.5: InitialiseTips");
    app.InitialiseTips();
    LOG_STAGE_OK("Stage 6.5: InitialiseTips");

    LOG_STAGE_OK("Stage 6: app.Init");

    // Stage 6.9: Discover packaged DLC (mash-up texture packs + skins).
    // Android has no system DLC store, so this scans the packs shipped inside
    // the APK and registers them so the DLC/skin menus are fully populated.
    LOG_STAGE_START("Stage 6.9: DLC Discovery");
    app.StartInstallDLCProcess(ProfileManager.GetPrimaryPad());
    LOG_STAGE_OK("Stage 6.9: DLC Discovery");

    // Stage 7.5: Android dashboard owns pre-game setup; skip the in-VR launcher.
    LOG_STAGE_START("Stage 7.5: VR Launcher");
    {
        std::string savedNickname;
        {
            std::ifstream config(s_storagePath + "/launcher.cfg");
            std::getline(config, savedNickname);
        }
        if (!savedNickname.empty()) ProfileManager.SetGamertag(savedNickname.c_str());
        app.CheckGameSettingsChanged(true, ProfileManager.GetPrimaryPad());

        LogBootMessage(ANDROID_LOG_INFO, "[VR LAUNCHER] Player: %s — entering original Minecraft main menu",
            ProfileManager.GetGamertag(0));

        // Restart menu music for main menu (was playing during init, may have faded)
        VRAudioPlayer::Instance().PlayMenuMusic("music/menu1.ogg");

        // Skip Intro in VR — go straight to MainMenu
        if (!ui.NavigateToScene(0, eUIScene_MainMenu, nullptr, eUILayer_Scene, eUIGroup_PAD)) {
            __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[VR LAUNCHER] Failed to push MainMenu — trying LoadOrJoinMenu");
            ui.NavigateToScene(0, eUIScene_LoadOrJoinMenu, nullptr, eUILayer_Scene, eUIGroup_PAD);
        }
    }
    LOG_STAGE_OK("Stage 7.5: VR Launcher complete, entering main menu");

    // Stage 8: Main Engine Loop
    LOG_STAGE_START("Stage 8: Main Loop Running");

    while (appState->destroyRequested == 0) {
        // Poll Android system events
        int events;
        android_poll_source* source;
        while (ALooper_pollAll(g_appActive ? 0 : 20, nullptr, &events, (void**)&source) >= 0) {
            if (source) {
                source->process(appState, source);
                // Handle keyboard input for chat (y-button + stick click to toggle)
                if (appState->inputQueue) {
                    AInputEvent* event;
                    while (AInputQueue_getEvent(appState->inputQueue, &event) == 0) {
                        int32_t eventType = AInputEvent_getType(event);
                        if (eventType == AINPUT_EVENT_TYPE_KEY) {
                            int32_t keyCode = AKeyEvent_getKeyCode(event);
                            int32_t action = AKeyEvent_getAction(event);
                            if (action == AKEY_EVENT_ACTION_DOWN) {
                                // Only handle if chat input is active
                                if (VRGuiRaycast::Instance().IsChatInputActive()) {
                                    OnInputEvent(appState, event);
                                    AInputQueue_finishEvent(appState->inputQueue, event, 1); // consumed
                                } else {
                                    AInputQueue_finishEvent(appState->inputQueue, event, 0); // not consumed — let OS handle vol/back
                                }
                            } else {
                                AInputQueue_finishEvent(appState->inputQueue, event, 0);
                            }
                        } else {
                            // MOTION, FOCUS, and other events: always pass through to OS
                            AInputQueue_finishEvent(appState->inputQueue, event, 0);
                        }
                    }
                }
            }
            if (appState->destroyRequested != 0) break;
        }

        if (!g_appActive) {
            OpenXRContext::Instance().PollEvents();
            usleep(10000);
            continue;
        }

        // OpenXR Frame Synchronization
        if (OpenXRContext::Instance().BeginFrame()) {
            static uint32_t s_frameCounter = 0;
            s_frameCounter++;

            // A. Update 6DoF Head Tracking
            Vector3 hmdPos = OpenXRContext::Instance().GetHmdPosition();
            Quaternion hmdRot = OpenXRContext::Instance().GetHmdOrientation();
            VRCameraBridge::Instance().UpdateHmdPose(hmdPos, hmdRot);

            // B. Query Active 4J UI Scene
            UIScene* topScene = nullptr;
            if (app.GetGameStarted()) {
                topScene = ui.GetTopScene(0, eUILayer_Scene, eUIGroup_PAD);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Popup, eUIGroup_PAD);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Alert, eUIGroup_Fullscreen);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Error, eUIGroup_Fullscreen);
            } else {
                topScene = ui.GetTopScene(0, eUILayer_Scene, eUIGroup_PAD);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Scene, eUIGroup_Fullscreen);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Fullscreen, eUIGroup_Fullscreen);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Popup, eUIGroup_Fullscreen);
                if (!topScene) topScene = ui.GetTopScene(0, eUILayer_Popup, eUIGroup_PAD);
            }
            Minecraft* pMC = Minecraft::GetInstance();
            bool isPlayerDead = pMC && pMC->player && (pMC->player->getHealth() <= 0.0f || !pMC->player->isAlive());
            EUIScene currentScene = topScene ? topScene->getSceneType() : (app.GetGameStarted() ? eUIScene_COUNT : eUIScene_Intro);

            // C. Controller Pose & Button Polling
            ControllerPose rightCtrl = OpenXRContext::Instance().GetController(1);
            ControllerPose leftCtrl = OpenXRContext::Instance().GetController(0);

            int imeFallbackMode = ANDROID_KEYBOARD_NONE;
            {
                std::lock_guard<std::mutex> lock(s_pendingImeFallbackMutex);
                if (s_pendingImeFallbackReady) {
                    imeFallbackMode = s_pendingImeFallbackMode;
                    s_pendingImeFallbackReady = false;
                    s_pendingImeFallbackMode = ANDROID_KEYBOARD_NONE;
                }
            }
            if (imeFallbackMode != ANDROID_KEYBOARD_NONE) {
                CallActivityStringMethod("hideNicknameKeyboard", "");
                if (imeFallbackMode == ANDROID_KEYBOARD_CHAT && s_chatImeActive) {
                    s_chatImeActive = false;
                    VRKeyboard::Instance().Show(VRKB_MODE_CHAT, "");
                } else if (imeFallbackMode == ANDROID_KEYBOARD_PLATFORM && InputManager.HasPendingKeyboard()) {
                    VRKeyboard::Instance().Show(VRKB_MODE_PLATFORM, GetPendingPlatformKeyboardTextUtf8(),
                                               InputManager.GetKeyboardMaxChars());
                }
            }

            // Button clicks with clean rising-edge detection (prevents click spamming)
            static bool s_wasClicking = false;
            static bool s_wasButtonAHeld = false;   // separate tracker so A works while trigger is held
            bool isClickingRaw = (rightCtrl.trigger > 0.5f) || rightCtrl.buttonA;
            bool isClicking = isClickingRaw && !s_wasClicking;
            bool justPressedA = rightCtrl.buttonA && !s_wasButtonAHeld; // independent from trigger state
            s_wasClicking = isClickingRaw;
            s_wasButtonAHeld = rightCtrl.buttonA;

            // Pause Menu toggling strictly with flat Left Controller Menu button (do NOT hijack Y button!)
            static bool s_wasMenuButtonHeld = false;
            bool menuButtonRaw = leftCtrl.buttonMenu;
            bool menuButtonJustPressed = menuButtonRaw && !s_wasMenuButtonHeld;
            s_wasMenuButtonHeld = menuButtonRaw;

            // In menus, Right Controller (B) button acts as NavigateBack (Resume)
            static bool s_wasButtonBHeld = false;
            bool buttonBJustPressed = rightCtrl.buttonB && !s_wasButtonBHeld;
            s_wasButtonBHeld = rightCtrl.buttonB;

            const bool textEntryOwnsInput = VRKeyboard::Instance().IsVisible() || s_chatImeActive ||
                                            s_platformKeyboardActive.load();
            if (textEntryOwnsInput) {
                isClickingRaw = false;
                isClicking = false;
                justPressedA = false;
                menuButtonJustPressed = false;
                buttonBJustPressed = false;
            }

            // Scene-change click guard: 30-frame cooldown PLUS a release latch.
            // The latch stays engaged while any confirm/back button is still
            // physically held after the change — otherwise the continuous click
            // state re-rising at cooldown end produces a phantom click on the
            // new scene.
            static EUIScene s_prevSceneDebounce = eUIScene_COUNT;
            static int s_sceneDebounceFrames = 0;
            static bool s_clickLatch = false;
            if (currentScene != s_prevSceneDebounce) {
                s_prevSceneDebounce = currentScene;
                s_sceneDebounceFrames = 30; // 0.5s cooldown
                s_clickLatch = (rightCtrl.trigger > 0.5f) || rightCtrl.buttonA || rightCtrl.buttonB || leftCtrl.buttonMenu;
            }
            if (s_clickLatch && !(rightCtrl.trigger > 0.5f) && !rightCtrl.buttonA && !rightCtrl.buttonB && !leftCtrl.buttonMenu) {
                s_clickLatch = false; // all confirm/back buttons released — re-arm
            }
            if (s_sceneDebounceFrames > 0 || s_clickLatch) {
                if (s_sceneDebounceFrames > 0) s_sceneDebounceFrames--;
                isClicking = false;
                isClickingRaw = false;
                justPressedA = false;
                menuButtonJustPressed = false;
                buttonBJustPressed = false;
            }

            // Recenter Logic:
            // - When scene changes
            // - At initial startup (frame 10)
            // - When user presses thumbstick click (L3/R3)
            static EUIScene s_lastScene = eUIScene_COUNT;
            bool userRecenter = rightCtrl.stickClick || leftCtrl.stickClick;
            static bool s_wasRecenter = false;
            bool justRecenter = userRecenter && !s_wasRecenter;
            s_wasRecenter = userRecenter;

            if (currentScene != s_lastScene || s_frameCounter == 10 || justRecenter) {
                if (currentScene != s_lastScene) {
                    s_lastScene = currentScene;
                }
                VRGuiRaycast::Instance().ForceRecenter(
                    hmdPos,
                    VRCameraBridge::Instance().GetForward(),
                    VRCameraBridge::Instance().GetUp()
                );
            } else {
                VRGuiRaycast::Instance().UpdateQuadTransform(
                    hmdPos,
                    VRCameraBridge::Instance().GetForward(),
                    VRCameraBridge::Instance().GetUp()
                );
            }

            // Direct Autosave Screen dismissal on (A) or trigger press
            static bool s_wasTriggerHeld = false;
            bool triggerJustPulled = (rightCtrl.trigger > 0.5f) && !s_wasTriggerHeld;
            s_wasTriggerHeld = (rightCtrl.trigger > 0.5f);

            static int s_introAutoDismiss = 0;
            if (currentScene == eUIScene_Intro) {
                if (++s_introAutoDismiss > 30 || justPressedA || triggerJustPulled) {
                    ui.NavigateToHomeMenu();
                }
            } else {
                s_introAutoDismiss = 0;
            }

            if (currentScene == eUIScene_SaveMessage && (justPressedA || triggerJustPulled)) {
                VRAudioPlayer::Instance().PlaySFX("sound/random/click.m4a");
                ui.NavigateToHomeMenu();
            }

            // Debounce counter for scene navigation (0.5s = 36 frames at 72 Hz)
            static int s_sceneNavigateCooldown = 0;
            if (s_sceneNavigateCooldown > 0) {
                s_sceneNavigateCooldown--;
            }

            // Flanked pause state tracker: ensures world simulation stays paused while PauseMenu is open
            static bool s_wasPauseOpen = false;
            bool isPauseOpen = ui.IsPauseMenuDisplayed(0) || (currentScene == eUIScene_PauseMenu);
            if (!isPauseOpen && s_wasPauseOpen) {
                app.SetAppPaused(false);
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR PAUSE] Pause menu closed (resumed simulation)");
            } else if (isPauseOpen && !s_wasPauseOpen) {
                app.SetAppPaused(true);
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR PAUSE] Pause menu opened (suspended simulation)");
            }
            s_wasPauseOpen = isPauseOpen;

            bool isMenuOpen = (!app.GetGameStarted()) || (currentScene != eUIScene_COUNT) || isPauseOpen || ui.IsContainerMenuDisplayed(0);

            if (app.GetGameStarted()) {
                // Pause Menu control: single entry on edge, resume on toggle or (B)
                if (menuButtonJustPressed && s_sceneNavigateCooldown == 0) {
                    if (isPauseOpen) {
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR PAUSE] Resuming game via Menu button");
                        app.SetAppPaused(false);
                        ui.NavigateBack(0);
                        s_sceneNavigateCooldown = 36;
                    } else if (!isMenuOpen && !isPlayerDead) {
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR PAUSE] Opening Pause Menu via Menu button");
                        if (ui.NavigateToScene(0, eUIScene_PauseMenu, nullptr, eUILayer_Scene, eUIGroup_PAD)) {
                            app.SetAppPaused(true);
                            s_sceneNavigateCooldown = 36;
                        }
                    }
                } else if (buttonBJustPressed && isMenuOpen && s_sceneNavigateCooldown == 0) {
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR MENU] Navigating back via (B) button");
                    if (isPauseOpen) {
                        app.SetAppPaused(false);
                    }
                    ui.NavigateBack(0);
                    s_sceneNavigateCooldown = 36;
                }

                // Death Menu handling: show scene strictly on rising edge of player death
                static bool s_wasPlayerDead = false;
                bool justDied = isPlayerDead && !s_wasPlayerDead;
                s_wasPlayerDead = isPlayerDead;

                static bool s_deathShown = false;
                if (justDied && !s_deathShown && !isPauseOpen && s_sceneNavigateCooldown == 0) {
                    s_deathShown = true;
                    s_sceneNavigateCooldown = 36;
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[DEATH] Player died (hp=%.1f)! Showing Death Menu (1x edge).", pMC->player->getHealth());
                    ui.NavigateToScene(0, eUIScene_DeathMenu, nullptr, eUILayer_Scene, eUIGroup_PAD);
                }

                // Reset death menu flag when player is alive and healthy again
                if (!isPlayerDead && pMC->player && pMC->player->getHealth() > 0.0f) {
                    s_deathShown = false;
                }
            }

            // (B) = back also in pre-game menus (game-not-started path). Guarded
            // against popping the root MainMenu itself (that would blank the UI).
            if (!app.GetGameStarted() && buttonBJustPressed && s_sceneNavigateCooldown == 0
                && topScene && topScene->getSceneType() != eUIScene_MainMenu) {
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR MENU] Navigating back via (B) button (pre-game)");
                ui.NavigateBack(0);
                s_sceneNavigateCooldown = 36;
            }

            // Authentic Music & World Autosave state management
            static bool s_wasGameStarted = false;
            if (app.GetGameStarted() && !s_wasGameStarted) {
                s_wasGameStarted = true;
                VRAudioPlayer::Instance().StopMusic();
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[AUDIO] World loaded, stopped menu music");
            } else if (!app.GetGameStarted() && s_wasGameStarted) {
                s_wasGameStarted = false;
                VRAudioPlayer::Instance().PlayMenuMusic("music/menu1.ogg");
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[AUDIO] Returned to menus, resumed menu music");
            }

            // Autosave counters declared OUTSIDE if/else so the else branch resets the SAME variables.
            // (Bug: two separate static pairs with identical names in sibling scopes never share state.)
            static int s_worldPlayFrames = 0;
            static bool s_hasSavedInitialWorld = false;
            if (app.GetGameStarted()) {
                s_worldPlayFrames++;
                // Save world 5 seconds (360 frames) after creation, then autosave every 60 seconds (4320 frames)
                if ((!s_hasSavedInitialWorld && s_worldPlayFrames > 360) || (s_worldPlayFrames % 4320 == 0)) {
                    s_hasSavedInitialWorld = true;
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[AUTOSAVE] Triggering world save (frame %d)", s_worldPlayFrames);
                    app.SetXuiServerAction(0, eXuiServerAction_SaveGame);
                }
            } else {
                s_worldPlayFrames = 0;
                s_hasSavedInitialWorld = false;
            }

            // Remote debug command execution via /sdcard/Android/data/com.minecraft.legacy.vr/files/cmd.txt
            // Polled every 720 frames (~10s at 72Hz) to minimize syscall overhead on the render thread.
            static int s_cmdCheckCounter = 0;
            if (++s_cmdCheckCounter % 720 == 0) {
                FILE* fcmd = fopen("/sdcard/Android/data/com.minecraft.legacy.vr/files/cmd.txt", "r");
                if (fcmd) {
                    char cbuf[128] = {0};
                    if (fgets(cbuf, sizeof(cbuf), fcmd)) {
                        std::string cmdStr(cbuf);
                        while (!cmdStr.empty() && (cmdStr.back() == '\r' || cmdStr.back() == '\n' || cmdStr.back() == ' ')) cmdStr.pop_back();
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[DEBUG CMD] Executing command: '%s'", cmdStr.c_str());
                        if (cmdStr == "play" || cmdStr == "load_or_join") {
                            ui.NavigateToScene(0, eUIScene_LoadOrJoinMenu);
                        } else if (cmdStr == "create_world") {
                            CreateWorldMenuInitData* params = new CreateWorldMenuInitData();
                            params->iPad = 0;
                            ui.NavigateToScene(0, eUIScene_CreateWorldMenu, (void*)params);
                        } else if (cmdStr == "main_menu") {
                            ui.NavigateToHomeMenu();
                        } else if (cmdStr == "pause") {
                            ui.NavigateToScene(0, eUIScene_PauseMenu, nullptr, eUILayer_Scene, eUIGroup_PAD);
                        } else if (cmdStr == "resume") {
                            ui.NavigateBack(0);
                        } else if (cmdStr == "exit_world") {
                            app.SetAction(0, eAppAction_ExitWorld);
                            ui.CloseAllPlayersScenes();
                            ui.NavigateToHomeMenu();
                        } else if (cmdStr == "click_play") {
                            justPressedA = true;
                        } else if (cmdStr == "shoot") {
                            // Dump the Scaleform UI framebuffer as a PNG so menu layout problems can be
                            // inspected on the PC without wearing the headset.
                            const char* shotPath = "/sdcard/Android/data/com.minecraft.legacy.vr/files/screenshots/ui.png";
                            const bool ok = CRIggyVRBridge::Instance().SaveUIScreenshot(shotPath);
                            __android_log_print(ANDROID_LOG_INFO, "MCLegacy",
                                                "[SHOT] scene=%d saved=%d %s", (int)currentScene, ok ? 1 : 0, shotPath);
                        } else if (cmdStr.rfind("shoot ", 0) == 0) {
                            std::string shotPath = "/sdcard/Android/data/com.minecraft.legacy.vr/files/screenshots/" + cmdStr.substr(6) + ".png";
                            const bool ok = CRIggyVRBridge::Instance().SaveUIScreenshot(shotPath.c_str());
                            __android_log_print(ANDROID_LOG_INFO, "MCLegacy",
                                                "[SHOT] scene=%d saved=%d %s", (int)currentScene, ok ? 1 : 0, shotPath.c_str());
                        } else if (cmdStr == "logscene") {
                            __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SCENE] currentScene=%d gameStarted=%d",
                                                (int)currentScene, app.GetGameStarted() ? 1 : 0);
                        }
                    }
                    fclose(fcmd);
                    remove("/sdcard/Android/data/com.minecraft.legacy.vr/files/cmd.txt");
                }
            }

            // Auto-capture the Create World movie once per visit: this is the fastest way to tell
            // whether the missing options are absent from the SWF or merely unbound natively.
            {
                static EUIScene s_shotLastScene = eUIScene_COUNT;
                static int s_shotDelay = 0;
                if (currentScene == eUIScene_CreateWorldMenu) {
                    if (s_shotLastScene != eUIScene_CreateWorldMenu) {
                        s_shotLastScene = eUIScene_CreateWorldMenu;
                        s_shotDelay = 120; // let the scene finish its intro animation first
                    } else if (s_shotDelay > 0 && --s_shotDelay == 0) {
                        const char* shotPath = "/sdcard/Android/data/com.minecraft.legacy.vr/files/screenshots/createworld.png";
                        const bool ok = CRIggyVRBridge::Instance().SaveUIScreenshot(shotPath);
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SHOT] createworld auto saved=%d %s",
                                            ok ? 1 : 0, shotPath);
                    }
                } else {
                    s_shotLastScene = currentScene;
                    s_shotDelay = 0;
                }
            }

            // D. Laser Pointer Raycast to UI Quad
            int cursorX = -1;
            int cursorY = -1;
            if (rightCtrl.isActive) {
                RaycastHitResult hit = VRGuiRaycast::Instance().Raycast(rightCtrl.position, rightCtrl.forward);
                if (hit.hasHit) {
                    cursorX = hit.screenX;
                    cursorY = hit.screenY;
                }
            }

            // =====================================================================
            // Meta Quest 3 → Xbox 360 button mapping
            // =====================================================================
            // Left controller:
            //   Left Stick      → Move (forward/back/strafe)
            //   Left Stick click→ Sprint (LTHUMB)
            //   Left Trigger    → Place / Use item  (LT)
            //   Left Grip       → Sneak / Fly Down  (RTHUMB — held = crouch/descend)
            //   X button        → Open Crafting / Creative tab  (X)
            //   Y button        → Open Inventory  (Y)   [NO chat conflict — see below]
            //   Menu button     → Pause / Resume   (START)
            //
            // Right controller:
            //   Right Stick X   → Smooth turn (body yaw, handled below)
            //   Right Stick Y   → Hotbar prev/next slot (D-pad L/R)
            //   Right Stick click→ Recenter UI quad / UI Back
            //   Right Trigger   → Break / Attack  (RT)
            //   Right Grip      → Sprint alternative / RB  (RB — hold to sprint if not clicking)
            //   A button        → Jump / Fly Up  (A)
            //   B button        → Drop Item / Navigate Back  (B)
            //
            // Chat: Left Grip + X (hold grip, tap X) — avoids conflicting with Y/inventory
            // =====================================================================
            DWORD buttons = 0;

            // Always-active: menu/pause + UI navigation from left stick
            if (leftCtrl.buttonMenu)      buttons |= _360_JOY_BUTTON_START;
            if (rightCtrl.stickClick)     buttons |= _360_JOY_BUTTON_BACK;  // recenter / UI back
            // Left stick click = Sneak / Fly Down (RTHUMB)

            // Left stick D-pad emulation (menu navigation + hotbar row selection)
            if (leftCtrl.stickY > 0.5f)   buttons |= _360_JOY_BUTTON_DPAD_UP    | _360_JOY_BUTTON_LSTICK_UP;
            if (leftCtrl.stickY < -0.5f)  buttons |= _360_JOY_BUTTON_DPAD_DOWN  | _360_JOY_BUTTON_LSTICK_DOWN;
            if (leftCtrl.stickX < -0.5f)  buttons |= _360_JOY_BUTTON_DPAD_LEFT  | _360_JOY_BUTTON_LSTICK_LEFT;
            if (leftCtrl.stickX > 0.5f)   buttons |= _360_JOY_BUTTON_DPAD_RIGHT | _360_JOY_BUTTON_LSTICK_RIGHT;

            // Hotbar single-step navigation: 1 press/flick = exactly 1 slot (no auto-repeat).
            static int s_hotbarDir = 0;
            static bool s_wasLeftGripHotbar = false;
            if (!isMenuOpen) {
                int newDir = s_hotbarDir;
                if (rightCtrl.stickY > 0.65f) newDir = 1;
                else if (rightCtrl.stickY < -0.65f) newDir = -1;
                else if (fabsf(rightCtrl.stickY) < 0.35f) newDir = 0;
                if (newDir != 0 && newDir != s_hotbarDir) {
                    buttons |= (newDir > 0) ? _360_JOY_BUTTON_DPAD_RIGHT : _360_JOY_BUTTON_DPAD_LEFT;
                }
                s_hotbarDir = newDir;
                // Left grip (former crouch button) advances hotbar by 1 slot per press.
                const bool leftGripDown = (leftCtrl.grip > 0.5f && !leftCtrl.buttonA);
                if (leftGripDown && !s_wasLeftGripHotbar) {
                    buttons |= _360_JOY_BUTTON_DPAD_RIGHT;
                }
                s_wasLeftGripHotbar = leftGripDown;
            } else {
                s_hotbarDir = 0;
                s_wasLeftGripHotbar = (leftCtrl.grip > 0.5f);
            }

            // A and RT always active: menu confirm in menus (ACTION_MENU_A mask
            // includes both A and RT), jump/break in game.
            if (rightCtrl.buttonA)           buttons |= _360_JOY_BUTTON_A;
            if (rightCtrl.buttonB)           buttons |= _360_JOY_BUTTON_B;    // UI Back/Cancel in menus, Drop in game
            if (rightCtrl.trigger > 0.5f)    buttons |= _360_JOY_BUTTON_RT;

            if (isMenuOpen) {
                if (leftCtrl.buttonB)      buttons |= _360_JOY_BUTTON_Y;       // Quick-move in container menus
                if (leftCtrl.grip  > 0.5f) buttons |= _360_JOY_BUTTON_LB;      // Previous tab in Crafting/Inventory
                if (rightCtrl.grip > 0.5f) buttons |= _360_JOY_BUTTON_RB;      // Next tab in Crafting/Inventory
                if (rightCtrl.stickX < -0.6f) buttons |= _360_JOY_BUTTON_LB;
                if (rightCtrl.stickX >  0.6f) buttons |= _360_JOY_BUTTON_RB;
            } else {
                if (leftCtrl.trigger  > 0.5f) buttons |= _360_JOY_BUTTON_LT;   // Place/Use
                if (leftCtrl.buttonA)         buttons |= _360_JOY_BUTTON_X;    // Crafting
                if (leftCtrl.buttonB)         buttons |= _360_JOY_BUTTON_Y;    // Inventory
                // Left stick click = Sneak / Fly-Down (RTHUMB)
                if (leftCtrl.stickClick) buttons |= _360_JOY_BUTTON_RTHUMB;
                // Right grip = RB
                if (rightCtrl.grip > 0.4f)    buttons |= _360_JOY_BUTTON_RB;
            }

            // Right stick Y is handled above for hotbar — pass 0 to InputManager so engine
            // doesn't also try to move the camera pitch (HMD already handles that).
            float inputRightStickY = 0.0f;

            // Left grip + X opens chat. Keep X mapped to crafting for all other presses.
            const bool chatChord = leftCtrl.grip > 0.4f && leftCtrl.buttonA;
            static bool s_wasChatChord = false;
            const bool openChatPressed = chatChord && !s_wasChatChord;
            s_wasChatChord = chatChord;
            if (chatChord) buttons &= ~_360_JOY_BUTTON_X;

            Minecraft* chatMinecraft = Minecraft::GetInstance();
            bool cancelChatKeyboard = false;
            {
                std::lock_guard<std::mutex> lock(s_pendingChatMutex);
                cancelChatKeyboard = s_pendingChatCancelled;
                s_pendingChatCancelled = false;
            }
            if (cancelChatKeyboard) {
                s_chatImeActive = false;
                if (chatMinecraft && dynamic_cast<ChatScreen*>(chatMinecraft->getScreen()))
                    chatMinecraft->setScreen(nullptr);
            }
            if (s_chatImeActive && (leftCtrl.buttonB || rightCtrl.buttonB)) {
                CallActivityStringMethod("hideNicknameKeyboard", "");
                s_chatImeActive = false;
                if (chatMinecraft && dynamic_cast<ChatScreen*>(chatMinecraft->getScreen()))
                    chatMinecraft->setScreen(nullptr);
            }
            if (s_platformKeyboardActive.load() && (leftCtrl.buttonB || rightCtrl.buttonB) &&
                !VRKeyboard::Instance().IsVisible()) {
                CallActivityStringMethod("hideNicknameKeyboard", "");
                s_platformKeyboardActive.store(false);
                WriteLogToFile("IME", "Platform IME cancelled with B button");
                if (InputManager.HasPendingKeyboard()) {
                    InputManager.CompleteKeyboard(nullptr, 0, false);
                }
            }

            // Consume movement and action input while either keyboard is active.
            const bool kbTyping = VRKeyboard::Instance().IsVisible() || s_chatImeActive ||
                                  s_platformKeyboardActive.load();
            float inputLeftStickX = leftCtrl.stickX;
            float inputLeftStickY = leftCtrl.stickY;
            if (isMenuOpen) {
                inputLeftStickX = 0.0f;
                inputLeftStickY = 0.0f;
            }
            if (kbTyping) {
                inputLeftStickX = 0.0f;
                inputLeftStickY = 0.0f;
                buttons = 0;
            }

            InputManager.SetMenuDisplayed(0, isMenuOpen);
            InputManager.UpdateFromOpenXR(buttons, inputLeftStickX, inputLeftStickY, isMenuOpen ? 0.0f : rightCtrl.stickX, inputRightStickY);

            if (openChatPressed && app.GetGameStarted() && !isMenuOpen && chatMinecraft && chatMinecraft->getScreen() == nullptr) {
                chatMinecraft->setScreen(new ChatScreen());
                AndroidShowChatKeyboard(L"", 200);
                s_chatImeActive = true;
            }

            // ---- In-VR Minecraft keyboard ----------------------------------
            // The panel is anchored in front of the HMD and driven by the right
            // controller laser (or left-stick navigation + A to press).
            {
                VRKeyboard& kb = VRKeyboard::Instance();
                if (kb.IsVisible()) {
                    // Position the panel from the HMD pose (uses the bridge's
                    // cached orientation, same source as the world aim beam).
                    Vector3 kbHmdPos = OpenXRContext::Instance().GetHmdPosition();
                    Quaternion kbHmdRot = OpenXRContext::Instance().GetHmdOrientation();
                    Vector3 kbFwd = kbHmdRot.TransformDirection(Vector3(0.0f, 0.0f, -1.0f));
                    Vector3 kbUp  = kbHmdRot.TransformDirection(Vector3(0.0f, 1.0f, 0.0f));
                    kb.UpdateTransform(kbHmdPos, kbFwd, kbUp);

                    // Both controller rays can target and activate keys; the left stick
                    // remains available for navigation.
                    float kbU[2] = {0.0f, 0.0f}, kbV[2] = {0.0f, 0.0f};
                    const bool kbHitLeft = leftCtrl.isActive &&
                        kb.Raycast(leftCtrl.position, leftCtrl.forward, kbU[0], kbV[0]);
                    const bool kbHitRight = rightCtrl.isActive &&
                        kb.Raycast(rightCtrl.position, rightCtrl.forward, kbU[1], kbV[1]);
                    kb.SetCursor(0, kbHitLeft, kbU[0], kbV[0]);
                    kb.SetCursor(1, kbHitRight, kbU[1], kbV[1]);
                    const bool leftKbClick = (leftCtrl.trigger > 0.5f) || leftCtrl.buttonA;
                    const bool rightKbClick = (rightCtrl.trigger > 0.5f) || rightCtrl.buttonA;
                    if (kb.UpdateInput(leftCtrl.stickX, leftCtrl.stickY, leftKbClick, rightKbClick,
                                       leftCtrl.buttonA, rightCtrl.buttonA)) {
                        VRAudioPlayer::Instance().PlaySFX("sound/random/click.m4a", 1.0f, 1.0f);
                    }

                    // Keep the edited field live and route completion to its owner.
                    ChatScreen* kbChat = chatMinecraft ? dynamic_cast<ChatScreen*>(chatMinecraft->getScreen()) : nullptr;
                    const VRKeyboardMode keyboardMode = kb.GetMode();
                    const bool keyboardTextChanged = kb.ConsumeTextChanged();
                    if (keyboardMode == VRKB_MODE_CHAT && kbChat && keyboardTextChanged) {
                        std::wstring wbuf = Utf8ToWide(kb.GetText());
                        kbChat->setMessageFromVR(wbuf);
                    }
                    if (keyboardMode == VRKB_MODE_PLATFORM && keyboardTextChanged && InputManager.HasPendingKeyboard()) {
                        const std::u16string text = Utf8ToUtf16(kb.GetText());
                        InputManager.UpdateKeyboardText(reinterpret_cast<const uint16_t*>(text.data()),
                                                        static_cast<unsigned int>(text.size()));
                    }
                    std::string kbSubmitted;
                    if (kb.ConsumeSubmitted(kbSubmitted)) {
                        if (keyboardMode == VRKB_MODE_CHAT && kbChat) {
                            std::wstring wbuf = Utf8ToWide(kbSubmitted);
                            kbChat->setMessageFromVR(wbuf);
                            kbChat->submitFromVR();
                        } else if (keyboardMode == VRKB_MODE_PLATFORM && InputManager.HasPendingKeyboard()) {
                            const std::u16string text = Utf8ToUtf16(kbSubmitted);
                            s_platformKeyboardActive.store(false);
                            InputManager.CompleteKeyboard(reinterpret_cast<const uint16_t*>(text.data()),
                                                          static_cast<unsigned int>(text.size()), true);
                        }
                        kb.Hide();
                    }
                    if (kb.ConsumeCancelled()) {
                        if (keyboardMode == VRKB_MODE_CHAT) {
                            if (chatMinecraft) chatMinecraft->setScreen(nullptr);
                        } else if (keyboardMode == VRKB_MODE_PLATFORM && InputManager.HasPendingKeyboard()) {
                            const std::u16string text = Utf8ToUtf16(kb.GetText());
                            s_platformKeyboardActive.store(false);
                            InputManager.CompleteKeyboard(reinterpret_cast<const uint16_t*>(text.data()),
                                                          static_cast<unsigned int>(text.size()), false);
                        }
                        kb.Hide();
                    }
                }
            }

            std::u16string submittedChat;
            bool chatTextReady = false;
            bool submitChat = false;
            {
                std::lock_guard<std::mutex> lock(s_pendingChatMutex);
                if (s_pendingChatTextReady) {
                    submittedChat.swap(s_pendingChatText);
                    s_pendingChatTextReady = false;
                    submitChat = s_pendingChatSubmit;
                    s_pendingChatSubmit = false;
                    chatTextReady = true;
                }
            }
            if (chatTextReady && submitChat) s_chatImeActive = false;
            if (chatTextReady && chatMinecraft) {
                ChatScreen* chat = dynamic_cast<ChatScreen*>(chatMinecraft->getScreen());
                if (chat) {
                    std::wstring message;
                    message.reserve(submittedChat.size());
                    for (size_t i = 0; i < submittedChat.size(); ++i) {
                        uint32_t cp = submittedChat[i];
                        if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < submittedChat.size()) {
                            const uint32_t low = submittedChat[i + 1];
                            if (low >= 0xDC00 && low <= 0xDFFF) {
                                cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                                ++i;
                            }
                        }
                        message.push_back(static_cast<wchar_t>(cp));
                    }
                    chat->setMessageFromVR(message);
                    if (submitChat) chat->submitFromVR();
                } else if (submitChat) {
                    C_4JInput::Instance().CompleteKeyboard(
                        reinterpret_cast<const uint16_t*>(submittedChat.data()),
                        static_cast<unsigned int>(submittedChat.size()), true);
                }
            }

            std::u16string platformText;
            bool platformTextReady = false;
            bool submitPlatformText = false;
            bool cancelPlatformText = false;
            {
                std::lock_guard<std::mutex> lock(s_pendingPlatformKeyboardMutex);
                if (s_pendingPlatformKeyboardTextReady) {
                    platformText.swap(s_pendingPlatformKeyboardText);
                    platformTextReady = true;
                    submitPlatformText = s_pendingPlatformKeyboardSubmit;
                    cancelPlatformText = s_pendingPlatformKeyboardCancelled;
                    s_pendingPlatformKeyboardTextReady = false;
                    s_pendingPlatformKeyboardSubmit = false;
                    s_pendingPlatformKeyboardCancelled = false;
                }
            }
            if (platformTextReady && InputManager.HasPendingKeyboard()) {
                InputManager.UpdateKeyboardText(reinterpret_cast<const uint16_t*>(platformText.data()),
                                                static_cast<unsigned int>(platformText.size()));
                if (submitPlatformText || cancelPlatformText) {
                    s_platformKeyboardActive.store(false);
                    InputManager.CompleteKeyboard(reinterpret_cast<const uint16_t*>(platformText.data()),
                                                  static_cast<unsigned int>(platformText.size()),
                                                  submitPlatformText && !cancelPlatformText);
                }
            }

            // E. Tick 4J Subsystems & Network
            app.HandleXuiActions();
            StorageManager.Tick();
            ProfileManager.Tick();
            g_NetworkManager.DoWork();

            // Poll for disconnected remote players
            {
                uint8_t disconnectedSmallId;
                while (AndroidNetLayer::PopDisconnectedSmallId(&disconnectedSmallId)) {
                    INetworkPlayer* pPlayer = g_NetworkManager.GetPlayerBySmallId(disconnectedSmallId);
                    if (pPlayer) {
                        // Notify session data about the leaving player
                        g_NetworkManager.UpdateAndSetGameSessionData(pPlayer);
                    }
                    AndroidNetLayer::PushFreeSmallId(disconnectedSmallId);
                    AndroidNetLayer::ClearSocketForSmallId(disconnectedSmallId);
                }
            }

            Minecraft* pMinecraft = Minecraft::GetInstance();
            if (pMinecraft && app.GetGameStarted()) {
                pMinecraft->noRender = true; // In VR mode, run_middle() ticks world/entities/network; stereoscopic rendering is handled by OpenXR RenderEyes
                bool isGamePaused = ui.IsPauseMenuDisplayed(0) || (currentScene == eUIScene_PauseMenu) || (currentScene == eUIScene_DeathMenu) || app.IsAppPaused();
                if (!isGamePaused && !isMenuOpen) {
                    // Right stick snap turning (disabled while any menu is open)
                    static bool s_snapTurnReady = true; float stickRX = rightCtrl.stickX; if (fabsf(stickRX) > 0.60f && s_snapTurnReady) { VRCameraBridge::Instance().AddBodyYaw(stickRX > 0.0f ? 30.0f : -30.0f); s_snapTurnReady = false; } else if (fabsf(stickRX) < 0.35f) { s_snapTurnReady = true; }
                    if (fabsf(stickRX) > 0.15f) {
                        float turnSpeedDegPerSec = 220.0f; // degrees/sec (fast & responsive)
                        if (false) { VRCameraBridge::Instance().AddBodyYaw(0.0f); }
                    }
                    C4JRender::Instance().SetVRBodyYaw(VRCameraBridge::Instance().GetBodyYaw());

                    if (pMinecraft->player) {
                        // HMD gaze controls player movement direction (walking ALWAYS follows your head).
                        Vector3 headFwd = VRCameraBridge::Instance().GetForward().Normalized();
                        float bodyYawDeg = VRCameraBridge::Instance().GetBodyYaw();
                        float pitchDeg = -asinf(std::max(-1.0f, std::min(1.0f, headFwd.y))) * (180.0f / 3.1415926535f);
                        float headYawDeg = -atan2f(headFwd.x, headFwd.z) * (180.0f / 3.1415926535f);
                        float totalYaw = headYawDeg + bodyYawDeg;

                        pMinecraft->player->xRot = pitchDeg;
                        pMinecraft->player->xRotO = pitchDeg;
                        pMinecraft->player->yRot = totalYaw;
                        pMinecraft->player->yRotO = totalYaw;

                        // Right controller controls block breaking/placing/entity targeting ONLY.
                        if (rightCtrl.isActive && rightCtrl.forward.LengthSq() > 0.01f) {
                            Vector3 rf = rightCtrl.forward.Normalized();
                            Vector3 handOff = rightCtrl.position - hmdPos;
                            float by = -bodyYawDeg * (3.1415926535f / 180.0f);
                            float c = cosf(by), s = sinf(by);
                            g_vrHandAimDir[0] = c * rf.x + s * rf.z;
                            g_vrHandAimDir[1] = rf.y;
                            g_vrHandAimDir[2] = -s * rf.x + c * rf.z;
                            g_vrHandAimOff[0] = c * handOff.x + s * handOff.z;
                            g_vrHandAimOff[1] = handOff.y;
                            g_vrHandAimOff[2] = -s * handOff.x + c * handOff.z;
                            g_vrHandAimActive = true;
                        } else {
                            g_vrHandAimActive = false;
                        }

                        // Safety Check: prevent void falling and repeated fall damage on world entry
                        static Level* s_lastLevel = nullptr;
                        static bool s_hasSafelySpawned = false;
                        static int s_spawnTicks = 0;
                        if (pMinecraft->level != s_lastLevel) {
                            s_lastLevel = pMinecraft->level;
                            s_hasSafelySpawned = false;
                            s_spawnTicks = 0;
                        }
                        if (isPlayerDead) {
                            s_hasSafelySpawned = false;
                        }
                        if (!s_hasSafelySpawned && pMinecraft->level) {
                            s_spawnTicks++;
                            int px = (int)std::floor(pMinecraft->player->x);
                            int pz = (int)std::floor(pMinecraft->player->z);
                            int safeY = FindSafeSpawnY(pMinecraft->level, px, pz);
                            if (safeY > 0) {
                                TeleportToGround(pMinecraft->player, (double)px + 0.5, (double)safeY + 1.62 + 0.05, (double)pz + 0.5);
                                s_hasSafelySpawned = true;
                                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SAFE SPAWN] Positioned player cleanly at (%.2f, %.2f, %.2f) safeY=%d",
                                    pMinecraft->player->x, pMinecraft->player->y, pMinecraft->player->z, safeY);
                            } else {
                                // While waiting for world chunks to generate/mesh, keep player suspended and invincible
                                pMinecraft->player->xd = 0.0;
                                pMinecraft->player->yd = 0.0;
                                pMinecraft->player->zd = 0.0;
                                pMinecraft->player->fallDistance = 0.0f;
                                pMinecraft->player->invulnerableTime = 100;
                                if (s_spawnTicks > 180 && pMinecraft->player->y < 10.0) {
                                    TeleportToGround(pMinecraft->player, (double)px + 0.5, 70.0 + 1.62 + 0.05, (double)pz + 0.5);
                                    s_hasSafelySpawned = true;
                                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SAFE SPAWN] Fallback ground level Y=70 applied");
                                }
                            }
                        }

                        // Void rescue: if player somehow falls into the void below y=-10
                        if (pMinecraft->player->y < -10.0 && pMinecraft->level) {
                            int px = (int)std::floor(pMinecraft->player->x);
                            int pz = (int)std::floor(pMinecraft->player->z);
                            int safeY = FindSafeSpawnY(pMinecraft->level, px, pz);
                            if (safeY <= 0) safeY = 70;
                            TeleportToGround(pMinecraft->player, pMinecraft->player->x, (double)safeY + 1.62 + 0.05, pMinecraft->player->z);
                            __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VOID RESCUE] Rescued falling player to Y=%d", safeY);
                        }

                        // Periodic Player Status Logging (once per second)
                        static int s_pLog = 0;
                        if (++s_pLog % 72 == 0) {
                            __android_log_print(ANDROID_LOG_INFO, "MCLegacy",
                                "[PLAYER STATUS] pos=(%.2f, %.2f, %.2f) hp=%.1f dead=%d onGround=%d fallDist=%.2f yaw=%.1f",
                                pMinecraft->player->x, pMinecraft->player->y, pMinecraft->player->z,
                                pMinecraft->player->getHealth(), (int)(!pMinecraft->player->isAlive()),
                                (int)pMinecraft->player->onGround, pMinecraft->player->fallDistance,
                                totalYaw);
                        }
                    }
                    if (pMinecraft->player && !pMinecraft->cameraTargetPlayer) {
                        pMinecraft->cameraTargetPlayer = pMinecraft->player;
                    }
                    if (pMinecraft->gameRenderer) {
                        Timer* gameTimer = pMinecraft->getTimer();
                        pMinecraft->gameRenderer->pick(gameTimer ? gameTimer->a : 1.0f);
                    }
                    pMinecraft->run_middle();
                }
                pMinecraft->noRender = false; // Restore noRender so stereoscopic RenderEyeCallback can render!

                // Update VR comfort vignette intensity based on player velocity
                UpdateVignetteIntensity(pMinecraft);
            }

            // E2. LAN multiplayer: discovery pump + join handling for the Multiplayer tab
            {
                static bool s_discoveryOn = false;
                bool lanSceneOpen = (currentScene == eUIScene_LoadOrJoinMenu ||
                                     currentScene == eUIScene_LoadCreateJoinMenu ||
                                     currentScene == eUIScene_JoinMenu);
                if (lanSceneOpen && !s_discoveryOn) { AndroidNetLayer::StartDiscovery(); s_discoveryOn = true; }
                if (!lanSceneOpen && s_discoveryOn) { AndroidNetLayer::StopDiscovery(); s_discoveryOn = false; }
                if (s_discoveryOn && (s_frameCounter % 30 == 0)) {
                    g_lanSessions.clear();
                    for (const AndroidLANSession& s : AndroidNetLayer::GetDiscoveredSessions()) {
                        VRLanSessionInfo info;
                        memset(&info, 0, sizeof(info));
                        int ci = 0;
                        for (; ci < 47 && s.hostName[ci]; ++ci) info.name[ci] = (char)(s.hostName[ci] & 0x7F);
                        info.name[ci] = 0;
                        strncpy(info.ip, s.hostIP, sizeof(info.ip) - 1);
                        info.port = s.hostPort;
                        info.players = s.playerCount;
                        info.maxPlayers = s.maxPlayers;
                        info.joinable = (s.isJoinable != 0);
                        g_lanSessions.push_back(info);
                    }
                }

                if (g_pendingLanJoin) {
                    g_pendingLanJoin = false;
                    g_lanJoinState = 1;
                    AndroidNetLayer::BeginJoinGame(g_pendingLanJoinIP, g_pendingLanJoinPort);
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[LAN] Joining %s:%d ...", g_pendingLanJoinIP, g_pendingLanJoinPort);
                }
                if (g_lanJoinState == 1) {
                    AndroidNetLayer::eJoinState jst = AndroidNetLayer::GetJoinState();
                    if (jst == AndroidNetLayer::eJoinState_Success) {
                        AndroidNetLayer::FinalizeJoin();
                        { IQNet qnetLocal; qnetLocal.ClientJoinGame(); } // non-static member, static state
                        g_NetworkManager.SetLocalGame(false);

                        // Client game start — mirrors StateChange_AnyToStarting (not-host path)
                        LoadingInputParams* joinParams = new LoadingInputParams();
                        joinParams->func = &CGameNetworkManager::RunNetworkGameThreadProc;
                        joinParams->lpParam = NULL;
                        UIFullscreenProgressCompletionData* joinCompletion = new UIFullscreenProgressCompletionData();
                        joinCompletion->bShowBackground = TRUE;
                        joinCompletion->bShowLogo = TRUE;
                        joinCompletion->bShowTips = TRUE;
                        joinCompletion->type = e_ProgressCompletion_CloseAllPlayersUIScenes;
                        joinCompletion->iPad = DEFAULT_XUI_MENU_USER;
                        joinParams->completionData = joinCompletion;
                        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[LAN] Join successful — starting client game");
                        if (!ui.NavigateToScene(0, eUIScene_FullscreenProgress, joinParams)) {
                            delete joinCompletion;
                            delete joinParams;
                            g_lanJoinState = 2;
                        } else {
                            g_lanJoinState = 0;
                        }
                    } else if (jst == AndroidNetLayer::eJoinState_Failed || jst == AndroidNetLayer::eJoinState_Rejected) {
                        __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[LAN] Join failed (state=%d reason=%d)", (int)jst, AndroidNetLayer::GetJoinRejectReason());
                        g_lanJoinState = 2;
                    }
                }
            }

            // F. Update Interactive VR UI
            // Primary click = RT/A (pickup/place stack); alt click = LT (place single / pick
            // half stack); quick move = left Y. Alt/quick only act inside container menus.
            CRIggyVRBridge::Instance().UpdateMenu(cursorX, cursorY, isClickingRaw, leftCtrl.trigger > 0.5f, leftCtrl.buttonB);

            // UI navigation is left-stick driven (console-native gamepad flow:
            // stick -> ACTION_MENU_* -> scenes -> SWF focus -> handlePress).
            // Laser pointing at the UI is intentionally NOT driving focus — it
            // fought the stick focus and mis-hit controls.

            // Consume pending navigation requests from IggyShim button clicks
            extern int g_pendingUIScene;
            extern bool g_pendingUISceneSet;
            if (g_pendingUISceneSet) {
                g_pendingUISceneSet = false;
                int rawScene = g_pendingUIScene;
                g_pendingUIScene = -1;

                if (rawScene == -2) {
                    // Respawn from death screen: revive player and close death menu
                    if (pMC && pMC->player) pMC->player->respawn();
                    app.SetAppPaused(false);
                    ui.NavigateBack(0);
                } else if (rawScene == -3) {
                    // Back to Game from pause menu
                    app.SetAppPaused(false);
                    ui.NavigateBack(0);
                } else if (rawScene == -4) {
                    // Create and launch new world with options from IggyShim Create World menu
                    LaunchVRWorld(g_pendingCreateSeed, g_pendingCreateGameMode, g_pendingCreateWorldXZ);
                } else if (rawScene == -5) {
                    // Toggle game mode (Survival ↔ Creative) via host options
                    int curGM = app.GetGameHostOption(eGameHostOption_GameType);
                    int nextGM = (curGM == 0) ? 1 : 0; // 0=Survival 1=Creative
                    app.SetGameHostOption(eGameHostOption_GameType, nextGM);
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[VR] Game mode toggled: %d -> %d", curGM, nextGM);
                    app.SetAppPaused(false);
                    ui.NavigateBack(0);
                } else if (rawScene == -6) {
                    // Play Tutorial from the Create tab
                    LaunchVRTutorial();
                } else {
                    EUIScene targetScene = (EUIScene)rawScene;
                    if (targetScene == eUIScene_JoinMenu) {
                        // JoinMenu requires a selected FriendSessionInfo - without one the ctor
                        // dereferences NULL. Route to the session browser instead.
                        ui.NavigateToScene(0, eUIScene_LoadOrJoinMenu, nullptr, eUILayer_Scene, eUIGroup_PAD);
                    } else if (targetScene == eUIScene_COUNT) {
                        // "Exit Game" - quit the app
                        appState->destroyRequested = 1;
                    } else {
                        ui.NavigateToScene(0, targetScene, nullptr, eUILayer_Scene, eUIGroup_PAD);
                    }
                }
            }

            ui.CheckMenuDisplayed();
            ui.tick();
            // In VR there is no "press Start" moment — suppress the overlay every frame.
            ui.HidePressStart();
            // HandleXuiActions already called at line ~1555 (before run_middle).
            // Calling it again here would double-process actions queued before run_middle
            // (e.g. autosave) and cause double writes. Only run_middle-generated actions
            // need processing here — those are picked up by the call at the next frame.
            if (isMenuOpen) { ui.render(); }
            
            // Keep the game HUD and tutorial popup visible as a head-locked VR layer.
            // Skip it while the in-VR keyboard is open: a quad layer always draws
            // above eye-buffer content, so leaving it up would hide the keyboard
            // (which is rendered into the eye buffer).
            GLuint uiTex = CRIggyVRBridge::Instance().GetUITexture();
            if (uiTex > 0 && isMenuOpen && !VRKeyboard::Instance().IsVisible()) {
                OpenXRContext::Instance().SubmitUITexture(uiTex);
            }

            // G. Render Stereoscopic Eyes (Left & Right Viewports)
            struct timespec renderStart, renderEnd;
            clock_gettime(CLOCK_MONOTONIC, &renderStart);

            OpenXRContext::Instance().RenderEyes(RenderEyeCallback);

            clock_gettime(CLOCK_MONOTONIC, &renderEnd);
            double frameRenderMs = (renderEnd.tv_sec - renderStart.tv_sec) * 1000.0 + (renderEnd.tv_nsec - renderStart.tv_nsec) * 1e-6;

            static double s_accumAppRenderMs = 0.0;
            static struct timespec s_lastHeartbeatTime = {0, 0};
            s_accumAppRenderMs += frameRenderMs;

            // H. Submit Frame to Meta Quest 3 Compositor
            OpenXRContext::Instance().EndFrame();

            if (s_frameCounter == 1) {
                clock_gettime(CLOCK_MONOTONIC, &s_lastHeartbeatTime);
                s_accumAppRenderMs = 0.0;
                LOG_STAGE_OK("Stage 8: First frame rendered successfully (ui.tick, ui.render, OpenXR EndFrame)");
            } else if (s_frameCounter % 360 == 0) {
                struct timespec now;
                clock_gettime(CLOCK_MONOTONIC, &now);
                double elapsedMs = (now.tv_sec - s_lastHeartbeatTime.tv_sec) * 1000.0 + (now.tv_nsec - s_lastHeartbeatTime.tv_nsec) * 1e-6;
                double fps = (elapsedMs > 0.0) ? (360.0 / (elapsedMs / 1000.0)) : 0.0;
                double avgAppRenderMs = s_accumAppRenderMs / 360.0;
                LogBootMessage(ANDROID_LOG_INFO, "[VR ENGINE HEARTBEAT] 360 frames in %.1f ms (measured %.2f FPS, app render avg: %.2f ms/frame, total frames: %u)",
                    elapsedMs, fps, avgAppRenderMs, s_frameCounter);
                s_lastHeartbeatTime = now;
                s_accumAppRenderMs = 0.0;
            }
        } else {
            usleep(3000);
        }
    }

    __android_log_print(ANDROID_LOG_INFO, LOG_TAG, "Minecraft Legacy VR Engine exited gracefully.");
}
