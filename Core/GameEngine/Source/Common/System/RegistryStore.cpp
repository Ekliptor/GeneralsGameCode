/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2025 Electronic Arts Inc.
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

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "Common/RegistryStore.h"

#include <cstdio>
#include <cstdlib>
#include <mutex>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#include <knownfolders.h>
#endif

#if RTS_PLATFORM_SDL
#include <SDL3/SDL.h>
#endif

RegistryStore *TheRegistryStore = nullptr;
RegistryStore *TheGeneralsRegistryStore = nullptr;

namespace
{
	// Resolve the directory used for the RegistrySettings.ini file. Keeps
	// TheGlobalData out of the path — TheRegistryStore is first hit by
	// CommandLine parsing before TheGlobalData is constructed.
	AsciiString resolveConfigDir(Bool useGeneralsRoot)
	{
#ifdef _WIN32
		PWSTR wpath = nullptr;
		if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_Documents, 0, nullptr, &wpath)))
		{
			char buf[MAX_PATH] = {0};
			WideCharToMultiByte(CP_UTF8, 0, wpath, -1, buf, sizeof(buf), nullptr, nullptr);
			CoTaskMemFree(wpath);
			AsciiString out(buf);
#if RTS_GENERALS
			(void)useGeneralsRoot;
			out.concat("\\Command and Conquer Generals Data\\");
#else
			out.concat(useGeneralsRoot
				? "\\Command and Conquer Generals Data\\"
				: "\\Command and Conquer Generals Zero Hour Data\\");
#endif
			CreateDirectoryA(out.str(), nullptr);
			return out;
		}
#elif RTS_PLATFORM_SDL
#if RTS_GENERALS
		(void)useGeneralsRoot;
		if (char *p = SDL_GetPrefPath("EA", "Generals"))
#else
		if (char *p = SDL_GetPrefPath("EA", useGeneralsRoot ? "Generals" : "GeneralsZeroHour"))
#endif
		{
			AsciiString out(p);
			SDL_free(p);
			return out;
		}
#else
		(void)useGeneralsRoot;
#endif
		return AsciiString("");
	}

	AsciiString sanitizeIniValue(const AsciiString &in)
	{
		std::string s(in.str());
		for (char &ch : s)
		{
			if (ch == '\r' || ch == '\n')
				ch = ' ';
		}
		return AsciiString(s.c_str());
	}
}

#ifdef _WIN32
// Retail installations write these keys to HKLM (installer) or HKCU (user).
// On first launch after the swap we read them once and seed the INI so the
// new build picks up where the retail install left off. After the initial
// seeding the registry is ignored.
static Bool readLegacyRegistryString(Bool useGeneralsRoot, AsciiString path, AsciiString name, AsciiString &val)
{
#if RTS_GENERALS
	(void)useGeneralsRoot;
	AsciiString fullPath = "SOFTWARE\\Electronic Arts\\EA Games\\Generals";
#elif RTS_ZEROHOUR
	AsciiString fullPath = useGeneralsRoot
		? "SOFTWARE\\Electronic Arts\\EA Games\\Generals"
		: "SOFTWARE\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour";
#else
	(void)useGeneralsRoot;
	AsciiString fullPath = "SOFTWARE\\Electronic Arts\\EA Games\\Generals";
#endif
	if (!path.isEmpty())
		fullPath.concat(path);

	// Per-user HKCU takes precedence over machine-wide HKLM, matching upstream registry.cpp.
	const HKEY roots[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
	for (HKEY root : roots)
	{
		HKEY handle = nullptr;
		if (RegOpenKeyExA(root, fullPath.str(), 0, KEY_READ, &handle) != ERROR_SUCCESS)
			continue;
		char buffer[256] = {0};
		DWORD size = sizeof(buffer) - 1;
		DWORD type = 0;
		LONG rc = RegQueryValueExA(handle, name.str(), nullptr, &type, reinterpret_cast<LPBYTE>(buffer), &size);
		RegCloseKey(handle);
		if (rc == ERROR_SUCCESS && (type == REG_SZ || type == REG_EXPAND_SZ))
		{
			buffer[sizeof(buffer) - 1] = '\0';
			val = buffer;
			return TRUE;
		}
	}
	return FALSE;
}

static Bool readLegacyRegistryUInt(Bool useGeneralsRoot, AsciiString path, AsciiString name, UnsignedInt &val)
{
#if RTS_GENERALS
	(void)useGeneralsRoot;
	AsciiString fullPath = "SOFTWARE\\Electronic Arts\\EA Games\\Generals";
#elif RTS_ZEROHOUR
	AsciiString fullPath = useGeneralsRoot
		? "SOFTWARE\\Electronic Arts\\EA Games\\Generals"
		: "SOFTWARE\\Electronic Arts\\EA Games\\Command and Conquer Generals Zero Hour";
#else
	(void)useGeneralsRoot;
	AsciiString fullPath = "SOFTWARE\\Electronic Arts\\EA Games\\Generals";
#endif
	if (!path.isEmpty())
		fullPath.concat(path);

	const HKEY roots[2] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
	for (HKEY root : roots)
	{
		HKEY handle = nullptr;
		if (RegOpenKeyExA(root, fullPath.str(), 0, KEY_READ, &handle) != ERROR_SUCCESS)
			continue;
		DWORD value = 0;
		DWORD size = sizeof(value);
		DWORD type = 0;
		LONG rc = RegQueryValueExA(handle, name.str(), nullptr, &type, reinterpret_cast<LPBYTE>(&value), &size);
		RegCloseKey(handle);
		if (rc == ERROR_SUCCESS && type == REG_DWORD && size == sizeof(value))
		{
			val = static_cast<UnsignedInt>(value);
			return TRUE;
		}
	}
	return FALSE;
}
#endif // _WIN32

RegistryStore::RegistryStore(Bool useGeneralsRoot)
	: m_useGeneralsRoot(useGeneralsRoot)
{
	load(AsciiString("RegistrySettings.ini"));
}

RegistryStore::~RegistryStore() = default;

Bool RegistryStore::load(AsciiString fname)
{
	m_filename = resolveConfigDir(m_useGeneralsRoot);
	m_filename.concat(fname);

	FILE *fp = std::fopen(m_filename.str(), "r");
	if (!fp)
		return FALSE;

	char buf[2048];
	while (std::fgets(buf, sizeof(buf), fp) != nullptr)
	{
		AsciiString line(buf);
		line.trim();
		if (line.isEmpty() || line.getCharAt(0) == ';' || line.getCharAt(0) == '#')
			continue;
		AsciiString key, val;
		line.nextToken(&key, "=");
		if (line.isEmpty() || line.getCharAt(0) != '=')
			continue;
		val = line.str() + 1; // skip the '=' that nextToken left behind
		key.trim();
		val.trim();
		if (key.isEmpty() || val.isEmpty())
			continue;
		(*this)[key] = val;
	}
	std::fclose(fp);
	return TRUE;
}

static std::mutex &registryInitMutex()
{
	static std::mutex m;
	return m;
}

RegistryStore *RegistryStore::get()
{
	std::lock_guard<std::mutex> lock(registryInitMutex());
	if (!TheRegistryStore)
		TheRegistryStore = NEW RegistryStore(FALSE);
	return TheRegistryStore;
}

RegistryStore *RegistryStore::getGenerals()
{
#if RTS_GENERALS
	return get();
#else
	std::lock_guard<std::mutex> lock(registryInitMutex());
	if (!TheGeneralsRegistryStore)
		TheGeneralsRegistryStore = NEW RegistryStore(TRUE);
	return TheGeneralsRegistryStore;
#endif
}

AsciiString RegistryStore::makeKey(AsciiString path, AsciiString name) const
{
	AsciiString out = path;
	if (!out.isEmpty() && !name.isEmpty())
		out.concat("\\");
	out.concat(name);
	return out;
}

Bool RegistryStore::getString(AsciiString path, AsciiString name, AsciiString &val)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const AsciiString key = makeKey(path, name);
	iterator it = find(key);
	if (it == end())
	{
		for (iterator scan = begin(); scan != end(); ++scan)
		{
			if (scan->first.compareNoCase(key) == 0)
			{
				it = scan;
				break;
			}
		}
	}
	if (it != end())
	{
		val = it->second;
		return TRUE;
	}
#ifdef _WIN32
	if (readLegacyRegistryString(m_useGeneralsRoot, path, name, val))
	{
		(*this)[key] = sanitizeIniValue(val);
		write();
		return TRUE;
	}
#endif
	return FALSE;
}

Bool RegistryStore::getUnsignedInt(AsciiString path, AsciiString name, UnsignedInt &val)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const AsciiString key = makeKey(path, name);
	iterator it = find(key);
	if (it == end())
	{
		for (iterator scan = begin(); scan != end(); ++scan)
		{
			if (scan->first.compareNoCase(key) == 0)
			{
				it = scan;
				break;
			}
		}
	}
	if (it != end())
	{
		val = static_cast<UnsignedInt>(std::strtoul(it->second.str(), nullptr, 10));
		return TRUE;
	}
#ifdef _WIN32
	if (readLegacyRegistryUInt(m_useGeneralsRoot, path, name, val))
	{
		AsciiString asText;
		asText.format("%u", val);
		(*this)[key] = asText;
		write();
		return TRUE;
	}
#endif
	return FALSE;
}

Bool RegistryStore::setString(AsciiString path, AsciiString name, AsciiString val)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const AsciiString cleanVal = sanitizeIniValue(val);
	const AsciiString key = makeKey(path, name);
	for (iterator scan = begin(); scan != end(); ++scan)
	{
		if (scan->first.compareNoCase(key) == 0)
		{
			scan->second = cleanVal;
			return write();
		}
	}
	(*this)[key] = cleanVal;
	return write();
}

Bool RegistryStore::setUnsignedInt(AsciiString path, AsciiString name, UnsignedInt val)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	AsciiString asText;
	asText.format("%u", val);
	const AsciiString key = makeKey(path, name);
	for (iterator scan = begin(); scan != end(); ++scan)
	{
		if (scan->first.compareNoCase(key) == 0)
		{
			scan->second = asText;
			return write();
		}
	}
	(*this)[key] = asText;
	return write();
}
