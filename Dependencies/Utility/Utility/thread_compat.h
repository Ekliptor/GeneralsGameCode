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

// This file contains thread related functions for compatibility with non-windows platforms.
#pragma once
#include <pthread.h>
#include <unistd.h>
#include <cstdint>
#include <time.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

inline int GetCurrentThreadId()
{
#if defined(__APPLE__)
  uint64_t tid = 0;
  pthread_threadid_np(nullptr, &tid);
  return static_cast<int>(tid);
#elif defined(__linux__) && defined(SYS_gettid)
  return static_cast<int>(syscall(SYS_gettid));
#else
  return static_cast<int>(reinterpret_cast<uintptr_t>(pthread_self()));
#endif
}

#ifndef _OSDEP_SLEEP_DEFINED_
#define _OSDEP_SLEEP_DEFINED_
inline void Sleep(unsigned int ms)
{
  struct timespec ts;
  ts.tv_sec = ms / 1000;
  ts.tv_nsec = static_cast<long>(ms % 1000) * 1000000L;
  nanosleep(&ts, nullptr);
}
#endif

