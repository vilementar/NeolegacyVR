// ==============================================================================
// AndroidStubs.h - POSIX / Android NDK Stubs for Sony & Xbox System Calls
// ==============================================================================

#pragma once

#include "AndroidTypes.h"
#include <pthread.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <android/log.h>
#include <string>

#define LOG_TAG "MinecraftVR_4J"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

// Sony CellFS to POSIX mapping
typedef int CellFsErrno;
#define CELL_FS_SUCCEEDED 0
#define CELL_FS_O_RDONLY O_RDONLY
#define CELL_FS_O_WRONLY O_WRONLY
#define CELL_FS_O_RDWR   O_RDWR
#define CELL_FS_O_CREAT  O_CREAT
#define CELL_FS_O_TRUNC  O_TRUNC

inline int cellFsOpen(const char *path, int flags, int *fd, const void *arg, uint64_t size) {
    int f = open(path, flags, 0666);
    if (f < 0) return -1;
    *fd = f;
    return CELL_FS_SUCCEEDED;
}

inline int cellFsClose(int fd) {
    return close(fd) == 0 ? CELL_FS_SUCCEEDED : -1;
}

inline int cellFsRead(int fd, void *buf, uint64_t nbytes, uint64_t *nread) {
    ssize_t r = read(fd, buf, (size_t)nbytes);
    if (r < 0) return -1;
    if (nread) *nread = (uint64_t)r;
    return CELL_FS_SUCCEEDED;
}

inline int cellFsWrite(int fd, const void *buf, uint64_t nbytes, uint64_t *nwritten) {
    ssize_t w = write(fd, buf, (size_t)nbytes);
    if (w < 0) return -1;
    if (nwritten) *nwritten = (uint64_t)w;
    return CELL_FS_SUCCEEDED;
}

// Xbox Online / User Stubs
inline DWORD XUserGetSigninState(DWORD dwUserIndex) { return 1; } // eXUserSigninState_SignedInLocally
inline DWORD XUserGetName(DWORD dwUserIndex, char* pBuffer, DWORD cbBuffer) {
    strncpy(pBuffer, "Quest3_Steve", cbBuffer);
    return 0;
}
inline DWORD XShowSigninUI(DWORD cPanes, DWORD dwFlags) { return 0; }
inline DWORD XShowKeyboardUI(DWORD dwUserIndex, DWORD dwFlags, const wchar_t* wszDefaultText,
                             const wchar_t* wszTitleText, const wchar_t* wszDescriptionText,
                             wchar_t* wszResultText, DWORD cchResultText, void* pOverlapped) {
    return 0;
}
