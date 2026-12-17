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

#include "Precompiled/PreRTS.h"
#include "OpenALAudioDevice/OpenALAudioStream.h"

OpenALAudioStream::OpenALAudioStream()
	: m_source(0)
	, m_queuedCount(0)
	, m_paused(FALSE)
{
	(void)alGetError();
	alGenSources(1, &m_source);
	if (alGetError() != AL_NO_ERROR || m_source == 0) {
		m_source = 0;
		return;
	}
	alSourcef(m_source, AL_PITCH, 1.0f);
	alSourcef(m_source, AL_GAIN, 1.0f);
	alSource3f(m_source, AL_POSITION, 0.0f, 0.0f, 0.0f);
	alSource3f(m_source, AL_VELOCITY, 0.0f, 0.0f, 0.0f);
	alSourcei(m_source, AL_SOURCE_RELATIVE, AL_TRUE);
}

OpenALAudioStream::~OpenALAudioStream()
{
	reset();
	if (m_source != 0) {
		alDeleteSources(1, &m_source);
		m_source = 0;
	}
	for (ALuint buf : m_freeBuffers) {
		alDeleteBuffers(1, &buf);
	}
	m_freeBuffers.clear();
}

void OpenALAudioStream::bufferData(const UnsignedByte* data, Int sizeInBytes, ALenum format, Int sampleRateHz)
{
	if (m_source == 0 || data == nullptr || sizeInBytes <= 0 || sampleRateHz <= 0) {
		return;
	}

	reclaimProcessed();

	(void)alGetError();
	const ALuint buf = allocBuffer();
	if (buf == 0) {
		return;
	}
	alBufferData(buf, format, data, sizeInBytes, sampleRateHz);
	if (alGetError() != AL_NO_ERROR) {
		m_freeBuffers.push_back(buf);
		return;
	}
	alSourceQueueBuffers(m_source, 1, &buf);
	if (alGetError() != AL_NO_ERROR) {
		m_freeBuffers.push_back(buf);
		return;
	}
	++m_queuedCount;

	// Self-heal: on Apple's OpenAL, buffers queued to a source in AL_STOPPED or
	// AL_INITIAL are instantly marked "processed" and never actually play until
	// alSourcePlay is called. That happens naturally on first buffer (INITIAL)
	// and on any underrun (STOPPED), so just kick the source whenever we add a
	// buffer while it isn't already playing. No-op if caller explicitly paused.
	ALint state = 0;
	alGetSourcei(m_source, AL_SOURCE_STATE, &state);
	if (!m_paused && state != AL_PLAYING && state != AL_PAUSED) {
		alSourcePlay(m_source);
	}
}

void OpenALAudioStream::setVolume(Real volume)
{
	if (m_source == 0) return;
	if (volume < 0.0f) volume = 0.0f;
	if (volume > 1.0f) volume = 1.0f;
	alSourcef(m_source, AL_GAIN, static_cast<ALfloat>(volume));
}

void OpenALAudioStream::play()
{
	if (m_source == 0 || m_paused) return;
	if (isPlaying()) return;
	if (m_queuedCount == 0) return;
	alSourcePlay(m_source);
}

void OpenALAudioStream::pause()
{
	m_paused = TRUE;
	if (m_source == 0) return;
	ALint state = 0;
	alGetSourcei(m_source, AL_SOURCE_STATE, &state);
	if (state == AL_PLAYING) {
		alSourcePause(m_source);
	}
}

void OpenALAudioStream::resume()
{
	m_paused = FALSE;
	if (m_source == 0 || m_queuedCount == 0) return;
	ALint state = 0;
	alGetSourcei(m_source, AL_SOURCE_STATE, &state);
	if (state == AL_PAUSED || state == AL_INITIAL || state == AL_STOPPED) {
		alSourcePlay(m_source);
	}
}

void OpenALAudioStream::reset()
{
	m_paused = FALSE;
	if (m_source == 0) return;

	alSourceStop(m_source);

	ALint queued = 0;
	alGetSourcei(m_source, AL_BUFFERS_QUEUED, &queued);
	for (ALint i = 0; i < queued; ++i) {
		ALuint buf = 0;
		alSourceUnqueueBuffers(m_source, 1, &buf);
		if (buf != 0) {
			m_freeBuffers.push_back(buf);
		}
	}
	m_queuedCount = 0;
}

void OpenALAudioStream::update()
{
	reclaimProcessed();
}

Bool OpenALAudioStream::isPlaying() const
{
	if (m_source == 0) return false;
	ALint state = 0;
	alGetSourcei(m_source, AL_SOURCE_STATE, &state);
	return state == AL_PLAYING;
}

ALuint OpenALAudioStream::allocBuffer()
{
	if (!m_freeBuffers.empty()) {
		const ALuint buf = m_freeBuffers.front();
		m_freeBuffers.pop_front();
		return buf;
	}
	ALuint buf = 0;
	alGenBuffers(1, &buf);
	return buf;
}

void OpenALAudioStream::reclaimProcessed()
{
	if (m_source == 0) return;
	ALint processed = 0;
	alGetSourcei(m_source, AL_BUFFERS_PROCESSED, &processed);
	for (ALint i = 0; i < processed; ++i) {
		ALuint buf = 0;
		alSourceUnqueueBuffers(m_source, 1, &buf);
		if (buf != 0) {
			m_freeBuffers.push_back(buf);
			--m_queuedCount;
		}
	}
}
