#pragma once

#include "C4JThread.h"

class ShutdownManager
{
public:
	typedef enum
	{
		eMainThread,

		eLeaderboardThread,
		eCommerceThread,
		ePostProcessThread,
		eRunUpdateThread,
		eRenderChunkUpdateThread,
		eServerThread,
		eStorageManagerThreads,
		eConnectionReadThreads,
		eConnectionWriteThreads,
		eEventQueueThreads,

		eThreadIdCount
	} EThreadId;

	static void Initialise() {}
	static void StartShutdown() {}
	static void MainThreadHandleShutdown() {}

	static void HasStarted(EThreadId threadId) {}
	static void HasStarted(EThreadId threadId, C4JThread::EventArray *eventArray) {}
	static bool ShouldRun(EThreadId threadId) { return true; }
	static void HasFinished(EThreadId threadId) {}
};
