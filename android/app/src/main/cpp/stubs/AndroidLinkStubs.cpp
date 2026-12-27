// ==============================================================================
// AndroidLinkStubs.cpp - Missing console platform & middleware linker stubs
// Meta Quest 3 VR standalone port
// ==============================================================================

#include "stdafx.h"
#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <atomic>

#include "extraX64.h"
#include "extraX64client.h"

#include "Exceptions.h"
#include "PSVita/Sentient/DynamicConfigurations.h"
#include "Common/Leaderboards/LeaderboardManager.h"

#include "Screen.h"
#include "TitleScreen.h"

#include "../network/AndroidNetLayer.h"
#include "Common/Network/PlatformNetworkManagerStub.h"
#include "DeathScreen.h"
#include "InBedChatScreen.h"
#include "ConfirmScreen.h"
#include "CreateWorldScreen.h"
#include "OptionsScreen.h"

// ------------------------------------------------------------------------------
// 1. Math & D3DX
// ------------------------------------------------------------------------------
D3DXVECTOR3::D3DXVECTOR3() : x(0.0f), y(0.0f), z(0.0f), pad(0.0f) {}
D3DXVECTOR3::D3DXVECTOR3(float _x, float _y, float _z) : x(_x), y(_y), z(_z), pad(0.0f) {}
D3DXVECTOR3& D3DXVECTOR3::operator += ( CONST D3DXVECTOR3& add ) {
    x += add.x; y += add.y; z += add.z;
    return *this;
}

// ------------------------------------------------------------------------------
// 2. Memory Section, SoundEngine, App, Config & Exceptions
// ------------------------------------------------------------------------------
void MemSect(int id) {}

int CMinecraftApp::GetTPConfigVal(WCHAR *pwchDataFile) { return 0; }

LeaderboardManager* LeaderboardManager::m_instance = nullptr;

DWORD MinecraftDynamicConfigurations::GetTrialTime() { return 1800; }

RuntimeException::RuntimeException(const wstring& information) {}

// ------------------------------------------------------------------------------
// 3. Screens Implementation (Providing real vtables & typeinfo)
// ------------------------------------------------------------------------------
#if 0
Random* TitleScreen::random = nullptr;
TitleScreen::TitleScreen() : vo(0.0f), multiplayerButton(nullptr) {}
void TitleScreen::init() {}
void TitleScreen::tick() {}
void TitleScreen::keyPressed(wchar_t eventCharacter, int eventKey) {}
void TitleScreen::buttonClicked(Button *button) {}
void TitleScreen::render(int xm, int ym, float a) {}

void DeathScreen::init() {}
void DeathScreen::keyPressed(char eventCharacter, int eventKey) {}
void DeathScreen::buttonClicked(Button *button) {}
void DeathScreen::render(int xm, int ym, float a) {}
bool DeathScreen::isPauseScreen() { return false; }
#endif

void InBedChatScreen::init() {}
void InBedChatScreen::removed() {}
void InBedChatScreen::keyPressed(wchar_t ch, int eventKey) {}
void InBedChatScreen::render(int xm, int ym, float a) {}
void InBedChatScreen::buttonClicked(Button *button) {}
void InBedChatScreen::sendWakeUp() {}

ConfirmScreen::ConfirmScreen(Screen *parent, const wstring& title1, const wstring& title2, int id)
    : parent(parent), title1(title1), title2(title2), yesButton(L"Yes"), noButton(L"No"), id(id) {}
ConfirmScreen::ConfirmScreen(Screen *parent, const wstring& title1, const wstring& title2, const wstring& yesButton, const wstring& noButton, int id)
    : parent(parent), title1(title1), title2(title2), yesButton(yesButton), noButton(noButton), id(id) {}
void ConfirmScreen::init() {}
void ConfirmScreen::buttonClicked(Button *button) {}
void ConfirmScreen::render(int xm, int ym, float a) {}

#if 0
CreateWorldScreen::CreateWorldScreen(Screen *lastScreen)
    : lastScreen(lastScreen), nameEdit(nullptr), seedEdit(nullptr), done(false) {}
void CreateWorldScreen::tick() {}
void CreateWorldScreen::init() {}
void CreateWorldScreen::updateResultFolder() {}
wstring CreateWorldScreen::findAvailableFolderName(LevelStorageSource *levelSource, const wstring& folder) { return folder; }
void CreateWorldScreen::removed() {}
void CreateWorldScreen::buttonClicked(Button *button) {}
void CreateWorldScreen::keyPressed(wchar_t ch, int eventKey) {}
void CreateWorldScreen::mouseClicked(int x, int y, int buttonNum) {}
void CreateWorldScreen::render(int xm, int ym, float a) {}
void CreateWorldScreen::tabPressed() {}

OptionsScreen::OptionsScreen(Screen *lastScreen, Options *options)
    : lastScreen(lastScreen), title(L"Options"), options(options) {}
void OptionsScreen::init() {}
void OptionsScreen::buttonClicked(Button *button) {}
void OptionsScreen::render(int xm, int ym, float a) {}
#endif

// ------------------------------------------------------------------------------
// 4. Xbox / QNet Networking & Identity Stubs (Out-of-line implementations)
// ------------------------------------------------------------------------------
bool IsEqualXUID(PlayerUID a, PlayerUID b) { return a == b; }
void PIXAddNamedCounter(int a, char *b, ...) {}

// Per-player metadata for multiplayer-aware QNet stubs
static uint8_t s_qnetSmallIds[MINECRAFT_NET_MAX_PLAYERS] = {};
static bool s_qnetPlayerLocal[MINECRAFT_NET_MAX_PLAYERS] = {};
static bool s_qnetPlayerHost[MINECRAFT_NET_MAX_PLAYERS] = {};
static bool s_qnetPlayerActive[MINECRAFT_NET_MAX_PLAYERS] = {};
static wchar_t s_qnetGamertags[MINECRAFT_NET_MAX_PLAYERS][32] = {};

BYTE IQNetPlayer::GetSmallId() {
    ptrdiff_t idx = this - &IQNet::m_player[0];
    if (idx >= 0 && idx < MINECRAFT_NET_MAX_PLAYERS) return s_qnetSmallIds[idx];
    return 0;
}
void IQNetPlayer::SendData(IQNetPlayer *player, const void *pvData, DWORD dwDataSize, DWORD dwFlags) {
    uint8_t targetSmallId = player->GetSmallId();
    AndroidNetLayer::SendToSmallId(targetSmallId, pvData, (int)dwDataSize);
}
bool IQNetPlayer::IsSameSystem(IQNetPlayer *player) {
    ptrdiff_t myIdx = this - &IQNet::m_player[0];
    ptrdiff_t theirIdx = player - &IQNet::m_player[0];
    return s_qnetPlayerLocal[myIdx] && s_qnetPlayerLocal[theirIdx];
}
DWORD IQNetPlayer::GetSendQueueSize( IQNetPlayer *player, DWORD dwFlags ) { return 0; }
DWORD IQNetPlayer::GetCurrentRtt() { return 0; }
bool IQNetPlayer::IsHost() {
    ptrdiff_t idx = this - &IQNet::m_player[0];
    if (idx >= 0 && idx < MINECRAFT_NET_MAX_PLAYERS) return s_qnetPlayerHost[idx];
    return false;
}
bool IQNetPlayer::IsGuest() { return false; }
bool IQNetPlayer::IsLocal() {
    ptrdiff_t idx = this - &IQNet::m_player[0];
    if (idx >= 0 && idx < MINECRAFT_NET_MAX_PLAYERS) return s_qnetPlayerLocal[idx];
    return true;
}
PlayerUID IQNetPlayer::GetXuid() {
    ptrdiff_t idx = this - &IQNet::m_player[0];
    return (PlayerUID)(10001ULL + idx);
}
LPCWSTR IQNetPlayer::GetGamertag() {
    ptrdiff_t idx = this - &IQNet::m_player[0];
    if (idx >= 0 && idx < MINECRAFT_NET_MAX_PLAYERS && s_qnetGamertags[idx][0] != 0)
        return s_qnetGamertags[idx];
    static const wchar_t* tag = L"Player";
    return tag;
}
int IQNetPlayer::GetSessionIndex() { return 0; }
bool IQNetPlayer::IsTalking() { return false; }
bool IQNetPlayer::IsMutedByLocalUser(DWORD dwUserIndex) { return false; }
bool IQNetPlayer::HasVoice() { return false; }
bool IQNetPlayer::HasCamera() { return false; }
int IQNetPlayer::GetUserIndex() {
    ptrdiff_t idx = this - &IQNet::m_player[0];
    if (idx >= 0 && idx < XUSER_MAX_COUNT) return (int)idx;
    return 0;
}
void IQNetPlayer::SetCustomDataValue(ULONG_PTR ulpCustomDataValue) { m_customData = ulpCustomDataValue; }
ULONG_PTR IQNetPlayer::GetCustomDataValue() { return m_customData; }

static bool s_bQNetStubGameRunning = false;
static bool s_bQNetIsHosting = true;
static DWORD s_qnetPlayerCount = 1;

IQNetPlayer IQNet::m_player[MINECRAFT_NET_MAX_PLAYERS];
DWORD IQNet::s_playerCount = 1;
bool IQNet::s_isHosting = true;
HRESULT IQNet::AddLocalPlayerByUserIndex(DWORD dwUserIndex) { return 0; }
IQNetPlayer *IQNet::GetHostPlayer() { return &m_player[0]; }
IQNetPlayer *IQNet::GetLocalPlayerByUserIndex(DWORD dwUserIndex) { return &m_player[dwUserIndex < (DWORD)XUSER_MAX_COUNT ? dwUserIndex : 0]; }
IQNetPlayer *IQNet::GetPlayerByIndex(DWORD dwPlayerIndex) {
    if (dwPlayerIndex < (DWORD)MINECRAFT_NET_MAX_PLAYERS) return &m_player[dwPlayerIndex];
    return &m_player[0];
}
IQNetPlayer *IQNet::GetPlayerBySmallId(BYTE SmallId) {
    for (int i = 0; i < MINECRAFT_NET_MAX_PLAYERS; i++) {
        if (s_qnetPlayerActive[i] && s_qnetSmallIds[i] == SmallId)
            return &m_player[i];
    }
    return nullptr;
}
IQNetPlayer *IQNet::GetPlayerByXuid(PlayerUID xuid) {
    for (int i = 0; i < MINECRAFT_NET_MAX_PLAYERS; i++) {
        if (s_qnetPlayerActive[i] && (PlayerUID)(10001ULL + i) == xuid)
            return &m_player[i];
    }
    return &m_player[0];
}
DWORD IQNet::GetPlayerCount() { return s_playerCount; }
QNET_STATE IQNet::GetState() { return s_bQNetStubGameRunning ? QNET_STATE_GAME_PLAY : QNET_STATE_IDLE; }
bool IQNet::IsHost() { return s_isHosting; }
HRESULT IQNet::JoinGameFromInviteInfo(DWORD dwUserIndex, DWORD dwUserMask, const INVITE_INFO *pInviteInfo) { return 0; }
void IQNet::HostGame() {
    s_bQNetStubGameRunning = true;
    s_bQNetIsHosting = true;
    s_isHosting = true;
    // Setup local host player (pad 0)
    s_qnetSmallIds[0] = 0;
    s_qnetPlayerLocal[0] = true;
    s_qnetPlayerHost[0] = true;
    s_qnetPlayerActive[0] = true;
    s_qnetPlayerCount = 1;
    s_playerCount = 1;
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[QNET] HostGame called, state -> QNET_STATE_GAME_PLAY");
}
void IQNet::ClientJoinGame() {
    s_bQNetStubGameRunning = true;
    s_bQNetIsHosting = false;
    s_isHosting = false;
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[QNET] ClientJoinGame called");
}
void IQNet::EndGame() {
    s_bQNetStubGameRunning = false;
    // Reset all remote players
    for (int i = XUSER_MAX_COUNT; i < MINECRAFT_NET_MAX_PLAYERS; i++) {
        s_qnetPlayerActive[i] = false;
    }
    s_qnetPlayerCount = 1;
    s_playerCount = 1;
    s_isHosting = false;
    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[QNET] EndGame called, state -> QNET_STATE_IDLE");
}

QNET_STATE _iQNetStubState = QNET_STATE_IDLE;

void Android_SetupRemoteQNetPlayer(uint8_t smallId) {
    int slot = -1;
    for (int i = XUSER_MAX_COUNT; i < MINECRAFT_NET_MAX_PLAYERS; i++) {
        if (!s_qnetPlayerActive[i]) { slot = i; break; }
    }
    if (slot < 0) {
        __android_log_print(ANDROID_LOG_ERROR, "MCLegacy", "[QNET] No free slot for remote player smallId=%d", smallId);
        return;
    }
    s_qnetSmallIds[slot] = smallId;
    s_qnetPlayerLocal[slot] = false;
    s_qnetPlayerHost[slot] = false;
    s_qnetPlayerActive[slot] = true;
    swprintf(s_qnetGamertags[slot], 32, L"Player_%d", smallId);
    s_qnetPlayerCount++;
    IQNet::s_playerCount = s_qnetPlayerCount;

    extern CPlatformNetworkManagerStub* g_pPlatformNetworkManager;
    if (g_pPlatformNetworkManager) {
        g_pPlatformNetworkManager->NotifyPlayerJoined(&IQNet::m_player[slot]);
    }

    __android_log_print(ANDROID_LOG_INFO, "MCLegacy", "[QNET] Remote player added: slot=%d, smallId=%d", slot, smallId);
}

// ------------------------------------------------------------------------------
// 5. Xbox Memory, Compression & System APIs (Standard C++ mangling)
// ------------------------------------------------------------------------------
void XMemCpy(void *a, const void *b, unsigned long s) { memcpy(a, b, s); }
void XMemSet(void *a, int t, unsigned long s) { memset(a, t, s); }
void XMemSet128(void *a, int t, unsigned long s) { memset(a, t, s); }
void* XPhysicalAlloc(unsigned long a, unsigned long b, unsigned long c, unsigned int d) { return malloc(a); }
void XPhysicalFree(void *a) { free(a); }

HRESULT XMemCompress(XMEMCOMPRESSION_CONTEXT Context, VOID *pDestination, SIZE_T *pDestSize, CONST VOID *pSource, SIZE_T SrcSize) {
    memcpy(pDestination, pSource, SrcSize);
    if (pDestSize) *pDestSize = SrcSize;
    return 0; // S_OK
}
HRESULT XMemDecompress(XMEMDECOMPRESSION_CONTEXT Context, VOID *pDestination, SIZE_T *pDestSize, CONST VOID *pSource, SIZE_T SrcSize) {
    memcpy(pDestination, pSource, SrcSize);
    if (pDestSize) *pDestSize = SrcSize;
    return 0; // S_OK
}
HRESULT XMemCreateCompressionContext(XMEMCODEC_TYPE CodecType, CONST VOID *pCodecParams, DWORD Flags, XMEMCOMPRESSION_CONTEXT *pContext) {
    if (pContext) *pContext = (XMEMCOMPRESSION_CONTEXT)1;
    return 0;
}
HRESULT XMemCreateDecompressionContext(XMEMCODEC_TYPE CodecType, CONST VOID *pCodecParams, DWORD Flags, XMEMDECOMPRESSION_CONTEXT *pContext) {
    if (pContext) *pContext = (XMEMDECOMPRESSION_CONTEXT)1;
    return 0;
}
void XMemDestroyCompressionContext(XMEMCOMPRESSION_CONTEXT Context) {}
void XMemDestroyDecompressionContext(XMEMDECOMPRESSION_CONTEXT Context) {}

static std::atomic<DWORD> s_androidSystemLanguage{XC_LANGUAGE_ENGLISH};
static std::atomic<DWORD> s_androidSystemLocale{XC_LOCALE_UNITED_STATES};
static std::atomic<DWORD> s_androidLanguageOverride{0};
static std::atomic<DWORD> s_androidLocaleOverride{0};

void AndroidSetSystemLocale(const char* language, const char* country) {
    char lang[3] = {0, 0, 0};
    char region[3] = {0, 0, 0};
    if (language) {
        lang[0] = static_cast<char>(tolower(static_cast<unsigned char>(language[0])));
        lang[1] = static_cast<char>(tolower(static_cast<unsigned char>(language[1])));
    }
    if (country) {
        region[0] = static_cast<char>(toupper(static_cast<unsigned char>(country[0])));
        region[1] = static_cast<char>(toupper(static_cast<unsigned char>(country[1])));
    }

    DWORD systemLanguage = XC_LANGUAGE_ENGLISH;
    if (strcmp(lang, "ja") == 0) systemLanguage = XC_LANGUAGE_JAPANESE;
    else if (strcmp(lang, "de") == 0) systemLanguage = XC_LANGUAGE_GERMAN;
    else if (strcmp(lang, "fr") == 0) systemLanguage = XC_LANGUAGE_FRENCH;
    else if (strcmp(lang, "es") == 0) systemLanguage = XC_LANGUAGE_SPANISH;
    else if (strcmp(lang, "it") == 0) systemLanguage = XC_LANGUAGE_ITALIAN;
    else if (strcmp(lang, "ko") == 0) systemLanguage = XC_LANGUAGE_KOREAN;
    else if (strcmp(lang, "zh") == 0)
        systemLanguage = (strcmp(region, "CN") == 0 || strcmp(region, "SG") == 0)
            ? XC_LANGUAGE_SCHINESE : XC_LANGUAGE_TCHINESE;
    else if (strcmp(lang, "pt") == 0) systemLanguage = XC_LANGUAGE_PORTUGUESE;
    else if (strcmp(lang, "pl") == 0) systemLanguage = XC_LANGUAGE_POLISH;
    else if (strcmp(lang, "ru") == 0) systemLanguage = XC_LANGUAGE_RUSSIAN;
    else if (strcmp(lang, "nl") == 0) systemLanguage = XC_LANGUAGE_DUTCH;
    else if (strcmp(lang, "fi") == 0) systemLanguage = XC_LANGUAGE_FINISH;
    else if (strcmp(lang, "sv") == 0) systemLanguage = XC_LANGUAGE_SWEDISH;
    else if (strcmp(lang, "da") == 0) systemLanguage = XC_LANGUAGE_DANISH;
    else if (strcmp(lang, "nb") == 0 || strcmp(lang, "no") == 0) systemLanguage = XC_LANGUAGE_BNORWEGIAN;
    else if (strcmp(lang, "tr") == 0) systemLanguage = XC_LANGUAGE_TURKISH;
    else if (strcmp(lang, "el") == 0) systemLanguage = XC_LANGUAGE_GREEK;

    DWORD systemLocale = XC_LOCALE_UNITED_STATES;
    if (strcmp(region, "PL") == 0) systemLocale = XC_LOCALE_POLAND;
    else if (strcmp(region, "GB") == 0) systemLocale = XC_LOCALE_GREAT_BRITAIN;
    else if (strcmp(region, "CA") == 0) systemLocale = XC_LOCALE_CANADA;
    else if (strcmp(region, "AU") == 0) systemLocale = XC_LOCALE_AUSTRALIA;
    else if (strcmp(region, "NZ") == 0) systemLocale = XC_LOCALE_NEW_ZEALAND;
    else if (strcmp(region, "IE") == 0) systemLocale = XC_LOCALE_IRELAND;
    else if (strcmp(region, "DE") == 0) systemLocale = XC_LOCALE_GERMANY;
    else if (strcmp(region, "AT") == 0) systemLocale = XC_LOCALE_AUSTRIA;
    else if (strcmp(region, "CH") == 0) systemLocale = XC_LOCALE_SWITZERLAND;
    else if (strcmp(region, "FR") == 0) systemLocale = XC_LOCALE_FRANCE;
    else if (strcmp(region, "ES") == 0) systemLocale = XC_LOCALE_SPAIN;
    else if (strcmp(region, "MX") == 0) systemLocale = XC_LOCALE_MEXICO;
    else if (strcmp(region, "BR") == 0) systemLocale = XC_LOCALE_BRAZIL;
    else if (strcmp(region, "PT") == 0) systemLocale = XC_LOCALE_PORTUGAL;
    else if (strcmp(region, "IT") == 0) systemLocale = XC_LOCALE_ITALY;
    else if (strcmp(region, "JP") == 0) systemLocale = XC_LOCALE_JAPAN;
    else if (strcmp(region, "KR") == 0) systemLocale = XC_LOCALE_KOREA;
    else if (strcmp(region, "TW") == 0) systemLocale = XC_LOCALE_TAIWAN;
    else if (strcmp(region, "CN") == 0) systemLocale = XC_LOCALE_CHINA;
    else if (strcmp(region, "HK") == 0) systemLocale = XC_LOCALE_HONG_KONG;
    else if (strcmp(region, "SG") == 0) systemLocale = XC_LOCALE_SINGAPORE;
    else if (strcmp(region, "RU") == 0) systemLocale = XC_LOCALE_RUSSIAN_FEDERATION;
    else if (strcmp(region, "NL") == 0) systemLocale = XC_LOCALE_NETHERLANDS;
    else if (strcmp(region, "FI") == 0) systemLocale = XC_LOCALE_FINLAND;
    else if (strcmp(region, "SE") == 0) systemLocale = XC_LOCALE_SWEDEN;
    else if (strcmp(region, "DK") == 0) systemLocale = XC_LOCALE_DENMARK;
    else if (strcmp(region, "NO") == 0) systemLocale = XC_LOCALE_NORWAY;
    else if (strcmp(region, "TR") == 0) systemLocale = XC_LOCALE_TURKEY;
    else if (strcmp(region, "GR") == 0) systemLocale = XC_LOCALE_GREECE;

    s_androidSystemLanguage.store(systemLanguage, std::memory_order_release);
    s_androidSystemLocale.store(systemLocale, std::memory_order_release);
}

void AndroidSetLanguageOverride(DWORD language, DWORD locale) {
    s_androidLocaleOverride.store(locale, std::memory_order_release);
    s_androidLanguageOverride.store(language, std::memory_order_release);
}

DWORD XGetLanguage() {
    const DWORD overrideLanguage = s_androidLanguageOverride.load(std::memory_order_acquire);
    return overrideLanguage ? overrideLanguage : s_androidSystemLanguage.load(std::memory_order_acquire);
}

DWORD XGetLocale() {
    const DWORD overrideLanguage = s_androidLanguageOverride.load(std::memory_order_acquire);
    if (overrideLanguage) {
        const DWORD overrideLocale = s_androidLocaleOverride.load(std::memory_order_acquire);
        if (overrideLocale) return overrideLocale;
    }
    return s_androidSystemLocale.load(std::memory_order_acquire);
}
DWORD XEnableGuestSignin(BOOL fEnable) { return 0; }
DWORD XUserGetSigninInfo(DWORD dwUserIndex, DWORD dwFlags, PXUSER_SIGNIN_INFO pSigninInfo) { return 0; }
HRESULT XPartyGetUserList(XPARTY_USER_LIST *pUserList) { return 0; }
void XSetThreadProcessor(HANDLE a, int b) {}
void XShowAchievementsUI(int i) {}
DWORD XBackgroundDownloadSetMode(XBACKGROUND_DOWNLOAD_MODE Mode) { return 0; }

// ------------------------------------------------------------------------------
// 6. RAD Game Tools Iggy UI Middleware is implemented in IggyShim.cpp
// ------------------------------------------------------------------------------
