#pragma once

#include "Common/Consoles_App.h"

class CConsoleMinecraftApp : public CMinecraftApp 
{
public:
    CConsoleMinecraftApp() {}

    virtual void SetRichPresenceContext(int iPad, int contextId) override {}
    virtual void CaptureSaveThumbnail() override {}
    virtual void GetSaveThumbnail(PBYTE*, DWORD*) override {}
    virtual void ReleaseSaveThumbnail() override {}
    virtual void GetScreenshot(int iPad, PBYTE *pbData, DWORD *pdwSize) override {}
    virtual void ReadBannedList(int iPad, eTMSAction action = (eTMSAction)0, bool bCallback = false) override {}
    virtual int LoadLocalTMSFile(WCHAR *wchTMSFile) override { return 0; }
    virtual int LoadLocalTMSFile(WCHAR *wchTMSFile, eFileExtensionType eExt) override { return 0; }
    virtual void FreeLocalTMSFiles(eTMSFileType eType) override {}
    virtual int GetLocalTMSFileIndex(WCHAR *wchTMSFile, bool bFilenameIncludesExtension, eFileExtensionType eEXT) override { return 0; }
};

extern CConsoleMinecraftApp app;
