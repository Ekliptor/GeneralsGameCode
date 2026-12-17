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

// OpenALAudioFileCache — ref-counted cache of fully decoded PCM16 game audio
// buffers, keyed by VFS path. Decodes arbitrary formats via FFmpegFile so the
// backend stays format-agnostic; the Miles equivalent is AudioFileCache in
// MilesAudioManager.h.

#pragma once

#include "Common/AsciiString.h"
#include "Common/STLTypedefs.h"

#if defined(__has_include)
#  if __has_include(<AL/al.h>)
#    include <AL/al.h>
#  elif __has_include(<OpenAL/al.h>)
#    include <OpenAL/al.h>
#  else
#    include <al.h>
#  endif
#else
#  include <AL/al.h>
#endif

#include <cstddef>
#include <cstdint>

class OpenALAudioFileCache
{
public:
	OpenALAudioFileCache();
	~OpenALAudioFileCache();

	OpenALAudioFileCache(const OpenALAudioFileCache&) = delete;
	OpenALAudioFileCache& operator=(const OpenALAudioFileCache&) = delete;

	// Configure maximum decoded PCM byte budget for cached buffers.
	void setMaxSize(UnsignedInt maxSize) { m_maxSize = maxSize; }

	// Returns an ALuint buffer handle for the decoded contents of `path`. On
	// first call per path, opens the file via TheFileSystem, decodes to PCM16
	// with FFmpeg, uploads via alBufferData, and records an entry. Subsequent
	// calls bump a refcount and hand back the same buffer. Returns 0 on
	// failure.
	ALuint openBuffer(const AsciiString& path, Bool countAgainstBudget = TRUE);

	// Drop one reference. When the count drops to zero the buffer becomes a
	// candidate for eviction; actual alDeleteBuffers happens lazily when we
	// need to reclaim space or on shutdown.
	void closeBuffer(ALuint buffer);

	// Tear everything down — stops nothing, just deletes every buffer.
	// Callers must have stopped any AL source that still has one of our
	// buffers bound before calling this (OpenALAudioManager::closeDevice
	// handles that).
	void reset();

private:
	struct Entry
	{
		AsciiString  path;
		ALuint       buffer          = 0;
		Int          refCount        = 0;
		size_t       byteSize        = 0;
		uint64_t     lastUsed        = 0;
		Bool         countedInBudget = TRUE;
	};

	void evictIfNeeded(size_t incomingBytes);

	std::vector<Entry> m_entries;
	size_t             m_maxSize           = 64u * 1024u * 1024u; // 64 MiB default budget
	size_t             m_currentlyUsedSize = 0;
	uint64_t           m_lruTick           = 0;
};
