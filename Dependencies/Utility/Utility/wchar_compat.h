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

// This file contains WCHAR and related macros for compatibility with non-windows platforms.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

// WCHAR
typedef wchar_t WCHAR;
typedef const WCHAR* LPCWSTR;
typedef WCHAR* LPWSTR;

#define _wcsicmp wcscasecmp
#define wcsicmp wcscasecmp

// MultiByteToWideChar / WideCharToMultiByte (Win32 contract: cb/cch == -1 includes NUL;
// output capacity 0 queries required length including NUL when input length is -1).
#ifndef CP_ACP
#define CP_ACP 0
#endif
#ifndef CP_UTF8
#define CP_UTF8 65001
#endif

inline int MultiByteToWideChar(unsigned int /*cp*/, unsigned int /*flags*/,
                               const char* mbstr, int cb, WCHAR* wcstr, int cch)
{
	if (!mbstr || cb == 0)
		return 0;

	const bool includeNull = (cb < 0);
	const size_t srcLen = includeNull ? strlen(mbstr) : static_cast<size_t>(cb);

	// Decode UTF-8 when valid, otherwise fall back byte-by-byte (Latin-1/CP1252).
	size_t outCount = 0;
	size_t i = 0;
	while (i < srcLen)
	{
		const unsigned char c = static_cast<unsigned char>(mbstr[i]);
		uint32_t cp = c;
		size_t advance = 1;
		if ((c & 0xE0) == 0xC0 && i + 1 < srcLen &&
		    (static_cast<unsigned char>(mbstr[i + 1]) & 0xC0) == 0x80)
		{
			uint32_t v = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(mbstr[i + 1]) & 0x3Fu);
			if (v >= 0x80) { cp = v; advance = 2; }
		}
		else if ((c & 0xF0) == 0xE0 && i + 2 < srcLen &&
		         (static_cast<unsigned char>(mbstr[i + 1]) & 0xC0) == 0x80 &&
		         (static_cast<unsigned char>(mbstr[i + 2]) & 0xC0) == 0x80)
		{
			uint32_t v = ((c & 0x0Fu) << 12) |
			             ((static_cast<unsigned char>(mbstr[i + 1]) & 0x3Fu) << 6) |
			             (static_cast<unsigned char>(mbstr[i + 2]) & 0x3Fu);
			if (v >= 0x800 && !(v >= 0xD800 && v <= 0xDFFF)) { cp = v; advance = 3; }
		}
		else if ((c & 0xF8) == 0xF0 && i + 3 < srcLen &&
		         (static_cast<unsigned char>(mbstr[i + 1]) & 0xC0) == 0x80 &&
		         (static_cast<unsigned char>(mbstr[i + 2]) & 0xC0) == 0x80 &&
		         (static_cast<unsigned char>(mbstr[i + 3]) & 0xC0) == 0x80)
		{
			uint32_t v = ((c & 0x07u) << 18) |
			             ((static_cast<unsigned char>(mbstr[i + 1]) & 0x3Fu) << 12) |
			             ((static_cast<unsigned char>(mbstr[i + 2]) & 0x3Fu) << 6) |
			             (static_cast<unsigned char>(mbstr[i + 3]) & 0x3Fu);
			if (v >= 0x10000 && v <= 0x10FFFF) { cp = v; advance = 4; }
		}

		if (cch > 0)
		{
			if (static_cast<int>(outCount) >= cch)
				return 0;
			if (wcstr)
				wcstr[outCount] = static_cast<WCHAR>(cp);
		}
		++outCount;
		i += advance;
	}

	if (includeNull)
	{
		if (cch > 0)
		{
			if (static_cast<int>(outCount) >= cch)
				return 0;
			if (wcstr)
				wcstr[outCount] = L'\0';
		}
		++outCount;
	}

	return static_cast<int>(outCount);
}

inline int WideCharToMultiByte(unsigned int cp, unsigned int /*flags*/,
                               const WCHAR* wcstr, int cch, char* mbstr, int cb,
                               const char* defchar, int* used)
{
	if (used)
		*used = 0;
	if (!wcstr || cch == 0)
		return 0;

	const bool includeNull = (cch < 0);
	const size_t srcLen = includeNull ? wcslen(wcstr) : static_cast<size_t>(cch);
	const char fallback = (defchar && *defchar) ? *defchar : '?';

	size_t outCount = 0;
	for (size_t i = 0; i < srcLen; ++i)
	{
		const uint32_t ch = static_cast<uint32_t>(wcstr[i]);
		char tmp[4];
		size_t n = 0;
		if (cp == CP_UTF8)
		{
			if (ch < 0x80)
			{
				tmp[0] = static_cast<char>(ch);
				n = 1;
			}
			else if (ch < 0x800)
			{
				tmp[0] = static_cast<char>(0xC0 | (ch >> 6));
				tmp[1] = static_cast<char>(0x80 | (ch & 0x3F));
				n = 2;
			}
			else if (ch < 0x10000 && !(ch >= 0xD800 && ch <= 0xDFFF))
			{
				tmp[0] = static_cast<char>(0xE0 | (ch >> 12));
				tmp[1] = static_cast<char>(0x80 | ((ch >> 6) & 0x3F));
				tmp[2] = static_cast<char>(0x80 | (ch & 0x3F));
				n = 3;
			}
			else if (ch <= 0x10FFFF && !(ch >= 0xD800 && ch <= 0xDFFF))
			{
				tmp[0] = static_cast<char>(0xF0 | (ch >> 18));
				tmp[1] = static_cast<char>(0x80 | ((ch >> 12) & 0x3F));
				tmp[2] = static_cast<char>(0x80 | ((ch >> 6) & 0x3F));
				tmp[3] = static_cast<char>(0x80 | (ch & 0x3F));
				n = 4;
			}
			else
			{
				tmp[0] = fallback;
				n = 1;
				if (used) *used = 1;
			}
		}
		else
		{
			if (ch <= 0xFF)
			{
				tmp[0] = static_cast<char>(ch);
			}
			else
			{
				tmp[0] = fallback;
				if (used) *used = 1;
			}
			n = 1;
		}

		if (cb > 0)
		{
			if (static_cast<int>(outCount + n) > cb)
				return 0;
			if (mbstr)
				memcpy(mbstr + outCount, tmp, n);
		}
		outCount += n;
	}

	if (includeNull)
	{
		if (cb > 0)
		{
			if (static_cast<int>(outCount + 1) > cb)
				return 0;
			if (mbstr)
				mbstr[outCount] = '\0';
		}
		++outCount;
	}

	return static_cast<int>(outCount);
}

