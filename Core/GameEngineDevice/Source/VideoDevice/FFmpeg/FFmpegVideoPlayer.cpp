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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

//////// FFmpegVideoPlayer.cpp ///////////////////////////
// Stephan Vedder, April 2025
/////////////////////////////////////////////////

//----------------------------------------------------------------------------
//         Includes
//----------------------------------------------------------------------------

#include "Precompiled/PreRTS.h"
#include "Lib/BaseType.h"
#include "VideoDevice/FFmpeg/FFmpegVideoPlayer.h"
#include "Common/AudioAffect.h"
#include "Common/GameAudio.h"
#include "Common/GameMemory.h"
#include "Common/GlobalData.h"
#include "Common/Registry.h"
#include "Common/FileSystem.h"

#include "VideoDevice/FFmpeg/FFmpegFile.h"

extern "C" {
	#include <libavcodec/avcodec.h>
	#include <libavutil/samplefmt.h>
	#include <libswscale/swscale.h>
	#include <libswresample/swresample.h>
}

#if RTS_AUDIO_OPENAL
#include "OpenALAudioDevice/OpenALAudioManager.h"
#include "OpenALAudioDevice/OpenALAudioStream.h"
#endif

#include <chrono>

//----------------------------------------------------------------------------
//         Externals
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Defines
//----------------------------------------------------------------------------
#define VIDEO_LANG_PATH_FORMAT "Data/%s/Movies/%s.%s"
#define VIDEO_PATH	"Data\\Movies"
#define VIDEO_EXT		"bik"



//----------------------------------------------------------------------------
//         Private Types
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Data
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Public Data
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Prototypes
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Private Functions
//----------------------------------------------------------------------------



//----------------------------------------------------------------------------
//         Public Functions
//----------------------------------------------------------------------------


//============================================================================
// FFmpegVideoPlayer::FFmpegVideoPlayer
//============================================================================

FFmpegVideoPlayer::FFmpegVideoPlayer()
{

}

//============================================================================
// FFmpegVideoPlayer::~FFmpegVideoPlayer
//============================================================================

FFmpegVideoPlayer::~FFmpegVideoPlayer()
{
	deinit();
}

//============================================================================
// FFmpegVideoPlayer::init
//============================================================================

void	FFmpegVideoPlayer::init()
{
	// Need to load the stuff from the ini file.
	VideoPlayer::init();

	primeVideoAudio();
}

//============================================================================
// FFmpegVideoPlayer::deinit
//============================================================================

void FFmpegVideoPlayer::deinit()
{
	if (TheAudio) {
		TheAudio->releaseVideoAudioStreamHandle();
	}
	VideoPlayer::deinit();
}

//============================================================================
// FFmpegVideoPlayer::reset
//============================================================================

void	FFmpegVideoPlayer::reset()
{
	VideoPlayer::reset();
}

//============================================================================
// FFmpegVideoPlayer::update
//============================================================================

void	FFmpegVideoPlayer::update()
{
	VideoPlayer::update();

}

//============================================================================
// FFmpegVideoPlayer::loseFocus
//============================================================================

void	FFmpegVideoPlayer::loseFocus()
{
	VideoPlayer::loseFocus();
	for (VideoStreamInterface *s = firstStream(); s != nullptr; s = s->next())
	{
		static_cast<FFmpegVideoStream *>(s)->pause();
	}
}

//============================================================================
// FFmpegVideoPlayer::regainFocus
//============================================================================

void	FFmpegVideoPlayer::regainFocus()
{
	VideoPlayer::regainFocus();
	for (VideoStreamInterface *s = firstStream(); s != nullptr; s = s->next())
	{
		static_cast<FFmpegVideoStream *>(s)->resume();
	}
}

//============================================================================
// FFmpegVideoPlayer::createStream
//============================================================================

VideoStreamInterface* FFmpegVideoPlayer::createStream( File* file )
{

	if ( file == nullptr )
	{
		return nullptr;
	}

	FFmpegFile* ffmpegHandle = NEW FFmpegFile();
	if(!ffmpegHandle->open(file))
	{
		delete ffmpegHandle;
		return nullptr;
	}

	FFmpegVideoStream *stream = NEW FFmpegVideoStream(ffmpegHandle);

	if ( stream )
	{
		stream->m_next = m_firstStream;
		stream->m_player = this;
		m_firstStream = stream;
	}

	return stream;
}

//============================================================================
// FFmpegVideoPlayer::open
//============================================================================

VideoStreamInterface*	FFmpegVideoPlayer::open( AsciiString movieTitle )
{
	VideoStreamInterface*	stream = nullptr;

	const Video* pVideo = getVideo(movieTitle);
	if (pVideo) {
		DEBUG_LOG(("FFmpegVideoPlayer::createStream() - About to open bink file"));

		if (TheGlobalData->m_modDir.isNotEmpty())
		{
			char filePath[ _MAX_PATH ];
			snprintf( filePath, ARRAY_SIZE(filePath), "%s%s\\%s.%s", TheGlobalData->m_modDir.str(), VIDEO_PATH, pVideo->m_filename.str(), VIDEO_EXT );
			File* file =  TheFileSystem->openFile(filePath);
			DEBUG_ASSERTLOG(!file, ("opened bink file %s", filePath));
			if (file)
			{
				return createStream( file );
			}
		}

		char localizedFilePath[ _MAX_PATH ];
		snprintf( localizedFilePath, ARRAY_SIZE(localizedFilePath), VIDEO_LANG_PATH_FORMAT, GetRegistryLanguage().str(), pVideo->m_filename.str(), VIDEO_EXT );
		File* file =  TheFileSystem->openFile(localizedFilePath);
		DEBUG_ASSERTLOG(!file, ("opened localized bink file %s", localizedFilePath));
		if (!file)
		{
			char filePath[ _MAX_PATH ];
			snprintf( filePath, ARRAY_SIZE(filePath), "%s\\%s.%s", VIDEO_PATH, pVideo->m_filename.str(), VIDEO_EXT );
			file = TheFileSystem->openFile(filePath);
			DEBUG_ASSERTLOG(!file, ("opened bink file %s", filePath));
		}

		DEBUG_LOG(("FFmpegVideoPlayer::createStream() - About to create stream"));
		stream = createStream( file );
	}

	return stream;
}

//============================================================================
// FFmpegVideoPlayer::load
//============================================================================

VideoStreamInterface*	FFmpegVideoPlayer::load( AsciiString movieTitle )
{
	return open(movieTitle); // load() used to have the same body as open(), so I'm combining them.  Munkee.
}

//============================================================================
//============================================================================
void FFmpegVideoPlayer::notifyVideoPlayerOfNewProvider( Bool nowHasValid )
{
	if (!TheAudio) {
		return;
	}
	if (!nowHasValid) {
		TheAudio->releaseVideoAudioStreamHandle();
	} else {
		primeVideoAudio();
	}
}

void FFmpegVideoPlayer::setVolume( Real volume )
{
#if RTS_AUDIO_OPENAL
	for (VideoStreamInterface *s = firstStream(); s != nullptr; s = s->next())
	{
		static_cast<FFmpegVideoStream *>(s)->setVolume(volume);
	}
#else
	(void)volume;
#endif
}

//============================================================================
// Legacy name preserved from the Bink/Miles pairing; the hook now just
// requests the audio backend's video-audio handle (OpenALAudioStream under
// OpenAL, nullptr under Miles). ToDo (Phase 3 cleanup): rename to a neutral
// identifier like primeVideoAudioHandle.
//============================================================================
void FFmpegVideoPlayer::primeVideoAudio()
{
	if (TheAudio) {
		(void)TheAudio->getVideoAudioStreamHandle();
	}
}

namespace {
UnsignedInt64 steadyNowMs()
{
	return static_cast<UnsignedInt64>(
		std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now().time_since_epoch()).count());
}
} // namespace

//============================================================================
// FFmpegVideoStream::FFmpegVideoStream
//============================================================================

FFmpegVideoStream::FFmpegVideoStream(FFmpegFile* file)
: m_ffmpegFile(file)
, m_memFile(nullptr)
{
	m_ffmpegFile->setFrameCallback(onFrame);
	m_ffmpegFile->setUserData(this);

#if RTS_AUDIO_OPENAL
	// Allocate a dedicated OpenALAudioStream per video with an audio track so
	// concurrent UI/briefing videos never stomp or interleave each other's audio.
	// Querying getVideoAudioStreamHandle() verifies the OpenAL context is live.
	if (m_ffmpegFile->hasAudio() && TheAudio && TheAudio->getVideoAudioStreamHandle() != nullptr)
	{
		m_audioStream = NEW OpenALAudioStream();
		if (m_audioStream->getSource() == 0)
		{
			delete m_audioStream;
			m_audioStream = nullptr;
		}
		else
		{
			m_audioStream->setVolume(TheAudio->getVolume(AudioAffect_Speech));
		}
	}
#endif

	m_logicalFrame = 0;
	m_pendingDecode = true;
	m_startTime = steadyNowMs();
}

//============================================================================
// FFmpegVideoStream::~FFmpegVideoStream
//============================================================================

FFmpegVideoStream::~FFmpegVideoStream()
{
#if RTS_AUDIO_OPENAL
	delete m_audioStream;
	m_audioStream = nullptr;
#endif
	swr_free(&m_swrContext);
	av_freep(&m_audioBuffer);
	av_frame_free(&m_frame);
	sws_freeContext(m_swsContext);
	delete m_ffmpegFile;
}

void FFmpegVideoStream::setVolume(Real volume)
{
#if RTS_AUDIO_OPENAL
	if (m_audioStream) {
		m_audioStream->setVolume(volume);
	}
#else
	(void)volume;
#endif
}

void FFmpegVideoStream::pause()
{
	if (m_paused) return;
	m_paused = true;
	m_pauseStartTime = steadyNowMs();
#if RTS_AUDIO_OPENAL
	if (m_audioStream) {
		m_audioStream->pause();
	}
#endif
}

void FFmpegVideoStream::resume()
{
	if (!m_paused) return;
	m_paused = false;
	const UnsignedInt64 now = steadyNowMs();
	if (now > m_pauseStartTime) {
		m_startTime += (now - m_pauseStartTime);
	}
#if RTS_AUDIO_OPENAL
	if (m_audioStream) {
		m_audioStream->resume();
	}
#endif
}

void FFmpegVideoStream::onFrame(AVFrame *frame, int stream_idx, int stream_type, void *user_data)
{
	(void)stream_idx;
	FFmpegVideoStream *videoStream = static_cast<FFmpegVideoStream *>(user_data);
	if (stream_type == AVMEDIA_TYPE_VIDEO) {
		av_frame_free(&videoStream->m_frame);
		videoStream->m_frame = av_frame_clone(frame);
		videoStream->m_gotFrame = true;
	}
#if RTS_AUDIO_OPENAL
	else if (stream_type == AVMEDIA_TYPE_AUDIO) {
		if (videoStream->m_suppressAudio || videoStream->m_audioStream == nullptr) {
			return;
		}
		OpenALAudioStream* audioStream = videoStream->m_audioStream;
		audioStream->update();

		const AVSampleFormat inFmt = static_cast<AVSampleFormat>(frame->format);
		const int inCh   = frame->ch_layout.nb_channels;
		const int inRate = frame->sample_rate;
		if (inCh <= 0 || inRate <= 0 || frame->nb_samples <= 0) {
			return;
		}

		// Resample to 44100 Hz mono/stereo S16 for OpenAL compatibility (matches OpenALAudioFileCache).
		constexpr int kTargetRate = 44100;
		const int outCh = (inCh == 1) ? 1 : 2;
		AVChannelLayout outLayout;
		av_channel_layout_default(&outLayout, outCh);

		if (videoStream->m_swrContext == nullptr
			|| videoStream->m_swrInFmt      != inFmt
			|| videoStream->m_swrInChannels != inCh
			|| videoStream->m_swrInRate     != inRate)
		{
			swr_free(&videoStream->m_swrContext);
			AVChannelLayout inLayout = {};
			const AVChannelLayout* srcLayout = &frame->ch_layout;
			Bool ownInLayout = FALSE;
			if (frame->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC) {
				av_channel_layout_default(&inLayout, inCh);
				srcLayout = &inLayout;
				ownInLayout = TRUE;
			}
			const int swrErr = swr_alloc_set_opts2(&videoStream->m_swrContext,
				&outLayout, AV_SAMPLE_FMT_S16, kTargetRate,
				srcLayout,  inFmt,             inRate,
				0, nullptr);
			if (ownInLayout) {
				av_channel_layout_uninit(&inLayout);
			}
			if (swrErr < 0 || videoStream->m_swrContext == nullptr
				|| swr_init(videoStream->m_swrContext) < 0)
			{
				DEBUG_LOG(("swr_init failed for video audio (fmt=%d ch=%d→%d rate=%d)",
					inFmt, inCh, outCh, inRate));
				swr_free(&videoStream->m_swrContext);
				av_channel_layout_uninit(&outLayout);
				return;
			}
			videoStream->m_swrInFmt      = inFmt;
			videoStream->m_swrInChannels = inCh;
			videoStream->m_swrInRate     = inRate;
		}
		av_channel_layout_uninit(&outLayout);

		const int estSamples = swr_get_out_samples(videoStream->m_swrContext, frame->nb_samples);
		const int outSamplesCap = (estSamples > 0) ? estSamples : (frame->nb_samples * 4);
		const int outSize = av_samples_get_buffer_size(nullptr, outCh, outSamplesCap, AV_SAMPLE_FMT_S16, 1);
		if (outSize <= 0) {
			return;
		}
		uint8_t* newBuf = static_cast<uint8_t*>(av_realloc(videoStream->m_audioBuffer, outSize));
		if (newBuf == nullptr) {
			DEBUG_LOG(("Failed to allocate audio buffer"));
			return;
		}
		videoStream->m_audioBuffer = newBuf;

		uint8_t* outPtrs[1] = { videoStream->m_audioBuffer };
		const int converted = swr_convert(videoStream->m_swrContext,
			outPtrs, outSamplesCap,
			const_cast<const uint8_t**>(frame->extended_data), frame->nb_samples);
		if (converted <= 0) {
			return;
		}

		const int bytesWritten = converted * outCh * static_cast<int>(sizeof(int16_t));
		const ALenum format = OpenALAudioManager::getALFormat(outCh, 16);
		audioStream->bufferData(videoStream->m_audioBuffer, bytesWritten, format, kTargetRate);
	}
#endif
}


//============================================================================
// FFmpegVideoStream::update
//============================================================================

void FFmpegVideoStream::update()
{
#if RTS_AUDIO_OPENAL
	if (m_audioStream && !m_paused) {
		m_audioStream->update();
		m_audioStream->play();
	}
#endif
}

//============================================================================
// FFmpegVideoStream::isFrameReady
//============================================================================

Bool FFmpegVideoStream::isFrameReady()
{
	if (m_paused) {
		return FALSE;
	}
	const UnsignedInt64 now = steadyNowMs();
	const double targetMs = m_ffmpegFile->getFrameTimeMs() * static_cast<double>(m_logicalFrame);
	return (now >= m_startTime) && (static_cast<double>(now - m_startTime) >= targetMs);
}

//============================================================================
// FFmpegVideoStream::frameDecompress
//============================================================================

void FFmpegVideoStream::frameDecompress()
{
	if (!m_pendingDecode) {
		return;
	}
	m_pendingDecode = false;
	m_gotFrame = false;

	while (m_good && !m_gotFrame) {
		m_good = m_ffmpegFile->decodePacket();
	}

	if (!m_gotFrame) {
		// Reached EOF earlier than container nb_frames reported: lock actual frame
		// count so Display::update() sees frameIndex() == frameCount() - 1 and stops
		// cleanly without looping infinitely (keeping the last decoded frame intact).
		m_actualFrameCount = (m_logicalFrame > 0) ? (m_logicalFrame + 1) : 1;
	}
}

//============================================================================
// FFmpegVideoStream::frameRender
//============================================================================

void FFmpegVideoStream::frameRender( VideoBuffer *buffer )
{
	if (m_pendingDecode) {
		frameDecompress();
	}
	if (buffer == nullptr || m_frame == nullptr || m_frame->data[0] == nullptr) {
		return;
	}

	const int srcW = m_frame->width  > 0 ? m_frame->width  : width();
	const int srcH = m_frame->height > 0 ? m_frame->height : height();
	if (srcW <= 0 || srcH <= 0 || buffer->width() == 0 || buffer->height() == 0) {
		return;
	}

	AVPixelFormat dst_pix_fmt;
	int bytesPerPixel = 4;

	switch (buffer->format()) {
		case VideoBuffer::TYPE_R8G8B8:
			// D3DFMT_R8G8B8 is B,G,R in little-endian memory (AV_PIX_FMT_BGR24).
			dst_pix_fmt = AV_PIX_FMT_BGR24;
			bytesPerPixel = 3;
			break;
		case VideoBuffer::TYPE_X8R8G8B8:
			dst_pix_fmt = AV_PIX_FMT_BGR0;
			bytesPerPixel = 4;
			break;
		case VideoBuffer::TYPE_R5G6B5:
			dst_pix_fmt = AV_PIX_FMT_RGB565;
			bytesPerPixel = 2;
			break;
		case VideoBuffer::TYPE_X1R5G5B5:
			dst_pix_fmt = AV_PIX_FMT_RGB555;
			bytesPerPixel = 2;
			break;
		default:
			return;
	}

	m_swsContext = sws_getCachedContext(m_swsContext,
		srcW,
		srcH,
		static_cast<AVPixelFormat>(m_frame->format),
		buffer->width(),
		buffer->height(),
		dst_pix_fmt,
		SWS_BICUBIC,
		nullptr,
		nullptr,
		nullptr);
	if (m_swsContext == nullptr) {
		DEBUG_LOG(("Failed to create SwsContext"));
		return;
	}

	uint8_t *buffer_data = static_cast<uint8_t *>(buffer->lock());
	if (buffer_data == nullptr) {
		DEBUG_LOG(("Failed to lock videobuffer"));
		return;
	}

	const UnsignedInt pitch = buffer->pitch();
	uint8_t *dstPtr = buffer_data + (buffer->yPos() * pitch) + (buffer->xPos() * static_cast<UnsignedInt>(bytesPerPixel));
	int dst_strides[4] = { static_cast<int>(pitch), 0, 0, 0 };
	uint8_t *dst_data[4] = { dstPtr, nullptr, nullptr, nullptr };
	[[maybe_unused]] int result =
		sws_scale(m_swsContext, m_frame->data, m_frame->linesize, 0, srcH, dst_data, dst_strides);
	DEBUG_ASSERTLOG(result >= 0, ("Failed to scale frame"));
	buffer->unlock();
}

//============================================================================
// FFmpegVideoStream::frameNext
//============================================================================

void FFmpegVideoStream::frameNext()
{
	const Int total = frameCount();
	if (!m_good || (total > 0 && (m_logicalFrame + 1) >= total))
	{
		// Match Bink's wrap-to-0 contract without eagerly decoding/playing frame 0
		// audio: WindowVideoManager checks frameIndex() == 0 immediately after
		// frameNext() to stop/pause one-shot UI videos before the next frameDecompress().
		m_ffmpegFile->seekFrame(0);
#if RTS_AUDIO_OPENAL
		if (m_audioStream) {
			m_audioStream->reset();
		}
#endif
		m_good = true;
		m_logicalFrame = 0;
		m_pendingDecode = true;
		m_startTime = steadyNowMs();
		return;
	}

	++m_logicalFrame;
	m_pendingDecode = true;
}

//============================================================================
// FFmpegVideoStream::frameIndex
//============================================================================

Int FFmpegVideoStream::frameIndex()
{
	return m_logicalFrame;
}

//============================================================================
// FFmpegVideoStream::totalFrames
//============================================================================

Int	FFmpegVideoStream::frameCount()
{
	if (m_actualFrameCount > 0) {
		return m_actualFrameCount;
	}
	const Int n = m_ffmpegFile->getNumFrames();
	return (n > 0) ? n : 1;
}

//============================================================================
// FFmpegVideoStream::frameGoto
//============================================================================

void FFmpegVideoStream::frameGoto( Int index )
{
	const Int total = frameCount();
	if (index < 0) index = 0;
	if (total > 0 && index >= total) index = total - 1;

	m_suppressAudio = true;
	if (m_ffmpegFile->seekFrame(index)) {
		m_good = true;
		m_gotFrame = false;
		// Decode forward from the landed keyframe to the target frame.
		while (m_good) {
			m_gotFrame = false;
			while (m_good && !m_gotFrame) {
				m_good = m_ffmpegFile->decodePacket();
			}
			if (!m_gotFrame || m_ffmpegFile->getCurrentFrame() >= index) {
				break;
			}
		}
	}
	m_suppressAudio = false;
#if RTS_AUDIO_OPENAL
	if (m_audioStream) {
		m_audioStream->reset();
	}
#endif
	m_logicalFrame = index;
	m_pendingDecode = false;
	const UnsignedInt64 now = steadyNowMs();
	const UnsignedInt64 targetOffset = static_cast<UnsignedInt64>(m_ffmpegFile->getFrameTimeMs() * static_cast<double>(m_logicalFrame));
	m_startTime = (now >= targetOffset) ? (now - targetOffset) : 0;
}

//============================================================================
// VideoStream::height
//============================================================================

Int		FFmpegVideoStream::height()
{
	return m_ffmpegFile->getHeight();
}

//============================================================================
// VideoStream::width
//============================================================================

Int		FFmpegVideoStream::width()
{
	return m_ffmpegFile->getWidth();
}


