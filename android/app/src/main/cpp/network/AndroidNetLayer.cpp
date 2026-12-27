// ==============================================================================
// AndroidNetLayer.cpp - POSIX Socket Networking for Android/Quest 3
// Port of neoLegacy WinsockNetLayer using POSIX sockets + pthreads
// ==============================================================================

#include "AndroidNetLayer.h"
#include "../stubs/AndroidTypes.h"
// Pull in std containers and Android compat types before any game headers
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <memory>
#include <string>
// Must include extraX64.h before any game headers that need IQNetPlayer/INVITE_INFO
#include "extraX64.h"
#include "extraX64client.h"
#include "ArrayWithLength.h"
#include "Common/Network/GameNetworkManager.h"
#include "Common/Network/NetworkPlayerInterface.h"
#include "Socket.h"

// Defined in AndroidLinkStubs.cpp — sets up per-player QNet state for a new remote player
extern void Android_SetupRemoteQNetPlayer(uint8_t smallId);

#define NET_TAG "MCNet"
#define NET_LOG(...) __android_log_print(ANDROID_LOG_INFO, NET_TAG, __VA_ARGS__)
#define NET_ERR(...) __android_log_print(ANDROID_LOG_ERROR, NET_TAG, __VA_ARGS__)

static bool RecvExact(NETSOCKET sock, uint8_t* buf, int len)
{
    int totalRecv = 0;
    while (totalRecv < len)
    {
        int r = recv(sock, (char*)buf + totalRecv, len - totalRecv, 0);
        if (r <= 0) return false;
        totalRecv += r;
    }
    return true;
}

static void SendRejectWithReason(NETSOCKET clientSocket, int reason)
{
    uint8_t buf[6];
    buf[0] = ANDROID_SMALLID_REJECT;
    buf[1] = 255;
    buf[2] = (uint8_t)((reason >> 24) & 0xff);
    buf[3] = (uint8_t)((reason >> 16) & 0xff);
    buf[4] = (uint8_t)((reason >> 8) & 0xff);
    buf[5] = (uint8_t)(reason & 0xff);
    send(clientSocket, (const char*)buf, sizeof(buf), 0);
}

// Static member definitions
NETSOCKET AndroidNetLayer::s_listenSocket = INVALID_SOCKET;
NETSOCKET AndroidNetLayer::s_hostConnectionSocket = INVALID_SOCKET;
HANDLE AndroidNetLayer::s_acceptThread = nullptr;
HANDLE AndroidNetLayer::s_clientRecvThread = nullptr;

bool AndroidNetLayer::s_isHost = false;
bool AndroidNetLayer::s_connected = false;
bool AndroidNetLayer::s_active = false;
bool AndroidNetLayer::s_initialized = false;

uint8_t AndroidNetLayer::s_localSmallId = 0;
uint8_t AndroidNetLayer::s_hostSmallId = 0;
unsigned int AndroidNetLayer::s_nextSmallId = XUSER_MAX_COUNT;

CRITICAL_SECTION AndroidNetLayer::s_sendLock;
CRITICAL_SECTION AndroidNetLayer::s_connectionsLock;

std::vector<AndroidRemoteConnection> AndroidNetLayer::s_connections;

NETSOCKET AndroidNetLayer::s_advertiseSock = INVALID_SOCKET;
HANDLE AndroidNetLayer::s_advertiseThread = nullptr;
volatile bool AndroidNetLayer::s_advertising = false;
AndroidLANBroadcast AndroidNetLayer::s_advertiseData = {};
CRITICAL_SECTION AndroidNetLayer::s_advertiseLock;
int AndroidNetLayer::s_hostGamePort = ANDROID_NET_DEFAULT_PORT;

NETSOCKET AndroidNetLayer::s_discoverySock = INVALID_SOCKET;
HANDLE AndroidNetLayer::s_discoveryThread = nullptr;
volatile bool AndroidNetLayer::s_discovering = false;
CRITICAL_SECTION AndroidNetLayer::s_discoveryLock;
std::vector<AndroidLANSession> AndroidNetLayer::s_discoveredSessions;

CRITICAL_SECTION AndroidNetLayer::s_disconnectLock;
std::vector<uint8_t> AndroidNetLayer::s_disconnectedSmallIds;

CRITICAL_SECTION AndroidNetLayer::s_freeSmallIdLock;
std::vector<uint8_t> AndroidNetLayer::s_freeSmallIds;
NETSOCKET AndroidNetLayer::s_smallIdToSocket[256];
CRITICAL_SECTION AndroidNetLayer::s_smallIdToSocketLock;

HANDLE AndroidNetLayer::s_joinThread = nullptr;
volatile AndroidNetLayer::eJoinState AndroidNetLayer::s_joinState = AndroidNetLayer::eJoinState_Idle;
volatile int AndroidNetLayer::s_joinAttempt = 0;
volatile bool AndroidNetLayer::s_joinCancel = false;
char AndroidNetLayer::s_joinIP[256] = {};
int AndroidNetLayer::s_joinPort = 0;
uint8_t AndroidNetLayer::s_joinAssignedSmallId = 0;
int AndroidNetLayer::s_joinRejectReason = 0;

bool g_AndroidMultiplayerHost = false;
bool g_AndroidMultiplayerJoin = false;
int g_AndroidMultiplayerPort = ANDROID_NET_DEFAULT_PORT;
char g_AndroidMultiplayerIP[256] = "127.0.0.1";

bool AndroidNetLayer::Initialize()
{
    if (s_initialized) return true;

    InitializeCriticalSection(&s_sendLock);
    InitializeCriticalSection(&s_connectionsLock);
    InitializeCriticalSection(&s_advertiseLock);
    InitializeCriticalSection(&s_discoveryLock);
    InitializeCriticalSection(&s_disconnectLock);
    InitializeCriticalSection(&s_freeSmallIdLock);
    InitializeCriticalSection(&s_smallIdToSocketLock);

    for (int i = 0; i < 256; i++)
        s_smallIdToSocket[i] = INVALID_SOCKET;

    s_initialized = true;
    StartDiscovery();

    NET_LOG("AndroidNetLayer initialized");
    return true;
}

void AndroidNetLayer::Shutdown()
{
    StopAdvertising();
    StopDiscovery();

    s_joinCancel = true;
    if (s_joinThread != nullptr)
    {
        WaitForSingleObject(s_joinThread, 5000);
        CloseHandle(s_joinThread);
        s_joinThread = nullptr;
    }
    s_joinState = eJoinState_Idle;

    s_active = false;
    s_connected = false;

    if (s_listenSocket != INVALID_SOCKET)
    {
        close(s_listenSocket);
        s_listenSocket = INVALID_SOCKET;
    }

    if (s_hostConnectionSocket != INVALID_SOCKET)
    {
        close(s_hostConnectionSocket);
        s_hostConnectionSocket = INVALID_SOCKET;
    }

    if (s_acceptThread != nullptr)
    {
        WaitForSingleObject(s_acceptThread, 2000);
        CloseHandle(s_acceptThread);
        s_acceptThread = nullptr;
    }

    std::vector<HANDLE> recvThreads;
    EnterCriticalSection(&s_connectionsLock);
    for (size_t i = 0; i < s_connections.size(); i++)
    {
        s_connections[i].active = false;
        if (s_connections[i].tcpSocket != INVALID_SOCKET)
        {
            close(s_connections[i].tcpSocket);
            s_connections[i].tcpSocket = INVALID_SOCKET;
        }
        if (s_connections[i].recvThread != nullptr)
        {
            recvThreads.push_back(s_connections[i].recvThread);
            s_connections[i].recvThread = nullptr;
        }
    }
    LeaveCriticalSection(&s_connectionsLock);

    for (size_t i = 0; i < recvThreads.size(); i++)
    {
        WaitForSingleObject(recvThreads[i], 2000);
        CloseHandle(recvThreads[i]);
    }

    EnterCriticalSection(&s_connectionsLock);
    s_connections.clear();
    LeaveCriticalSection(&s_connectionsLock);

    if (s_clientRecvThread != nullptr)
    {
        WaitForSingleObject(s_clientRecvThread, 2000);
        CloseHandle(s_clientRecvThread);
        s_clientRecvThread = nullptr;
    }

    if (s_initialized)
    {
        EnterCriticalSection(&s_disconnectLock);
        s_disconnectedSmallIds.clear();
        LeaveCriticalSection(&s_disconnectLock);

        EnterCriticalSection(&s_freeSmallIdLock);
        s_freeSmallIds.clear();
        LeaveCriticalSection(&s_freeSmallIdLock);

        DeleteCriticalSection(&s_sendLock);
        DeleteCriticalSection(&s_connectionsLock);
        DeleteCriticalSection(&s_advertiseLock);
        DeleteCriticalSection(&s_discoveryLock);
        DeleteCriticalSection(&s_disconnectLock);
        DeleteCriticalSection(&s_freeSmallIdLock);
        DeleteCriticalSection(&s_smallIdToSocketLock);
        s_initialized = false;
    }

    NET_LOG("AndroidNetLayer shutdown");
}

bool AndroidNetLayer::HostGame(int port, const char* bindIp)
{
    if (!s_initialized && !Initialize()) return false;

    s_isHost = true;
    s_localSmallId = 0;
    s_hostSmallId = 0;
    s_nextSmallId = XUSER_MAX_COUNT;
    s_hostGamePort = port;

    EnterCriticalSection(&s_freeSmallIdLock);
    s_freeSmallIds.clear();
    LeaveCriticalSection(&s_freeSmallIdLock);
    EnterCriticalSection(&s_smallIdToSocketLock);
    for (int i = 0; i < 256; i++)
        s_smallIdToSocket[i] = INVALID_SOCKET;
    LeaveCriticalSection(&s_smallIdToSocketLock);

    struct addrinfo hints = {};
    struct addrinfo* result = nullptr;

    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    hints.ai_flags = (bindIp == nullptr || bindIp[0] == 0) ? AI_PASSIVE : 0;

    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", port);

    const char* resolvedBindIp = (bindIp != nullptr && bindIp[0] != 0) ? bindIp : nullptr;
    int iResult = getaddrinfo(resolvedBindIp, portStr, &hints, &result);
    if (iResult != 0)
    {
        NET_ERR("getaddrinfo failed for %s:%d - %d", resolvedBindIp ? resolvedBindIp : "*", port, iResult);
        return false;
    }

    s_listenSocket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (s_listenSocket == INVALID_SOCKET)
    {
        NET_ERR("socket() failed: %s", strerror(errno));
        freeaddrinfo(result);
        return false;
    }

    int opt = 1;
    setsockopt(s_listenSocket, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    iResult = ::bind(s_listenSocket, result->ai_addr, result->ai_addrlen);
    freeaddrinfo(result);
    if (iResult < 0)
    {
        NET_ERR("bind() failed: %s", strerror(errno));
        close(s_listenSocket);
        s_listenSocket = INVALID_SOCKET;
        return false;
    }

    iResult = listen(s_listenSocket, SOMAXCONN);
    if (iResult < 0)
    {
        NET_ERR("listen() failed: %s", strerror(errno));
        close(s_listenSocket);
        s_listenSocket = INVALID_SOCKET;
        return false;
    }

    s_active = true;
    s_connected = true;

    s_acceptThread = CreateThread(nullptr, 0, AcceptThreadProc, nullptr, 0, nullptr);

    NET_LOG("Hosting on %s:%d", resolvedBindIp ? resolvedBindIp : "*", port);
    return true;
}

bool AndroidNetLayer::JoinGame(const char* ip, int port)
{
    if (!s_initialized && !Initialize()) return false;

    s_isHost = false;
    s_hostSmallId = 0;
    s_connected = false;
    s_active = false;

    if (s_hostConnectionSocket != INVALID_SOCKET)
    {
        close(s_hostConnectionSocket);
        s_hostConnectionSocket = INVALID_SOCKET;
    }

    if (s_clientRecvThread != nullptr)
    {
        WaitForSingleObject(s_clientRecvThread, 5000);
        CloseHandle(s_clientRecvThread);
        s_clientRecvThread = nullptr;
    }

    struct addrinfo hints = {};
    struct addrinfo* result = nullptr;

    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", port);

    int iResult = getaddrinfo(ip, portStr, &hints, &result);
    if (iResult != 0)
    {
        NET_ERR("getaddrinfo failed for %s:%d - %d", ip, port, iResult);
        return false;
    }

    bool connected = false;
    uint8_t assignedSmallId = 0;
    const int maxAttempts = 3;
    const int connectTimeoutSec = 5;

    for (int attempt = 0; attempt < maxAttempts; ++attempt)
    {
        if (s_joinCancel) break;

        s_hostConnectionSocket = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
        if (s_hostConnectionSocket == INVALID_SOCKET) break;

        int noDelay = 1;
        setsockopt(s_hostConnectionSocket, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));

        // Non-blocking connect with poll() timeout
        int flags = fcntl(s_hostConnectionSocket, F_GETFL, 0);
        fcntl(s_hostConnectionSocket, F_SETFL, flags | O_NONBLOCK);

        iResult = connect(s_hostConnectionSocket, result->ai_addr, result->ai_addrlen);
        if (iResult < 0 && errno == EINPROGRESS)
        {
            struct pollfd pfd;
            pfd.fd = s_hostConnectionSocket;
            pfd.events = POLLOUT;
            int pollResult = poll(&pfd, 1, connectTimeoutSec * 1000);
            if (pollResult <= 0 || (pfd.revents & POLLERR))
            {
                NET_LOG("connect() to %s:%d timed out (attempt %d/%d)", ip, port, attempt + 1, maxAttempts);
                close(s_hostConnectionSocket);
                s_hostConnectionSocket = INVALID_SOCKET;
                continue;
            }
            int sockErr = 0;
            socklen_t errLen = sizeof(sockErr);
            getsockopt(s_hostConnectionSocket, SOL_SOCKET, SO_ERROR, &sockErr, &errLen);
            if (sockErr != 0)
            {
                NET_LOG("connect() to %s:%d failed (attempt %d/%d): %s", ip, port, attempt + 1, maxAttempts, strerror(sockErr));
                close(s_hostConnectionSocket);
                s_hostConnectionSocket = INVALID_SOCKET;
                continue;
            }
        }
        else if (iResult < 0)
        {
            NET_LOG("connect() to %s:%d failed (attempt %d/%d): %s", ip, port, attempt + 1, maxAttempts, strerror(errno));
            close(s_hostConnectionSocket);
            s_hostConnectionSocket = INVALID_SOCKET;
            usleep(200000);
            continue;
        }

        // Restore blocking mode
        fcntl(s_hostConnectionSocket, F_SETFL, flags);

        // Set recv timeout for handshake
        struct timeval tv;
        tv.tv_sec = connectTimeoutSec;
        tv.tv_usec = 0;
        setsockopt(s_hostConnectionSocket, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        uint8_t assignBuf[1];
        int bytesRecv = recv(s_hostConnectionSocket, (char*)assignBuf, 1, 0);
        if (bytesRecv != 1)
        {
            NET_LOG("Failed to receive smallId from host (attempt %d/%d)", attempt + 1, maxAttempts);
            close(s_hostConnectionSocket);
            s_hostConnectionSocket = INVALID_SOCKET;
            continue;
        }

        if (assignBuf[0] == ANDROID_SMALLID_REJECT)
        {
            uint8_t rejectBuf[5];
            if (!RecvExact(s_hostConnectionSocket, rejectBuf, 5))
            {
                close(s_hostConnectionSocket);
                s_hostConnectionSocket = INVALID_SOCKET;
                continue;
            }
            int reason = ((rejectBuf[1] & 0xff) << 24) | ((rejectBuf[2] & 0xff) << 16) |
                ((rejectBuf[3] & 0xff) << 8) | (rejectBuf[4] & 0xff);
            NET_LOG("Connection rejected, reason: %d", reason);
            close(s_hostConnectionSocket);
            s_hostConnectionSocket = INVALID_SOCKET;
            freeaddrinfo(result);
            return false;
        }

        assignedSmallId = assignBuf[0];
        connected = true;
        break;
    }
    freeaddrinfo(result);

    if (!connected) return false;

    // Clear recv timeout
    struct timeval noTimeout = {0, 0};
    setsockopt(s_hostConnectionSocket, SOL_SOCKET, SO_RCVTIMEO, &noTimeout, sizeof(noTimeout));

    s_localSmallId = assignedSmallId;

    strncpy(g_AndroidMultiplayerIP, ip, sizeof(g_AndroidMultiplayerIP) - 1);
    g_AndroidMultiplayerPort = port;

    NET_LOG("Connected to %s:%d, assigned smallId=%d", ip, port, s_localSmallId);

    s_active = true;
    s_connected = true;

    s_clientRecvThread = CreateThread(nullptr, 0, ClientRecvThreadProc, nullptr, 0, nullptr);

    return true;
}

bool AndroidNetLayer::BeginJoinGame(const char* ip, int port)
{
    if (!s_initialized && !Initialize()) return false;

    CancelJoinGame();
    if (s_joinThread != nullptr)
    {
        WaitForSingleObject(s_joinThread, 5000);
        CloseHandle(s_joinThread);
        s_joinThread = nullptr;
    }

    s_isHost = false;
    s_hostSmallId = 0;
    s_connected = false;
    s_active = false;

    if (s_hostConnectionSocket != INVALID_SOCKET)
    {
        close(s_hostConnectionSocket);
        s_hostConnectionSocket = INVALID_SOCKET;
    }

    if (s_clientRecvThread != nullptr)
    {
        WaitForSingleObject(s_clientRecvThread, 5000);
        CloseHandle(s_clientRecvThread);
        s_clientRecvThread = nullptr;
    }

    strncpy(s_joinIP, ip, sizeof(s_joinIP) - 1);
    s_joinIP[sizeof(s_joinIP) - 1] = '\0';
    s_joinPort = port;
    s_joinAttempt = 0;
    s_joinCancel = false;
    s_joinAssignedSmallId = 0;
    s_joinRejectReason = 0;
    s_joinState = eJoinState_Connecting;

    s_joinThread = CreateThread(nullptr, 0, JoinThreadProc, nullptr, 0, nullptr);
    if (s_joinThread == nullptr)
    {
        s_joinState = eJoinState_Failed;
        return false;
    }
    return true;
}

DWORD WINAPI AndroidNetLayer::JoinThreadProc(LPVOID param)
{
    struct addrinfo hints = {}, *result = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;

    char portStr[16];
    snprintf(portStr, sizeof(portStr), "%d", s_joinPort);

    if (getaddrinfo(s_joinIP, portStr, &hints, &result) != 0)
    {
        NET_ERR("JoinThread: getaddrinfo failed for %s:%d", s_joinIP, s_joinPort);
        s_joinState = eJoinState_Failed;
        return 0;
    }

    bool connected = false;
    uint8_t assignedSmallId = 0;
    NETSOCKET sock = INVALID_SOCKET;
    const int connectTimeoutSec = 5;

    for (int attempt = 0; attempt < JOIN_MAX_ATTEMPTS; ++attempt)
    {
        if (s_joinCancel) { freeaddrinfo(result); s_joinState = eJoinState_Cancelled; return 0; }

        s_joinAttempt = attempt + 1;

        sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
        if (sock == INVALID_SOCKET) break;

        int noDelay = 1;
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));

        // Non-blocking connect
        int flags = fcntl(sock, F_GETFL, 0);
        fcntl(sock, F_SETFL, flags | O_NONBLOCK);

        int iResult = connect(sock, result->ai_addr, result->ai_addrlen);
        if (iResult < 0)
        {
            if (errno == EINPROGRESS)
            {
                struct pollfd pfd;
                pfd.fd = sock;
                pfd.events = POLLOUT;
                int pollResult = poll(&pfd, 1, connectTimeoutSec * 1000);
                if (pollResult <= 0 || (pfd.revents & POLLERR))
                {
                    NET_LOG("JoinThread: connect() timed out (attempt %d/%d)", attempt + 1, JOIN_MAX_ATTEMPTS);
                    close(sock); sock = INVALID_SOCKET;
                    continue;
                }
                int sockErr = 0;
                socklen_t errLen = sizeof(sockErr);
                getsockopt(sock, SOL_SOCKET, SO_ERROR, &sockErr, &errLen);
                if (sockErr != 0)
                {
                    close(sock); sock = INVALID_SOCKET;
                    continue;
                }
            }
            else
            {
                close(sock); sock = INVALID_SOCKET;
                for (int w = 0; w < 4 && !s_joinCancel; w++) usleep(50000);
                continue;
            }
        }

        // Restore blocking mode
        fcntl(sock, F_SETFL, flags);

        // Recv timeout for handshake
        struct timeval tv = { connectTimeoutSec, 0 };
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

        uint8_t assignBuf[1];
        if (recv(sock, (char*)assignBuf, 1, 0) != 1)
        {
            close(sock); sock = INVALID_SOCKET;
            continue;
        }

        if (assignBuf[0] == ANDROID_SMALLID_REJECT)
        {
            uint8_t rejectBuf[5];
            if (!RecvExact(sock, rejectBuf, 5))
            {
                close(sock); sock = INVALID_SOCKET;
                continue;
            }
            int reason = ((rejectBuf[1] & 0xff) << 24) | ((rejectBuf[2] & 0xff) << 16) |
                ((rejectBuf[3] & 0xff) << 8) | (rejectBuf[4] & 0xff);
            s_joinRejectReason = reason;
            close(sock);
            freeaddrinfo(result);
            s_joinState = eJoinState_Rejected;
            return 0;
        }

        assignedSmallId = assignBuf[0];
        connected = true;
        break;
    }
    freeaddrinfo(result);

    if (s_joinCancel)
    {
        if (sock != INVALID_SOCKET) close(sock);
        s_joinState = eJoinState_Cancelled;
        return 0;
    }

    if (!connected)
    {
        s_joinState = eJoinState_Failed;
        return 0;
    }

    // Clear recv timeout
    struct timeval noTimeout = {0, 0};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &noTimeout, sizeof(noTimeout));

    s_hostConnectionSocket = sock;
    s_joinAssignedSmallId = assignedSmallId;
    s_joinState = eJoinState_Success;
    return 0;
}

void AndroidNetLayer::CancelJoinGame()
{
    s_joinCancel = true;

    NETSOCKET sock = s_hostConnectionSocket;
    if (sock != INVALID_SOCKET)
    {
        s_hostConnectionSocket = INVALID_SOCKET;
        close(sock);
    }

    if (s_joinState == eJoinState_Success || s_joinState == eJoinState_Connecting)
        s_joinState = eJoinState_Cancelled;
}

bool AndroidNetLayer::FinalizeJoin()
{
    if (s_joinState != eJoinState_Success) return false;

    s_localSmallId = s_joinAssignedSmallId;

    strncpy(g_AndroidMultiplayerIP, s_joinIP, sizeof(g_AndroidMultiplayerIP) - 1);
    g_AndroidMultiplayerPort = s_joinPort;

    NET_LOG("Finalized join to %s:%d, smallId=%d", s_joinIP, s_joinPort, s_localSmallId);

    s_active = true;
    s_connected = true;

    s_clientRecvThread = CreateThread(nullptr, 0, ClientRecvThreadProc, nullptr, 0, nullptr);

    if (s_joinThread != nullptr)
    {
        WaitForSingleObject(s_joinThread, 2000);
        CloseHandle(s_joinThread);
        s_joinThread = nullptr;
    }

    s_joinState = eJoinState_Idle;
    return true;
}

AndroidNetLayer::eJoinState AndroidNetLayer::GetJoinState() { return s_joinState; }
int AndroidNetLayer::GetJoinAttempt() { return s_joinAttempt; }
int AndroidNetLayer::GetJoinMaxAttempts() { return JOIN_MAX_ATTEMPTS; }
int AndroidNetLayer::GetJoinRejectReason() { return s_joinRejectReason; }

bool AndroidNetLayer::SendOnSocket(NETSOCKET sock, const void* data, int dataSize)
{
    if (sock == INVALID_SOCKET || dataSize <= 0 || dataSize > ANDROID_NET_MAX_PACKET_SIZE) return false;

    EnterCriticalSection(&s_sendLock);

    // 4-byte big-endian length prefix
    uint8_t header[4];
    header[0] = (uint8_t)((dataSize >> 24) & 0xFF);
    header[1] = (uint8_t)((dataSize >> 16) & 0xFF);
    header[2] = (uint8_t)((dataSize >> 8) & 0xFF);
    header[3] = (uint8_t)(dataSize & 0xFF);

    int totalSent = 0;
    while (totalSent < 4)
    {
        int sent = send(sock, (const char*)header + totalSent, 4 - totalSent, MSG_NOSIGNAL);
        if (sent <= 0)
        {
            LeaveCriticalSection(&s_sendLock);
            return false;
        }
        totalSent += sent;
    }

    totalSent = 0;
    while (totalSent < dataSize)
    {
        int sent = send(sock, (const char*)data + totalSent, dataSize - totalSent, MSG_NOSIGNAL);
        if (sent <= 0)
        {
            LeaveCriticalSection(&s_sendLock);
            return false;
        }
        totalSent += sent;
    }

    LeaveCriticalSection(&s_sendLock);
    return true;
}

bool AndroidNetLayer::SendToSmallId(uint8_t targetSmallId, const void* data, int dataSize)
{
    if (!s_active) return false;

    if (s_isHost)
    {
        NETSOCKET sock = GetSocketForSmallId(targetSmallId);
        if (sock == INVALID_SOCKET) return false;
        return SendOnSocket(sock, data, dataSize);
    }
    else
    {
        return SendOnSocket(s_hostConnectionSocket, data, dataSize);
    }
}

NETSOCKET AndroidNetLayer::GetSocketForSmallId(uint8_t smallId)
{
    EnterCriticalSection(&s_smallIdToSocketLock);
    NETSOCKET sock = s_smallIdToSocket[smallId];
    LeaveCriticalSection(&s_smallIdToSocketLock);
    return sock;
}

void AndroidNetLayer::ClearSocketForSmallId(uint8_t smallId)
{
    EnterCriticalSection(&s_smallIdToSocketLock);
    s_smallIdToSocket[smallId] = INVALID_SOCKET;
    LeaveCriticalSection(&s_smallIdToSocketLock);
}

void AndroidNetLayer::HandleDataReceived(uint8_t fromSmallId, uint8_t toSmallId, unsigned char* data, unsigned int dataSize)
{
    INetworkPlayer* pPlayerFrom = g_NetworkManager.GetPlayerBySmallId(fromSmallId);
    INetworkPlayer* pPlayerTo = g_NetworkManager.GetPlayerBySmallId(toSmallId);

    if (pPlayerFrom == nullptr || pPlayerTo == nullptr)
    {
        NET_ERR("RECV DROPPED %u bytes from=%d to=%d (NULL player)", dataSize, fromSmallId, toSmallId);
        return;
    }

    if (s_isHost)
    {
        ::Socket* pSocket = pPlayerFrom->GetSocket();
        if (pSocket != nullptr)
            pSocket->pushDataToQueue(data, dataSize, false);
    }
    else
    {
        ::Socket* pSocket = pPlayerTo->GetSocket();
        if (pSocket != nullptr)
            pSocket->pushDataToQueue(data, dataSize, true);
    }
}

DWORD WINAPI AndroidNetLayer::AcceptThreadProc(LPVOID param)
{
    NET_LOG("AcceptThread started");

    while (s_active)
    {
        struct sockaddr_in remoteAddress;
        memset(&remoteAddress, 0, sizeof(remoteAddress));
        socklen_t remoteAddressLength = sizeof(remoteAddress);
        NETSOCKET clientSocket = accept(s_listenSocket, (sockaddr*)&remoteAddress, &remoteAddressLength);
        if (clientSocket == INVALID_SOCKET)
        {
            if (s_active)
                NET_ERR("accept() failed: %s", strerror(errno));
            break;
        }

        int noDelay = 1;
        setsockopt(clientSocket, IPPROTO_TCP, TCP_NODELAY, &noDelay, sizeof(noDelay));

        char remoteIP[64];
        inet_ntop(AF_INET, &remoteAddress.sin_addr, remoteIP, sizeof(remoteIP));

        // Assign a smallId
        uint8_t assignedSmallId;
        EnterCriticalSection(&s_freeSmallIdLock);
        if (!s_freeSmallIds.empty())
        {
            assignedSmallId = s_freeSmallIds.back();
            s_freeSmallIds.pop_back();
        }
        else if (s_nextSmallId < ANDROID_NET_MAX_CLIENTS)
        {
            assignedSmallId = (uint8_t)s_nextSmallId++;
        }
        else
        {
            LeaveCriticalSection(&s_freeSmallIdLock);
            NET_LOG("Server full, rejecting %s", remoteIP);
            SendRejectWithReason(clientSocket, 4); // eDisconnect_ServerFull
            close(clientSocket);
            continue;
        }
        LeaveCriticalSection(&s_freeSmallIdLock);

        // Send assigned smallId
        uint8_t assignBuf[1] = { assignedSmallId };
        int sent = send(clientSocket, (const char*)assignBuf, 1, MSG_NOSIGNAL);
        if (sent != 1)
        {
            NET_ERR("Failed to send smallId to client %s", remoteIP);
            close(clientSocket);
            PushFreeSmallId(assignedSmallId);
            continue;
        }

        AndroidRemoteConnection conn;
        conn.tcpSocket = clientSocket;
        conn.smallId = assignedSmallId;
        conn.active = true;
        conn.recvThread = nullptr;

        EnterCriticalSection(&s_connectionsLock);
        s_connections.push_back(conn);
        int connIdx = static_cast<int>(s_connections.size()) - 1;
        LeaveCriticalSection(&s_connectionsLock);

        NET_LOG("Client %s connected, smallId=%d", remoteIP, assignedSmallId);

        EnterCriticalSection(&s_smallIdToSocketLock);
        s_smallIdToSocket[assignedSmallId] = clientSocket;
        LeaveCriticalSection(&s_smallIdToSocketLock);

        Android_SetupRemoteQNetPlayer(assignedSmallId);

        DWORD* threadParam = new DWORD;
        *threadParam = connIdx;
        HANDLE hThread = CreateThread(nullptr, 0, RecvThreadProc, threadParam, 0, nullptr);

        EnterCriticalSection(&s_connectionsLock);
        if (connIdx < static_cast<int>(s_connections.size()))
            s_connections[connIdx].recvThread = hThread;
        LeaveCriticalSection(&s_connectionsLock);
    }

    NET_LOG("AcceptThread exiting");
    return 0;
}

DWORD WINAPI AndroidNetLayer::RecvThreadProc(LPVOID param)
{
    DWORD connIdx = *static_cast<DWORD*>(param);
    delete static_cast<DWORD*>(param);

    EnterCriticalSection(&s_connectionsLock);
    if (connIdx >= static_cast<DWORD>(s_connections.size()))
    {
        LeaveCriticalSection(&s_connectionsLock);
        return 0;
    }
    NETSOCKET sock = s_connections[connIdx].tcpSocket;
    uint8_t clientSmallId = s_connections[connIdx].smallId;
    LeaveCriticalSection(&s_connectionsLock);

    std::vector<uint8_t> recvBuf(ANDROID_NET_RECV_BUFFER_SIZE);

    while (s_active)
    {
        uint8_t header[4];
        if (!RecvExact(sock, header, 4))
        {
            NET_LOG("Client smallId=%d disconnected (header)", clientSmallId);
            break;
        }

        int packetSize =
            ((uint32_t)header[0] << 24) |
            ((uint32_t)header[1] << 16) |
            ((uint32_t)header[2] << 8) |
            (uint32_t)header[3];

        if (packetSize <= 0 || packetSize > ANDROID_NET_MAX_PACKET_SIZE)
        {
            NET_ERR("Invalid packet size %d from smallId=%d", packetSize, clientSmallId);
            break;
        }

        if ((int)recvBuf.size() < packetSize)
            recvBuf.resize(packetSize);

        if (!RecvExact(sock, &recvBuf[0], packetSize))
        {
            NET_LOG("Client smallId=%d disconnected (body)", clientSmallId);
            break;
        }

        HandleDataReceived(clientSmallId, s_hostSmallId, &recvBuf[0], packetSize);
    }

    // Cleanup connection
    EnterCriticalSection(&s_connectionsLock);
    for (size_t i = 0; i < s_connections.size(); i++)
    {
        if (s_connections[i].smallId == clientSmallId)
        {
            s_connections[i].active = false;
            if (s_connections[i].tcpSocket != INVALID_SOCKET)
            {
                close(s_connections[i].tcpSocket);
                s_connections[i].tcpSocket = INVALID_SOCKET;
            }
            break;
        }
    }
    LeaveCriticalSection(&s_connectionsLock);

    EnterCriticalSection(&s_disconnectLock);
    s_disconnectedSmallIds.push_back(clientSmallId);
    LeaveCriticalSection(&s_disconnectLock);

    return 0;
}

DWORD WINAPI AndroidNetLayer::ClientRecvThreadProc(LPVOID param)
{
    NET_LOG("ClientRecvThread started");

    std::vector<uint8_t> recvBuf(ANDROID_NET_RECV_BUFFER_SIZE);

    while (s_active && s_hostConnectionSocket != INVALID_SOCKET)
    {
        uint8_t header[4];
        if (!RecvExact(s_hostConnectionSocket, header, 4))
        {
            NET_LOG("Disconnected from host (header)");
            break;
        }

        int packetSize = (header[0] << 24) | (header[1] << 16) | (header[2] << 8) | header[3];

        if (packetSize <= 0 || packetSize > ANDROID_NET_MAX_PACKET_SIZE)
        {
            NET_ERR("Invalid packet size %d from host", packetSize);
            break;
        }

        if ((int)recvBuf.size() < packetSize)
            recvBuf.resize(packetSize);

        if (!RecvExact(s_hostConnectionSocket, &recvBuf[0], packetSize))
        {
            NET_LOG("Disconnected from host (body)");
            break;
        }

        HandleDataReceived(s_hostSmallId, s_localSmallId, &recvBuf[0], packetSize);
    }

    s_connected = false;
    NET_LOG("ClientRecvThread exiting");
    return 0;
}

bool AndroidNetLayer::PopDisconnectedSmallId(uint8_t* outSmallId)
{
    bool found = false;
    EnterCriticalSection(&s_disconnectLock);
    if (!s_disconnectedSmallIds.empty())
    {
        *outSmallId = s_disconnectedSmallIds.back();
        s_disconnectedSmallIds.pop_back();
        found = true;
    }
    LeaveCriticalSection(&s_disconnectLock);
    return found;
}

void AndroidNetLayer::PushFreeSmallId(uint8_t smallId)
{
    if (smallId < (uint8_t)XUSER_MAX_COUNT) return;

    EnterCriticalSection(&s_freeSmallIdLock);
    bool alreadyFree = false;
    for (size_t i = 0; i < s_freeSmallIds.size(); i++)
    {
        if (s_freeSmallIds[i] == smallId) { alreadyFree = true; break; }
    }
    if (!alreadyFree)
        s_freeSmallIds.push_back(smallId);
    LeaveCriticalSection(&s_freeSmallIdLock);
}

void AndroidNetLayer::CloseConnectionBySmallId(uint8_t smallId)
{
    EnterCriticalSection(&s_connectionsLock);
    for (size_t i = 0; i < s_connections.size(); i++)
    {
        if (s_connections[i].smallId == smallId && s_connections[i].active && s_connections[i].tcpSocket != INVALID_SOCKET)
        {
            close(s_connections[i].tcpSocket);
            s_connections[i].tcpSocket = INVALID_SOCKET;
            NET_LOG("Force-closed TCP for smallId=%d", smallId);
            break;
        }
    }
    LeaveCriticalSection(&s_connectionsLock);
}

// ======================== LAN Discovery ========================

bool AndroidNetLayer::StartAdvertising(int gamePort, const wchar_t* hostName, unsigned int gameSettings, unsigned int texPackId, unsigned char subTexId, unsigned short netVer)
{
    if (s_advertising) return true;
    if (!s_initialized) return false;

    EnterCriticalSection(&s_advertiseLock);
    memset(&s_advertiseData, 0, sizeof(s_advertiseData));
    s_advertiseData.magic = ANDROID_LAN_BROADCAST_MAGIC;
    s_advertiseData.netVersion = netVer;
    s_advertiseData.gamePort = (uint16_t)gamePort;
    wcsncpy(s_advertiseData.hostName, hostName, 31);
    s_advertiseData.playerCount = 1;
    s_advertiseData.maxPlayers = 8;
    s_advertiseData.gameHostSettings = gameSettings;
    s_advertiseData.texturePackParentId = texPackId;
    s_advertiseData.subTexturePackId = subTexId;
    s_advertiseData.isJoinable = 0;
    s_hostGamePort = gamePort;
    LeaveCriticalSection(&s_advertiseLock);

    s_advertiseSock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_advertiseSock == INVALID_SOCKET)
    {
        NET_ERR("Failed to create advertise socket: %s", strerror(errno));
        return false;
    }

    int broadcast = 1;
    setsockopt(s_advertiseSock, SOL_SOCKET, SO_BROADCAST, &broadcast, sizeof(broadcast));

    s_advertising = true;
    s_advertiseThread = CreateThread(nullptr, 0, AdvertiseThreadProc, nullptr, 0, nullptr);

    NET_LOG("Started advertising on UDP port %d", ANDROID_LAN_DISCOVERY_PORT);
    return true;
}

void AndroidNetLayer::StopAdvertising()
{
    s_advertising = false;

    if (s_advertiseSock != INVALID_SOCKET)
    {
        close(s_advertiseSock);
        s_advertiseSock = INVALID_SOCKET;
    }

    if (s_advertiseThread != nullptr)
    {
        WaitForSingleObject(s_advertiseThread, 2000);
        CloseHandle(s_advertiseThread);
        s_advertiseThread = nullptr;
    }
}

void AndroidNetLayer::UpdateAdvertisePlayerCount(uint8_t count)
{
    EnterCriticalSection(&s_advertiseLock);
    s_advertiseData.playerCount = count;
    LeaveCriticalSection(&s_advertiseLock);
}

void AndroidNetLayer::UpdateAdvertiseMaxPlayers(uint8_t maxPlayers)
{
    EnterCriticalSection(&s_advertiseLock);
    s_advertiseData.maxPlayers = maxPlayers;
    LeaveCriticalSection(&s_advertiseLock);
}

void AndroidNetLayer::UpdateAdvertiseJoinable(bool joinable)
{
    EnterCriticalSection(&s_advertiseLock);
    s_advertiseData.isJoinable = joinable ? 1 : 0;
    LeaveCriticalSection(&s_advertiseLock);
}

DWORD WINAPI AndroidNetLayer::AdvertiseThreadProc(LPVOID param)
{
    struct sockaddr_in broadcastAddr;
    memset(&broadcastAddr, 0, sizeof(broadcastAddr));
    broadcastAddr.sin_family = AF_INET;
    broadcastAddr.sin_port = htons(ANDROID_LAN_DISCOVERY_PORT);
    broadcastAddr.sin_addr.s_addr = INADDR_BROADCAST;

    while (s_advertising)
    {
        EnterCriticalSection(&s_advertiseLock);
        AndroidLANBroadcast data = s_advertiseData;
        LeaveCriticalSection(&s_advertiseLock);

        int sent = sendto(s_advertiseSock, (const char*)&data, sizeof(data), 0,
            (struct sockaddr*)&broadcastAddr, sizeof(broadcastAddr));

        if (sent < 0 && s_advertising)
            NET_ERR("Broadcast sendto failed: %s", strerror(errno));

        usleep(1000000); // 1 second
    }

    return 0;
}

bool AndroidNetLayer::StartDiscovery()
{
    if (s_discovering) return true;
    if (!s_initialized) return false;

    s_discoverySock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s_discoverySock == INVALID_SOCKET)
    {
        NET_ERR("Failed to create discovery socket: %s", strerror(errno));
        return false;
    }

    int reuseAddr = 1;
    setsockopt(s_discoverySock, SOL_SOCKET, SO_REUSEADDR, &reuseAddr, sizeof(reuseAddr));

    struct sockaddr_in bindAddr;
    memset(&bindAddr, 0, sizeof(bindAddr));
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_port = htons(ANDROID_LAN_DISCOVERY_PORT);
    bindAddr.sin_addr.s_addr = INADDR_ANY;

    if (::bind(s_discoverySock, (struct sockaddr*)&bindAddr, sizeof(bindAddr)) < 0)
    {
        NET_ERR("Discovery bind failed: %s", strerror(errno));
        close(s_discoverySock);
        s_discoverySock = INVALID_SOCKET;
        return false;
    }

    // Recv timeout 500ms
    struct timeval tv = { 0, 500000 };
    setsockopt(s_discoverySock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    s_discovering = true;
    s_discoveryThread = CreateThread(nullptr, 0, DiscoveryThreadProc, nullptr, 0, nullptr);

    NET_LOG("Listening for LAN games on UDP port %d", ANDROID_LAN_DISCOVERY_PORT);
    return true;
}

void AndroidNetLayer::StopDiscovery()
{
    s_discovering = false;

    if (s_discoverySock != INVALID_SOCKET)
    {
        close(s_discoverySock);
        s_discoverySock = INVALID_SOCKET;
    }

    if (s_discoveryThread != nullptr)
    {
        WaitForSingleObject(s_discoveryThread, 2000);
        CloseHandle(s_discoveryThread);
        s_discoveryThread = nullptr;
    }

    EnterCriticalSection(&s_discoveryLock);
    s_discoveredSessions.clear();
    LeaveCriticalSection(&s_discoveryLock);
}

std::vector<AndroidLANSession> AndroidNetLayer::GetDiscoveredSessions()
{
    std::vector<AndroidLANSession> result;
    EnterCriticalSection(&s_discoveryLock);
    result = s_discoveredSessions;
    LeaveCriticalSection(&s_discoveryLock);
    return result;
}

DWORD WINAPI AndroidNetLayer::DiscoveryThreadProc(LPVOID param)
{
    char recvBuf[512];

    while (s_discovering)
    {
        struct sockaddr_in senderAddr;
        socklen_t senderLen = sizeof(senderAddr);

        int recvLen = recvfrom(s_discoverySock, recvBuf, sizeof(recvBuf), 0,
            (struct sockaddr*)&senderAddr, &senderLen);

        if (recvLen < 0) continue;

        if (recvLen < (int)sizeof(AndroidLANBroadcast)) continue;

        AndroidLANBroadcast* broadcast = (AndroidLANBroadcast*)recvBuf;
        if (broadcast->magic != ANDROID_LAN_BROADCAST_MAGIC) continue;

        char senderIP[64];
        inet_ntop(AF_INET, &senderAddr.sin_addr, senderIP, sizeof(senderIP));

        uint32_t now = GetTickCount();

        EnterCriticalSection(&s_discoveryLock);

        bool found = false;
        for (size_t i = 0; i < s_discoveredSessions.size(); i++)
        {
            if (strcmp(s_discoveredSessions[i].hostIP, senderIP) == 0 &&
                s_discoveredSessions[i].hostPort == (int)broadcast->gamePort)
            {
                s_discoveredSessions[i].netVersion = broadcast->netVersion;
                wcsncpy(s_discoveredSessions[i].hostName, broadcast->hostName, 31);
                s_discoveredSessions[i].playerCount = broadcast->playerCount;
                s_discoveredSessions[i].maxPlayers = broadcast->maxPlayers;
                s_discoveredSessions[i].gameHostSettings = broadcast->gameHostSettings;
                s_discoveredSessions[i].texturePackParentId = broadcast->texturePackParentId;
                s_discoveredSessions[i].subTexturePackId = broadcast->subTexturePackId;
                s_discoveredSessions[i].isJoinable = (broadcast->isJoinable != 0);
                s_discoveredSessions[i].lastSeenTick = now;
                found = true;
                break;
            }
        }

        if (!found)
        {
            AndroidLANSession session;
            memset(&session, 0, sizeof(session));
            strncpy(session.hostIP, senderIP, sizeof(session.hostIP) - 1);
            session.hostPort = (int)broadcast->gamePort;
            session.netVersion = broadcast->netVersion;
            wcsncpy(session.hostName, broadcast->hostName, 31);
            session.playerCount = broadcast->playerCount;
            session.maxPlayers = broadcast->maxPlayers;
            session.gameHostSettings = broadcast->gameHostSettings;
            session.texturePackParentId = broadcast->texturePackParentId;
            session.subTexturePackId = broadcast->subTexturePackId;
            session.isJoinable = (broadcast->isJoinable != 0);
            session.lastSeenTick = now;
            s_discoveredSessions.push_back(session);

            NET_LOG("Discovered game at %s:%d", session.hostIP, session.hostPort);
        }

        // Expire old sessions (5 second timeout)
        for (size_t i = s_discoveredSessions.size(); i > 0; i--)
        {
            if (now - s_discoveredSessions[i - 1].lastSeenTick > 5000)
            {
                s_discoveredSessions.erase(s_discoveredSessions.begin() + (i - 1));
            }
        }

        LeaveCriticalSection(&s_discoveryLock);
    }

    return 0;
}
