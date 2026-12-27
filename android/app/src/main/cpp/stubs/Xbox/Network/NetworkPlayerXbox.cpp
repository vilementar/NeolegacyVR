#include "stdafx.h"
#include "NetworkPlayerXbox.h"

NetworkPlayerXbox::NetworkPlayerXbox(IQNetPlayer *qnetPlayer, Socket *pSocket)
{
	m_qnetPlayer = qnetPlayer;
	m_pSocket = pSocket;
}

unsigned char NetworkPlayerXbox::GetSmallId()
{
	return m_qnetPlayer ? m_qnetPlayer->GetSmallId() : 0;
}

void NetworkPlayerXbox::SendData(INetworkPlayer *player, const void *pvData, int dataSize, bool lowPriority, bool ack)
{
	if (!m_qnetPlayer) return;
	DWORD flags = QNET_SENDDATA_RELIABLE | QNET_SENDDATA_SEQUENTIAL;
	if (lowPriority) flags |= QNET_SENDDATA_LOW_PRIORITY | QNET_SENDDATA_SECONDARY;
	m_qnetPlayer->SendData(player ? ((NetworkPlayerXbox *)player)->m_qnetPlayer : NULL, pvData, dataSize, flags);
}

bool NetworkPlayerXbox::IsSameSystem(INetworkPlayer *player)
{
	if (!m_qnetPlayer) return true;
	return (m_qnetPlayer->IsSameSystem(player ? ((NetworkPlayerXbox *)player)->m_qnetPlayer : NULL) == TRUE);
}

int NetworkPlayerXbox::GetSendQueueSizeBytes(INetworkPlayer *player, bool lowPriority)
{
	if (!m_qnetPlayer) return 0;
	DWORD flags = QNET_GETSENDQUEUESIZE_BYTES;
	if (lowPriority) flags |= QNET_GETSENDQUEUESIZE_SECONDARY_TYPE;
	return m_qnetPlayer->GetSendQueueSize(player ? ((NetworkPlayerXbox *)player)->m_qnetPlayer : NULL, flags);
}

int NetworkPlayerXbox::GetSendQueueSizeMessages(INetworkPlayer *player, bool lowPriority)
{
	if (!m_qnetPlayer) return 0;
	DWORD flags = QNET_GETSENDQUEUESIZE_MESSAGES;
	if (lowPriority) flags |= QNET_GETSENDQUEUESIZE_SECONDARY_TYPE;
	return m_qnetPlayer->GetSendQueueSize(player ? ((NetworkPlayerXbox *)player)->m_qnetPlayer : NULL, flags);
}

int NetworkPlayerXbox::GetCurrentRtt()
{
	return m_qnetPlayer ? m_qnetPlayer->GetCurrentRtt() : 0;
}

bool NetworkPlayerXbox::IsHost()
{
	return m_qnetPlayer ? (m_qnetPlayer->IsHost() == TRUE) : true;
}

bool NetworkPlayerXbox::IsGuest()
{
	return m_qnetPlayer ? (m_qnetPlayer->IsGuest() == TRUE) : false;
}

bool NetworkPlayerXbox::IsLocal()
{
	return m_qnetPlayer ? (m_qnetPlayer->IsLocal() == TRUE) : true;
}

int NetworkPlayerXbox::GetSessionIndex()
{
	return m_qnetPlayer ? m_qnetPlayer->GetSessionIndex() : 0;
}

bool NetworkPlayerXbox::IsTalking()
{
	return m_qnetPlayer ? (m_qnetPlayer->IsTalking() == TRUE) : false;
}

bool NetworkPlayerXbox::IsMutedByLocalUser(int userIndex)
{
	return m_qnetPlayer ? (m_qnetPlayer->IsMutedByLocalUser(userIndex) == TRUE) : false;
}

bool NetworkPlayerXbox::HasVoice()
{
	return m_qnetPlayer ? (m_qnetPlayer->HasVoice() == TRUE) : false;
}

bool NetworkPlayerXbox::HasCamera()
{
	return m_qnetPlayer ? (m_qnetPlayer->HasCamera() == TRUE) : false;
}

int NetworkPlayerXbox::GetUserIndex()
{
	return m_qnetPlayer ? m_qnetPlayer->GetUserIndex() : 0;
}

void NetworkPlayerXbox::SetSocket(Socket *pSocket)
{
	m_pSocket = pSocket;
}

Socket *NetworkPlayerXbox::GetSocket()
{
	return m_pSocket;
}

PlayerUID NetworkPlayerXbox::GetUID()
{
	return m_qnetPlayer ? m_qnetPlayer->GetXuid() : 0;
}

const wchar_t *NetworkPlayerXbox::GetOnlineName()
{
	return m_qnetPlayer ? m_qnetPlayer->GetGamertag() : L"Player";
}

std::wstring NetworkPlayerXbox::GetDisplayName()
{
	return m_qnetPlayer ? m_qnetPlayer->GetGamertag() : L"Player";
}

IQNetPlayer *NetworkPlayerXbox::GetQNetPlayer()
{
	return m_qnetPlayer;
}
