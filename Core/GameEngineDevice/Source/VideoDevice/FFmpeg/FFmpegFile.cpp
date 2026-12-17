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

//////// FFmpegFile.cpp ///////////////////////////
// Stephan Vedder, April 2025
/////////////////////////////////////////////////

#include "Precompiled/PreRTS.h"
#include "VideoDevice/FFmpeg/FFmpegFile.h"
#include "Common/file.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}


FFmpegFile::FFmpegFile() {}

FFmpegFile::FFmpegFile(File *file)
{
	open(file);
}

FFmpegFile::~FFmpegFile()
{
	close();
}

Bool FFmpegFile::open(File *file)
{
	DEBUG_ASSERTCRASH(m_file == nullptr, ("already open"));
	DEBUG_ASSERTCRASH(file != nullptr, ("null file pointer"));
	if (file == nullptr) {
		return false;
	}
#if LOGGING_LEVEL != LOGLEVEL_NONE
	av_log_set_level(AV_LOG_INFO);
#endif

// This is required for FFmpeg older than 4.0 -> deprecated afterwards though
#if LIBAVFORMAT_VERSION_MAJOR < 58
	av_register_all();
#endif

	m_file = file;
	m_currentVideoFrame = -1;
	m_flushedEOF = false;

	// FFmpeg setup
	m_fmtCtx = avformat_alloc_context();
	if (!m_fmtCtx) {
		DEBUG_LOG(("Failed to alloc AVFormatContext"));
		close();
		return false;
	}

	constexpr size_t avio_ctx_buffer_size = 0x10000;
	uint8_t *buffer = static_cast<uint8_t *>(av_malloc(avio_ctx_buffer_size));
	if (buffer == nullptr) {
		DEBUG_LOG(("Failed to alloc AVIOContextBuffer"));
		close();
		return false;
	}

	m_avioCtx = avio_alloc_context(buffer, avio_ctx_buffer_size, 0, file, &readPacket, nullptr, &seekPacket);
	if (m_avioCtx == nullptr) {
		av_free(buffer);
		DEBUG_LOG(("Failed to alloc AVIOContext"));
		close();
		return false;
	}

	m_fmtCtx->pb = m_avioCtx;
	m_fmtCtx->flags |= AVFMT_FLAG_CUSTOM_IO;

	int result = avformat_open_input(&m_fmtCtx, nullptr, nullptr, nullptr);
	if (result < 0) {
		char error_buffer[1024];
		av_strerror(result, error_buffer, sizeof(error_buffer));
		DEBUG_LOG(("Failed 'avformat_open_input': %s", error_buffer));
		close();
		return false;
	}

	result = avformat_find_stream_info(m_fmtCtx, nullptr);
	if (result < 0) {
		char error_buffer[1024];
		av_strerror(result, error_buffer, sizeof(error_buffer));
		DEBUG_LOG(("Failed 'avformat_find_stream_info': %s", error_buffer));
		close();
		return false;
	}

	m_streams.resize(m_fmtCtx->nb_streams);
	bool openedVideo = false;
	bool openedAudio = false;
	for (unsigned int stream_idx = 0; stream_idx < m_fmtCtx->nb_streams; stream_idx++) {
		AVStream *av_stream = m_fmtCtx->streams[stream_idx];
		const AVMediaType mtype = av_stream->codecpar->codec_type;
		// Only decode the primary video stream and primary audio stream (matching
		// Bink track 0). Skip subtitle/data/attachment streams and secondary audio
		// tracks so multi-track .bik files never mix tracks or fail to open.
		if (mtype == AVMEDIA_TYPE_VIDEO) {
			if (openedVideo) continue;
		} else if (mtype == AVMEDIA_TYPE_AUDIO) {
			if (openedAudio) continue;
		} else {
			continue;
		}

		const AVCodec *input_codec = avcodec_find_decoder(av_stream->codecpar->codec_id);
		if (input_codec == nullptr) {
			DEBUG_LOG(("Codec not supported: '%s'", avcodec_get_name(av_stream->codecpar->codec_id)));
			continue;
		}

		AVCodecContext *codec_ctx = avcodec_alloc_context3(input_codec);
		if (codec_ctx == nullptr) {
			DEBUG_LOG(("Could not allocate codec context"));
			close();
			return false;
		}

		result = avcodec_parameters_to_context(codec_ctx, av_stream->codecpar);
		if (result < 0) {
			char error_buffer[1024];
			av_strerror(result, error_buffer, sizeof(error_buffer));
			DEBUG_LOG(("Failed 'avcodec_parameters_to_context': %s", error_buffer));
			avcodec_free_context(&codec_ctx);
			close();
			return false;
		}

		result = avcodec_open2(codec_ctx, input_codec, nullptr);
		if (result < 0) {
			char error_buffer[1024];
			av_strerror(result, error_buffer, sizeof(error_buffer));
			DEBUG_LOG(("Failed 'avcodec_open2': %s", error_buffer));
			avcodec_free_context(&codec_ctx);
			close();
			return false;
		}

		FFmpegStream &output_stream = m_streams[stream_idx];
		output_stream.codec_ctx = codec_ctx;
		output_stream.codec = input_codec;
		output_stream.stream_type = input_codec->type;
		output_stream.stream_idx = stream_idx;
		output_stream.frame = av_frame_alloc();
		if (output_stream.frame == nullptr) {
			DEBUG_LOG(("Could not allocate AVFrame"));
			close();
			return false;
		}
		if (mtype == AVMEDIA_TYPE_VIDEO)
			openedVideo = true;
		else if (mtype == AVMEDIA_TYPE_AUDIO)
			openedAudio = true;
	}

	if (!openedVideo && !openedAudio) {
		DEBUG_LOG(("FFmpegFile::open: no supported audio or video stream found"));
		close();
		return false;
	}

	m_packet = av_packet_alloc();
	if (m_packet == nullptr) {
		DEBUG_LOG(("Could not allocate AVPacket"));
		close();
		return false;
	}

	return true;
}

/**
 * Read an FFmpeg packet from file
 */
int FFmpegFile::readPacket(void *opaque, uint8_t *buf, int buf_size)
{
	File *file = static_cast<File *>(opaque);
	const int read = file->read(buf, buf_size);

	// Streaming protocol requires us to return real errors - when we read less equal 0 we're at EOF
	if (read <= 0)
		return AVERROR_EOF;

	return read;
}

/**
 * Seek within the underlying File for container probing (duration) and looping.
 */
int64_t FFmpegFile::seekPacket(void *opaque, int64_t offset, int whence)
{
	File *file = static_cast<File *>(opaque);
	if (file == nullptr) {
		return -1;
	}
	if (whence & AVSEEK_SIZE) {
		return static_cast<int64_t>(file->size());
	}
	File::seekMode mode = File::START;
	switch (whence & ~AVSEEK_FORCE) {
		case SEEK_SET: mode = File::START;   break;
		case SEEK_CUR: mode = File::CURRENT; break;
		case SEEK_END: mode = File::END;     break;
		default: return -1;
	}
	if (offset < INT_MIN || offset > INT_MAX) {
		return -1;
	}
	const Int newPos = file->seek(static_cast<Int>(offset), mode);
	return (newPos < 0) ? -1 : static_cast<int64_t>(newPos);
}

/**
 * close all the open FFmpeg handles for an open file.
 */
void FFmpegFile::close()
{
	if (m_fmtCtx != nullptr) {
		avformat_close_input(&m_fmtCtx);
	}

	for (auto &stream : m_streams) {
		if (stream.codec_ctx != nullptr) {
			avcodec_free_context(&stream.codec_ctx);
		}
		if (stream.frame != nullptr) {
			av_frame_free(&stream.frame);
		}
	}
	m_streams.clear();

	if (m_avioCtx != nullptr) {
		av_freep(&m_avioCtx->buffer);
		avio_context_free(&m_avioCtx);
	}

	if (m_packet != nullptr) {
		av_packet_free(&m_packet);
	}

	if (m_file != nullptr) {
		m_file->close();
		m_file = nullptr;
	}

	m_currentVideoFrame = -1;
	m_flushedEOF = false;
}

void FFmpegFile::drainFrames(FFmpegStream &stream)
{
	if (stream.codec_ctx == nullptr || stream.frame == nullptr) {
		return;
	}
	for (;;) {
		int recv = avcodec_receive_frame(stream.codec_ctx, stream.frame);
		if (recv == AVERROR(EAGAIN) || recv == AVERROR_EOF) {
			break;
		}
		if (recv < 0) {
			char error_buffer[1024];
			av_strerror(recv, error_buffer, sizeof(error_buffer));
			DEBUG_LOG(("Failed 'avcodec_receive_frame': %s", error_buffer));
			break;
		}
		if (stream.stream_type == AVMEDIA_TYPE_VIDEO) {
			++m_currentVideoFrame;
		}
		if (m_frameCallback != nullptr) {
			m_frameCallback(stream.frame, stream.stream_idx, stream.stream_type, m_userData);
		}
		av_frame_unref(stream.frame);
	}
}

Bool FFmpegFile::decodePacket()
{
	DEBUG_ASSERTCRASH(m_fmtCtx != nullptr, ("null format context"));
	DEBUG_ASSERTCRASH(m_packet != nullptr, ("null packet pointer"));
	if (m_fmtCtx == nullptr || m_packet == nullptr) {
		return false;
	}

	int result = av_read_frame(m_fmtCtx, m_packet);
	if (result == AVERROR_EOF) {
		// Flush delayed frames from all decoders once on EOF so short clips
		// and B-frame videos don't drop their final samples/frames.
		if (!m_flushedEOF) {
			m_flushedEOF = true;
			for (auto &stream : m_streams) {
				if (stream.codec_ctx != nullptr) {
					avcodec_send_packet(stream.codec_ctx, nullptr);
					drainFrames(stream);
				}
			}
		}
		return false;
	}
	if (result < 0) {
		char error_buffer[1024];
		av_strerror(result, error_buffer, sizeof(error_buffer));
		DEBUG_LOG(("Failed 'av_read_frame': %s", error_buffer));
		return false;
	}

	const int stream_idx = m_packet->stream_index;
	if (stream_idx < 0 || static_cast<size_t>(stream_idx) >= m_streams.size()) {
		av_packet_unref(m_packet);
		return true;
	}

	auto &stream = m_streams[stream_idx];
	AVCodecContext *codec_ctx = stream.codec_ctx;
	if (codec_ctx == nullptr) {
		av_packet_unref(m_packet);
		return true;
	}
	result = avcodec_send_packet(codec_ctx, m_packet);
	if (result == AVERROR(EAGAIN)) {
		// Decoder output queue is full — drain frames first, then retry sending.
		drainFrames(stream);
		result = avcodec_send_packet(codec_ctx, m_packet);
	}
	av_packet_unref(m_packet);

	// Handle any send errors
	if (result < 0 && result != AVERROR(EAGAIN) && result != AVERROR_EOF) {
		char error_buffer[1024];
		av_strerror(result, error_buffer, sizeof(error_buffer));
		DEBUG_LOG(("Failed 'avcodec_send_packet': %s", error_buffer));
		return false;
	}

	drainFrames(stream);
	return true;
}

static double getStreamFps(const AVStream *av_stream)
{
	if (av_stream == nullptr)
		return 0.0;
	if (av_stream->avg_frame_rate.num > 0 && av_stream->avg_frame_rate.den > 0)
	{
		const double fps = av_q2d(av_stream->avg_frame_rate);
		if (fps > 0.0)
			return fps;
	}
	if (av_stream->r_frame_rate.num > 0 && av_stream->r_frame_rate.den > 0)
	{
		const double fps = av_q2d(av_stream->r_frame_rate);
		if (fps > 0.0)
			return fps;
	}
	return 0.0;
}

Bool FFmpegFile::seekFrame(int frame_idx)
{
	if (m_fmtCtx == nullptr) {
		return false;
	}
	if (frame_idx < 0) {
		frame_idx = 0;
	}

	const FFmpegStream *vid = findMatch(AVMEDIA_TYPE_VIDEO);
	int64_t timestamp = 0;
	int seekStreamIdx = -1;
	int flags = AVSEEK_FLAG_BACKWARD;
	if (vid != nullptr && vid->stream_idx >= 0 && static_cast<unsigned>(vid->stream_idx) < m_fmtCtx->nb_streams) {
		AVStream *av_stream = m_fmtCtx->streams[vid->stream_idx];
		const double fps = getStreamFps(av_stream);
		const double tb  = av_q2d(av_stream->time_base);
		seekStreamIdx = vid->stream_idx;
		if (frame_idx > 0 && fps > 0.0 && tb > 0.0) {
			// seconds = frame_idx / fps; ticks = seconds / time_base
			timestamp = static_cast<int64_t>((static_cast<double>(frame_idx) / fps) / tb);
		}
	}

	int result = av_seek_frame(m_fmtCtx, seekStreamIdx, timestamp, flags);
	if (result < 0) {
		// Retry with AVSEEK_FLAG_ANY if backward keyframe seek is unsupported.
		result = av_seek_frame(m_fmtCtx, seekStreamIdx, timestamp, AVSEEK_FLAG_ANY);
		if (result < 0) {
			char error_buffer[1024];
			av_strerror(result, error_buffer, sizeof(error_buffer));
			DEBUG_LOG(("Failed 'av_seek_frame': %s", error_buffer));
			return false;
		}
	}

	for (auto &stream : m_streams) {
		if (stream.codec_ctx != nullptr) {
			avcodec_flush_buffers(stream.codec_ctx);
		}
	}
	m_currentVideoFrame = (frame_idx == 0) ? -1 : (frame_idx - 1);
	m_flushedEOF = false;
	return true;
}

Bool FFmpegFile::hasAudio() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_AUDIO);
	return stream != nullptr;
}

Real FFmpegFile::getDurationMS() const
{
	if (m_fmtCtx == nullptr) {
		return 0.0f;
	}
	if (m_fmtCtx->duration != AV_NOPTS_VALUE && m_fmtCtx->duration > 0) {
		return static_cast<Real>(m_fmtCtx->duration) * 1000.0f / static_cast<Real>(AV_TIME_BASE);
	}
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_AUDIO);
	if (stream == nullptr) {
		stream = findMatch(AVMEDIA_TYPE_VIDEO);
	}
	if (stream != nullptr && stream->stream_idx >= 0 && static_cast<unsigned>(stream->stream_idx) < m_fmtCtx->nb_streams) {
		AVStream *av_stream = m_fmtCtx->streams[stream->stream_idx];
		if (av_stream->duration != AV_NOPTS_VALUE && av_stream->duration > 0) {
			return static_cast<Real>(av_stream->duration * av_q2d(av_stream->time_base) * 1000.0);
		}
	}
	return 0.0f;
}

const FFmpegFile::FFmpegStream *FFmpegFile::findMatch(Int type) const
{
	for (auto &stream : m_streams) {
		if (stream.stream_type == type)
			return &stream;
	}

	return nullptr;
}

Int FFmpegFile::getNumChannels() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_AUDIO);
	if (stream == nullptr)
		return 0;

	return stream->codec_ctx->ch_layout.nb_channels;
}

Int FFmpegFile::getSampleRate() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_AUDIO);
	if (stream == nullptr)
		return 0;

	return stream->codec_ctx->sample_rate;
}

Int FFmpegFile::getBytesPerSample() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_AUDIO);
	if (stream == nullptr)
		return 0;

	return av_get_bytes_per_sample(stream->codec_ctx->sample_fmt);
}

Int FFmpegFile::getSizeForSamples(Int numSamples) const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_AUDIO);
	if (stream == nullptr)
		return 0;

	return av_samples_get_buffer_size(nullptr, stream->codec_ctx->ch_layout.nb_channels, numSamples, stream->codec_ctx->sample_fmt, 1);
}

Int FFmpegFile::getHeight() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_VIDEO);
	if (stream == nullptr)
		return 0;

	return stream->codec_ctx->height;
}

Int FFmpegFile::getWidth() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_VIDEO);
	if (stream == nullptr)
		return 0;

	return stream->codec_ctx->width;
}

Int FFmpegFile::getNumFrames() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_VIDEO);
	if (m_fmtCtx == nullptr || stream == nullptr || m_fmtCtx->streams[stream->stream_idx] == nullptr)
		return 0;

	AVStream *av_stream = m_fmtCtx->streams[stream->stream_idx];
	if (av_stream->nb_frames > 0) {
		return static_cast<Int>(av_stream->nb_frames);
	}
	const double fps = getStreamFps(av_stream);
	if (fps <= 0.0) {
		return 0;
	}
	if (m_fmtCtx->duration != AV_NOPTS_VALUE && m_fmtCtx->duration > 0) {
		return static_cast<Int>((m_fmtCtx->duration / static_cast<double>(AV_TIME_BASE)) * fps);
	}
	if (av_stream->duration != AV_NOPTS_VALUE && av_stream->duration > 0) {
		return static_cast<Int>(av_stream->duration * av_q2d(av_stream->time_base) * fps);
	}
	return 0;
}

Int FFmpegFile::getCurrentFrame() const
{
	return m_currentVideoFrame > 0 ? m_currentVideoFrame : 0;
}

Int FFmpegFile::getPixelFormat() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_VIDEO);
	if (stream == nullptr)
		return AV_PIX_FMT_NONE;

	return stream->codec_ctx->pix_fmt;
}

double FFmpegFile::getFrameTimeMs() const
{
	const FFmpegStream *stream = findMatch(AVMEDIA_TYPE_VIDEO);
	if (m_fmtCtx == nullptr || stream == nullptr || m_fmtCtx->streams[stream->stream_idx] == nullptr)
		return 0.0;
	const double fps = getStreamFps(m_fmtCtx->streams[stream->stream_idx]);
	if (fps <= 0.0)
		return 1000.0 / 30.0; // ~30 fps fallback
	return 1000.0 / fps;
}

UnsignedInt FFmpegFile::getFrameTime() const
{
	return static_cast<UnsignedInt>(getFrameTimeMs());
}
