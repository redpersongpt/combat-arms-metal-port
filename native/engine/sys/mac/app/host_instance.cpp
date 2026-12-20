// sys/mac/app/host_instance.cpp - single-instance lock of Engine.exe (client.cpp TiMutexHandler).
//
// Windows: WinMain creates the named mutex "CA_GAME" (owned) unless connect.cfg [MutexSetup]
// MutexEnable=0 (_DEBUG builds never do); ERROR_ALREADY_EXISTS -> "CombatArms já está em execução"
// and exit. RunClientApp releases it after the main loop.
// native port: the "mutex" is an exclusive flock() on the data root directory (the current
// directory when WinMain asks for it): one client per data root, released by the kernel when the
// process dies, nothing written into the data root. Clients on different data roots (test clones)
// can run side by side.
#include "bdefs.h"

#include "client_app.h"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

bool TiMutexHandler::Initialize(const char *szMutexName)
{
	(void)szMutexName;   // "CA_GAME": one lock name per data root here
	Clear();

#ifndef _DEBUG
	if (IsMutexEnable())
	{
		m_fd = open(".", O_RDONLY | O_CLOEXEC);
		if (m_fd < 0 || flock(m_fd, LOCK_EX | LOCK_NB) != 0)
		{
			Clear();
			return false;
		}
	}
#endif

	return true;
}

bool TiMutexHandler::IsMutexEnable()
{
	char szCurrentDirectory[MAX_PATH];
	memset(szCurrentDirectory, 0x00, sizeof(szCurrentDirectory));
	GetCurrentDirectory(sizeof(szCurrentDirectory), szCurrentDirectory);

	strcat(szCurrentDirectory, "\\connect.cfg");

	int nMutex = GetPrivateProfileInt("MutexSetup", "MutexEnable", 1, szCurrentDirectory);
	if (nMutex)
		return true;

	return false;
}

void TiMutexHandler::Clear()
{
	if (m_fd >= 0)
	{
		flock(m_fd, LOCK_UN);
		close(m_fd);
		m_fd = -1;
	}
}
