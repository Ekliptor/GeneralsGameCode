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

////////////////////////////////////////////////////////////////////////////////
//																																						//
//  (c) 2001-2003 Electronic Arts Inc.																				//
//																																						//
////////////////////////////////////////////////////////////////////////////////

///////// StdLocalFileSystem.cpp /////////////////////////
// Stephan Vedder, April 2025
////////////////////////////////////////////////////////////

#include "Common/AsciiString.h"
#include "Common/GameMemory.h"
#include "Common/PerfTimer.h"
#include "StdDevice/Common/StdLocalFileSystem.h"
#include "StdDevice/Common/StdLocalFile.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <filesystem>
#ifndef _WIN32
#include <strings.h>
#include <sys/stat.h>
#endif

StdLocalFileSystem::StdLocalFileSystem() : LocalFileSystem()
{
}

StdLocalFileSystem::~StdLocalFileSystem() {
}

//DECLARE_PERF_TIMER(StdLocalFileSystem_openFile)
static std::filesystem::path fixFilenameFromWindowsPath(const Char *filename, Int access)
{
	if (filename == nullptr || *filename == '\0')
		return std::filesystem::path();
	std::string fixedFilename(filename);

#ifndef _WIN32
	// Replace backslashes with forward slashes on unix
	std::replace(fixedFilename.begin(), fixedFilename.end(), '\\', '/');
#endif

	// Convert the filename to a std::filesystem::path and pass that
	std::filesystem::path path(std::move(fixedFilename));

#ifndef _WIN32
	// Check if the path exists as-is; if not, walk path components and resolve
	// existing directories/files case-insensitively (for both reads and writes,
	// so writing "Data/INI/weapon.ini" overwrites existing "Data/INI/Weapon.ini"
	// instead of creating a differently-cased duplicate on case-sensitive FSes).
	std::error_code ec;
	if (!std::filesystem::exists(path, ec))
	{
		// The walk begins at the root of the path, which is empty
		// for a relative path. The first part of a relative path is then matched like the parts after it.
		std::filesystem::path pathFixed = path.root_path();
		std::filesystem::path pathCurrent = path.root_path();
		for (const auto& p : path.relative_path())
		{
			if (p.empty() || p == "." || p == "..")
			{
				pathFixed /= p;
				pathCurrent /= p;
				continue;
			}

			std::filesystem::path pathFixedPart;
			if (std::filesystem::exists(pathFixed / p, ec) && !ec)
			{
				pathFixedPart = p;
			}
			else
			{
				// Check if the subpath exists using case-insensitive comparison
				// The first part of a relative path is searched in the working directory.
				const std::filesystem::path pathSearch = pathFixed.empty() ? std::filesystem::path(".") : pathFixed;
				std::error_code iterEc;
				for (auto it = std::filesystem::directory_iterator(pathSearch, iterEc);
				     !iterEc && it != std::filesystem::directory_iterator();
				     it.increment(iterEc))
				{
					if (strcasecmp(it->path().filename().string().c_str(), p.string().c_str()) == 0)
					{
						pathFixedPart = it->path().filename();
						break;
					}
				}
			}

			if (pathFixedPart.empty())
			{
				// Required to allow creation of new files
				if (!(access & File::WRITE))
				{
					DEBUG_LOG(("StdLocalFileSystem::fixFilenameFromWindowsPath - Error finding file %s", filename));
					DEBUG_LOG(("StdLocalFileSystem::fixFilenameFromWindowsPath - Got so far %s", pathCurrent.string().c_str()));

					return std::filesystem::path();
				}

				// Use the caller's spelling for the new component to be created
				pathFixedPart = p;
			}

			// Copy of the current path to mirror the current depth
			pathFixed /= pathFixedPart;
			pathCurrent /= p;
		}
		path = pathFixed;
	}
#endif

	return path;
}

File * StdLocalFileSystem::openFile(const Char *filename, Int access, size_t bufferSize)
{
	//USE_PERF_TIMER(StdLocalFileSystem_openFile)

	// sanity check
	if (*filename == '\0') {
		return nullptr;
	}

	std::filesystem::path path = fixFilenameFromWindowsPath(filename, access);

	if (path.empty()) {
		return nullptr;
	}

	if (access & File::WRITE) {
		// if opening the file for writing, we need to make sure the directory is there
		// before we try to create the file.
		std::filesystem::path dir = path.parent_path();
		std::error_code ec;
		if (!dir.empty() && (!std::filesystem::exists(dir, ec) || ec)) {
			ec.clear();
			if (!std::filesystem::create_directories(dir, ec) || ec) {
				if (!std::filesystem::is_directory(dir, ec)) {
					DEBUG_LOG(("StdLocalFileSystem::openFile - Error creating directory %s", dir.string().c_str()));
					return nullptr;
				}
			}
		}
	}

	StdLocalFile *file = newInstance( StdLocalFile );

	if (file->open(path.string().c_str(), access, bufferSize) == FALSE) {
		deleteInstance(file);
		file = nullptr;
	} else {
		file->deleteOnClose();
	}

// this will also need to play nice with the STREAMING type that I added, if we ever enable this

// srj sez: this speeds up INI loading, but makes BIG files unusable.
// don't enable it without further tweaking.
//
// unless you like running really slowly.
//	if (!(access&File::WRITE)) {
//		// Return a ramfile.
//		RAMFile *ramFile = newInstance( RAMFile );
//		if (ramFile->open(file)) {
//			file->close(); // is deleteonclose, so should delete.
//			ramFile->deleteOnClose();
//			return ramFile;
//		}	else {
//			ramFile->close();
//			deleteInstance(ramFile);
//		}
//	}

	return file;
}

void StdLocalFileSystem::update()
{
}

void StdLocalFileSystem::init()
{
}

void StdLocalFileSystem::reset()
{
}

//DECLARE_PERF_TIMER(StdLocalFileSystem_doesFileExist)
Bool StdLocalFileSystem::doesFileExist(const Char *filename) const
{
	std::filesystem::path path = fixFilenameFromWindowsPath(filename, 0);
	if(path.empty()) {
		return FALSE;
	}

	std::error_code ec;
	return std::filesystem::exists(path, ec);
}

static bool matchesWildcardNoCase(const char *pattern, const char *str)
{
	if (!pattern || !*pattern || strcmp(pattern, "*") == 0 || strcmp(pattern, "*.*") == 0)
		return true;

	const char *p = pattern;
	const char *s = str;
	const char *starP = nullptr;
	const char *starS = nullptr;

	while (*s)
	{
		if (*p == '*')
		{
			starP = p++;
			starS = s;
		}
		else if (*p == '?' || std::tolower(static_cast<unsigned char>(*p)) == std::tolower(static_cast<unsigned char>(*s)))
		{
			++p;
			++s;
		}
		else if (starP)
		{
			p = starP + 1;
			s = ++starS;
		}
		else
		{
			return false;
		}
	}

	while (*p == '*')
		++p;

	return *p == '\0';
}

void StdLocalFileSystem::getFileListInDirectory(const AsciiString& currentDirectory, const AsciiString& originalDirectory, const AsciiString& searchName, FilenameList & filenameList, Bool searchSubdirectories) const
{
	AsciiString directory = originalDirectory;
	if (!directory.isEmpty() && !currentDirectory.isEmpty() &&
		!directory.endsWith("\\") && !directory.endsWith("/"))
	{
		directory.concat('/');
	}
	directory.concat(currentDirectory);

	std::filesystem::path resolvedDir;
	if (directory.isEmpty())
	{
		resolvedDir = ".";
	}
	else
	{
		resolvedDir = fixFilenameFromWindowsPath(directory.str(), 0);
		if (resolvedDir.empty())
		{
			return;
		}
	}

	// Build a normalized prefix for entries we insert (matching Win32LocalFileSystem).
	AsciiString entryPrefix = directory;
#ifndef _WIN32
	if (!entryPrefix.isEmpty())
	{
		std::string normPrefix(entryPrefix.str());
		std::replace(normPrefix.begin(), normPrefix.end(), '\\', '/');
		entryPrefix = normPrefix.c_str();
	}
#endif
	if (!entryPrefix.isEmpty() && !entryPrefix.endsWith("\\") && !entryPrefix.endsWith("/"))
	{
		entryPrefix.concat('/');
	}

	std::error_code ec;
	auto iter = std::filesystem::directory_iterator(resolvedDir, ec);
	if (ec) {
		DEBUG_LOG(("StdLocalFileSystem::getFileListInDirectory - Error opening directory %s", resolvedDir.string().c_str()));
		return;
	}

	std::vector<std::string> subdirs;
	for (; !ec && iter != std::filesystem::directory_iterator(); iter.increment(ec))
	{
		std::string filenameStr = iter->path().filename().string();
		if (filenameStr == "." || filenameStr == "..")
			continue;

		std::error_code dirEc;
		const bool isDir = iter->is_directory(dirEc);
		if (dirEc)
			continue;

		if (isDir)
		{
			if (searchSubdirectories)
				subdirs.push_back(std::move(filenameStr));
		}
		else if (matchesWildcardNoCase(searchName.str(), filenameStr.c_str()))
		{
			AsciiString newFilename = entryPrefix;
			newFilename.concat(filenameStr.c_str());
			if (filenameList.find(newFilename) == filenameList.end())
			{
				filenameList.insert(newFilename);
			}
		}
	}

	if (searchSubdirectories)
	{
		for (const std::string &subdirName : subdirs)
		{
			AsciiString tempsearchstr = currentDirectory;
			if (!tempsearchstr.isEmpty() && !tempsearchstr.endsWith("\\") && !tempsearchstr.endsWith("/"))
			{
				tempsearchstr.concat('/');
			}
			tempsearchstr.concat(subdirName.c_str());
			tempsearchstr.concat('/');

			// recursively add files in subdirectories if required.
			getFileListInDirectory(tempsearchstr, originalDirectory, searchName, filenameList, searchSubdirectories);
		}
	}
}

Bool StdLocalFileSystem::getFileInfo(const AsciiString& filename, FileInfo *fileInfo) const
{
	if (fileInfo == nullptr)
		return FALSE;

	std::filesystem::path path = fixFilenameFromWindowsPath(filename.str(), 0);

	if (path.empty()) {
		return FALSE;
	}

	constexpr int64_t kWin32EpochOffset100ns = 11644473600LL * 10000000LL;
	uint64_t fileSize = 0;
	uint64_t win32Time = 0;

#ifndef _WIN32
	// Use ::stat() directly on POSIX so timestamps are deterministic across calls
	// with zero clock-sampling jitter between system_clock and file_time_type::clock.
	struct stat st;
	if (::stat(path.c_str(), &st) != 0)
	{
		return FALSE;
	}
	fileSize = static_cast<uint64_t>(st.st_size);
#if defined(__APPLE__)
	const int64_t unixTicks100ns = static_cast<int64_t>(st.st_mtimespec.tv_sec) * 10000000LL
		+ static_cast<int64_t>(st.st_mtimespec.tv_nsec) / 100LL;
#else
	const int64_t unixTicks100ns = static_cast<int64_t>(st.st_mtim.tv_sec) * 10000000LL
		+ static_cast<int64_t>(st.st_mtim.tv_nsec) / 100LL;
#endif
	win32Time = (unixTicks100ns + kWin32EpochOffset100ns > 0)
		? static_cast<uint64_t>(unixTicks100ns + kWin32EpochOffset100ns)
		: 0ULL;
#else
	std::error_code ec;
	auto file_size = std::filesystem::file_size(path, ec);
	if (ec)
	{
		return FALSE;
	}

	auto write_time = std::filesystem::last_write_time(path, ec);
	if (ec)
	{
		return FALSE;
	}

	fileSize = static_cast<uint64_t>(file_size);
	const auto sysNow = std::chrono::system_clock::now();
	const auto fileNow = std::filesystem::file_time_type::clock::now();
	const auto sysTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
		write_time - fileNow + sysNow);
	const int64_t unixTicks100ns = std::chrono::duration_cast<
		std::chrono::duration<int64_t, std::ratio<1, 10000000>>>(sysTime.time_since_epoch()).count();
	win32Time = (unixTicks100ns + kWin32EpochOffset100ns > 0)
		? static_cast<uint64_t>(unixTicks100ns + kWin32EpochOffset100ns)
		: 0ULL;
#endif

	fileInfo->sizeHigh = static_cast<UnsignedInt>(fileSize >> 32);
	fileInfo->sizeLow = static_cast<UnsignedInt>(fileSize & UINT32_MAX);
	fileInfo->timestampHigh = static_cast<UnsignedInt>(win32Time >> 32);
	fileInfo->timestampLow = static_cast<UnsignedInt>(win32Time & UINT32_MAX);

	return TRUE;
}

Bool StdLocalFileSystem::createDirectory(AsciiString directory)
{
	Bool result = FALSE;

	if (directory.isEmpty())
		return FALSE;

#ifdef _WIN32
	if (directory.getLength() >= _MAX_DIR)
		return FALSE;
	std::filesystem::path path(directory.str());
#else
	// Resolve any existing differently-cased ancestor directories so we do not
	// create duplicate trees (e.g. "data/maps" alongside "Data/Maps") on Linux.
	std::filesystem::path path = fixFilenameFromWindowsPath(directory.str(), File::WRITE);
	if (path.empty())
		return FALSE;
#endif

	std::error_code ec;
	const bool created = std::filesystem::create_directories(path, ec);
	if (!ec && (created || std::filesystem::is_directory(path, ec))) {
		result = TRUE;
	}
	return result;
}

AsciiString StdLocalFileSystem::normalizePath(const AsciiString& filePath) const
{
	if (filePath.isEmpty()) {
		return AsciiString::TheEmptyString;
	}

	std::string nonNormalized(filePath.str());
#ifndef _WIN32
	// Replace backslashes with forward slashes on non-Windows platforms
	std::replace(nonNormalized.begin(), nonNormalized.end(), '\\', '/');
#endif
	std::error_code ec;
	std::filesystem::path absPath = std::filesystem::absolute(std::filesystem::path(nonNormalized), ec);
	if (ec) {
		return AsciiString::TheEmptyString;
	}
	return AsciiString(absPath.lexically_normal().string().c_str());
}
