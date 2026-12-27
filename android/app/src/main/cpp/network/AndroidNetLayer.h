// ==============================================================================
// AndroidNetLayer.h - POSIX Socket Networking Layer for Android/Quest 3
// Port of neoLegacy WinsockNetLayer to POSIX sockets for LAN multiplayer.
// ==============================================================================

#pragma once

#include <vector>
#include <sys/socket.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <poll.h>
#include <string.h>
#include <android/log.h>

#include "../stubs/AndroidTypes.h"

#define ANDROID_NET_DEFAULT_PORT 25565
#define ANDROID_NET_MAX_CLIENTS 255
#define ANDROID_SMALLID_REJECT 0xFF
#define ANDROID_NET_RECV_BUFFER_SIZE 65536
#define ANDROID_NET_MAX_PACKET_SIZE (4 * 1024 * 1024)
#define ANDROID_LAN_DISCOVERY_PORT 25566
#define ANDROID_LAN_BROADCAST_MAGIC 0x4D434C4E

#ifndef INVALID_SOCKET
#define INVALID_SOCKET (-1)
#endif
#ifndef SOCKET_ERROR
#define SOCKET_ERROR (-1)
#endif

typedef int NETSOCKET;

class Socket;

#pragma pack(push, 1)
struct AndroidLANBroadcast
{
    uint32_t magic;
    uint16_t netVersion;
    uint16_t gamePort;
    wchar_t hostName[32];
    uint8_t playerCount;
    uint8_t maxPlayers;
    uint32_t gameHostSettings;
    uint32_t texturePackParentId;
    uint8_t subTexturePackId;
    uint8_t isJoinable;
};
#pragma pack(pop)

struct AndroidLANSession
{
    char hostIP[64];
    int hostPort;
    wchar_t hostName[32];
    unsigned short netVersion;
    unsigned char playerCount;
    unsigned char maxPlayers;
    unsigned int gameHostSettings;
    unsigned int texturePackParentId;
    unsigned char subTexturePackId;
    bool isJoinable;
    uint32_t lastSeenTick;
};

struct AndroidRemoteConnection
{
    NETSOCKET tcpSocket;
    uint8_t smallId;
    HANDLE recvThread;
    volatile bool active;
};

class AndroidNetLayer
{
public:
    static bool Initialize();
    static void Shutdown();

    static bool HostGame(int port, const char* bindIp = nullptr);
    static bool JoinGame(const char* ip, int port);

    enum eJoinState
    {
        eJoinState_Idle,
        eJoinState_Connecting,
        eJoinState_Success,
        eJoinState_Failed,
        eJoinState_Rejected,
        eJoinState_Cancelled
    };
    static bool BeginJoinGame(const char* ip, int port);
    static void CancelJoinGame();
    static bool FinalizeJoin();
    static eJoinState GetJoinState();
    static int GetJoinAttempt();
    static int GetJoinMaxAttempts();
    static int GetJoinRejectReason();

    static bool SendToSmallId(uint8_t targetSmallId, const void* data, int dataSize);
    static bool SendOnSocket(NETSOCKET sock, const void* data, int dataSize);

    static bool IsHosting() { return s_isHost; }
    static bool IsConnected() { return s_connected; }
    static bool IsActive() { return s_active; }

    static uint8_t GetLocalSmallId() { return s_localSmallId; }
    static uint8_t GetHostSmallId() { return s_hostSmallId; }

    static NETSOCKET GetSocketForSmallId(uint8_t smallId);
    static void ClearSocketForSmallId(uint8_t smallId);

    static void HandleDataReceived(uint8_t fromSmallId, uint8_t toSmallId, unsigned char* data, unsigned int dataSize);

    static bool PopDisconnectedSmallId(uint8_t* outSmallId);
    static void PushFreeSmallId(uint8_t smallId);
    static void CloseConnectionBySmallId(uint8_t smallId);

    static bool StartAdvertising(int gamePort, const wchar_t* hostName, unsigned int gameSettings, unsigned int texPackId, unsigned char subTexId, unsigned short netVer);
    static void StopAdvertising();
    static void UpdateAdvertisePlayerCount(uint8_t count);
    static void UpdateAdvertiseMaxPlayers(uint8_t maxPlayers);
    static void UpdateAdvertiseJoinable(bool joinable);

    static bool StartDiscovery();
    static void StopDiscovery();
    static std::vector<AndroidLANSession> GetDiscoveredSessions();

    static int GetHostPort() { return s_hostGamePort; }

private:
    static DWORD WINAPI AcceptThreadProc(LPVOID param);
    static DWORD WINAPI RecvThreadProc(LPVOID param);
    static DWORD WINAPI ClientRecvThreadProc(LPVOID param);
    static DWORD WINAPI AdvertiseThreadProc(LPVOID param);
    static DWORD WINAPI DiscoveryThreadProc(LPVOID param);
    static DWORD WINAPI JoinThreadProc(LPVOID param);

    static NETSOCKET s_listenSocket;
    static NETSOCKET s_hostConnectionSocket;
    static HANDLE s_acceptThread;
    static HANDLE s_clientRecvThread;

    static bool s_isHost;
    static bool s_connected;
    static bool s_active;
    static bool s_initialized;

    static uint8_t s_localSmallId;
    static uint8_t s_hostSmallId;
    static unsigned int s_nextSmallId;

    static CRITICAL_SECTION s_sendLock;
    static CRITICAL_SECTION s_connectionsLock;

    static std::vector<AndroidRemoteConnection> s_connections;

    static NETSOCKET s_advertiseSock;
    static HANDLE s_advertiseThread;
    static volatile bool s_advertising;
    static AndroidLANBroadcast s_advertiseData;
    static CRITICAL_SECTION s_advertiseLock;
    static int s_hostGamePort;

    static NETSOCKET s_discoverySock;
    static HANDLE s_discoveryThread;
    static volatile bool s_discovering;
    static CRITICAL_SECTION s_discoveryLock;
    static std::vector<AndroidLANSession> s_discoveredSessions;

    static CRITICAL_SECTION s_disconnectLock;
    static std::vector<uint8_t> s_disconnectedSmallIds;

    static CRITICAL_SECTION s_freeSmallIdLock;
    static std::vector<uint8_t> s_freeSmallIds;
    static NETSOCKET s_smallIdToSocket[256];
    static CRITICAL_SECTION s_smallIdToSocketLock;

    static const int JOIN_MAX_ATTEMPTS = 3;
    static HANDLE s_joinThread;
    static volatile eJoinState s_joinState;
    static volatile int s_joinAttempt;
    static volatile bool s_joinCancel;
    static char s_joinIP[256];
    static int s_joinPort;
    static uint8_t s_joinAssignedSmallId;
    static int s_joinRejectReason;
};

extern bool g_AndroidMultiplayerHost;
extern bool g_AndroidMultiplayerJoin;
extern int g_AndroidMultiplayerPort;
extern char g_AndroidMultiplayerIP[256];
