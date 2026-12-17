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

// OpenALAudioStream — streaming OpenAL source with a rolling buffer queue.
// Used by the FFmpeg video player for the movie audio track and (optionally)
// for long music streams that don't fit the normal sample cache.

#pragma once

#include "Lib/BaseType.h"

#if defined(__has_include)
#  if __has_include(<AL/al.h>)
#    include <AL/al.h>
#    include <AL/alc.h>
#  elif __has_include(<OpenAL/al.h>)
#    include <OpenAL/al.h>
#    include <OpenAL/alc.h>
#  else
#    include <al.h>
#    include <alc.h>
#  endif
#else
#  include <AL/al.h>
#  include <AL/alc.h>
#endif

#include <deque>

class OpenALAudioStream
{
public:
	OpenALAudioStream();
	~OpenALAudioStream();

	OpenALAudioStream(const OpenALAudioStream&) = delete;
	OpenALAudioStream& operator=(const OpenALAudioStream&) = delete;

	// Queue a block of PCM audio for playback. The data is copied into an AL buffer.
	void bufferData(const UnsignedByte* data, Int sizeInBytes, ALenum format, Int sampleRateHz);

	// Start the source if it has queued data and is not already playing.
	void play();

	// Pause/resume playback (e.g. on focus loss/regain).
	void pause();
	void resume();

	// Stop playback, drop all queued buffers. Safe to call repeatedly.
	void reset();

	// Recycle completed buffers back into the free pool. Call before bufferData
	// in the producer loop so the free list stays non-empty.
	void update();

	// Set playback gain in [0.0, 1.0].
	void setVolume(Real volume);

	// True when the source is actively rendering audio.
	Bool isPlaying() const;

	ALuint getSource() const { return m_source; }

private:
	ALuint allocBuffer();
	void reclaimProcessed();

	ALuint m_source;
	std::deque<ALuint> m_freeBuffers;
	Int m_queuedCount;
	Bool m_paused;
};
