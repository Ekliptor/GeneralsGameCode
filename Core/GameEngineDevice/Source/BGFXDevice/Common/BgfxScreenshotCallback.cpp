/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
*/

#include "BGFXDevice/Common/BgfxScreenshotCallback.h"

#include "TARGA.h"

#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb_image_write.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
bool HasExtensionNoCase(const char* path, const char* ext)
{
	if (!path || !ext) return false;
	const size_t pathLen = std::strlen(path);
	const size_t extLen  = std::strlen(ext);
	if (pathLen < extLen) return false;
	const char* tail = path + (pathLen - extLen);
	for (size_t i = 0; i < extLen; ++i)
	{
		if (std::tolower(static_cast<unsigned char>(tail[i])) !=
		    std::tolower(static_cast<unsigned char>(ext[i])))
			return false;
	}
	return true;
}
} // namespace

// --- diagnostics --------------------------------------------------------

void BgfxScreenshotCallback::fatal(const char* filePath, uint16_t line,
                                   bgfx::Fatal::Enum /*code*/, const char* str)
{
	std::fprintf(stderr, "[bgfx:fatal] %s:%u: %s\n",
	             filePath ? filePath : "<null>",
	             static_cast<unsigned>(line),
	             str ? str : "<null>");
	std::fflush(stderr);
}

void BgfxScreenshotCallback::traceVargs(const char* /*filePath*/, uint16_t /*line*/,
                                        const char* format, va_list argList)
{
	if (format)
	{
		std::vfprintf(stderr, format, argList);
		std::fflush(stderr);
	}
}

// --- profiler (unused) --------------------------------------------------

void BgfxScreenshotCallback::profilerBegin(const char* /*name*/, uint32_t /*abgr*/,
                                           const char* /*filePath*/, uint16_t /*line*/) {}
void BgfxScreenshotCallback::profilerBeginLiteral(const char* /*name*/, uint32_t /*abgr*/,
                                                  const char* /*filePath*/, uint16_t /*line*/) {}
void BgfxScreenshotCallback::profilerEnd() {}

// --- shader cache (unused — fall back to bgfx's in-memory defaults) -----

uint32_t BgfxScreenshotCallback::cacheReadSize(uint64_t /*id*/) { return 0; }
bool BgfxScreenshotCallback::cacheRead(uint64_t /*id*/, void* /*data*/, uint32_t /*size*/) { return false; }
void BgfxScreenshotCallback::cacheWrite(uint64_t /*id*/, const void* /*data*/, uint32_t /*size*/) {}

// --- screenshot ---------------------------------------------------------

void BgfxScreenshotCallback::setJpegQuality(int quality)
{
	if (quality < 1) quality = 1;
	if (quality > 100) quality = 100;
	m_jpegQuality = quality;
}

void BgfxScreenshotCallback::screenShot(const char* filePath,
                                        uint32_t width,
                                        uint32_t height,
                                        uint32_t pitch,
                                        bgfx::TextureFormat::Enum format,
                                        const void* data,
                                        uint32_t /*size*/,
                                        bool yflip)
{
	if (!filePath || !*filePath || !data || width == 0 || height == 0)
	{
		std::fprintf(stderr, "[bgfx:screenShot] ignored (missing path or data)\n");
		return;
	}

	const bool isRGBA = (format == bgfx::TextureFormat::RGBA8 || format == bgfx::TextureFormat::RGBA8S
	                  || format == bgfx::TextureFormat::RGBA8U || format == bgfx::TextureFormat::RGBA8I);
	const bool isRGB  = (format == bgfx::TextureFormat::RGB8 || format == bgfx::TextureFormat::RGB8S
	                  || format == bgfx::TextureFormat::RGB8U || format == bgfx::TextureFormat::RGB8I);
	const uint32_t srcBpp = isRGB ? 3u : 4u;

	const uint32_t pixelCount = width * height;
	uint8_t* rgb = static_cast<uint8_t*>(std::malloc(static_cast<size_t>(pixelCount) * 3));
	if (!rgb)
	{
		std::fprintf(stderr, "[bgfx:screenShot] malloc failed for %ux%u screenshot\n", width, height);
		return;
	}

	const bool writePng = HasExtensionNoCase(filePath, ".png");
	const bool writeJpg = HasExtensionNoCase(filePath, ".jpg") || HasExtensionNoCase(filePath, ".jpeg");

	// Extract tightly-packed [R, G, B] pixels.
	// - Targa::Save calls InvertImage() on TGA_TRUECOLOR to swap byte 0 <-> byte 2
	//   to on-disk BGR, so Targa expects [R, G, B] in memory.
	// - stbi_write_png / stbi_write_jpg expect top-down [R, G, B].
	//   When bgfx delivers yflip=true (bottom-left origin, e.g. OpenGL), flip rows
	//   while extracting for PNG/JPEG.
	const bool flipForStb = (writePng || writeJpg) && yflip;
	const uint8_t* srcBase = static_cast<const uint8_t*>(data);
	for (uint32_t y = 0; y < height; ++y)
	{
		const uint32_t srcY = flipForStb ? (height - 1u - y) : y;
		const uint8_t* srcRow = srcBase + static_cast<size_t>(srcY) * pitch;
		uint8_t* dstRow = rgb + static_cast<size_t>(y) * width * 3;
		for (uint32_t x = 0; x < width; ++x)
		{
			const uint8_t* px = srcRow + static_cast<size_t>(x) * srcBpp;
			uint8_t* out = dstRow + static_cast<size_t>(x) * 3;
			if (isRGBA || isRGB)
			{
				out[0] = px[0]; // R
				out[1] = px[1]; // G
				out[2] = px[2]; // B
			}
			else
			{
				// BGRA8 (default on Metal / D3D / Vulkan)
				out[0] = px[2]; // R
				out[1] = px[1]; // G
				out[2] = px[0]; // B
			}
		}
	}

	if (writePng)
	{
		if (!stbi_write_png(filePath, static_cast<int>(width), static_cast<int>(height),
		                    3, rgb, static_cast<int>(width * 3)))
		{
			std::fprintf(stderr, "[bgfx:screenShot] stbi_write_png(%s) failed\n", filePath);
		}
		std::free(rgb);
		return;
	}

	if (writeJpg)
	{
		if (!stbi_write_jpg(filePath, static_cast<int>(width), static_cast<int>(height),
		                    3, rgb, m_jpegQuality))
		{
			std::fprintf(stderr, "[bgfx:screenShot] stbi_write_jpg(%s) failed\n", filePath);
		}
		std::free(rgb);
		return;
	}

	Targa targ;
	std::memset(&targ.Header, 0, sizeof(targ.Header));
	targ.Header.Width = static_cast<short>(width);
	targ.Header.Height = static_cast<short>(height);
	targ.Header.PixelDepth = 24;
	targ.Header.ImageType = TGA_TRUECOLOR;
	targ.SetImage(reinterpret_cast<char*>(rgb), static_cast<long>(static_cast<size_t>(pixelCount) * 3));

	// TGA origin convention: TGAF_IMAGE + `Header.ImageType=TGA_TRUECOLOR`
	// writes pixels with bottom-left origin. bgfx's `_yflip=true` means the
	// source buffer already has bottom-left origin, so we leave it. When
	// `_yflip=false` the source is top-down and needs a flip to match TGA.
	if (!yflip)
		targ.YFlip();

	const long rc = targ.Save(filePath, TGAF_IMAGE, false);
	if (rc != 0)
	{
		std::fprintf(stderr, "[bgfx:screenShot] Targa::Save(%s) failed: rc=%ld\n", filePath, rc);
	}

	// Targa keeps the pointer we handed it; avoid freeing it before Save
	// returns. After Save we can drop the buffer — clear the pointer so the
	// destructor doesn't double-free.
	targ.SetImage(nullptr, 0);
	std::free(rgb);
}

// --- video capture (unused) --------------------------------------------

void BgfxScreenshotCallback::captureBegin(uint32_t /*width*/, uint32_t /*height*/,
                                          uint32_t /*pitch*/,
                                          bgfx::TextureFormat::Enum /*format*/,
                                          bool /*yflip*/) {}
void BgfxScreenshotCallback::captureEnd() {}
void BgfxScreenshotCallback::captureFrame(const void* /*data*/, uint32_t /*size*/) {}
