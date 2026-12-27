// ==============================================================================
// 4J_Storage_Android.h - Android File & Storage System Stub for 4J Engine
// ==============================================================================

#pragma once

#include "AndroidTypes.h"
#include "extraX64.h"
#include <vector>
#include <string>
#include <unordered_map>
#include <time.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>
#include <cstring>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <android/log.h>

#define MAX_DISPLAYNAME_LENGTH 128
#define MAX_DETAILS_LENGTH 128
#define MAX_SAVEFILENAME_LENGTH 64

#define USER_INDEX_ANY 0x000000FF
#define RESULT LONG

class C4JStringTable;

typedef struct
{
    time_t          modifiedTime;
    unsigned int    dataSize;
    unsigned int    thumbnailSize;
} CONTAINER_METADATA;

typedef struct  
{
    char UTF8SaveFilename[MAX_SAVEFILENAME_LENGTH];
    char UTF8SaveTitle[MAX_DISPLAYNAME_LENGTH];
    CONTAINER_METADATA metaData;
    PBYTE thumbnailData;
    unsigned int thumbnailSize;
} SAVE_INFO, *PSAVE_INFO;

typedef struct  
{
    int iSaveC;
    PSAVE_INFO SaveInfoA;
} SAVE_DETAILS, *PSAVE_DETAILS;

#ifndef CURRENT_DLC_VERSION_NUM
#define CURRENT_DLC_VERSION_NUM 3
#endif

class C4JStorage
{
public:
    typedef struct  
    {
        unsigned int    uiFileSize;
        DWORD           dwType;
        DWORD           dwWchCount;
        WCHAR           wchFile[1];
    }
    DLC_FILE_DETAILS, *PDLC_FILE_DETAILS;

    typedef struct
    {
        DWORD   dwType;
        DWORD   dwWchCount;
        WCHAR   wchData[1];
    }
    DLC_FILE_PARAM, *PDLC_FILE_PARAM;

    enum EMessageResult
    {
        EMessage_Undefined=0,
        EMessage_Busy,
        EMessage_Pending,
        EMessage_Cancelled,
        EMessage_ResultAccept,
        EMessage_ResultDecline,
        EMessage_ResultThirdOption,
        EMessage_ResultFourthOption
    };

    enum ESaveGameControlState
    {
        ESaveGameControl_Idle=0,
        ESaveGameControl_Save,    
        ESaveGameControl_InternalRequestingDevice,
        ESaveGameControl_InternalGetSaveName,
        ESaveGameControl_InternalSaving,
        ESaveGameControl_CopySave,
        ESaveGameControl_CopyingSave,
    };

    enum ESaveGameState
    {
        ESaveGame_Idle=0,
        ESaveGame_Save,    
        ESaveGame_SaveCompleteSuccess,
        ESaveGame_SaveCompleteFail,
        ESaveGame_SaveIncomplete,
        ESaveGame_SaveIncomplete_WaitingOnResponse,
        ESaveGame_Load,    
        ESaveGame_LoadCompleteSuccess,
        ESaveGame_LoadCompleteFail,
        ESaveGame_Delete,    
        ESaveGame_DeleteSuccess,
        ESaveGame_DeleteFail,
        ESaveGame_Rename,    
        ESaveGame_RenameSuccess,
        ESaveGame_RenameFail,
        ESaveGame_GetSavesInfo,    
        ESaveGame_GetSaveThumbnail,
        ESaveGame_GetSaveInfo,
        ESaveGame_SaveCache,
        ESaveGame_ReconstructCache
    };

    enum ELoadGameStatus
    {
        ELoadGame_Idle=0,
        ELoadGame_InProgress,
        ELoadGame_NoSaves,
        ELoadGame_ChangedDevice,
        ELoadGame_DeviceRemoved
    };

    enum EDeleteGameStatus
    {
        EDeleteGame_Idle=0,
        EDeleteGame_InProgress,
    };

    enum ESGIStatus
    {
        ESGIStatus_Error=0,
        ESGIStatus_Idle,
        ESGIStatus_ReadInProgress,
        ESGIStatus_NoSaves,
    };

    enum EDLCStatus
    {
        EDLC_Error=0,
        EDLC_Idle,
        EDLC_NoOffers,
        EDLC_AlreadyEnumeratedAllOffers,
        EDLC_NoInstalledDLC,
        EDLC_Pending,
        EDLC_LoadInProgress,
        EDLC_Loaded,
        EDLC_ChangedDevice
    };

    enum ESavingMessage
    {
        ESavingMessage_None=0,
        ESavingMessage_Short,
        ESavingMessage_Long
    };

    enum ESaveIncompleteType
    {
        ESaveIncomplete_None,
        ESaveIncomplete_OutOfQuota,
        ESaveIncomplete_OutOfLocalStorage,
        ESaveIncomplete_Unknown
    };

    enum ETMSStatus
    {
        ETMSStatus_Idle=0,
        ETMSStatus_Fail,
        ETMSStatus_Fail_ReadInProgress,
        ETMSStatus_Fail_WriteInProgress,
        ETMSStatus_Pending,
    };

    enum eTMS_FileType
    {
        eTMS_FileType_Normal=0,
        eTMS_FileType_Graphic,
    };

    enum eTMS_FILETYPEVAL
    {
        TMS_FILETYPE_BINARY,
        TMS_FILETYPE_CONFIG,
        TMS_FILETYPE_JSON,
        TMS_FILETYPE_MAX
    };

    enum eTMS_UGCTYPE
    {
        TMS_UGCTYPE_NONE,
        TMS_UGCTYPE_IMAGE,
        TMS_UGCTYPE_MAX
    };

    enum eGlobalStorage
    {
        eGlobalStorage_Title=0,
        eGlobalStorage_TitleUser,
        eGlobalStorage_Max
    };

    typedef struct  
    {
        CHAR            szFilename[256];
        int             iFileSize;
        eTMS_FILETYPEVAL eFileTypeVal;
    }
    TMSPP_FILE_DETAILS, *PTMSPP_FILE_DETAILS;

    typedef struct  
    {
        int iCount;
        PTMSPP_FILE_DETAILS FileDetailsA;
    }
    TMSPP_FILE_LIST, *PTMSPP_FILE_LIST;

    typedef struct  
    {
        DWORD dwSize;
        PBYTE pbData;
    }
    TMSPP_FILEDATA, *PTMSPP_FILEDATA;

    typedef struct  
    {
        DWORD dwVersion;
        DWORD dwNewOffers;
        DWORD dwTotalOffers;
        DWORD dwInstalledTotalOffers;
        BYTE bPadding[1024-sizeof(DWORD)*4];
    }
    DLC_TMS_DETAILS;

    C4JStorage() : m_pStringTable(nullptr) {}

    void Tick(void) {}

    EMessageResult RequestMessageBox(UINT uiTitle, UINT uiText, UINT *uiOptionA, UINT uiOptionC, DWORD dwPad=255,
        int( *Func)(LPVOID,int,const EMessageResult)=NULL, LPVOID lpParam=NULL, C4JStringTable *pStringTable=NULL, WCHAR *pwchFormatString=NULL, DWORD dwFocusButton=0) {
        return EMessage_ResultAccept;
    }

    EMessageResult GetMessageBoxResult() { return EMessage_ResultAccept; }

    bool SetSaveDevice(int( *Func)(LPVOID,const bool), LPVOID lpParam, bool bForceResetOfSaveDevice=false) { return true; }

    void Init(unsigned int uiSaveVersion, LPCWSTR pwchDefaultSaveName, char *pszSavePackName, int iMinimumSaveSize,
              int( *Func)(LPVOID, const ESavingMessage, int), LPVOID lpParam, LPCSTR szGroupID) {}

    std::string m_currentSaveTitle = "New World";
    std::string m_currentSaveFilename = "Save0001";
    int m_currentSaveId = 1;
    void* m_allocatedSaveData = nullptr;
    unsigned int m_allocatedSaveDataSize = 0;
    void* m_loadedSaveData = nullptr;
    unsigned int m_loadedSaveDataSize = 0;
    std::vector<uint8_t> m_thumbnailData;

    std::vector<SAVE_INFO> m_saveInfoList;
    SAVE_DETAILS m_saveDetailsInfo = { 0, nullptr };

    struct SubfileEntry {
        unsigned int id;
        unsigned char *data;
        unsigned int size;
        bool allocatedByUs;
    };
    std::vector<SubfileEntry> m_subfiles;

    static void EnsureStorageDir(const std::string& path) {
        struct stat st;
        if (stat(path.c_str(), &st) != 0) {
            mkdir(path.c_str(), 0777);
        }
    }

    void ResetSaveData() {
        if (m_allocatedSaveData) {
            free(m_allocatedSaveData);
            m_allocatedSaveData = nullptr;
            m_allocatedSaveDataSize = 0;
        }
        if (m_loadedSaveData) {
            free(m_loadedSaveData);
            m_loadedSaveData = nullptr;
            m_loadedSaveDataSize = 0;
        }
        m_thumbnailData.clear();
        m_currentSaveTitle = "New World";
        m_currentSaveFilename.clear();
        m_currentSaveId = 0;
        m_savesDirty = true;
        ResetSubfiles();
    }

    void SetDefaultSaveNameForKeyboardDisplay(LPCWSTR pwchDefaultSaveName) {
        SetSaveTitle(pwchDefaultSaveName);
    }

    static std::string WideToUtf8(LPCWSTR text) {
        std::string out;
        if (!text) return out;
        for (const wchar_t* p = text; *p; ++p) {
            uint32_t cp = (uint32_t)*p;
            if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
            if (cp > 0x10FFFF) cp = 0xFFFD;
            if (cp <= 0x7F) out.push_back((char)cp);
            else if (cp <= 0x7FF) { out.push_back((char)(0xC0 | (cp >> 6))); out.push_back((char)(0x80 | (cp & 0x3F))); }
            else if (cp <= 0xFFFF) { out.push_back((char)(0xE0 | (cp >> 12))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
            else { out.push_back((char)(0xF0 | (cp >> 18))); out.push_back((char)(0x80 | ((cp >> 12) & 0x3F))); out.push_back((char)(0x80 | ((cp >> 6) & 0x3F))); out.push_back((char)(0x80 | (cp & 0x3F))); }
        }
        return out;
    }
    static std::string SaveRoot() { return "/sdcard/Android/data/com.minecraft.legacy.vr/files/saves"; }
    void SetSaveTitle(LPCWSTR pwchDefaultSaveName) {
        std::string title = WideToUtf8(pwchDefaultSaveName);
        if (!title.empty()) m_currentSaveTitle = title;
        if (m_currentSaveFilename.empty()) {
            EnsureStorageDir(SaveRoot());
            for (int id = 1; id <= 9999; ++id) {
                char buf[16]; snprintf(buf, sizeof(buf), "Save%04d", id);
                std::string candidate = SaveRoot() + "/" + buf;
                struct stat st;
                if (stat(candidate.c_str(), &st) != 0) { m_currentSaveId = id; m_currentSaveFilename = buf; break; }
            }
            if (m_currentSaveFilename.empty()) { m_currentSaveId = 1; m_currentSaveFilename = "Save0001"; }
        }
        m_savesDirty = true;
        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[STORAGE] SetSaveTitle: '%s', filename: '%s'", m_currentSaveTitle.c_str(), m_currentSaveFilename.c_str());
    }
    bool GetSaveUniqueNumber(INT *piVal) {
        if (piVal) *piVal = m_currentSaveId;
        return true;
    }

    bool GetSaveUniqueFilename(char *pszName) {
        if (pszName) {
            if (m_currentSaveFilename.empty()) {
                SetSaveTitle(nullptr);
            }
            // In 4J engine, callers like PendingConnection pass a 14-byte buffer (char[14])
            size_t maxCopy = 13;
            if (m_currentSaveFilename.length() < maxCopy) {
                maxCopy = m_currentSaveFilename.length();
            }
            memcpy(pszName, m_currentSaveFilename.c_str(), maxCopy);
            pszName[maxCopy] = '\0';
        }
        return true;
    }

    void SetSaveUniqueFilename(char *szFilename) {
        if (szFilename && szFilename[0] != 0) {
            m_currentSaveFilename = szFilename;
        }
    }

    void SetState(ESaveGameControlState eControlState, int( *Func)(LPVOID,const bool), LPVOID lpParam) {
        m_savesDirty = true;
        if (Func) Func(lpParam, true);
    }
    void SetSaveDisabled(bool bDisable) {}
    bool GetSaveDisabled(void) { return false; }
    void ContinueIncompleteOperation() {}

    unsigned int GetSaveSize() {
        return m_loadedSaveDataSize;
    }

    void GetSaveData(void *pvData, unsigned int *puiBytes) {
        if (puiBytes) *puiBytes = m_loadedSaveDataSize;
        if (pvData && m_loadedSaveData && m_loadedSaveDataSize > 0) {
            memcpy(pvData, m_loadedSaveData, m_loadedSaveDataSize);
        }
    }

    PVOID AllocateSaveData(unsigned int uiBytes) {
        if (m_allocatedSaveData) {
            free(m_allocatedSaveData);
            m_allocatedSaveData = nullptr;
        }
        m_allocatedSaveData = malloc(uiBytes);
        m_allocatedSaveDataSize = uiBytes;
        return m_allocatedSaveData;
    }

    void SetSaveImages(PBYTE pbThumbnail, DWORD dwThumbnailBytes, PBYTE pbImage, DWORD dwImageBytes, PBYTE pbTextData, DWORD dwTextDataBytes) {
        m_thumbnailData.clear();
        if (pbThumbnail && dwThumbnailBytes > 0) {
            m_thumbnailData.assign(pbThumbnail, pbThumbnail + dwThumbnailBytes);
        }
    }

    ESaveGameState SaveSaveData(int( *Func)(LPVOID, const bool), LPVOID lpParam) {
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr");
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr/files");
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves");

        if (m_currentSaveFilename.empty()) {
            m_currentSaveFilename = "save_world";
        }
        std::string saveDir = std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves/") + m_currentSaveFilename;
        EnsureStorageDir(saveDir);

        std::string metaPath = saveDir + "/meta.txt";
        FILE* fmeta = fopen(metaPath.c_str(), "w");
        if (fmeta) {
            fprintf(fmeta, "%s\n%s\n", m_currentSaveTitle.c_str(), m_currentSaveFilename.c_str());
            fclose(fmeta);
        }

        if (m_allocatedSaveData && m_allocatedSaveDataSize > 0) {
            std::string datPath = saveDir + "/world.dat";
            FILE* fdat = fopen(datPath.c_str(), "wb");
            if (fdat) {
                fwrite(m_allocatedSaveData, 1, m_allocatedSaveDataSize, fdat);
                fclose(fdat);
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SAVE OK] Saved world.dat (%u bytes) to %s",
                    m_allocatedSaveDataSize, datPath.c_str());
            }
        }

        if (!m_thumbnailData.empty()) {
            std::string thumbPath = saveDir + "/icon.bin";
            FILE* fthumb = fopen(thumbPath.c_str(), "wb");
            if (fthumb) {
                fwrite(m_thumbnailData.data(), 1, m_thumbnailData.size(), fthumb);
                fclose(fthumb);
            }
        }

        m_savesDirty = true;
        if (Func) Func(lpParam, true);
        return ESaveGame_SaveCompleteSuccess;
    }

    void SetSaveDeviceSelected(unsigned int uiPad, bool bSelected) {}
    bool GetSaveDeviceSelected(unsigned int iPad) { return true; }

    ESaveGameState DoesSaveExist(bool *pbExists) {
        if (pbExists) {
            *pbExists = false;
            if (!m_currentSaveFilename.empty()) {
                std::string datPath = std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves/") + m_currentSaveFilename + "/world.dat";
                struct stat st;
                if (stat(datPath.c_str(), &st) == 0 && st.st_size > 0) {
                    *pbExists = true;
                }
            }
        }
        return ESaveGame_Idle;
    }

    bool EnoughSpaceForAMinSaveGame() { return true; }

    void SetSaveMessageVPosition(float fY) {}

    ESaveGameState GetSavesInfo(int iPad, int( *Func)(LPVOID lpParam, SAVE_DETAILS *pSaveDetails, const bool), LPVOID lpParam, char *pszSavePackName) {
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr");
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr/files");
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves");

        m_saveInfoList.clear();
        DIR* dir = opendir("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves");
        if (dir) {
            struct dirent* ent;
            while ((ent = readdir(dir)) != nullptr) {
                if (ent->d_name[0] == '.') continue;
                std::string folderName = ent->d_name;
                std::string folderPath = std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves/") + folderName;
                std::string datPath = folderPath + "/world.dat";
                struct stat stDat;
                if (stat(datPath.c_str(), &stDat) == 0 && S_ISREG(stDat.st_mode) && stDat.st_size > 0) {
                    SAVE_INFO info;
                    memset(&info, 0, sizeof(info));
                    snprintf(info.UTF8SaveFilename, sizeof(info.UTF8SaveFilename), "%s", folderName.c_str());

                    std::string metaPath = folderPath + "/meta.txt";
                    std::string title = folderName;
                    FILE* fmeta = fopen(metaPath.c_str(), "r");
                    if (fmeta) {
                        char titleBuf[MAX_DISPLAYNAME_LENGTH] = {0};
                        if (fgets(titleBuf, sizeof(titleBuf), fmeta)) {
                            std::string t(titleBuf);
                            while (!t.empty() && (t.back() == '\r' || t.back() == '\n')) t.pop_back();
                            if (!t.empty()) title = t;
                        }
                        fclose(fmeta);
                    }
                    snprintf(info.UTF8SaveTitle, sizeof(info.UTF8SaveTitle), "%s", title.c_str());
                    info.metaData.modifiedTime = stDat.st_mtime;
                    info.metaData.dataSize = (unsigned int)stDat.st_size;
                    info.thumbnailData = nullptr;
                    info.thumbnailSize = 0;

                    m_saveInfoList.push_back(info);
                    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SAVES FOUND] World: '%s' (dir: %s, %u bytes)",
                        info.UTF8SaveTitle, info.UTF8SaveFilename, info.metaData.dataSize);
                }
            }
            closedir(dir);
        }

        m_savesDirty = false;
        m_saveDetailsInfo.iSaveC = (int)m_saveInfoList.size();
        m_saveDetailsInfo.SaveInfoA = m_saveInfoList.empty() ? nullptr : m_saveInfoList.data();

        if (Func) {
            Func(lpParam, &m_saveDetailsInfo, true);
        }
        return ESaveGame_Idle;
    }

    PSAVE_DETAILS ReturnSavesInfo() {
        if (m_savesDirty || (m_saveDetailsInfo.iSaveC == 0 && m_saveInfoList.empty())) {
            GetSavesInfo(0, nullptr, nullptr, nullptr);
        }
        return &m_saveDetailsInfo;
    }
    bool m_savesDirty = true;

    void ClearSavesInfo() {}

    ESaveGameState LoadSaveDataThumbnail(PSAVE_INFO pSaveInfo, int( *Func)(LPVOID lpParam, PBYTE pbThumbnail, DWORD dwThumbnailBytes), LPVOID lpParam) {
        if (Func) Func(lpParam, nullptr, 0);
        return ESaveGame_Idle;
    }

    ESaveGameState LoadSaveData(PSAVE_INFO pSaveInfo, int( *Func)(LPVOID lpParam, const bool, const bool), LPVOID lpParam) {
        if (!pSaveInfo) {
            if (Func) Func(lpParam, true /*bIsCorrupt*/, false /*bIsOwner*/);
            return ESaveGame_LoadCompleteFail;
        }

        m_currentSaveFilename = pSaveInfo->UTF8SaveFilename;
        m_currentSaveTitle = pSaveInfo->UTF8SaveTitle;
        std::string saveDir = std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves/") + m_currentSaveFilename;
        std::string datPath = saveDir + "/world.dat";

        if (m_loadedSaveData) {
            free(m_loadedSaveData);
            m_loadedSaveData = nullptr;
            m_loadedSaveDataSize = 0;
        }

        FILE* fdat = fopen(datPath.c_str(), "rb");
        if (!fdat) {
            __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[LOAD FAIL] Cannot open %s", datPath.c_str());
            if (Func) Func(lpParam, true, false);
            return ESaveGame_LoadCompleteFail;
        }

        fseek(fdat, 0, SEEK_END);
        m_loadedSaveDataSize = (unsigned int)ftell(fdat);
        fseek(fdat, 0, SEEK_SET);

        m_loadedSaveData = malloc(m_loadedSaveDataSize);
        fread(m_loadedSaveData, 1, m_loadedSaveDataSize, fdat);
        fclose(fdat);
        __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[LOAD OK] Loaded world.dat (%u bytes) from %s", m_loadedSaveDataSize, datPath.c_str());

        // Also duplicate to allocated save data so subsequent saves modify this
        if (m_allocatedSaveData) free(m_allocatedSaveData);
        m_allocatedSaveData = malloc(m_loadedSaveDataSize);
        m_allocatedSaveDataSize = m_loadedSaveDataSize;
        memcpy(m_allocatedSaveData, m_loadedSaveData, m_loadedSaveDataSize);

        // Load subfiles
        ResetSubfiles();
        std::string subPath = saveDir + "/subfiles.bin";
        FILE* fsub = fopen(subPath.c_str(), "rb");
        if (fsub) {
            uint32_t magic = 0;
            uint32_t count = 0;
            fread(&magic, sizeof(uint32_t), 1, fsub);
            fread(&count, sizeof(uint32_t), 1, fsub);
            if (magic == 0x53554246) {
                for (uint32_t i = 0; i < count; i++) {
                    uint32_t id = 0, size = 0;
                    fread(&id, sizeof(uint32_t), 1, fsub);
                    fread(&size, sizeof(uint32_t), 1, fsub);
                    unsigned char* sdata = nullptr;
                    if (size > 0) {
                        sdata = (unsigned char*)malloc(size);
                        fread(sdata, 1, size, fsub);
                    }
                    SubfileEntry entry = { id, sdata, size, true };
                    m_subfiles.push_back(entry);
                }
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[LOAD OK] Loaded %u subfiles from %s", count, subPath.c_str());
            }
            fclose(fsub);
        }

        if (Func) Func(lpParam, false /*bIsCorrupt*/, true /*bIsOwner*/);
        return ESaveGame_LoadCompleteSuccess;
    }

    ESaveGameState DeleteSaveData(PSAVE_INFO pSaveInfo, int( *Func)(LPVOID lpParam, const bool), LPVOID lpParam) {
        if (pSaveInfo && pSaveInfo->UTF8SaveFilename[0] != 0) {
            std::string saveDir = std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves/") + pSaveInfo->UTF8SaveFilename;
            DIR* dir = opendir(saveDir.c_str());
            if (dir) {
                struct dirent* ent;
                while ((ent = readdir(dir)) != nullptr) {
                    if (ent->d_name[0] == '.') continue;
                    std::string filePath = saveDir + "/" + ent->d_name;
                    unlink(filePath.c_str());
                }
                closedir(dir);
                rmdir(saveDir.c_str());
                __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[DELETE OK] Removed world %s", saveDir.c_str());
            }
        }
        GetSavesInfo(0, nullptr, nullptr, nullptr);
        m_savesDirty = true;
        if (Func) Func(lpParam, true);
        return ESaveGame_DeleteSuccess;
    }

    unsigned int GetSubfileCount() { return (unsigned int)m_subfiles.size(); }
    void ResetSubfiles() {
        for (auto& entry : m_subfiles) {
            if (entry.allocatedByUs && entry.data) {
                free(entry.data);
                entry.data = nullptr;
            }
        }
        m_subfiles.clear();
    }
    void GetSubfileDetails(int idx, unsigned int *subfileId, unsigned char **data, unsigned int *sizeOut) {
        if (idx >= 0 && idx < (int)m_subfiles.size()) {
            if (subfileId) *subfileId = m_subfiles[idx].id;
            if (data) *data = m_subfiles[idx].data;
            if (sizeOut) *sizeOut = m_subfiles[idx].size;
        }
    }
    void UpdateSubfile(int idx, unsigned char *data, unsigned int size) {
        if (idx >= 0 && idx < (int)m_subfiles.size()) {
            m_subfiles[idx].data = data;
            m_subfiles[idx].size = size;
            m_subfiles[idx].allocatedByUs = false;
        }
    }
    int AddSubfile(unsigned int subfileId) {
        SubfileEntry entry = { subfileId, nullptr, 0, false };
        m_subfiles.push_back(entry);
        return (int)m_subfiles.size() - 1;
    }

    ESaveGameState SaveSubfiles(int( *Func)(LPVOID, const bool), LPVOID lpParam) {
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr");
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr/files");
        EnsureStorageDir("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves");

        if (m_currentSaveFilename.empty()) {
            m_currentSaveFilename = "save_world";
        }
        std::string saveDir = std::string("/sdcard/Android/data/com.minecraft.legacy.vr/files/saves/") + m_currentSaveFilename;
        EnsureStorageDir(saveDir);

        std::string subPath = saveDir + "/subfiles.bin";
        FILE* fsub = fopen(subPath.c_str(), "wb");
        if (fsub) {
            uint32_t magic = 0x53554246; // 'SUBF'
            uint32_t count = (uint32_t)m_subfiles.size();
            fwrite(&magic, sizeof(uint32_t), 1, fsub);
            fwrite(&count, sizeof(uint32_t), 1, fsub);
            for (const auto& entry : m_subfiles) {
                uint32_t id = entry.id;
                uint32_t size = entry.size;
                fwrite(&id, sizeof(uint32_t), 1, fsub);
                fwrite(&size, sizeof(uint32_t), 1, fsub);
                if (size > 0 && entry.data) {
                    fwrite(entry.data, 1, size, fsub);
                }
            }
            fclose(fsub);
            __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[SAVE OK] Saved %u subfiles to %s", count, subPath.c_str());
        }

        m_savesDirty = true;
        if (Func) Func(lpParam, true);
        return ESaveGame_SaveCompleteSuccess;
    }

    ESaveGameState GetSaveState() { return ESaveGame_Idle; }

    void SetDLCPackageRoot(char *pszDLCRoot) {}
    EDLCStatus GetDLCOffers(int iPad, int( *Func)(LPVOID, int, DWORD, int), LPVOID lpParam, DWORD dwOfferTypesBitmask=0) {
        if (Func) Func(lpParam, 0, 0, iPad);
        return EDLC_Idle;
    }
    DWORD CancelGetDLCOffers() { return 0; }
    void ClearDLCOffers() {}
    int GetOfferCount() { return 0; }
    DWORD GetAvailableDLCCount(int iPad) { return 0; }
    EDLCStatus GetInstalledDLC(int iPad, int( *Func)(LPVOID, int, int), LPVOID lpParam) {
        if (Func) Func(lpParam, 0, iPad);
        return EDLC_Idle;
    }
    XCONTENT_DATA& GetDLC(DWORD dw) { static XCONTENT_DATA dummy; return dummy; }
    DWORD MountInstalledDLC(int iPad, DWORD dwDLC, int( *Func)(LPVOID, int, DWORD, DWORD), LPVOID lpParam, LPCSTR szMountDrive=NULL) {
        if (Func) Func(lpParam, 0, dwDLC, 0);
        return 0;
    }
    DWORD UnmountInstalledDLC(LPCSTR szMountDrive = NULL) { return 0; }
    void GetMountedDLCFileList(const char* szMountDrive, std::vector<std::string>& fileList) {}
    std::string GetMountedPath(std::string szMount) { return ""; }

    ETMSStatus ReadTMSFile(int iQuadrant, eGlobalStorage eStorageFacility, eTMS_FileType eFileType,
                           WCHAR *pwchFilename, BYTE **ppBuffer, DWORD *pdwBufferSize, int( *Func)(LPVOID, WCHAR *, int, bool, int)=NULL, LPVOID lpParam=NULL, int iAction=0) {
        return ETMSStatus_Idle;
    }
    bool WriteTMSFile(int iQuadrant, eGlobalStorage eStorageFacility, WCHAR *pwchFilename, BYTE *pBuffer, DWORD dwBufferSize) { return true; }
    bool DeleteTMSFile(int iQuadrant, eGlobalStorage eStorageFacility, WCHAR *pwchFilename) { return true; }
    void StoreTMSPathName(WCHAR *pwchName=NULL) {}

    C4JStringTable *m_pStringTable;
};

extern C4JStorage StorageManager;

