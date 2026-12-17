/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/
#include "PreRTS.h"
#include "GameClient/ClientInstance.h"

#ifndef _WIN32
#include <cerrno>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <sys/file.h>
#include <unistd.h>
#endif

#define GENERALS_GUID "685EAFF2-3216-4265-B047-251C5F4B82F3"

namespace rts
{
HANDLE ClientInstance::s_mutexHandle = nullptr;
UnsignedInt ClientInstance::s_instanceIndex = 0;

#if defined(RTS_MULTI_INSTANCE)
Bool ClientInstance::s_isMultiInstance = true;
#else
Bool ClientInstance::s_isMultiInstance = false;
#endif

bool ClientInstance::initialize()
{
	if (isInitialized())
	{
		return true;
	}

#ifdef _WIN32
	// Create a mutex with a unique name to Generals in order to determine if our app is already running.
	// WARNING: DO NOT use this number for any other application except Generals.
	while (true)
	{
		if (isMultiInstance())
		{
			std::string guidStr = getFirstInstanceName();
			if (s_instanceIndex > 0u)
			{
				char idStr[33];
				itoa(s_instanceIndex, idStr, 10);
				guidStr.push_back('-');
				guidStr.append(idStr);
			}
			s_mutexHandle = CreateMutex(nullptr, FALSE, guidStr.c_str());
			if (GetLastError() == ERROR_ALREADY_EXISTS)
			{
				if (s_mutexHandle != nullptr)
				{
					CloseHandle(s_mutexHandle);
					s_mutexHandle = nullptr;
				}
				// Try again with a new instance.
				++s_instanceIndex;
				continue;
			}
		}
		else
		{
			s_mutexHandle = CreateMutex(nullptr, FALSE, getFirstInstanceName());
			if (GetLastError() == ERROR_ALREADY_EXISTS)
			{
				if (s_mutexHandle != nullptr)
				{
					CloseHandle(s_mutexHandle);
					s_mutexHandle = nullptr;
				}
				return false;
			}
		}
		break;
	}
#else
	// POSIX: use an advisory flock() lock file scoped per user in XDG_RUNTIME_DIR / TMPDIR / /tmp
	// so the OS automatically releases the lock on crash/exit and multi-user Linux hosts never collide.
	const char *tmpDir = std::getenv("XDG_RUNTIME_DIR");
	if (!tmpDir || !*tmpDir)
		tmpDir = std::getenv("TMPDIR");
	if (!tmpDir || !*tmpDir)
		tmpDir = "/tmp";
	std::string basePath(tmpDir);
	if (!basePath.empty() && basePath.back() != '/')
		basePath.push_back('/');
	const std::string uidStr = std::to_string(static_cast<unsigned long>(::getuid()));

	while (true)
	{
		std::string lockPath = basePath + "cnc-" + uidStr + "-" + getFirstInstanceName();
		if (isMultiInstance() && s_instanceIndex > 0u)
		{
			lockPath.push_back('-');
			lockPath.append(std::to_string(s_instanceIndex));
		}
		lockPath.append(".lock");

		int fd = ::open(lockPath.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0600);
		if (fd < 0)
		{
			// If TMPDIR is unwritable, fall back to allowing execution so we never brick startup.
			s_mutexHandle = reinterpret_cast<HANDLE>(1);
			break;
		}

		if (::flock(fd, LOCK_EX | LOCK_NB) == 0)
		{
			// Store fd + 1 so fd == 0 never aliases nullptr.
			s_mutexHandle = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(fd + 1));
			break;
		}

		const int err = errno;
		::close(fd);
		if (err == EWOULDBLOCK || err == EAGAIN)
		{
			if (isMultiInstance())
			{
				++s_instanceIndex;
				continue;
			}
			return false;
		}

		// Unexpected flock error (e.g. unsupported filesystem) — allow execution.
		s_mutexHandle = reinterpret_cast<HANDLE>(1);
		break;
	}
#endif

	return true;
}

bool ClientInstance::isInitialized()
{
	return s_mutexHandle != nullptr;
}

bool ClientInstance::isMultiInstance()
{
	return s_isMultiInstance;
}

void ClientInstance::setMultiInstance(bool v)
{
	if (isInitialized())
	{
		DEBUG_CRASH(("ClientInstance::setMultiInstance(%d) - cannot set multi instance after initialization", (int)v));
		return;
	}
	s_isMultiInstance = v;
}

void ClientInstance::skipPrimaryInstance()
{
	if (isInitialized())
	{
		DEBUG_CRASH(("ClientInstance::skipPrimaryInstance() - cannot skip primary instance after initialization"));
		return;
	}
	s_instanceIndex = 1;
}

UnsignedInt ClientInstance::getInstanceIndex()
{
	DEBUG_ASSERTLOG(isInitialized(), ("ClientInstance::isInitialized() failed"));
	return s_instanceIndex;
}

UnsignedInt ClientInstance::getInstanceId()
{
	return getInstanceIndex() + 1;
}

const char* ClientInstance::getFirstInstanceName()
{
	return GENERALS_GUID;
}

} // namespace rts
