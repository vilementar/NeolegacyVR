// ==============================================================================
// 4J_Profile_Android.h - Android Profile & Identity Abstraction for 4J Engine
// ==============================================================================

#pragma once

#include "AndroidTypes.h"
#include <string>

enum eAwardType
{
    eAwardType_Achievement = 0,
    eAwardType_GamerPic,
    eAwardType_Theme,
    eAwardType_AvatarItem,
};

enum eUpsellType
{
    eUpsellType_Custom = 0,
    eUpsellType_Achievement,
    eUpsellType_GamerPic,
    eUpsellType_Theme,
    eUpsellType_AvatarItem,
};

enum eUpsellResponse
{
    eUpsellResponse_Declined,
    eUpsellResponse_Accepted_NoPurchase,
    eUpsellResponse_Accepted_Purchase,
};

class CXuiStringTable;

class C_4JProfile
{
public:
    struct PROFILESETTINGS
    {
        int iYAxisInversion;
        int iControllerSensitivity;
        int iVibration;
        bool bSwapSticks;
    };

    C_4JProfile() : m_primaryPad(0), m_skinIndex(0) {
        strncpy(m_gamertag, "VilementarVR", sizeof(m_gamertag));
        m_gamertag[sizeof(m_gamertag) - 1] = '\0';
        swprintf(m_displayName, sizeof(m_displayName) / sizeof(wchar_t), L"VilementarVR");
    }

    void Initialise(DWORD dwTitleID, DWORD dwOfferID, unsigned short usProfileVersion,
                    UINT uiProfileValuesC, UINT uiProfileSettingsC, DWORD *pdwProfileSettingsA,
                    int iGameDefinedDataSizeX4, unsigned int *puiGameDefinedDataChangedBitmask) {}

    void SetTrialTextStringTable(CXuiStringTable *pStringTable, int iAccept, int iReject) {}
    void SetTrialAwardText(eAwardType AwardType, int iTitle, int iText) {}
    int  GetLockedProfile() { return 0; }
    void SetLockedProfile(int iProf) {}
    bool IsSignedIn(int iQuadrant) { return (iQuadrant == 0); }
    bool IsSignedInLive(int iProf) { return false; }
    bool IsGuest(int iQuadrant) { return false; }
    UINT RequestSignInUI(bool bFromInvite, bool bLocalGame, bool bNoGuestsAllowed, bool bMultiplayerSignIn, bool bAddUser,
                         int( *Func)(LPVOID, const bool, const int iPad), LPVOID lpParam, int iQuadrant=255) { return 0; }
    UINT DisplayOfflineProfile(int( *Func)(LPVOID, const bool, const int iPad), LPVOID lpParam, int iQuadrant=255) { return 0; }
    UINT RequestConvertOfflineToGuestUI(int( *Func)(LPVOID, const bool, const int iPad), LPVOID lpParam, int iQuadrant=255) { return 0; }
    void SetPrimaryPlayerChanged(bool bVal) {}
    bool QuerySigninStatus(void) { return true; }
    void GetXUID(int iPad, PlayerUID *pXuid, bool bOnlineXuid) { if (pXuid) *pXuid = 10001ULL; }
    BOOL AreXUIDSEqual(PlayerUID xuid1, PlayerUID xuid2) { return xuid1 == xuid2; }
    BOOL XUIDIsGuest(PlayerUID xuid) { return FALSE; }
    bool AllowedToPlayMultiplayer(int iProf) { return true; }
    bool GetChatAndContentRestrictions(int iPad, bool *pbChatRestricted, bool *pbContentRestricted, int *piAge) {
        if (pbChatRestricted) *pbChatRestricted = false;
        if (pbContentRestricted) *pbContentRestricted = false;
        if (piAge) *piAge = 25;
        return true;
    }
    void StartTrialGame() {}
    void AllowedPlayerCreatedContent(int iPad, bool thisQuadrantOnly, BOOL *allAllowed, BOOL *friendsAllowed) {
        if (allAllowed) *allAllowed = TRUE;
        if (friendsAllowed) *friendsAllowed = TRUE;
    }
    BOOL CanViewPlayerCreatedContent(int iPad, bool thisQuadrantOnly, PPlayerUID pXuids, DWORD dwXuidCount) { return TRUE; }
    void ShowProfileCard(int iPad, PlayerUID targetUid) {}
    bool GetProfileAvatar(int iPad, int( *Func)(LPVOID lpParam, PBYTE pbThumbnail, DWORD dwThumbnailBytes), LPVOID lpParam) { return false; }
    void CancelProfileAvatarRequest() {}

    int  GetPrimaryPad() { return m_primaryPad; }
    void SetPrimaryPad(int iPad) { m_primaryPad = iPad; }
    char* GetGamertag(int iPad) { return m_gamertag; }
    std::wstring GetDisplayName(int iPad) { return std::wstring(m_displayName); }

    void SetGamertag(const char* tag) {
        strncpy(m_gamertag, tag, sizeof(m_gamertag));
        m_gamertag[sizeof(m_gamertag) - 1] = '\0';
        size_t len = strlen(m_gamertag);
        for (size_t i = 0; i <= len && i < sizeof(m_displayName) / sizeof(wchar_t); ++i)
            m_displayName[i] = (wchar_t)(unsigned char)m_gamertag[i];
    }
    int GetSkinIndex() const { return m_skinIndex; }
    void SetSkinIndex(int idx) { m_skinIndex = idx; }
    bool IsFullVersion() { return true; }
    void SetSignInChangeCallback(void ( *Func)(LPVOID, bool, unsigned int), LPVOID lpParam) {}
    void SetNotificationsCallback(void ( *Func)(LPVOID, DWORD, unsigned int), LPVOID lpParam) {}
    bool RegionIsNorthAmerica(void) { return true; }
    bool LocaleIsUSorCanada(void) { return true; }
    HRESULT GetLiveConnectionStatus() { return S_OK; }
    bool IsSystemUIDisplayed() { return false; }
    void SetProfileReadErrorCallback(void ( *Func)(LPVOID), LPVOID lpParam) {}

    int  SetDefaultOptionsCallback(int( *Func)(LPVOID, PROFILESETTINGS *, const int iPad), LPVOID lpParam) { return 0; }
    int  SetOldProfileVersionCallback(int( *Func)(LPVOID, unsigned char *, const unsigned short, const int), LPVOID lpParam) { return 0; }
    PROFILESETTINGS* GetDashboardProfileSettings(int iPad) {
        static PROFILESETTINGS settings = { 0, 50, 1, false };
        return &settings;
    }
    void WriteToProfile(int iQuadrant, bool bGameDefinedDataChanged=false, bool bOverride5MinuteLimitOnProfileWrites=false) {}
    void ForceQueuedProfileWrites(int iPad=255) {}
    void* GetGameDefinedProfileData(int iQuadrant) {
        static uint8_t s_gameData[4][1024] = {0};
        return s_gameData[iQuadrant & 3];
    }
    void ResetProfileProcessState() {}
    void Tick(void) {}

    void AwardAchievement(int iPad, int iAchievement) {}
    bool CanBeAwarded(int iPad, int id) { return true; }
    eAwardType GetAwardType(int id) { return eAwardType_Achievement; }
    void Award(int iPad, int id) {}
    void AwardGamerPic(int iPad, int iGamerPic) {}
    void AwardTheme(int iPad, int iTheme) {}
    void AwardAvatarItem(int iPad, int iAvatarItem) {}
    void SetCurrentGameActivity(int iPad, int activity, bool b = false) {}
    void DisplayFullVersionPurchase(bool b, int iPad, int upsellId) {}

private:
    int m_primaryPad;
    char m_gamertag[64];
    wchar_t m_displayName[64];
    int m_skinIndex;
};

extern C_4JProfile ProfileManager;
