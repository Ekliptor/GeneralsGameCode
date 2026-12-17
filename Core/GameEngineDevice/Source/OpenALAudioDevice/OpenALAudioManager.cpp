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
#include "OpenALAudioDevice/OpenALAudioManager.h"
#include "OpenALAudioDevice/OpenALAudioStream.h"
#include "OpenALAudioDevice/OpenALAudioFileCache.h"

#include "Common/AudioAffect.h"
#include "Common/AudioEventInfo.h"
#include "Common/AudioRequest.h"
#include "Common/AudioHandleSpecialValues.h"
#include "Common/AudioSettings.h"
#include "Common/FileSystem.h"
#include "Common/file.h"
#include "Common/GameAudio.h"
#include "Common/GameCommon.h"
#include "Common/GameSounds.h"
#include "Common/GlobalData.h"
#include "VideoDevice/FFmpeg/FFmpegFile.h"

#include <cstdio>

static AudioPriority effectiveAudioPriority(const AudioEventRTS* ev)
{
	if (ev == nullptr) return AP_LOWEST;
	if (const AudioEventInfo* info = ev->getAudioEventInfo()) {
		return info->m_priority;
	}
	return ev->getAudioPriority();
}

OpenALAudioManager::OpenALAudioManager()
	: m_device(nullptr)
	, m_context(nullptr)
	, m_selectedProvider(PROVIDER_ERROR)
	, m_speakerType(0)
	, m_videoAudioStream(nullptr)
	, m_fileCache(nullptr)
{
}

OpenALAudioManager::~OpenALAudioManager()
{
	releaseVideoAudioStreamHandle();
	closeDevice();
}

void OpenALAudioManager::init()
{
	AudioManager::init();
	enumerateProviders();
	// Mirrors MilesAudioManager::init(): open the backend device here so that
	// TheAudio is ready to accept sources/buffers before any subsystem (e.g.
	// the video player's primeVideoAudio) asks for a stream handle.
	openDevice();
}

void OpenALAudioManager::postProcessLoad()
{
	AudioManager::postProcessLoad();
}

void OpenALAudioManager::reset()
{
	// Stop everything that was playing under the previous ruleset and flush
	// pending requests BEFORE removing level-specific AudioEventInfos so no
	// live or queued event holds a dangling AudioEventInfo pointer.
	stopOrFadeByAffect(AudioAffect_All, /*fadeMusic=*/FALSE);
	while (!m_fadingAudio.empty())
		finalizeEntry(m_fadingAudio, m_fadingAudio.begin());
	removeAllAudioRequests();
	removeLevelSpecificAudioEventInfos();
	m_currentMusicTrackName.clear();
	if (m_videoAudioStream) {
		m_videoAudioStream->reset();
	}
	AudioManager::reset();
}

void OpenALAudioManager::update()
{
	AudioManager::update();
	processRequestList();
	processPlayingList();
	processFadingList();
	if (m_videoAudioStream) {
		m_videoAudioStream->update();
	}
}

UnsignedInt OpenALAudioManager::getNum2DSamples() const
{
	return m_num2DSamples;
}

UnsignedInt OpenALAudioManager::getNum3DSamples() const
{
	return m_num3DSamples;
}

UnsignedInt OpenALAudioManager::getNumStreams() const
{
	return m_numStreams;
}

void OpenALAudioManager::openDevice()
{
	if (m_device != nullptr) {
		return;
	}
	if (TheGlobalData && !TheGlobalData->m_audioOn) {
		return;
	}

	const char* requestedDev = nullptr;
	if (m_selectedProvider < m_providers.size() && m_providers[m_selectedProvider] != "Default") {
		requestedDev = m_providers[m_selectedProvider].str();
	} else if (!m_prefProvider.isEmpty() && m_prefProvider != "Default") {
		requestedDev = m_prefProvider.str();
	}

	m_device = alcOpenDevice(requestedDev);
	if (m_device == nullptr && requestedDev != nullptr) {
		m_device = alcOpenDevice(nullptr); // fallback to system default
	}
	if (m_device == nullptr) {
		DEBUG_LOG(("OpenALAudioManager: alcOpenDevice failed"));
		setOn(FALSE, AudioAffect_All);
		return;
	}

	m_context = alcCreateContext(m_device, nullptr);
	if (m_context == nullptr) {
		DEBUG_LOG(("OpenALAudioManager: alcCreateContext failed"));
		alcCloseDevice(m_device);
		m_device = nullptr;
		setOn(FALSE, AudioAffect_All);
		return;
	}

	alcMakeContextCurrent(m_context);
	alDistanceModel(AL_INVERSE_DISTANCE_CLAMPED);
	alListener3f(AL_POSITION, 0.0f, 0.0f, 0.0f);
	alListener3f(AL_VELOCITY, 0.0f, 0.0f, 0.0f);
	const ALfloat orientation[6] = { 0.0f, 0.0f, -1.0f, 0.0f, 1.0f, 0.0f };
	alListenerfv(AL_ORIENTATION, orientation);

	const AudioSettings* settings = getAudioSettings();
	const UnsignedInt want2D     = (settings && settings->m_sampleCount2D > 0) ? static_cast<UnsignedInt>(settings->m_sampleCount2D) : 32u;
	const UnsignedInt want3D     = (settings && settings->m_sampleCount3D > 0) ? static_cast<UnsignedInt>(settings->m_sampleCount3D) : 32u;
	const UnsignedInt wantStream = (settings && settings->m_streamCount > 0)   ? static_cast<UnsignedInt>(settings->m_streamCount)   : 8u;

	auto allocPool = [](std::vector<ALuint>& pool, UnsignedInt count, Bool relative) {
		pool.clear();
		pool.reserve(count);
		(void)alGetError();
		for (UnsignedInt i = 0; i < count; ++i) {
			ALuint src = 0;
			alGenSources(1, &src);
			if (alGetError() != AL_NO_ERROR || src == 0) {
				break;
			}
			alSourcei(src, AL_SOURCE_RELATIVE, relative ? AL_TRUE : AL_FALSE);
			pool.push_back(src);
		}
	};

	// Allocate stream pool first (music/speech/fades), then 2D UI/SFX, then 3D SFX.
	allocPool(m_poolStream, wantStream < 4u ? 4u : wantStream, TRUE);
	allocPool(m_pool2D, want2D, TRUE);
	allocPool(m_pool3D, want3D, FALSE);
	m_numStreams   = static_cast<UnsignedInt>(m_poolStream.size());
	m_num2DSamples = static_cast<UnsignedInt>(m_pool2D.size());
	m_num3DSamples = static_cast<UnsignedInt>(m_pool3D.size());

	if (m_fileCache == nullptr) {
		m_fileCache = new OpenALAudioFileCache();
	}
	if (settings && settings->m_maxCacheSize > 0) {
		m_fileCache->setMaxSize(settings->m_maxCacheSize);
	}
}

void OpenALAudioManager::closeDevice()
{
	// Stop everything first so no source is referencing a buffer the cache is
	// about to alDeleteBuffers.
	stopOrFadeByAffect(AudioAffect_All, /*fadeMusic=*/FALSE);
	removeAllAudioRequests();

	while (!m_playingSounds.empty())
		finalizeEntry(m_playingSounds, m_playingSounds.begin());
	while (!m_playingMusic.empty())
		finalizeEntry(m_playingMusic, m_playingMusic.begin());
	while (!m_playingSpeech.empty())
		finalizeEntry(m_playingSpeech, m_playingSpeech.begin());
	while (!m_fadingAudio.empty())
		finalizeEntry(m_fadingAudio, m_fadingAudio.begin());
	m_currentMusicTrackName.clear();

	if (m_videoAudioStream) {
		delete m_videoAudioStream;
		m_videoAudioStream = nullptr;
	}

	auto freePool = [](std::vector<ALuint>& pool) {
		for (ALuint src : pool) {
			if (src != 0) {
				alDeleteSources(1, &src);
			}
		}
		pool.clear();
	};
	freePool(m_pool2D);
	freePool(m_pool3D);
	freePool(m_poolStream);

	if (m_fileCache) {
		delete m_fileCache;
		m_fileCache = nullptr;
	}

	if (m_context) {
		alcMakeContextCurrent(nullptr);
		alcDestroyContext(m_context);
		m_context = nullptr;
	}
	if (m_device) {
		alcCloseDevice(m_device);
		m_device = nullptr;
	}
}

void OpenALAudioManager::enumerateProviders()
{
	m_providers.clear();

	const ALCchar* names = nullptr;
	if (alcIsExtensionPresent(nullptr, "ALC_ENUMERATE_ALL_EXT") == AL_TRUE) {
		names = alcGetString(nullptr, ALC_ALL_DEVICES_SPECIFIER);
	} else if (alcIsExtensionPresent(nullptr, "ALC_ENUMERATION_EXT") == AL_TRUE) {
		names = alcGetString(nullptr, ALC_DEVICE_SPECIFIER);
	}

	if (names) {
		const ALCchar* p = names;
		while (*p) {
			m_providers.push_back(AsciiString(p));
			p += std::strlen(p) + 1;
		}
	}

	if (m_providers.empty()) {
		m_providers.push_back(AsciiString("Default"));
	}

	if (m_selectedProvider == PROVIDER_ERROR) {
		m_selectedProvider = 0;
	}
}

UnsignedInt OpenALAudioManager::getProviderCount() const
{
	return static_cast<UnsignedInt>(m_providers.size());
}

AsciiString OpenALAudioManager::getProviderName(UnsignedInt providerNum) const
{
	if (providerNum >= m_providers.size()) {
		return AsciiString::TheEmptyString;
	}
	return m_providers[providerNum];
}

UnsignedInt OpenALAudioManager::getProviderIndex(AsciiString providerName) const
{
	for (UnsignedInt i = 0; i < m_providers.size(); ++i) {
		if (m_providers[i] == providerName) {
			return i;
		}
	}
	return PROVIDER_ERROR;
}

void OpenALAudioManager::selectProvider(UnsignedInt providerNdx)
{
	// ToDo: closing and reopening an ALC device on a different name requires
	// tearing down every live OpenAL source. For now, treat the selection as
	// a preference that takes effect on next openDevice().
	if (providerNdx < m_providers.size()) {
		m_selectedProvider = providerNdx;
	}
}

void OpenALAudioManager::unselectProvider()
{
	m_selectedProvider = PROVIDER_ERROR;
}

void OpenALAudioManager::setDeviceListenerPosition()
{
	if (m_context == nullptr) return;

	alListener3f(AL_POSITION,
		static_cast<ALfloat>(m_listenerPosition.x),
		static_cast<ALfloat>(m_listenerPosition.y),
		static_cast<ALfloat>(m_listenerPosition.z));

	// m_listenerOrientation is a forward-pointing vector in the game's coord system.
	const ALfloat orientation[6] = {
		static_cast<ALfloat>(m_listenerOrientation.x),
		static_cast<ALfloat>(m_listenerOrientation.y),
		static_cast<ALfloat>(m_listenerOrientation.z),
		0.0f, 0.0f, 1.0f
	};
	alListenerfv(AL_ORIENTATION, orientation);
}

void* OpenALAudioManager::getVideoAudioStreamHandle()
{
	if (m_context == nullptr) {
		return nullptr;
	}
	if (m_videoAudioStream == nullptr) {
		m_videoAudioStream = new OpenALAudioStream();
	}
	m_videoAudioStream->setVolume(m_speechVolume);
	return m_videoAudioStream;
}

void OpenALAudioManager::releaseVideoAudioStreamHandle()
{
	if (m_videoAudioStream) {
		m_videoAudioStream->reset();
	}
}

ALenum OpenALAudioManager::getALFormat(Int numChannels, Int bitsPerSample)
{
	if (numChannels == 1) {
		if (bitsPerSample == 8)  return AL_FORMAT_MONO8;
		if (bitsPerSample == 16) return AL_FORMAT_MONO16;
	} else if (numChannels == 2) {
		if (bitsPerSample == 8)  return AL_FORMAT_STEREO8;
		if (bitsPerSample == 16) return AL_FORMAT_STEREO16;
	}
	return AL_FORMAT_MONO16;
}

Real OpenALAudioManager::getFileLengthMS(AsciiString strToLoad) const
{
	if (strToLoad.isEmpty() || TheFileSystem == nullptr) {
		return 0.0f;
	}

	File* file = TheFileSystem->openFile(strToLoad.str(), File::READ | File::BINARY | File::STREAMING);
	if (file == nullptr) {
		return 0.0f;
	}

	// FFmpegFile takes ownership of `file` and closes it in its destructor,
	// reading transparently from both loose files and .big archives.
	FFmpegFile ffmpeg;
	if (!ffmpeg.open(file)) {
		return 0.0f;
	}
	return ffmpeg.getDurationMS();
}

Real OpenALAudioManagerNull::getFileLengthMS(AsciiString strToLoad) const
{
	// The null backend still reports real file lengths so scripts can compute
	// CRC-relevant delays even when no device is open (same contract as
	// MilesAudioManagerDummy inheriting Miles' real getFileLengthMS).
	return OpenALAudioManager::getFileLengthMS(strToLoad);
}

// ============================================================================
// Phase 2: game-audio playback
// ============================================================================

AudioAffect OpenALAudioManager::affectFor(AudioType t)
{
	switch (t)
	{
		case AT_Music:     return AudioAffect_Music;
		case AT_Streaming: return AudioAffect_Speech;
		case AT_SoundEffect:
		default:           return AudioAffect_Sound;
	}
}

Real OpenALAudioManager::effectiveVolume(const AudioEventRTS* event, Bool forcedSpeech) const
{
	// Mirrors MilesAudioManager::getEffectiveVolume (MilesAudioManager.cpp:2664).
	if (event == nullptr) return 0.0f;
	if (forcedSpeech) {
		Real vol = event->getVolume() * m_speechVolume;
		if (vol < 0.0f) vol = 0.0f;
		if (vol > 1.0f) vol = 1.0f;
		return vol;
	}
	const AudioEventInfo* info = event->getAudioEventInfo();
	if (info == nullptr) return 0.0f;

	Real volume = event->getVolume() * event->getVolumeShift();

	switch (info->m_soundType)
	{
		case AT_Music:
			volume *= m_musicVolume;
			break;
		case AT_Streaming:
			volume *= m_speechVolume;
			break;
		case AT_SoundEffect:
			if (event->isPositionalAudio())
			{
				volume *= m_sound3DVolume;
				// getCurrentPosition is non-const on AudioEventRTS (it refreshes
				// from the attached Object/Drawable) and effectiveVolume() is
				// const, so cast away const locally. The mutation on the event
				// is about caching the latest object position.
				AudioEventRTS* mutable_event = const_cast<AudioEventRTS*>(event);
				const Coord3D* pos = mutable_event->getCurrentPosition();
				if (pos)
				{
					Coord3D delta = m_listenerPosition;
					delta.sub(*pos);
					const Real objDistance = delta.length();

					Real objMinDistance = info->m_minDistance;
					Real objMaxDistance = info->m_maxDistance;
					const AudioSettings* audioSettings = getAudioSettings();
					if (audioSettings && (info->m_type & ST_GLOBAL))
					{
						objMinDistance = static_cast<Real>(audioSettings->m_globalMinRange);
						objMaxDistance = static_cast<Real>(audioSettings->m_globalMaxRange);
					}

					if (objDistance >= objMaxDistance)
					{
						volume = 0.0f;
					}
					else if (audioSettings
						&& audioSettings->m_use3DSoundRangeVolumeFade
						&& objDistance > objMinDistance
						&& objMaxDistance > objMinDistance)
					{
						Real attenuation = (objDistance - objMinDistance) /
						                   (objMaxDistance - objMinDistance);
						attenuation = pow(attenuation,
						                  audioSettings->m_3DSoundRangeVolumeFadeExponent);
						volume *= 1.0f - attenuation;
					}
				}
			}
			else
			{
				volume *= m_soundVolume;
			}
			break;
	}

	if (volume < 0.0f) volume = 0.0f;
	if (volume > 1.0f) volume = 1.0f;
	return volume;
}

void OpenALAudioManager::applyVolume(PlayingAudio* pa)
{
	if (pa == nullptr || pa->source == 0) return;
	alSourcef(pa->source, AL_GAIN, effectiveVolume(pa->event.Peek(), pa->forcedSpeech));
}

ALuint OpenALAudioManager::acquireSource(SourcePoolKind kind, AudioPriority incomingPriority)
{
	std::vector<ALuint>& pool = (kind == POOL_3D) ? m_pool3D
	                          : (kind == POOL_STREAM) ? m_poolStream
	                          : m_pool2D;
	if (pool.empty()) {
		if (!killLowestPrioritySoundImmediately(kind, incomingPriority)) {
			return 0;
		}
	}
	if (pool.empty()) {
		return 0;
	}
	ALuint src = pool.back();
	pool.pop_back();
	return src;
}

void OpenALAudioManager::releaseSource(ALuint source, SourcePoolKind kind)
{
	if (source == 0) return;
	alSourceStop(source);
	alSourcei(source, AL_BUFFER, 0);
	std::vector<ALuint>& pool = (kind == POOL_3D) ? m_pool3D
	                          : (kind == POOL_STREAM) ? m_poolStream
	                          : m_pool2D;
	pool.push_back(source);
}

std::list<OpenALAudioManager::PlayingAudio*>::iterator
OpenALAudioManager::finalizeEntry(std::list<PlayingAudio*>& list,
                                   std::list<PlayingAudio*>::iterator it)
{
	PlayingAudio* pa = *it;
	if (pa) {
		if (pa->type == AT_Streaming && pa->event && pa->event->getUninterruptible()) {
			setDisallowSpeech(FALSE);
		}
		if (pa->source != 0) {
			releaseSource(pa->source, pa->poolKind);
			pa->source = 0;
		}
		if (m_fileCache && pa->buffer != 0) {
			m_fileCache->closeBuffer(pa->buffer);
		}
		delete pa;
	}
	return list.erase(it);
}

std::list<OpenALAudioManager::PlayingAudio*>::iterator
OpenALAudioManager::beginFadeEntry(std::list<PlayingAudio*>& list,
                                    std::list<PlayingAudio*>::iterator it)
{
	PlayingAudio* pa = *it;
	if (!pa || pa->source == 0) {
		return finalizeEntry(list, it);
	}
	const AudioSettings* settings = getAudioSettings();
	const Int fadeFrames = (settings && settings->m_fadeAudioFrames > 0) ? settings->m_fadeAudioFrames : 30;
	pa->isFading        = TRUE;
	pa->requestStop     = TRUE;
	pa->fadeFramesTotal = fadeFrames;
	pa->fadeFramesLeft  = fadeFrames;
	pa->fadeStartVolume = effectiveVolume(pa->event.Peek(), pa->forcedSpeech);
	alSourcei(pa->source, AL_LOOPING, AL_FALSE);
	m_fadingAudio.push_back(pa);
	return list.erase(it);
}

AsciiString OpenALAudioManager::filenameForPortion(AudioEventRTS* event) const
{
	if (event == nullptr) return AsciiString::TheEmptyString;
	switch (event->getNextPlayPortion())
	{
		case PP_Attack: return event->getAttackFilename();
		case PP_Decay:  return event->getDecayFilename();
		case PP_Done:   return AsciiString::TheEmptyString;
		case PP_Sound:
		default:        return event->getFilename();
	}
}

void OpenALAudioManager::playAudioEvent(RefCountPtr<DynamicAudioEventRTS> event, Bool forcedSpeech)
{
	if (event == nullptr || m_fileCache == nullptr || m_context == nullptr) {
		return;
	}

	const AudioEventInfo* info = event->getAudioEventInfo();
	if (info == nullptr) {
		return;
	}

	// Honor AC_INTERRUPT handleToKill set by doesViolateLimit() (mirrors MilesAudioManager).
	if (event->getHandleToKill() != AHSV_NoSound) {
		stopAudioByHandle(event->getHandleToKill(), /*immediate=*/TRUE);
	}

	const AudioType type = info->m_soundType;

	// Uninterruptible speech stops any currently playing speech first (Miles parity).
	if (type == AT_Streaming && event->getUninterruptible()) {
		while (!m_playingSpeech.empty()) {
			finalizeEntry(m_playingSpeech, m_playingSpeech.begin());
		}
	}

	const AsciiString path = filenameForPortion(event.Peek());
	if (path.isEmpty()) {
		return;
	}

	// Large music/streaming files bypass the small SFX cache budget so playing a
	// music track never evicts every cached WAV SFX.
	const Bool countInSfxBudget = (type == AT_SoundEffect);
	ALuint buffer = m_fileCache->openBuffer(path, countInSfxBudget);
	if (buffer == 0) {
		return;
	}

	const Bool isPositional = !forcedSpeech && event->isPositionalAudio() && (type == AT_SoundEffect);
	const SourcePoolKind poolKind = (type == AT_Music || type == AT_Streaming) ? POOL_STREAM
	                              : isPositional ? POOL_3D : POOL_2D;

	if (type == AT_Music) {
		while (!m_playingMusic.empty()) {
			finalizeEntry(m_playingMusic, m_playingMusic.begin());
		}
	}

	ALuint source = acquireSource(poolKind, effectiveAudioPriority(event.Peek()));
	if (source == 0) {
		m_fileCache->closeBuffer(buffer);
		return;
	}

	alSourceStop(source);
	alSourcei(source, AL_BUFFER, static_cast<ALint>(buffer));
	const Bool isLoopControl = BitIsSet(info->m_control, AC_LOOP);
	const Bool hasPortions = !event->getAttackFilename().isEmpty()
		|| !event->getDecayFilename().isEmpty();
	const Bool hasVariantsOrDelay = (info->m_sounds.size() > 1) || (info->m_delayMax > 0.0f);
	// Only use hardware AL_LOOPING for single-variant, zero-delay, infinite SFX loops
	// with no attack/decay. Everything else (music, multi-variant, delayed loops)
	// transitions cleanly in handleSourceStopped().
	const Bool permanentLoop = (type != AT_Music) && isLoopControl && (info->m_loopCount == 0)
		&& !hasPortions && !hasVariantsOrDelay;
	alSourcei(source, AL_LOOPING, permanentLoop ? AL_TRUE : AL_FALSE);
	alSourcef(source, AL_PITCH, event->getPitchShift() > 0.0f ? event->getPitchShift() : 1.0f);

	PlayingAudio* pa = new PlayingAudio();
	pa->source       = source;
	pa->buffer       = buffer;
	pa->poolKind     = poolKind;
	pa->event        = event;
	pa->type         = type;
	pa->positional   = isPositional;
	pa->forcedSpeech = forcedSpeech;
	pa->affect       = forcedSpeech ? AudioAffect_Speech
	                 : (isPositional ? AudioAffect_Sound3D : affectFor(type));
	pa->paused       = FALSE;
	pa->wantsPortion = hasPortions || isLoopControl;

	if (pa->positional) {
		Real objMinDistance = info->m_minDistance;
		Real objMaxDistance = info->m_maxDistance;
		const AudioSettings* audioSettings = getAudioSettings();
		if (audioSettings && (info->m_type & ST_GLOBAL)) {
			objMinDistance = static_cast<Real>(audioSettings->m_globalMinRange);
			objMaxDistance = static_cast<Real>(audioSettings->m_globalMaxRange);
		}
		if (objMinDistance <= 0.0f) objMinDistance = 1.0f;
		if (objMaxDistance < objMinDistance) objMaxDistance = objMinDistance;

		alSourcei(source, AL_SOURCE_RELATIVE, AL_FALSE);
		alSourcef(source, AL_ROLLOFF_FACTOR, 1.0f);
		alSourcef(source, AL_REFERENCE_DISTANCE, static_cast<ALfloat>(objMinDistance));
		alSourcef(source, AL_MAX_DISTANCE, static_cast<ALfloat>(objMaxDistance));
		const Coord3D* p = event->getCurrentPosition();
		if (p) {
			alSource3f(source, AL_POSITION,
				static_cast<ALfloat>(p->x),
				static_cast<ALfloat>(p->y),
				static_cast<ALfloat>(p->z));
		}
	} else {
		alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE);
		alSourcef(source, AL_ROLLOFF_FACTOR, 0.0f);
		alSource3f(source, AL_POSITION, 0.0f, 0.0f, 0.0f);
	}

	applyVolume(pa);

	(void)alGetError();
	alSourcePlay(source);

	const ALenum err = alGetError();
	if (err != AL_NO_ERROR) {
		DEBUG_LOG(("OpenALAudioManager: alSourcePlay failed (0x%x) for '%s'",
			err, path.str()));
		releaseSource(source, poolKind);
		m_fileCache->closeBuffer(buffer);
		delete pa;
		return;
	}

	if (type == AT_Music) {
		m_currentMusicTrackName = event->getEventName();
		m_playingMusic.push_back(pa);
	} else if (type == AT_Streaming || forcedSpeech) {
		m_playingSpeech.push_back(pa);
		if (type == AT_Streaming && event->getUninterruptible()) {
			setDisallowSpeech(TRUE);
		}
	} else {
		m_playingSounds.push_back(pa);
	}
}

Bool OpenALAudioManager::shouldProcessRequestThisFrame(const AudioRequest* req) const
{
	// Mirrors MilesAudioManager::shouldProcessRequestThisFrame.
	if (req == nullptr || req->m_pendingEvent == nullptr) return TRUE;
	return req->m_pendingEvent->getDelay() < MSEC_PER_LOGICFRAME_REAL;
}

void OpenALAudioManager::adjustRequest(AudioRequest* req)
{
	// Mirrors MilesAudioManager::adjustRequest: tick the delay
	// timer by one logic frame so a delayed event becomes eligible next frame.
	if (req == nullptr || req->m_pendingEvent == nullptr) {
		return;
	}
	req->m_pendingEvent->decrementDelay(MSEC_PER_LOGICFRAME_REAL);
	req->m_requiresCheckForSample = TRUE;
}

void OpenALAudioManager::processRequestList()
{
	// Mirrors MilesAudioManager::processRequestList. Iterate rather
	// than drain so delayed requests can be left in place for next frame.
	auto it = m_audioRequests.begin();
	while (it != m_audioRequests.end()) {
		AudioRequest* req = *it;
		if (req == nullptr) {
			it = m_audioRequests.erase(it);
			continue;
		}

		if (!shouldProcessRequestThisFrame(req)) {
			adjustRequest(req);
			++it;
			continue;
		}

		switch (req->m_request)
		{
			case AR_Play:
				if (req->m_pendingEvent != nullptr) {
					RefCountPtr<DynamicAudioEventRTS> ev = req->m_pendingEvent;
					req->m_pendingEvent = nullptr;
					Bool allowPlay = TRUE;
					if (req->m_requiresCheckForSample && m_sound != nullptr) {
						const AudioEventInfo* info = ev->getAudioEventInfo();
						if (info && info->m_soundType == AT_SoundEffect) {
							allowPlay = m_sound->canPlayNow(ev.Peek());
						}
					}
					if (allowPlay) {
						playAudioEvent(ev);
					}
				}
				break;
			case AR_Stop:
				if (req->m_pendingEvent == nullptr) {
					stopAudioByHandle(req->m_handleToInteractOn, /*immediate=*/FALSE);
				}
				break;
			case AR_Pause:
				if (req->m_pendingEvent == nullptr) {
					pauseAudioByHandle(req->m_handleToInteractOn);
				}
				break;
		}

		releaseAudioRequest(req);
		it = m_audioRequests.erase(it);
	}
}

Bool OpenALAudioManager::handleSourceStopped(PlayingAudio* pa)
{
	// Return TRUE if the entry should keep playing (we rewound / swapped
	// buffer / kicked the source), FALSE if the caller should finalize it.
	if (pa == nullptr || pa->event == nullptr || pa->source == 0) return FALSE;

	AudioEventRTS* ev = pa->event.Peek();
	const AudioEventInfo* info = ev->getAudioEventInfo();
	if (info == nullptr) return FALSE;

	// Retail MusicTrack INIs do not set AC_LOOP; Miles unconditionally loops all
	// AT_Music streams until stopped or faded.
	if (pa->type == AT_Music && !pa->requestStop) {
		alSourceRewind(pa->source);
		alSourcePlay(pa->source);
		return TRUE;
	}

	const PortionToPlay curPortion = ev->getNextPlayPortion();
	const Bool isLoopControl = BitIsSet(info->m_control, AC_LOOP);

	if (curPortion == PP_Sound && !pa->requestStop && isLoopControl) {
		Bool continueLoop = FALSE;
		if (info->m_loopCount == 0) {
			continueLoop = TRUE;
		} else {
			ev->decreaseLoopCount();
			continueLoop = ev->hasMoreLoops();
		}
		if (continueLoop) {
			// Pick next variant / delay for multi-variant or delayed loops.
			const Bool needsRequeue = (info->m_sounds.size() > 1) || (info->m_delayMax > 0.0f);
			if (needsRequeue) {
				ev->generateFilename();
				ev->generatePlayInfo();
				if (ev->getDelay() >= MSEC_PER_LOGICFRAME_REAL) {
					AudioRequest* req = allocateAudioRequest();
					req->m_pendingEvent = pa->event;
					req->m_requiresCheckForSample = true;
					req->m_request = AR_Play;
					appendAudioRequest(req);
					return FALSE; // free AL source during inter-loop delay
				}
				const AsciiString nextFile = ev->getFilename();
				if (!nextFile.isEmpty() && m_fileCache != nullptr) {
					ALuint nextBuf = m_fileCache->openBuffer(nextFile, pa->type == AT_SoundEffect);
					if (nextBuf != 0) {
						alSourceStop(pa->source);
						alSourcei(pa->source, AL_BUFFER, static_cast<ALint>(nextBuf));
						m_fileCache->closeBuffer(pa->buffer);
						pa->buffer = nextBuf;
						alSourcef(pa->source, AL_PITCH, ev->getPitchShift() > 0.0f ? ev->getPitchShift() : 1.0f);
						applyVolume(pa);
						alSourcePlay(pa->source);
						return TRUE;
					}
				}
			}
			alSourceRewind(pa->source);
			alSourcePlay(pa->source);
			return TRUE;
		}
	}

	// Attack → Sound → Decay → Done transitions.
	if (pa->wantsPortion) {
		if (pa->requestStop && curPortion == PP_Attack) {
			// Stopping during attack skips straight to decay (if any).
			ev->setNextPlayPortion(!ev->getDecayFilename().isEmpty() ? PP_Decay : PP_Done);
		} else {
			ev->advanceNextPlayPortion();
		}

		if (ev->getNextPlayPortion() != PP_Done) {
			const AsciiString next = filenameForPortion(ev);
			if (!next.isEmpty() && m_fileCache != nullptr) {
				ALuint nextBuf = m_fileCache->openBuffer(next, pa->type == AT_SoundEffect);
				if (nextBuf != 0) {
					alSourceStop(pa->source);
					alSourcei(pa->source, AL_BUFFER, static_cast<ALint>(nextBuf));
					const Bool hasVariantsOrDelay = (info->m_sounds.size() > 1) || (info->m_delayMax > 0.0f);
					const Bool hardLoopNext = (pa->type != AT_Music)
						&& (ev->getNextPlayPortion() == PP_Sound)
						&& !pa->requestStop
						&& isLoopControl && info->m_loopCount == 0
						&& !hasVariantsOrDelay
						&& ev->getDecayFilename().isEmpty();
					alSourcei(pa->source, AL_LOOPING, hardLoopNext ? AL_TRUE : AL_FALSE);
					m_fileCache->closeBuffer(pa->buffer);
					pa->buffer = nextBuf;
					applyVolume(pa);
					alSourcePlay(pa->source);
					return TRUE;
				}
			}
		}
	}

	return FALSE;
}

void OpenALAudioManager::processPlayingList()
{
	const AudioSettings* audioSettings = getAudioSettings();
	const Real minVol = audioSettings ? audioSettings->m_minVolume : 0.0f;

	// SFX + speech lists: poll for stopped, transition portions / loops,
	// refresh positional sources and cull out-of-range 3D sounds.
	auto updateNonMusic = [this, minVol](std::list<PlayingAudio*>& list) {
		auto it = list.begin();
		while (it != list.end()) {
			PlayingAudio* pa = *it;
			if (pa == nullptr || pa->source == 0) {
				it = list.erase(it);
				continue;
			}

			// Graceful stop on owner death: let the current sample finish naturally
			// (stopping any infinite loop) so death/explosion SFX aren't truncated.
			if (pa->event && pa->event->isDead() && !pa->requestStop) {
				pa->requestStop = TRUE;
				alSourcei(pa->source, AL_LOOPING, AL_FALSE);
			}

			if (pa->paused) {
				++it;
				continue;
			}

			ALint state = 0;
			alGetSourcei(pa->source, AL_SOURCE_STATE, &state);
			if (state == AL_STOPPED) {
				if (handleSourceStopped(pa)) {
					++it;
				} else {
					it = finalizeEntry(list, it);
				}
				continue;
			}

			if (pa->positional && pa->event) {
				const Coord3D* p = pa->event->getCurrentPosition();
				if (p == nullptr) {
					// Owner disappeared without a valid position — cull source.
					it = finalizeEntry(list, it);
					continue;
				}
				const Real vol = effectiveVolume(pa->event.Peek(), pa->forcedSpeech);
				if (minVol > 0.0f && vol < minVol) {
					// Out of hearing range: cull so off-screen looping 3D sounds
					// don't pin AL sources forever (mirrors MilesAudioManager:2357).
					it = finalizeEntry(list, it);
					continue;
				}
				alSource3f(pa->source, AL_POSITION,
					static_cast<ALfloat>(p->x),
					static_cast<ALfloat>(p->y),
					static_cast<ALfloat>(p->z));
				alSourcef(pa->source, AL_GAIN, vol);
			} else if (m_volumeHasChanged) {
				applyVolume(pa);
			}
			++it;
		}
	};

	updateNonMusic(m_playingSounds);
	updateNonMusic(m_playingSpeech);

	// Music list: completion bumps pa->loopCompletions on the active track so
	// hasMusicTrackCompleted() matches Miles semantics across track switches.
	auto it = m_playingMusic.begin();
	while (it != m_playingMusic.end()) {
		PlayingAudio* pa = *it;
		if (pa == nullptr || pa->source == 0) {
			it = m_playingMusic.erase(it);
			continue;
		}
		if (pa->paused) {
			++it;
			continue;
		}
		ALint state = 0;
		alGetSourcei(pa->source, AL_SOURCE_STATE, &state);
		if (state == AL_STOPPED) {
			++pa->loopCompletions;
			if (handleSourceStopped(pa)) {
				++it;
				continue;
			}
			it = finalizeEntry(m_playingMusic, it);
			continue;
		}
		if (m_volumeHasChanged) {
			applyVolume(pa);
		}
		++it;
	}

	m_volumeHasChanged = FALSE;
}

void OpenALAudioManager::processFadingList()
{
	auto it = m_fadingAudio.begin();
	while (it != m_fadingAudio.end()) {
		PlayingAudio* pa = *it;
		if (pa == nullptr || pa->source == 0) {
			it = m_fadingAudio.erase(it);
			continue;
		}
		if (pa->paused) {
			++it;
			continue;
		}
		ALint state = 0;
		alGetSourcei(pa->source, AL_SOURCE_STATE, &state);
		--pa->fadeFramesLeft;
		if (state == AL_STOPPED || pa->fadeFramesLeft <= 0 || pa->fadeFramesTotal <= 0) {
			it = finalizeEntry(m_fadingAudio, it);
			continue;
		}
		const Real frac = static_cast<Real>(pa->fadeFramesLeft) / static_cast<Real>(pa->fadeFramesTotal);
		alSourcef(pa->source, AL_GAIN, static_cast<ALfloat>(pa->fadeStartVolume * frac));
		++it;
	}
}

void OpenALAudioManager::stopAudioByHandle(AudioHandle handle, Bool immediate)
{
	if (handle == AHSV_StopTheMusic) {
		stopOrFadeByAffect(AudioAffect_Music, /*fadeMusic=*/FALSE);
		return;
	}
	if (handle == AHSV_StopTheMusicFade) {
		stopOrFadeByAffect(AudioAffect_Music, /*fadeMusic=*/TRUE);
		return;
	}

	// Cancel queued AR_Play requests for this handle when stopping immediately,
	// or for non-one-shot (music/speech/looping) sounds.
	for (auto it = m_audioRequests.begin(); it != m_audioRequests.end(); ) {
		AudioRequest* req = *it;
		if (req && req->m_request == AR_Play && req->m_pendingEvent
			&& req->m_pendingEvent->getPlayingHandle() == handle)
		{
			const AudioEventInfo* info = req->m_pendingEvent->getAudioEventInfo();
			const Bool isOneShotSfx = info && (info->m_soundType == AT_SoundEffect)
				&& !BitIsSet(info->m_control, AC_LOOP);
			if (immediate || !isOneShotSfx) {
				releaseAudioRequest(req);
				it = m_audioRequests.erase(it);
				continue;
			}
		}
		++it;
	}

	auto walk = [&](std::list<PlayingAudio*>& list) {
		for (auto it = list.begin(); it != list.end(); ++it) {
			PlayingAudio* pa = *it;
			if (pa && pa->event && pa->event->getPlayingHandle() == handle) {
				if (immediate || pa->type == AT_Music || pa->type == AT_Streaming) {
					finalizeEntry(list, it);
				} else {
					// Graceful stop: clear hardware looping and mark requestStop so
					// the current sample finishes (and transitions to decay if present)
					// rather than abruptly cutting mid-waveform.
					pa->requestStop = TRUE;
					alSourcei(pa->source, AL_LOOPING, AL_FALSE);
				}
				return true;
			}
		}
		return false;
	};
	if (walk(m_playingSounds)) return;
	if (walk(m_playingMusic)) return;
	walk(m_playingSpeech);
}

Bool OpenALAudioManager::isCurrentlyPlaying(AudioHandle handle)
{
	if (handle == AHSV_NoSound) return FALSE;
	auto checkList = [handle](const std::list<PlayingAudio*>& list) -> Bool {
		for (const PlayingAudio* pa : list) {
			if (pa && pa->event && pa->event->getPlayingHandle() == handle) {
				return TRUE;
			}
		}
		return FALSE;
	};
	if (checkList(m_playingSounds)) return TRUE;
	if (checkList(m_playingMusic))  return TRUE;
	if (checkList(m_playingSpeech)) return TRUE;
	for (const AudioRequest* req : m_audioRequests) {
		if (req && req->m_request == AR_Play && req->m_pendingEvent
			&& req->m_pendingEvent->getPlayingHandle() == handle)
		{
			return TRUE;
		}
	}
	return FALSE;
}

void OpenALAudioManager::pauseAudioByHandle(AudioHandle handle)
{
	auto walk = [&](std::list<PlayingAudio*>& list) {
		for (PlayingAudio* pa : list) {
			if (pa && pa->event && pa->event->getPlayingHandle() == handle) {
				alSourcePause(pa->source);
				pa->paused = TRUE;
				return true;
			}
		}
		return false;
	};
	if (walk(m_playingSounds)) return;
	if (walk(m_playingMusic)) return;
	walk(m_playingSpeech);
}

void OpenALAudioManager::stopOrFadeByAffect(AudioAffect which, Bool fadeMusic)
{
	auto walk = [&](std::list<PlayingAudio*>& list, Bool fade) {
		auto it = list.begin();
		while (it != list.end()) {
			PlayingAudio* pa = *it;
			if (pa && (pa->affect & which)) {
				it = fade ? beginFadeEntry(list, it) : finalizeEntry(list, it);
			} else {
				++it;
			}
		}
	};
	walk(m_playingSounds, FALSE);
	walk(m_playingMusic, fadeMusic);
	walk(m_playingSpeech, FALSE);
	walk(m_fadingAudio, FALSE);
}

void OpenALAudioManager::pauseByAffect(AudioAffect which)
{
	// Discard pending AR_Play requests for paused categories (mirrors MilesAudioManager:565).
	for (auto it = m_audioRequests.begin(); it != m_audioRequests.end(); ) {
		AudioRequest* req = *it;
		if (req && req->m_request == AR_Play && req->m_pendingEvent) {
			const AudioEventInfo* info = req->m_pendingEvent->getAudioEventInfo();
			const AudioAffect evAffect = info
				? (req->m_pendingEvent->isPositionalAudio() && info->m_soundType == AT_SoundEffect
					? AudioAffect_Sound3D : affectFor(info->m_soundType))
				: AudioAffect_Sound;
			if (evAffect & which) {
				releaseAudioRequest(req);
				it = m_audioRequests.erase(it);
				continue;
			}
		}
		++it;
	}

	auto walk = [&](std::list<PlayingAudio*>& list) {
		for (PlayingAudio* pa : list) {
			if (pa && (pa->affect & which) && pa->source != 0 && !pa->paused) {
				alSourcePause(pa->source);
				pa->paused = TRUE;
			}
		}
	};
	walk(m_playingSounds);
	walk(m_playingMusic);
	walk(m_playingSpeech);
	walk(m_fadingAudio);
}

void OpenALAudioManager::resumeByAffect(AudioAffect which)
{
	auto walk = [&](std::list<PlayingAudio*>& list) {
		for (PlayingAudio* pa : list) {
			if (pa && (pa->affect & which) && pa->source != 0 && pa->paused) {
				alSourcePlay(pa->source);
				pa->paused = FALSE;
			}
		}
	};
	walk(m_playingSounds);
	walk(m_playingMusic);
	walk(m_playingSpeech);
	walk(m_fadingAudio);
}

void OpenALAudioManager::stopAudio(AudioAffect which)
{
	stopOrFadeByAffect(which, /*fadeMusic=*/FALSE);
}

void OpenALAudioManager::pauseAudio(AudioAffect which)
{
	pauseByAffect(which);
}

void OpenALAudioManager::resumeAudio(AudioAffect which)
{
	resumeByAffect(which);
}

void OpenALAudioManager::pauseAmbient(Bool /*shouldPause*/)
{
	// Mirrors MilesAudioManager::pauseAmbient (no-op; never freeze all 2D/3D SFX).
}

void OpenALAudioManager::killAudioEventImmediately(AudioHandle audioEvent)
{
	stopAudioByHandle(audioEvent, /*immediate=*/TRUE);
}

AsciiString OpenALAudioManager::nextMusicTrack()
{
	// Use the base class's track-name table to pick the successor; hand off
	// to MusicManager which queues AR_Play via the request pipe.
	if (m_currentMusicTrackName.isEmpty()) {
		if (m_musicTracks.empty()) return AsciiString::TheEmptyString;
		m_currentMusicTrackName = m_musicTracks.front();
	} else {
		m_currentMusicTrackName = nextTrackName(m_currentMusicTrackName);
	}
	stopOrFadeByAffect(AudioAffect_Music);

	AudioEventRTS ev(m_currentMusicTrackName);
	TheAudio->addAudioEvent(&ev);
	return m_currentMusicTrackName;
}

AsciiString OpenALAudioManager::prevMusicTrack()
{
	if (m_currentMusicTrackName.isEmpty()) {
		if (m_musicTracks.empty()) return AsciiString::TheEmptyString;
		m_currentMusicTrackName = m_musicTracks.back();
	} else {
		m_currentMusicTrackName = prevTrackName(m_currentMusicTrackName);
	}
	stopOrFadeByAffect(AudioAffect_Music);

	AudioEventRTS ev(m_currentMusicTrackName);
	TheAudio->addAudioEvent(&ev);
	return m_currentMusicTrackName;
}

Bool OpenALAudioManager::isMusicPlaying() const
{
	for (const PlayingAudio* pa : m_playingMusic) {
		if (pa == nullptr || pa->source == 0 || pa->paused) continue;
		ALint state = 0;
		alGetSourcei(pa->source, AL_SOURCE_STATE, &state);
		if (state == AL_PLAYING) return TRUE;
	}
	return FALSE;
}

Bool OpenALAudioManager::hasMusicTrackCompleted(const AsciiString& trackName, Int numberOfTimes) const
{
	if (trackName.isEmpty()) return FALSE;
	// Match MilesAudioManager::hasMusicTrackCompleted: inspect the currently
	// active (non-fading) music entry matching trackName.
	for (const PlayingAudio* pa : m_playingMusic) {
		if (pa && !pa->isFading && pa->event && pa->event->getEventName() == trackName) {
			if (numberOfTimes <= 0) return TRUE;
			return pa->loopCompletions >= static_cast<UnsignedInt>(numberOfTimes);
		}
	}
	return FALSE;
}

AsciiString OpenALAudioManager::getMusicTrackName() const
{
	return m_currentMusicTrackName;
}

void OpenALAudioManager::adjustVolumeOfPlayingAudio(AsciiString eventName, Real newVolume)
{
	auto walk = [&](std::list<PlayingAudio*>& list) {
		for (PlayingAudio* pa : list) {
			if (pa && pa->event && pa->event->getEventName() == eventName) {
				pa->event->setVolume(newVolume);
				applyVolume(pa);
			}
		}
	};
	walk(m_playingSounds);
	walk(m_playingMusic);
	walk(m_playingSpeech);
}

void OpenALAudioManager::removePlayingAudio(AsciiString eventName)
{
	auto walk = [&](std::list<PlayingAudio*>& list) {
		auto it = list.begin();
		while (it != list.end()) {
			PlayingAudio* pa = *it;
			if (pa && pa->event && pa->event->getEventName() == eventName) {
				it = finalizeEntry(list, it);
			} else {
				++it;
			}
		}
	};
	walk(m_playingSounds);
	walk(m_playingMusic);
	walk(m_playingSpeech);
}

void OpenALAudioManager::setVolume(Real volume, AudioAffect whichToAffect)
{
	// Base class updates the category volume state vars; once that lands we
	// can push the resulting effectiveVolume to every playing AL source.
	AudioManager::setVolume(volume, whichToAffect);

	auto walk = [&](std::list<PlayingAudio*>& list) {
		for (PlayingAudio* pa : list) {
			if (pa && pa->source != 0 && (pa->affect & whichToAffect)) {
				applyVolume(pa);
			}
		}
	};
	walk(m_playingSounds);
	walk(m_playingMusic);
	walk(m_playingSpeech);
	if (m_videoAudioStream && (whichToAffect & AudioAffect_Speech)) {
		m_videoAudioStream->setVolume(m_speechVolume);
	}
}

void OpenALAudioManager::setListenerPosition(const Coord3D* newListenerPos, const Coord3D* newListenerOrientation)
{
	// Base class stores the state; push it into OpenAL right away so positional
	// sources that were just started track the current tactical camera.
	AudioManager::setListenerPosition(newListenerPos, newListenerOrientation);
	setDeviceListenerPosition();
}

// ============================================================================
// Polyphony culling
// ============================================================================

Int OpenALAudioManager::countEventName(const AsciiString& eventName) const
{
	Int count = 0;
	auto walk = [&](const std::list<PlayingAudio*>& list) {
		for (const PlayingAudio* pa : list) {
			if (pa && pa->event && pa->event->getEventName() == eventName) ++count;
		}
	};
	walk(m_playingSounds);
	walk(m_playingMusic);
	walk(m_playingSpeech);
	for (const AudioRequest* req : m_audioRequests) {
		if (req && req->m_pendingEvent
			&& req->m_pendingEvent->getEventName() == eventName) {
			++count;
		}
	}
	return count;
}

Bool OpenALAudioManager::isPlayingAlready(AudioEventRTS* event) const
{
	if (event == nullptr) return FALSE;
	return countEventName(event->getEventName()) > 0;
}

Bool OpenALAudioManager::isObjectPlayingVoice(UnsignedInt objID) const
{
	if (objID == 0) return FALSE;
	auto walk = [&](const std::list<PlayingAudio*>& list) {
		for (const PlayingAudio* pa : list) {
			if (!pa || !pa->event) continue;
			const AudioEventInfo* info = pa->event->getAudioEventInfo();
			if (!info || !(info->m_type & ST_VOICE)) continue;
			// Const getter on AudioEventRTS isn't available for ObjectID; cast
			// away const locally since the query is read-only semantically.
			AudioEventRTS* mutable_event = const_cast<AudioEventRTS*>(static_cast<const AudioEventRTS*>(pa->event.Peek()));
			if (static_cast<UnsignedInt>(mutable_event->getObjectID()) == objID) return true;
		}
		return false;
	};
	if (walk(m_playingSounds)) return TRUE;
	if (walk(m_playingMusic)) return TRUE;
	if (walk(m_playingSpeech)) return TRUE;
	return FALSE;
}

Bool OpenALAudioManager::doesViolateLimit(AudioEventRTS* event) const
{
	if (event == nullptr) return FALSE;
	const AudioEventInfo* info = event->getAudioEventInfo();
	if (info == nullptr || info->m_limit <= 0) return FALSE;

	event->setHandleToKill(AHSV_NoSound);

	Int playingCount = 0;
	Int requestCount = 0;
	AudioHandle oldestHandle = AHSV_NoSound;
	auto scanList = [&](const std::list<PlayingAudio*>& list) {
		for (const PlayingAudio* pa : list) {
			if (pa && pa->event && pa->event->getEventName() == event->getEventName()) {
				if (oldestHandle == AHSV_NoSound) {
					oldestHandle = pa->event->getPlayingHandle();
				}
				++playingCount;
			}
		}
	};
	scanList(m_playingSounds);
	scanList(m_playingMusic);
	scanList(m_playingSpeech);
	for (const AudioRequest* req : m_audioRequests) {
		if (req && req->m_request == AR_Play && req->m_pendingEvent
			&& req->m_pendingEvent->getEventName() == event->getEventName())
		{
			++requestCount;
		}
	}

	const Int totalCount = playingCount + requestCount;
	if (totalCount < info->m_limit) return FALSE;

	// Mirrors MilesAudioManager: AC_INTERRUPT permits over-limit only when
	// queued same-frame requests haven't already saturated the limit AND there
	// is a live playing handle to interrupt.
	if (BitIsSet(info->m_control, AC_INTERRUPT) && requestCount < info->m_limit && oldestHandle != AHSV_NoSound) {
		event->setHandleToKill(oldestHandle);
		return FALSE;
	}
	return TRUE;
}

Bool OpenALAudioManager::isPlayingLowerPriority(AudioEventRTS* event) const
{
	if (event == nullptr) return FALSE;
	const AudioPriority myPriority = effectiveAudioPriority(event);
	auto walk = [&](const std::list<PlayingAudio*>& list) {
		for (const PlayingAudio* pa : list) {
			if (pa && pa->event && effectiveAudioPriority(pa->event.Peek()) < myPriority) {
				return true;
			}
		}
		return false;
	};
	if (walk(m_playingSounds)) return TRUE;
	if (walk(m_playingSpeech)) return TRUE;
	return FALSE;
}

Bool OpenALAudioManager::killLowestPrioritySoundImmediately(SourcePoolKind kind, AudioPriority incomingPriority)
{
	// Only evict an entry from the requested pool whose priority is strictly
	// lower than incomingPriority (or any fading entry in that pool first).
	for (auto it = m_fadingAudio.begin(); it != m_fadingAudio.end(); ++it) {
		PlayingAudio* pa = *it;
		if (pa && pa->poolKind == kind) {
			finalizeEntry(m_fadingAudio, it);
			return TRUE;
		}
	}

	PlayingAudio* victim = nullptr;
	std::list<PlayingAudio*>* victimList = nullptr;
	std::list<PlayingAudio*>::iterator victimIt;

	auto scan = [&](std::list<PlayingAudio*>& list) {
		for (auto it = list.begin(); it != list.end(); ++it) {
			PlayingAudio* pa = *it;
			if (!pa || !pa->event || pa->poolKind != kind) continue;
			const AudioPriority prio = effectiveAudioPriority(pa->event.Peek());
			if (prio >= incomingPriority) continue;
			if (!victim || prio < effectiveAudioPriority(victim->event.Peek())) {
				victim = pa;
				victimList = &list;
				victimIt = it;
			}
		}
	};
	scan(m_playingSounds);
	if (kind == POOL_STREAM) {
		scan(m_playingSpeech);
	}

	if (victim && victimList) {
		finalizeEntry(*victimList, victimIt);
		return TRUE;
	}
	return FALSE;
}

// ============================================================================
// friend_forcePlayAudioEventRTS — synchronous, bypasses the request queue.
// ============================================================================

void OpenALAudioManager::friend_forcePlayAudioEventRTS(const AudioEventRTS* eventToPlay)
{
	if (eventToPlay == nullptr) return;

	// Resolve metadata if the caller handed us a bare event.
	if (!eventToPlay->getAudioEventInfo()) {
		getInfoForAudioEvent(eventToPlay);
		if (!eventToPlay->getAudioEventInfo()) {
			DEBUG_CRASH(("No info for forced audio event '%s'",
				eventToPlay->getEventName().str()));
			return;
		}
	}

	switch (eventToPlay->getAudioEventInfo()->m_soundType)
	{
		case AT_Music:
			if (!isOn(AudioAffect_Music)) return;
			break;
		case AT_SoundEffect:
			if (!isOn(AudioAffect_Sound) || !isOn(AudioAffect_Sound3D)) return;
			break;
		case AT_Streaming:
			if (!isOn(AudioAffect_Speech)) return;
			break;
	}

	// Pool-allocate a ref-counted copy matching GameAudio::addAudioEvent.
	RefCountPtr<DynamicAudioEventRTS> ev;
	ev.Assign_No_Add_Ref(newInstance(DynamicAudioEventRTS)(*eventToPlay));
	ev->generateFilename();
	ev->generatePlayInfo();

	for (std::list<std::pair<AsciiString, Real> >::iterator it = m_adjustedVolumes.begin();
		 it != m_adjustedVolumes.end(); ++it)
	{
		if (it->first == ev->getEventName()) {
			ev->setVolume(it->second);
			break;
		}
	}

	playAudioEvent(ev, /*forcedSpeech=*/TRUE);
}

// ============================================================================
// Stub closures — Miles parity for the few overrides that previously returned
// neutral defaults. Walks the m_playing* lists and uses finalizeEntry() so the
// AL source returns to the pool, the file-cache buffer ref is dropped, and the
// owning AudioEventRTS is released.
// ============================================================================

void OpenALAudioManager::removeAllDisabledAudio()
{
	// Mirrors MilesAudioManager::removeAllDisabledAudio (line 2175): events whose
	// runtime volume has been zeroed (e.g. INI reload disabling a sound, or the
	// SoundManager muting via adjustVolumeOfPlayingAudio) should be torn down so
	// they don't keep an AL source pinned. Walk all three playing lists.
	auto sweep = [this](std::list<PlayingAudio*>& list) {
		auto it = list.begin();
		while (it != list.end()) {
			PlayingAudio* pa = *it;
			if (pa && pa->event && pa->event->getVolume() == 0.0f) {
				it = finalizeEntry(list, it);
			} else {
				++it;
			}
		}
	};
	sweep(m_playingSounds);
	sweep(m_playingMusic);
	sweep(m_playingSpeech);
}

void OpenALAudioManager::closeAnySamplesUsingFile(const void* fileToClose)
{
	// Miles tracks `m_file` (a raw decoded-sample pointer) per playing entry and
	// matches it against fileToClose; it is invoked from AudioFileCache when a
	// sample is being unloaded. Our OpenALAudioFileCache is refcount-based and
	// the buffer lifetime is already pinned for any in-flight PlayingAudio (via
	// the openBuffer/closeBuffer pair in playAudioEvent/finalizeEntry), so a
	// sample cannot be torn out from under us by the cache. There is no opaque
	// `void*` file pointer that we share with external callers, and nothing in
	// the BGFX pipeline currently invokes this override. Defensive no-op: if a
	// future caller appears, the worst that happens is we leave entries playing,
	// which is safe given our refcount model.
	(void)fileToClose;
}

void OpenALAudioManager::notifyOfAudioCompletion(UnsignedInt audioCompleted, UnsignedInt flags)
{
	// In Miles this is the AIL end-of-sample callback dispatcher. On the OpenAL
	// pipeline we already poll source state in processPlayingList()/handleSourceStopped
	// every frame, so the bookkeeping (loop refire, portion advance, music-completion
	// counter, speech disallow window) happens internally without callbacks. This
	// override exists so external code paths that emit a completion notification
	// by AudioHandle still work: locate the matching entry and force-finalize it.
	(void)flags;
	const AudioHandle handle = static_cast<AudioHandle>(audioCompleted);
	auto findAndFinalize = [this, handle](std::list<PlayingAudio*>& list) -> Bool {
		for (auto it = list.begin(); it != list.end(); ++it) {
			PlayingAudio* pa = *it;
			if (pa && pa->event && pa->event->getPlayingHandle() == handle) {
				if (!handleSourceStopped(pa)) {
					finalizeEntry(list, it);
				}
				return TRUE;
			}
		}
		return FALSE;
	};
	if (findAndFinalize(m_playingSounds)) return;
	if (findAndFinalize(m_playingMusic))  return;
	(void)findAndFinalize(m_playingSpeech);
}

#if defined(RTS_DEBUG)
void OpenALAudioManager::audioDebugDisplay(DebugDisplayInterface* dd, void* /*userData*/, FILE* fp)
{
	// Lightweight overlay: one line per active source across all three lists.
	// Output goes to the in-game DebugDisplayInterface when available, otherwise
	// to fp (or stderr as last resort).
	auto emit = [dd, fp](const char* line) {
		if (dd) {
			// DebugDisplayInterface uses printf-style printing; we don't pull in
			// its full API here to keep this header-light. Fallback to fp/stderr
			// is sufficient for log-based inspection.
		}
		std::fprintf(fp ? fp : stderr, "%s\n", line);
	};

	char buf[256];
	std::snprintf(buf, sizeof(buf),
		"[OpenAL] pools: 2d=%zu 3d=%zu stream=%zu  sfx=%zu music=%zu speech=%zu fade=%zu",
		m_pool2D.size(), m_pool3D.size(), m_poolStream.size(),
		m_playingSounds.size(), m_playingMusic.size(), m_playingSpeech.size(), m_fadingAudio.size());
	emit(buf);

	auto dump = [&](const char* tag, const std::list<PlayingAudio*>& list) {
		for (std::list<PlayingAudio*>::const_iterator it = list.begin();
			 it != list.end(); ++it)
		{
			const PlayingAudio* pa = *it;
			if (!pa || !pa->event) continue;
			ALint state = AL_INITIAL;
			if (pa->source != 0) {
				alGetSourcei(pa->source, AL_SOURCE_STATE, &state);
			}
			std::snprintf(buf, sizeof(buf),
				"  %s '%s' src=%u state=0x%x vol=%.2f pos=%d paused=%d",
				tag,
				pa->event->getEventName().str(),
				static_cast<unsigned>(pa->source),
				static_cast<unsigned>(state),
				static_cast<float>(effectiveVolume(pa->event.Peek())),
				pa->positional ? 1 : 0,
				pa->paused ? 1 : 0);
			emit(buf);
		}
	};
	dump("SFX",    m_playingSounds);
	dump("MUSIC",  m_playingMusic);
	dump("SPEECH", m_playingSpeech);
}
#endif
