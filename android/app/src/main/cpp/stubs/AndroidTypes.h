// ==============================================================================
// AndroidTypes.h - Platform Type Abstractions for Android NDK (arm64-v8a)
// Meta Quest 3 Standalone VR Port of Minecraft Legacy Console Edition
// ==============================================================================

#pragma once

#ifndef CP_UTF8
#define CP_UTF8 65001
#endif

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>
#include <wchar.h>
#include <math.h>
#include <pthread.h>
#include <time.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <sys/stat.h>
#include <dirent.h>
#include <signal.h>
#include <stdlib.h>
#include <string>
#include <android/log.h>
#include <android/asset_manager.h>

#ifndef TRUE
#define TRUE 1
#endif

#ifndef FALSE
#define FALSE 0
#endif

#ifndef _countof
#define _countof(array) (sizeof(array) / sizeof((array)[0]))
#endif

#ifndef _wcsicmp
#include <wchar.h>
#include <wctype.h>
static inline int _wcsicmp(const wchar_t* left, const wchar_t* right) {
    while (*left && *right) {
        const wint_t l = towlower(*left++);
        const wint_t r = towlower(*right++);
        if (l != r) return l < r ? -1 : 1;
    }
    return *left ? 1 : (*right ? -1 : 0);
}
#endif

#ifndef NULL
#define NULL 0
#endif

#define WINAPI
#ifndef CDECL
#define CDECL
#endif
#ifndef __cdecl
#define __cdecl
#endif
#ifndef __stdcall
#define __stdcall
#endif
#ifndef AILCALLBACK
#define AILCALLBACK
#endif
#ifndef AILCALL
#define AILCALL
#endif
#ifndef _TRUNCATE
#define _TRUNCATE ((size_t)-1)
#endif

#include <stdio.h>
#include <stdarg.h>
#include <strings.h>

template <size_t size>
inline int _vsnprintf_s(char (&buffer)[size], size_t count, const char *format, va_list argptr) {
    return vsnprintf(buffer, size, format, argptr);
}

inline int _vsnprintf_s(char *buffer, size_t sizeOfBuffer, size_t count, const char *format, va_list argptr) {
    return vsnprintf(buffer, sizeOfBuffer, format, argptr);
}

template <size_t size>
inline int sprintf_s(char (&buffer)[size], const char *format, ...) {
    va_list args;
    va_start(args, format);
    int ret = vsnprintf(buffer, size, format, args);
    va_end(args);
    return ret;
}

inline int sprintf_s(char *buffer, size_t sizeOfBuffer, const char *format, ...) {
    if (!buffer || sizeOfBuffer == 0) return -1;
    va_list args;
    va_start(args, format);
    int ret = vsnprintf(buffer, sizeOfBuffer, format, args);
    va_end(args);
    return ret;
}

typedef int errno_t;

inline errno_t fopen_s(FILE **file, const char *path, const char *mode) {
    if (!file) return EINVAL;
    *file = fopen(path, mode);
    return *file ? 0 : errno;
}

inline errno_t strcpy_s(char *destination, size_t capacity, const char *source) {
    if (!destination || !source || capacity == 0) return EINVAL;
    const size_t length = strlen(source);
    if (length >= capacity) {
        destination[0] = '\0';
        return ERANGE;
    }
    memcpy(destination, source, length + 1);
    return 0;
}

inline int _stricmp(const char *left, const char *right) {
    return strcasecmp(left, right);
}

template <size_t size>
inline errno_t wcsncpy_s(wchar_t (&strDest)[size], const wchar_t *strSource, size_t count) {
    wcsncpy(strDest, strSource, count < size ? count : size - 1);
    strDest[size - 1] = L'\0';
    return 0;
}

inline errno_t wcsncpy_s(wchar_t *strDest, size_t numberOfElements, const wchar_t *strSource, size_t count) {
    if (!strDest || numberOfElements == 0) return -1;
    wcsncpy(strDest, strSource, count < numberOfElements ? count : numberOfElements - 1);
    strDest[numberOfElements - 1] = L'\0';
    return 0;
}

inline errno_t wcscpy_s(wchar_t *strDest, size_t numberOfElements, const wchar_t *strSource) {
    if (!strDest || numberOfElements == 0) return -1;
    size_t srcLen = wcslen(strSource);
    if (srcLen >= numberOfElements) return -1;
    wcscpy(strDest, strSource);
    return 0;
}

template<size_t size>
inline errno_t wcscpy_s(wchar_t (&strDest)[size], const wchar_t *strSource) {
    return wcscpy_s(strDest, size, strSource);
}

template <size_t size>
inline errno_t strncpy_s(char (&strDest)[size], const char *strSource, size_t count) {
    strncpy(strDest, strSource, count < size ? count : size - 1);
    strDest[size - 1] = '\0';
    return 0;
}

inline errno_t strncpy_s(char *strDest, size_t numberOfElements, const char *strSource, size_t count) {
    if (!strDest || numberOfElements == 0) return -1;
    strncpy(strDest, strSource, count < numberOfElements ? count : numberOfElements - 1);
    strDest[numberOfElements - 1] = '\0';
    return 0;
}

inline wchar_t* _itow(int value, wchar_t *buffer, int radix) {
    if (!buffer || radix < 2 || radix > 36) {
        if (buffer) buffer[0] = L'\0';
        return buffer;
    }
    wchar_t *p = buffer;
    wchar_t *p1 = buffer;
    bool neg = false;
    if (value < 0 && radix == 10) {
        neg = true;
        value = -value;
    }
    unsigned int uval = (unsigned int)value;
    do {
        int rem = uval % radix;
        uval /= radix;
        *p++ = (wchar_t)(rem < 10 ? (L'0' + rem) : (L'a' + (rem - 10)));
    } while (uval);
    if (neg) *p++ = L'-';
    *p-- = L'\0';
    while (p1 < p) {
        wchar_t tmp = *p;
        *p-- = *p1;
        *p1++ = tmp;
    }
    return buffer;
}

inline char* _itoa(int value, char *buffer, int radix) {
    if (!buffer || radix < 2 || radix > 36) {
        if (buffer) buffer[0] = '\0';
        return buffer;
    }
    char *p = buffer;
    char *p1 = buffer;
    bool neg = false;
    if (value < 0 && radix == 10) {
        neg = true;
        value = -value;
    }
    unsigned int uval = (unsigned int)value;
    do {
        int rem = uval % radix;
        uval /= radix;
        *p++ = (char)(rem < 10 ? ('0' + rem) : ('a' + (rem - 10)));
    } while (uval);
    if (neg) *p++ = '-';
    *p-- = '\0';
    while (p1 < p) {
        char tmp = *p;
        *p-- = *p1;
        *p1++ = tmp;
    }
    return buffer;
}

inline errno_t _itoa_s(int value, char *buffer, size_t sizeInCharacters, int radix) {
    if (!buffer || sizeInCharacters == 0) return -1;
    char temp[64];
    _itoa(value, temp, radix);
    strncpy(buffer, temp, sizeInCharacters - 1);
    buffer[sizeInCharacters - 1] = '\0';
    return 0;
}

inline errno_t _i64toa_s(int64_t value, char *buffer, size_t sizeInCharacters, int radix) {
    if (!buffer || sizeInCharacters == 0) return -1;
    if (radix == 10) snprintf(buffer, sizeInCharacters, "%lld", (long long)value);
    else if (radix == 16) snprintf(buffer, sizeInCharacters, "%llx", (long long)value);
    else if (radix == 8) snprintf(buffer, sizeInCharacters, "%llo", (long long)value);
    else snprintf(buffer, sizeInCharacters, "%lld", (long long)value);
    return 0;
}


typedef uint64_t        ULONGLONG;
typedef uintptr_t       ULONG_PTR;
typedef size_t          SIZE_T;
typedef struct _FILETIME {
    uint32_t dwLowDateTime;
    uint32_t dwHighDateTime;
} FILETIME, *PFILETIME, *LPFILETIME;

#ifndef CONST
#define CONST const
#endif

// Windows / Xbox / Sony integer primitive mappings
typedef int32_t         BOOL;
typedef BOOL*           PBOOL;
typedef uint8_t         BYTE;
typedef uint8_t*        PBYTE;
typedef void*           PVOID;
typedef void*           LPVOID;
typedef uint16_t        WORD;
typedef int16_t         SHORT;
typedef uint32_t        DWORD;
typedef DWORD*          PDWORD;
typedef DWORD*          LPDWORD;

typedef union _ULARGE_INTEGER {
    struct {
        DWORD LowPart;
        DWORD HighPart;
    };
    struct {
        DWORD LowPart;
        DWORD HighPart;
    } u;
    ULONGLONG QuadPart;
} ULARGE_INTEGER, *PULARGE_INTEGER;
typedef uint64_t        UINT64;
typedef int64_t         INT64;
typedef int64_t         LONGLONG;
typedef wchar_t*        LPWSTR;
typedef uint32_t        UINT;
typedef int32_t         INT;
typedef uint32_t        ULONG;
typedef int32_t         LONG;
typedef LONG*           PLONG;
typedef int64_t         LONG64;
typedef uint64_t        ULONG64;
typedef LONG64*         PLONG64;

#ifndef CREATE_SUSPENDED
#define CREATE_SUSPENDED 0x00000004
#endif

typedef DWORD (WINAPI *LPTHREAD_START_ROUTINE)(LPVOID lpThreadParameter);
typedef LPTHREAD_START_ROUTINE PTHREAD_START_ROUTINE;

inline LONG InterlockedCompareExchangeRelease(LONG volatile *Destination, LONG Exchange, LONG Comperand) {
    return __sync_val_compare_and_swap(Destination, Comperand, Exchange);
}

inline LONG64 InterlockedCompareExchangeRelease64(LONG64 volatile *Destination, LONG64 Exchange, LONG64 Comperand) {
    return __sync_val_compare_and_swap(Destination, Comperand, Exchange);
}
typedef float           FLOAT;
#ifndef S8_DEFINED
#define S8_DEFINED
typedef int8_t          S8;
#endif
#ifndef U8_DEFINED
#define U8_DEFINED
typedef uint8_t         U8;
#endif
#ifndef S16_DEFINED
#define S16_DEFINED
typedef int16_t         S16;
#endif
#ifndef U16_DEFINED
#define U16_DEFINED
typedef uint16_t        U16;
#endif
#ifndef S32_DEFINED
#define S32_DEFINED
typedef int32_t         S32;
#endif
#ifndef U32_DEFINED
#define U32_DEFINED
typedef uint32_t        U32;
#endif
#ifndef S64_DEFINED
#define S64_DEFINED
typedef int64_t         S64;
#endif
#ifndef U64_DEFINED
#define U64_DEFINED
typedef uint64_t        U64;
#endif
#ifndef F32_DEFINED
#define F32_DEFINED
typedef float           F32;
#endif
#ifndef F64_DEFINED
#define F64_DEFINED
typedef double          F64;
#endif
#ifndef RRBOOL_DEFINED
#define RRBOOL_DEFINED
typedef int32_t         rrbool;
typedef int32_t         RRBOOL;
#endif
typedef wchar_t         WCHAR;
typedef char            CHAR;
typedef void*           HANDLE;
typedef void*           LPVOID;
typedef void*           HMSOUNDBANK;
typedef void*           HDIGDRIVER;
typedef void*           HSTREAM;
typedef void*           HSAMPLE;
typedef const void*     LPCVOID;
typedef const char*     LPCSTR;
typedef const wchar_t*  LPCWSTR;

typedef int32_t         HRESULT;
#define S_OK            ((HRESULT)0L)
#define S_FALSE         ((HRESULT)1L)
#define E_FAIL          ((HRESULT)0x80004005L)
#define E_INVALIDARG    ((HRESULT)0x80070057L)
#define E_OUTOFMEMORY   ((HRESULT)0x8007000EL)
#define HRESULT_SUCCEEDED(hr) (((HRESULT)(hr)) >= 0)
#define FAILED(hr)      (((HRESULT)(hr)) < 0)

#define ERROR_SUCCESS                   0L
#define ERROR_FILE_NOT_FOUND            2L
#define ERROR_PATH_NOT_FOUND            3L
#define ERROR_ALREADY_EXISTS            183L
#define ERROR_CANCELLED                 1223L

typedef bool            boolean;

#ifndef GL_ALPHA_TEST
#define GL_ALPHA_TEST                   0x0BC0
#endif
#ifndef GL_MODELVIEW
#define GL_MODELVIEW                    0x1700
#endif
#ifndef GL_PROJECTION
#define GL_PROJECTION                   0x1701
#endif
#ifndef GL_TEXTURE
#define GL_TEXTURE                      0x1702
#endif
#ifndef GL_MATRIX_MODE
#define GL_MATRIX_MODE                  0x0BA0
#endif
#ifndef GL_LIGHTING
#define GL_LIGHTING                     0x0B50
#endif
#ifndef GL_CLAMP
#define GL_CLAMP                        0x812F
#endif

inline DWORD GetTickCount() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (DWORD)(ts.tv_sec * 1000 + ts.tv_nsec / 1000000);
}

inline uint64_t GetTickCount64() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)(ts.tv_sec * 1000ULL + ts.tv_nsec / 1000000ULL);
}

inline void Sleep(DWORD dwMilliseconds) {
    usleep(dwMilliseconds * 1000);
}

extern AAssetManager* g_AssetManager;

inline void InitAppLogFile() {
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr", 0777);
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files", 0777);
    mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files/logs", 0777);
    FILE* f = fopen("/sdcard/Android/data/com.minecraft.legacy.vr/files/logs/app_latest.log", "w");
    if (f) {
        fprintf(f, "=== Minecraft Legacy VR Run Log Started ===\n");
        fflush(f);
        fclose(f);
    }
}

inline void WriteLogToFile(const char* tag, const char* str) {
    static FILE* s_appLogFile = nullptr;
    if (!s_appLogFile) {
        mkdir("/sdcard/Android/data/com.minecraft.legacy.vr", 0777);
        mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files", 0777);
        mkdir("/sdcard/Android/data/com.minecraft.legacy.vr/files/logs", 0777);
        s_appLogFile = fopen("/sdcard/Android/data/com.minecraft.legacy.vr/files/logs/app_latest.log", "a");
    }
    if (s_appLogFile && str) {
        time_t now = time(nullptr);
        char timeStr[64];
        strftime(timeStr, sizeof(timeStr), "%H:%M:%S", localtime(&now));
        fprintf(s_appLogFile, "[%s][%s] %s\n", timeStr, tag ? tag : "MCLegacy", str);
        fflush(s_appLogFile);
    }
}

inline void OutputDebugStringA(const char* lpOutputString) {
    if (lpOutputString) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "%s", lpOutputString);
        fprintf(stderr, "[4J] %s\n", lpOutputString);
        fflush(stderr);
        WriteLogToFile("4J", lpOutputString);
    }
}
inline void OutputDebugStringW(const wchar_t* lpOutputString) {
    if (lpOutputString) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "%ls", lpOutputString);
        fwprintf(stderr, L"[4J] %ls\n", lpOutputString);
        fflush(stderr);
        char narrowBuf[1024];
        snprintf(narrowBuf, sizeof(narrowBuf), "%ls", lpOutputString);
        WriteLogToFile("4J", narrowBuf);
    }
}
#ifdef UNICODE
#define OutputDebugString OutputDebugStringW
#else
#define OutputDebugString OutputDebugStringA
#endif

#define __debugbreak() __android_log_print(ANDROID_LOG_WARN, "MCLegacy", "[DEBUGBREAK] __debugbreak() at %s:%d", __FILE__, __LINE__)
#define ZeroMemory(p, s) memset((p), 0, (s))
#ifndef AUTO_VAR
#define AUTO_VAR(_var, _val) auto _var = (_val)
#endif
#ifndef MAKE_FOURCC
#define MAKE_FOURCC(a, b, c, d) ((uint32_t)(uint8_t)(a) | ((uint32_t)(uint8_t)(b) << 8) | ((uint32_t)(uint8_t)(c) << 16) | ((uint32_t)(uint8_t)(d) << 24))
#endif

typedef void            VOID;
typedef void*           XMEMCOMPRESSION_CONTEXT;
typedef void*           XMEMDECOMPRESSION_CONTEXT;
typedef pthread_mutex_t CRITICAL_SECTION;

inline void InitializeCriticalSection(CRITICAL_SECTION* cs) {
    if (!cs) return;
    pthread_mutexattr_t attr;
    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(cs, &attr);
    pthread_mutexattr_destroy(&attr);
}
inline void DeleteCriticalSection(CRITICAL_SECTION* cs) {
    if (cs) pthread_mutex_destroy(cs);
}
inline BOOL InitializeCriticalSectionAndSpinCount(CRITICAL_SECTION* cs, DWORD dwSpinCount) {
    InitializeCriticalSection(cs);
    return TRUE;
}
inline void EnterCriticalSection(CRITICAL_SECTION* cs) {
    if (!cs) return;
    if (cs->__private[0] == 0) {
        InitializeCriticalSection(cs);
    }
    pthread_mutex_lock(cs);
}
inline void LeaveCriticalSection(CRITICAL_SECTION* cs) {
    if (!cs) return;
    pthread_mutex_unlock(cs);
}
inline BOOL TryEnterCriticalSection(CRITICAL_SECTION* cs) {
    if (!cs) return FALSE;
    if (cs->__private[0] == 0) {
        InitializeCriticalSection(cs);
    }
    return pthread_mutex_trylock(cs) == 0;
}

#define TLS_OUT_OF_INDEXES ((DWORD)0xFFFFFFFF)
inline DWORD TlsAlloc() {
    pthread_key_t key;
    if (pthread_key_create(&key, NULL) == 0) {
        return (DWORD)key;
    }
    return TLS_OUT_OF_INDEXES;
}
inline BOOL TlsFree(DWORD dwTlsIndex) {
    return pthread_key_delete((pthread_key_t)dwTlsIndex) == 0;
}
inline LPVOID TlsGetValue(DWORD dwTlsIndex) {
    return pthread_getspecific((pthread_key_t)dwTlsIndex);
}
inline BOOL TlsSetValue(DWORD dwTlsIndex, LPVOID lpTlsValue) {
    return pthread_setspecific((pthread_key_t)dwTlsIndex, lpTlsValue) == 0;
}

typedef struct D3DXIMAGE_INFO {
    UINT Width;
    UINT Height;
    UINT Depth;
    UINT MipLevels;
    UINT Format;
    UINT ResourceType;
    UINT ImageFileFormat;
} D3DXIMAGE_INFO, *LPD3DXIMAGE_INFO;

#ifndef GL_MODELVIEW_MATRIX
#define GL_MODELVIEW_MATRIX 0x0BA6
#endif
#ifndef GL_PROJECTION_MATRIX
#define GL_PROJECTION_MATRIX 0x0BA7
#endif

#ifndef INFINITE
#define INFINITE 0xFFFFFFFF
#endif
#ifndef WAIT_TIMEOUT
#define WAIT_TIMEOUT 258L
#endif
#ifndef WAIT_OBJECT_0
#define WAIT_OBJECT_0 0L
#endif
#ifndef WAIT_FAILED
#define WAIT_FAILED ((DWORD)0xFFFFFFFF)
#endif

#ifndef PAGE_READWRITE
#define PAGE_READWRITE 0x04
#endif
#ifndef PAGE_NOACCESS
#define PAGE_NOACCESS 0x01
#endif
#ifndef PAGE_READONLY
#define PAGE_READONLY 0x02
#endif

#ifndef MEM_COMMIT
#define MEM_COMMIT 0x00001000
#endif
#ifndef MEM_RESERVE
#define MEM_RESERVE 0x00002000
#endif
#ifndef MEM_DECOMMIT
#define MEM_DECOMMIT 0x00004000
#endif
#ifndef MEM_RELEASE
#define MEM_RELEASE 0x00008000
#endif
#ifndef MEM_LARGE_PAGES
#define MEM_LARGE_PAGES 0x20000000
#endif

#ifndef MAXULONG_PTR
#define MAXULONG_PTR ((ULONG_PTR)~((ULONG_PTR)0))
#endif

#ifndef OPEN_ALWAYS
#define OPEN_ALWAYS 4
#endif
#ifndef FILE_FLAG_RANDOM_ACCESS
#define FILE_FLAG_RANDOM_ACCESS 0x10000000
#endif

typedef struct _MEMORYSTATUS {
    DWORD dwLength;
    DWORD dwMemoryLoad;
    SIZE_T dwTotalPhys;
    SIZE_T dwAvailPhys;
    SIZE_T dwTotalPageFile;
    SIZE_T dwAvailPageFile;
    SIZE_T dwTotalVirtual;
    SIZE_T dwAvailVirtual;
} MEMORYSTATUS, *LPMEMORYSTATUS;

inline void GlobalMemoryStatus(LPMEMORYSTATUS lpBuffer) {
    if (lpBuffer) {
        memset(lpBuffer, 0, sizeof(MEMORYSTATUS));
        lpBuffer->dwLength = sizeof(MEMORYSTATUS);
        lpBuffer->dwTotalPhys = 6ULL * 1024 * 1024 * 1024;
        lpBuffer->dwAvailPhys = 4ULL * 1024 * 1024 * 1024;
        lpBuffer->dwTotalVirtual = 8ULL * 1024 * 1024 * 1024;
        lpBuffer->dwAvailVirtual = 6ULL * 1024 * 1024 * 1024;
    }
}

inline LPVOID VirtualAlloc(LPVOID lpAddress, SIZE_T dwSize, DWORD flAllocationType, DWORD flProtect) {
    if (lpAddress != NULL) {
        return lpAddress;
    }
    return calloc(1, dwSize);
}

inline BOOL VirtualFree(LPVOID lpAddress, SIZE_T dwSize, DWORD dwFreeType) {
    if (dwFreeType & MEM_RELEASE) {
        if (lpAddress) free(lpAddress);
    }
    return TRUE;
}

inline BOOL WriteFile(HANDLE hFile, LPCVOID lpBuffer, DWORD nNumberOfBytesToWrite, LPDWORD lpNumberOfBytesWritten, void* lpOverlapped) {
    if (!hFile || hFile == (HANDLE)-1) return FALSE;
    int fd = (int)(intptr_t)hFile;
    ssize_t bytesWritten = write(fd, lpBuffer, nNumberOfBytesToWrite);
    if (bytesWritten >= 0) {
        if (lpNumberOfBytesWritten) *lpNumberOfBytesWritten = (DWORD)bytesWritten;
        return TRUE;
    }
    return FALSE;
}

#ifndef swscanf_s
#define swscanf_s swscanf
#endif



typedef union _LARGE_INTEGER {
    struct {
        DWORD LowPart;
        LONG  HighPart;
    };
    int64_t QuadPart;
} LARGE_INTEGER;

inline BOOL QueryPerformanceFrequency(LARGE_INTEGER *lpFrequency) {
    if (lpFrequency) {
        lpFrequency->QuadPart = 1000000000LL;
    }
    return TRUE;
}

inline BOOL QueryPerformanceCounter(LARGE_INTEGER *lpPerformanceCount) {
    if (lpPerformanceCount) {
        struct timespec ts;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        lpPerformanceCount->QuadPart = (int64_t)ts.tv_sec * 1000000000LL + ts.tv_nsec;
    }
    return TRUE;
}

typedef int8_t          __int8;
typedef uint8_t         __uint8;
typedef int16_t         __int16;
typedef uint16_t        __uint16;
typedef int32_t         __int32;
typedef uint32_t        __uint32;
typedef int64_t         __int64;
typedef uint64_t        __uint64;
typedef uint8_t         byte;
typedef uint64_t        XUID;
typedef uint64_t        PlayerUID;
typedef PlayerUID*      PPlayerUID;
typedef uint64_t        SessionID;
typedef uint64_t        GameSessionUID;

// Stubbed graphics handles for legacy direct D3D/Sony interfaces
struct ID3D11Device {};
struct ID3D11DeviceContext {};
struct IDXGISwapChain {};
struct D3D11_RECT { LONG left, top, right, bottom; };
struct D3D11_VIEWPORT { FLOAT TopLeftX, TopLeftY, Width, Height, MinDepth, MaxDepth; };

// Sony LibGCM & LibGXM Stubs
typedef uint32_t SceGxmContext;
typedef uint32_t SceGxmRenderTarget;
typedef uint32_t CellGcmContextData;

#define MAX_PATH 260

#define GENERIC_READ (0x80000000L)
#define GENERIC_WRITE (0x40000000L)
#define OPEN_EXISTING 3
#define CREATE_ALWAYS 2
#define FILE_FLAG_SEQUENTIAL_SCAN 0x08000000
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)
#define ERROR_IO_PENDING 997L
#define STILL_ACTIVE 259L
#define FILE_ATTRIBUTE_NORMAL 0x00000080
inline DWORD GetLastError() { return 0; }

#define FILE_BEGIN 0
#define FILE_CURRENT 1
#define FILE_END 2
#define INVALID_SET_FILE_POINTER ((DWORD)-1)

typedef void* HMODULE;
inline HMODULE GetModuleHandleA(const char* lpModuleName) { return nullptr; }
#define GetModuleHandle GetModuleHandleA

inline DWORD SetFilePointer(HANDLE hFile, LONG lDistanceToMove, PLONG lpDistanceToMoveHigh, DWORD dwMoveMethod) {
    if (hFile == INVALID_HANDLE_VALUE) return INVALID_SET_FILE_POINTER;
    int fd = (int)(intptr_t)hFile;
    int whence = SEEK_SET;
    if (dwMoveMethod == FILE_CURRENT) whence = SEEK_CUR;
    else if (dwMoveMethod == FILE_END) whence = SEEK_END;
    off_t res = lseek(fd, lDistanceToMove, whence);
    if (res == (off_t)-1) return INVALID_SET_FILE_POINTER;
    if (lpDistanceToMoveHigh) *lpDistanceToMoveHigh = 0;
    return (DWORD)res;
}

typedef struct _SYSTEMTIME {
    WORD wYear;
    WORD wMonth;
    WORD wDayOfWeek;
    WORD wDay;
    WORD wHour;
    WORD wMinute;
    WORD wSecond;
    WORD wMilliseconds;
} SYSTEMTIME, *PSYSTEMTIME, *LPSYSTEMTIME;

inline void GetLocalTime(SYSTEMTIME *lpSystemTime) {
    time_t rawtime;
    struct tm * timeinfo;
    time(&rawtime);
    timeinfo = localtime(&rawtime);
    if (lpSystemTime && timeinfo) {
        lpSystemTime->wYear = timeinfo->tm_year + 1900;
        lpSystemTime->wMonth = timeinfo->tm_mon + 1;
        lpSystemTime->wDayOfWeek = timeinfo->tm_wday;
        lpSystemTime->wDay = timeinfo->tm_mday;
        lpSystemTime->wHour = timeinfo->tm_hour;
        lpSystemTime->wMinute = timeinfo->tm_min;
        lpSystemTime->wSecond = timeinfo->tm_sec;
        lpSystemTime->wMilliseconds = 0;
    }
}

inline void GetSystemTime(SYSTEMTIME *lpSystemTime) {
    GetLocalTime(lpSystemTime);
}

inline BOOL FileTimeToSystemTime(const FILETIME *lpFileTime, LPSYSTEMTIME lpSystemTime) {
    if (!lpFileTime || !lpSystemTime) return FALSE;
    ULARGE_INTEGER ull;
    ull.LowPart = lpFileTime->dwLowDateTime;
    ull.HighPart = lpFileTime->dwHighDateTime;
    time_t t = 0;
    if (ull.QuadPart >= 116444736000000000ULL) {
        t = (time_t)((ull.QuadPart - 116444736000000000ULL) / 10000000ULL);
    }
    struct tm tm_val;
    gmtime_r(&t, &tm_val);
    lpSystemTime->wYear = (WORD)(tm_val.tm_year + 1900);
    lpSystemTime->wMonth = (WORD)(tm_val.tm_mon + 1);
    lpSystemTime->wDayOfWeek = (WORD)tm_val.tm_wday;
    lpSystemTime->wDay = (WORD)tm_val.tm_mday;
    lpSystemTime->wHour = (WORD)tm_val.tm_hour;
    lpSystemTime->wMinute = (WORD)tm_val.tm_min;
    lpSystemTime->wSecond = (WORD)tm_val.tm_sec;
    lpSystemTime->wMilliseconds = 0;
    return TRUE;
}

inline BOOL SystemTimeToFileTime(const SYSTEMTIME *lpSystemTime, LPFILETIME lpFileTime) {
    if (!lpSystemTime || !lpFileTime) return FALSE;
    struct tm tm_val;
    memset(&tm_val, 0, sizeof(tm_val));
    tm_val.tm_year = lpSystemTime->wYear - 1900;
    tm_val.tm_mon  = lpSystemTime->wMonth - 1;
    tm_val.tm_mday = lpSystemTime->wDay;
    tm_val.tm_hour = lpSystemTime->wHour;
    tm_val.tm_min  = lpSystemTime->wMinute;
    tm_val.tm_sec  = lpSystemTime->wSecond;
    time_t t = timegm(&tm_val);
    if (t == (time_t)-1) t = 0;
    uint64_t ull = ((uint64_t)t * 10000000ULL) + 116444736000000000ULL + ((uint64_t)lpSystemTime->wMilliseconds * 10000ULL);
    lpFileTime->dwLowDateTime = (DWORD)(ull & 0xFFFFFFFF);
    lpFileTime->dwHighDateTime = (DWORD)(ull >> 32);
    return TRUE;
}

#ifndef FILE_ATTRIBUTE_DIRECTORY
#define FILE_ATTRIBUTE_DIRECTORY 0x00000010
#endif
#ifndef FILE_ATTRIBUTE_NORMAL
#define FILE_ATTRIBUTE_NORMAL 0x00000080
#endif
#ifndef INVALID_FILE_ATTRIBUTES
#define INVALID_FILE_ATTRIBUTES ((DWORD)-1)
#endif

typedef struct _WIN32_FIND_DATAA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
    DWORD dwReserved0;
    DWORD dwReserved1;
    CHAR cFileName[ MAX_PATH ];
    CHAR cAlternateFileName[ 14 ];
} WIN32_FIND_DATAA, *PWIN32_FIND_DATAA, *LPWIN32_FIND_DATAA;
typedef WIN32_FIND_DATAA WIN32_FIND_DATA;
typedef PWIN32_FIND_DATAA PWIN32_FIND_DATA;
typedef LPWIN32_FIND_DATAA LPWIN32_FIND_DATA;

typedef struct _WIN32_FILE_ATTRIBUTE_DATA {
    DWORD dwFileAttributes;
    FILETIME ftCreationTime;
    FILETIME ftLastAccessTime;
    FILETIME ftLastWriteTime;
    DWORD nFileSizeHigh;
    DWORD nFileSizeLow;
} WIN32_FILE_ATTRIBUTE_DATA, *LPWIN32_FILE_ATTRIBUTE_DATA;

typedef enum _GET_FILEEX_INFO_LEVELS {
    GetFileExInfoStandard,
    GetFileExMaxInfoLevel
} GET_FILEEX_INFO_LEVELS;

inline BOOL DeleteFileA(LPCSTR lpFileName) {
    if (!lpFileName) return FALSE;
    return (unlink(lpFileName) == 0) ? TRUE : FALSE;
}
#define DeleteFile DeleteFileA

inline BOOL CreateDirectoryA(LPCSTR lpPathName, void* lpSecurityAttributes) {
    if (!lpPathName) return FALSE;
    return (mkdir(lpPathName, 0777) == 0) ? TRUE : FALSE;
}
#define CreateDirectory CreateDirectoryA

inline BOOL MoveFileA(LPCSTR lpExistingFileName, LPCSTR lpNewFileName) {
    if (!lpExistingFileName || !lpNewFileName) return FALSE;
    return (rename(lpExistingFileName, lpNewFileName) == 0) ? TRUE : FALSE;
}
#define MoveFile MoveFileA

inline DWORD GetFileAttributesA(LPCSTR lpFileName) {
    if (!lpFileName) return INVALID_FILE_ATTRIBUTES;
    struct stat st;
    if (stat(lpFileName, &st) != 0) {
        return INVALID_FILE_ATTRIBUTES;
    }
    DWORD attrs = 0;
    if (S_ISDIR(st.st_mode)) {
        attrs |= FILE_ATTRIBUTE_DIRECTORY;
    } else {
        attrs |= FILE_ATTRIBUTE_NORMAL;
    }
    return attrs;
}
#define GetFileAttributes GetFileAttributesA

inline BOOL GetFileAttributesExA(LPCSTR lpFileName, GET_FILEEX_INFO_LEVELS fInfoLevelId, LPVOID lpFileInformation) {
    if (!lpFileName || !lpFileInformation) return FALSE;
    if (fInfoLevelId != GetFileExInfoStandard) return FALSE;
    struct stat st;
    if (stat(lpFileName, &st) != 0) {
        return FALSE;
    }
    WIN32_FILE_ATTRIBUTE_DATA* pData = (WIN32_FILE_ATTRIBUTE_DATA*)lpFileInformation;
    pData->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
    pData->nFileSizeLow = (DWORD)st.st_size;
    pData->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
    ULARGE_INTEGER ull;
    ull.QuadPart = (uint64_t)st.st_mtime * 10000000ULL + 116444736000000000ULL;
    pData->ftLastWriteTime.dwLowDateTime = ull.LowPart;
    pData->ftLastWriteTime.dwHighDateTime = ull.HighPart;
    pData->ftCreationTime = pData->ftLastWriteTime;
    pData->ftLastAccessTime = pData->ftLastWriteTime;
    return TRUE;
}
#define GetFileAttributesEx GetFileAttributesExA

struct PosixFindData {
    DIR* dir;
    std::string dirPath;
    std::string pattern;
};

inline HANDLE FindFirstFileA(LPCSTR lpFileName, LPWIN32_FIND_DATA lpFindFileData) {
    if (!lpFileName || !lpFindFileData) return INVALID_HANDLE_VALUE;
    std::string path(lpFileName);
    std::string dirPath = ".";
    std::string pattern = "*";
    size_t lastSlash = path.find_last_of("/\\");
    if (lastSlash != std::string::npos) {
        dirPath = path.substr(0, lastSlash);
        pattern = path.substr(lastSlash + 1);
    } else {
        pattern = path;
    }
    if (pattern.empty()) pattern = "*";

    DIR* d = opendir(dirPath.empty() ? "." : dirPath.c_str());
    if (!d) return INVALID_HANDLE_VALUE;

    PosixFindData* pfd = new PosixFindData();
    pfd->dir = d;
    pfd->dirPath = dirPath;
    pfd->pattern = pattern;

    struct dirent* entry = nullptr;
    while ((entry = readdir(d)) != nullptr) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        strncpy(lpFindFileData->cFileName, entry->d_name, MAX_PATH - 1);
        lpFindFileData->cFileName[MAX_PATH - 1] = '\0';
        std::string fullPath = dirPath + "/" + entry->d_name;
        struct stat st;
        if (stat(fullPath.c_str(), &st) == 0) {
            lpFindFileData->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            lpFindFileData->nFileSizeLow = (DWORD)st.st_size;
            lpFindFileData->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
        } else {
            lpFindFileData->dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
            lpFindFileData->nFileSizeLow = 0;
            lpFindFileData->nFileSizeHigh = 0;
        }
        return (HANDLE)pfd;
    }

    closedir(d);
    delete pfd;
    return INVALID_HANDLE_VALUE;
}
#define FindFirstFile FindFirstFileA

inline BOOL FindNextFileA(HANDLE hFindFile, LPWIN32_FIND_DATA lpFindFileData) {
    if (!hFindFile || hFindFile == INVALID_HANDLE_VALUE || !lpFindFileData) return FALSE;
    PosixFindData* pfd = (PosixFindData*)hFindFile;
    struct dirent* entry = nullptr;
    while ((entry = readdir(pfd->dir)) != nullptr) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) continue;
        strncpy(lpFindFileData->cFileName, entry->d_name, MAX_PATH - 1);
        lpFindFileData->cFileName[MAX_PATH - 1] = '\0';
        std::string fullPath = pfd->dirPath + "/" + entry->d_name;
        struct stat st;
        if (stat(fullPath.c_str(), &st) == 0) {
            lpFindFileData->dwFileAttributes = S_ISDIR(st.st_mode) ? FILE_ATTRIBUTE_DIRECTORY : FILE_ATTRIBUTE_NORMAL;
            lpFindFileData->nFileSizeLow = (DWORD)st.st_size;
            lpFindFileData->nFileSizeHigh = (DWORD)((uint64_t)st.st_size >> 32);
        } else {
            lpFindFileData->dwFileAttributes = FILE_ATTRIBUTE_NORMAL;
            lpFindFileData->nFileSizeLow = 0;
            lpFindFileData->nFileSizeHigh = 0;
        }
        return TRUE;
    }
    return FALSE;
}
#define FindNextFile FindNextFileA

inline BOOL FindClose(HANDLE hFindFile) {
    if (!hFindFile || hFindFile == INVALID_HANDLE_VALUE) return FALSE;
    PosixFindData* pfd = (PosixFindData*)hFindFile;
    if (pfd->dir) closedir(pfd->dir);
    delete pfd;
    return TRUE;
}

inline HANDLE CreateFileA(const char* lpFileName, DWORD dwDesiredAccess, DWORD dwShareMode, void* lpSec, DWORD dwCreationDisposition, DWORD dwFlagsAndAttributes, HANDLE hTemplate) {
    int flags = 0;
    if ((dwDesiredAccess & GENERIC_READ) && (dwDesiredAccess & GENERIC_WRITE)) flags = O_RDWR;
    else if (dwDesiredAccess & GENERIC_WRITE) flags = O_WRONLY;
    else flags = O_RDONLY;
    if (dwCreationDisposition == CREATE_ALWAYS) flags |= O_CREAT | O_TRUNC;
    int fd = open(lpFileName, flags, 0666);
    if (fd < 0) return INVALID_HANDLE_VALUE;
    return (HANDLE)(intptr_t)fd;
}
#define CreateFile CreateFileA

inline BOOL ReadFile(HANDLE hFile, LPVOID lpBuffer, DWORD nNumberOfBytesToRead, LPDWORD lpNumberOfBytesRead, void* lpOverlapped) {
    if (hFile == INVALID_HANDLE_VALUE || !lpBuffer) return FALSE;
    int fd = (int)(intptr_t)hFile;
    ssize_t bytes = read(fd, lpBuffer, nNumberOfBytesToRead);
    if (bytes < 0) return FALSE;
    if (lpNumberOfBytesRead) *lpNumberOfBytesRead = (DWORD)bytes;
    return TRUE;
}

enum Win32HandleType {
    HANDLE_TYPE_EVENT = 0x45564E54,
    HANDLE_TYPE_THREAD = 0x54485244
};

struct Win32Header {
    uint32_t magic;
};

struct Win32Event {
    uint32_t magic;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
    bool manualReset;
    bool state;
};

struct Win32Thread {
    uint32_t magic;
    pthread_t thread;
    LPTHREAD_START_ROUTINE startRoutine;
    void* param;
    DWORD threadId;
    DWORD exitCode;
    bool suspended;
    bool finished;
    pthread_mutex_t mutex;
    pthread_cond_t cond;
};

// ---------------------------------------------------------------------------
// Per-thread crash-diagnostics setup.
//
// sigaltstack() state is per-thread, and CrashDiag::Install() only ever runs on
// the main thread. Without this, a stack overflow on one of the game's worker
// threads ("(4J) Server", "(4J) LevelRender", the CGameNetworkManager worker,
// ...) would fault while trying to push the signal frame onto the very stack
// that overflowed, and we would get no report at all.
//
// The buffer is intentionally leaked: it must stay mapped for the whole life of
// the thread, including during teardown, which is exactly when a late fault is
// most likely. 64 KiB per thread is cheap next to the 1 MiB stacks allocated
// below, and thread counts here are in the tens, not thousands.
// ---------------------------------------------------------------------------
inline void MCLegacy_InstallThreadAltStack() {
    static const size_t kAltStackSize = 64 * 1024;
    unsigned char* buf = (unsigned char*)malloc(kAltStackSize);
    if (!buf) return;

    stack_t ss;
    memset(&ss, 0, sizeof(ss));
    ss.ss_sp    = buf;
    ss.ss_size  = kAltStackSize;
    ss.ss_flags = 0;
    if (sigaltstack(&ss, nullptr) != 0) {
        free(buf);
    }
}

// Linux caps the comm field at 16 bytes including the NUL (TASK_COMM_LEN), so
// long 4J names like "(4J) LevelRender" have to be truncated to fit. Keeping
// the tail rather than the head is not useful here - the "(4J) " prefix is
// constant - so truncate from the end and preserve the leading characters.
inline void MCLegacy_SetThreadName(HANDLE hThread, const char* name) {
    if (!hThread || !name) return;
    Win32Thread* t = (Win32Thread*)hThread;
    char buf[16];
    memset(buf, 0, sizeof(buf));
    strncpy(buf, name, sizeof(buf) - 1);
    // Android's bionic provides the two-argument BSD form, which can name a
    // thread other than the caller. This is what makes the crash handler's
    // thread='...' field and debuggerd tombstones actually identifiable.
    pthread_setname_np(t->thread, buf);
}

inline void* Win32ThreadTrampoline(void* arg) {
    Win32Thread* t = (Win32Thread*)arg;

    // Must happen before any game code runs on this thread, so that a fault
    // anywhere in startRoutine is still reportable.
    MCLegacy_InstallThreadAltStack();

    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[Win32Thread] Trampoline started for %p (suspended=%d)", t, t->suspended);
    pthread_mutex_lock(&t->mutex);
    while (t->suspended) {
        pthread_cond_wait(&t->cond, &t->mutex);
    }
    pthread_mutex_unlock(&t->mutex);

    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[Win32Thread] Trampoline calling startRoutine %p for thread %p", t->startRoutine, t);
    DWORD res = t->startRoutine(t->param);
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[Win32Thread] Trampoline startRoutine returned %u for thread %p", res, t);

    pthread_mutex_lock(&t->mutex);
    t->exitCode = res;
    t->finished = true;
    pthread_cond_broadcast(&t->cond);
    pthread_mutex_unlock(&t->mutex);
    return nullptr;
}

inline HANDLE CreateThread(void* lpThreadAttributes, SIZE_T dwStackSize, LPTHREAD_START_ROUTINE lpStartAddress, LPVOID lpParameter, DWORD dwCreationFlags, LPDWORD lpThreadId) {
    Win32Thread* t = new Win32Thread();
    t->magic = HANDLE_TYPE_THREAD;
    t->startRoutine = lpStartAddress;
    t->param = lpParameter;
    t->exitCode = STILL_ACTIVE;
    t->finished = false;
    t->suspended = ((dwCreationFlags & CREATE_SUSPENDED) != 0);
    pthread_mutex_init(&t->mutex, nullptr);
    pthread_cond_init(&t->cond, nullptr);

    pthread_attr_t attr;
    pthread_attr_init(&attr);
    size_t stack = dwStackSize;
    if (stack < 1024 * 1024) {
        stack = 1024 * 1024; // Ensure at least 1MB stack for ARM64 recursion
    }
    pthread_attr_setstacksize(&attr, stack);
    int rc = pthread_create(&t->thread, &attr, Win32ThreadTrampoline, t);
    if (rc != 0) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "CreateThread failed: error %d (%s)", rc, strerror(rc));
    }
    pthread_attr_destroy(&attr);

    t->threadId = (DWORD)(uintptr_t)t->thread;
    if (lpThreadId) *lpThreadId = t->threadId;
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[Win32Thread] CreateThread handle %p (id=%u, suspended=%d, stack=%zu)", t, t->threadId, t->suspended, stack);
    return (HANDLE)t;
}

inline DWORD ResumeThread(HANDLE hThread) {
    if (!hThread) return 0;
    Win32Thread* t = (Win32Thread*)hThread;
    pthread_mutex_lock(&t->mutex);
    DWORD prev = t->suspended ? 1 : 0;
    t->suspended = false;
    pthread_cond_signal(&t->cond);
    pthread_mutex_unlock(&t->mutex);
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[Win32Thread] ResumeThread handle %p (prev=%u)", t, prev);
    return prev;
}

inline BOOL SetThreadPriority(HANDLE hThread, int nPriority) {
    return TRUE;
}

inline DWORD GetCurrentThreadId() {
    return (DWORD)(uintptr_t)pthread_self();
}

inline HANDLE GetCurrentThread() {
    return (HANDLE)(uintptr_t)pthread_self();
}

inline BOOL GetExitCodeThread(HANDLE hThread, LPDWORD lpExitCode) {
    if (!hThread) return FALSE;
    Win32Thread* t = (Win32Thread*)hThread;
    if (lpExitCode) {
        pthread_mutex_lock(&t->mutex);
        if (!t->finished) {
            *lpExitCode = STILL_ACTIVE;
        } else {
            *lpExitCode = t->exitCode;
        }
        pthread_mutex_unlock(&t->mutex);
    }
    return TRUE;
}

inline HANDLE CreateEvent(void* lpEventAttributes, BOOL bManualReset, BOOL bInitialState, LPCSTR lpName) {
    Win32Event* ev = new Win32Event();
    ev->magic = HANDLE_TYPE_EVENT;
    pthread_mutex_init(&ev->mutex, nullptr);
    pthread_cond_init(&ev->cond, nullptr);
    ev->manualReset = (bManualReset != FALSE);
    ev->state = (bInitialState != FALSE);
    return (HANDLE)ev;
}

inline BOOL SetEvent(HANDLE hEvent) {
    if (!hEvent) return FALSE;
    Win32Event* ev = (Win32Event*)hEvent;
    pthread_mutex_lock(&ev->mutex);
    ev->state = true;
    if (ev->manualReset) {
        pthread_cond_broadcast(&ev->cond);
    } else {
        pthread_cond_signal(&ev->cond);
    }
    pthread_mutex_unlock(&ev->mutex);
    return TRUE;
}

inline BOOL ResetEvent(HANDLE hEvent) {
    if (!hEvent) return FALSE;
    Win32Event* ev = (Win32Event*)hEvent;
    pthread_mutex_lock(&ev->mutex);
    ev->state = false;
    pthread_mutex_unlock(&ev->mutex);
    return TRUE;
}

inline DWORD WaitForSingleObject(HANDLE hHandle, DWORD dwMilliseconds) {
    if (!hHandle) return WAIT_FAILED;
    Win32Header* hdr = (Win32Header*)hHandle;
    
    struct timespec ts;
    bool hasTimeout = (dwMilliseconds != INFINITE);
    if (hasTimeout) {
        clock_gettime(CLOCK_REALTIME, &ts);
        ts.tv_sec += dwMilliseconds / 1000;
        ts.tv_nsec += (dwMilliseconds % 1000) * 1000000;
        if (ts.tv_nsec >= 1000000000) {
            ts.tv_sec++;
            ts.tv_nsec -= 1000000000;
        }
    }

    if (hdr->magic == HANDLE_TYPE_EVENT) {
        Win32Event* ev = (Win32Event*)hHandle;
        pthread_mutex_lock(&ev->mutex);
        while (!ev->state) {
            if (!hasTimeout) {
                pthread_cond_wait(&ev->cond, &ev->mutex);
            } else {
                int rc = pthread_cond_timedwait(&ev->cond, &ev->mutex, &ts);
                if (rc == ETIMEDOUT && !ev->state) {
                    pthread_mutex_unlock(&ev->mutex);
                    return WAIT_TIMEOUT;
                }
            }
        }
        if (!ev->manualReset) {
            ev->state = false;
        }
        pthread_mutex_unlock(&ev->mutex);
        return WAIT_OBJECT_0;
    }
    else if (hdr->magic == HANDLE_TYPE_THREAD) {
        Win32Thread* t = (Win32Thread*)hHandle;
        pthread_mutex_lock(&t->mutex);
        while (!t->finished) {
            if (!hasTimeout) {
                pthread_cond_wait(&t->cond, &t->mutex);
            } else {
                int rc = pthread_cond_timedwait(&t->cond, &t->mutex, &ts);
                if (rc == ETIMEDOUT && !t->finished) {
                    pthread_mutex_unlock(&t->mutex);
                    return WAIT_TIMEOUT;
                }
            }
        }
        pthread_mutex_unlock(&t->mutex);
        return WAIT_OBJECT_0;
    }
    return WAIT_OBJECT_0;
}

inline bool PeekEventState(HANDLE h) {
    if (!h) return false;
    Win32Header* hdr = (Win32Header*)h;
    if (hdr->magic == HANDLE_TYPE_EVENT) {
        Win32Event* ev = (Win32Event*)h;
        pthread_mutex_lock(&ev->mutex);
        bool s = ev->state;
        pthread_mutex_unlock(&ev->mutex);
        return s;
    } else if (hdr->magic == HANDLE_TYPE_THREAD) {
        Win32Thread* t = (Win32Thread*)h;
        pthread_mutex_lock(&t->mutex);
        bool s = t->finished;
        pthread_mutex_unlock(&t->mutex);
        return s;
    }
    return false;
}

inline DWORD WaitForMultipleObjects(DWORD nCount, const HANDLE *lpHandles, BOOL bWaitAll, DWORD dwMilliseconds) {
    if (nCount == 0 || !lpHandles) return WAIT_FAILED;

    uint64_t startMs = 0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    startMs = (uint64_t)ts.tv_sec * 1000 + (ts.tv_nsec / 1000000);

    while (true) {
        if (bWaitAll) {
            bool allSignaled = true;
            for (DWORD i = 0; i < nCount; i++) {
                if (!PeekEventState(lpHandles[i])) {
                    allSignaled = false;
                    break;
                }
            }
            if (allSignaled) {
                // All handles are signaled! Now consume auto-reset events.
                for (DWORD i = 0; i < nCount; i++) {
                    HANDLE h = lpHandles[i];
                    if (!h) continue;
                    Win32Header* hdr = (Win32Header*)h;
                    if (hdr->magic == HANDLE_TYPE_EVENT) {
                        Win32Event* ev = (Win32Event*)h;
                        pthread_mutex_lock(&ev->mutex);
                        if (!ev->manualReset) {
                            ev->state = false;
                        }
                        pthread_mutex_unlock(&ev->mutex);
                    }
                }
                return WAIT_OBJECT_0;
            }
        } else {
            for (DWORD i = 0; i < nCount; i++) {
                HANDLE h = lpHandles[i];
                if (!h) continue;
                Win32Header* hdr = (Win32Header*)h;
                if (hdr->magic == HANDLE_TYPE_EVENT) {
                    Win32Event* ev = (Win32Event*)h;
                    pthread_mutex_lock(&ev->mutex);
                    if (ev->state) {
                        if (!ev->manualReset) {
                            ev->state = false;
                        }
                        pthread_mutex_unlock(&ev->mutex);
                        return WAIT_OBJECT_0 + i;
                    }
                    pthread_mutex_unlock(&ev->mutex);
                } else if (hdr->magic == HANDLE_TYPE_THREAD) {
                    Win32Thread* t = (Win32Thread*)h;
                    pthread_mutex_lock(&t->mutex);
                    if (t->finished) {
                        pthread_mutex_unlock(&t->mutex);
                        return WAIT_OBJECT_0 + i;
                    }
                    pthread_mutex_unlock(&t->mutex);
                }
            }
        }

        if (dwMilliseconds != INFINITE) {
            clock_gettime(CLOCK_MONOTONIC, &ts);
            uint64_t nowMs = (uint64_t)ts.tv_sec * 1000 + (ts.tv_nsec / 1000000);
            if (nowMs - startMs >= dwMilliseconds) {
                return WAIT_TIMEOUT;
            }
        }

        usleep(500);
    }
}


inline BOOL CloseHandle(HANDLE hObject) {
    if (hObject == INVALID_HANDLE_VALUE || hObject == nullptr) return FALSE;
    uintptr_t val = (uintptr_t)hObject;
    if (val > 65536) {
        Win32Header* hdr = (Win32Header*)hObject;
        if (hdr->magic == HANDLE_TYPE_EVENT) {
            Win32Event* ev = (Win32Event*)hObject;
            pthread_mutex_destroy(&ev->mutex);
            pthread_cond_destroy(&ev->cond);
            delete ev;
            return TRUE;
        } else if (hdr->magic == HANDLE_TYPE_THREAD) {
            Win32Thread* t = (Win32Thread*)hObject;
            pthread_mutex_destroy(&t->mutex);
            pthread_cond_destroy(&t->cond);
            delete t;
            return TRUE;
        }
    }
    int fd = (int)val;
    close(fd);
    return TRUE;
}

inline DWORD GetFileSize(HANDLE hFile, LPDWORD lpFileSizeHigh) {
    if (hFile == INVALID_HANDLE_VALUE) return 0xFFFFFFFF;
    int fd = (int)(intptr_t)hFile;
    off_t cur = lseek(fd, 0, SEEK_CUR);
    off_t size = lseek(fd, 0, SEEK_END);
    lseek(fd, cur, SEEK_SET);
    if (lpFileSizeHigh) *lpFileSizeHigh = 0;
    return (DWORD)size;
}

#ifndef IDS_WORLD_SIZE
#define IDS_WORLD_SIZE 1945
#endif
#ifndef IDS_WORLD_SIZE_TITLE_CLASSIC
#define IDS_WORLD_SIZE_TITLE_CLASSIC 1946
#endif
#ifndef IDS_WORLD_SIZE_TITLE_LARGE
#define IDS_WORLD_SIZE_TITLE_LARGE 1947
#endif
#ifndef IDS_WORLD_SIZE_TITLE_MEDIUM
#define IDS_WORLD_SIZE_TITLE_MEDIUM 1948
#endif
#ifndef IDS_WORLD_SIZE_TITLE_SMALL
#define IDS_WORLD_SIZE_TITLE_SMALL 1949
#endif
#ifndef IDS_DISABLE_SAVING
#define IDS_DISABLE_SAVING 506
#endif
#ifndef IDS_INCREASE_WORLD_SIZE
#define IDS_INCREASE_WORLD_SIZE 1950
#endif
#ifndef IDS_INCREASE_WORLD_SIZE_OVERWRITE_EDGES
#define IDS_INCREASE_WORLD_SIZE_OVERWRITE_EDGES 1951
#endif
#ifndef IDS_GAMEOPTION_WORLD_SIZE
#define IDS_GAMEOPTION_WORLD_SIZE 608
#endif
#ifndef IDS_GAMEOPTION_INCREASE_WORLD_SIZE
#define IDS_GAMEOPTION_INCREASE_WORLD_SIZE 609
#endif
#ifndef IDS_GAMEOPTION_DISABLE_SAVING
#define IDS_GAMEOPTION_DISABLE_SAVING 596
#endif
#ifndef IDS_GAMEOPTION_INCREASE_WORLD_SIZE_OVERWRITE_EDGES
#define IDS_GAMEOPTION_INCREASE_WORLD_SIZE_OVERWRITE_EDGES 610
#endif

class CSocialManager {
public:
    static CSocialManager* Instance() {
        static CSocialManager s_mgr;
        return &s_mgr;
    }
    bool IsTitleAllowedToPostImages() { return false; }
    bool AreAllUsersAllowedToPostImages() { return false; }
};

#define THREAD_BASE_PRIORITY_LOWRT  15
#define THREAD_BASE_PRIORITY_MAX    2
#define THREAD_BASE_PRIORITY_MIN    -2
#define THREAD_BASE_PRIORITY_IDLE   -15

#define THREAD_PRIORITY_LOWEST          THREAD_BASE_PRIORITY_MIN
#define THREAD_PRIORITY_BELOW_NORMAL    (THREAD_PRIORITY_LOWEST+1)
#define THREAD_PRIORITY_NORMAL          0
#define THREAD_PRIORITY_HIGHEST         THREAD_BASE_PRIORITY_MAX
#define THREAD_PRIORITY_ABOVE_NORMAL    (THREAD_PRIORITY_HIGHEST-1)
#define THREAD_PRIORITY_ERROR_RETURN    (MAXLONG)
#define THREAD_PRIORITY_TIME_CRITICAL   THREAD_BASE_PRIORITY_LOWRT

