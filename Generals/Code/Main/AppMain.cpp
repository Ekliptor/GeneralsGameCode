/*
**	Command & Conquer Generals(tm)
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

// FILE: AppMain.cpp //////////////////////////////////////////////////////////
//
// Phase 2 — Cross-platform entry point used when RTS_PLATFORM=sdl. Mirrors
// WinMain.cpp's startup sequence (memory manager, command line, single-
// instance check) but creates the window and pumps events through SDL3.
//
// On Windows, the SDL-owned HWND is fed back into the legacy ApplicationHWnd
// global so DX8 init, cursor clipping, and window-title updates keep working
// without code changes elsewhere.
///////////////////////////////////////////////////////////////////////////////

#if RTS_PLATFORM_SDL

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <crtdbg.h>
#else
#include "osdep.h"
#endif

#include "Lib/BaseType.h"
#include "Common/CommandLine.h"
#include "Common/CriticalSection.h"
#include "Common/Debug.h"
#include "Common/GameEngine.h"
#include "Common/GameMemory.h"
#include "Common/GlobalData.h"
#include "Common/StackDump.h"
#include "Common/version.h"
#include "GameClient/ClientInstance.h"
#if defined(_WIN32) && defined(RTS_ENABLE_CRASHDUMP)
#include "MiniDumper/MiniDumper.h"
#endif

#include "SDLDevice/Common/SDLGameEngine.h"
#include "SDLDevice/Common/SDLGlobals.h"

#include "BuildVersion.h"
#include "GeneratedVersion.h"

// Process-wide globals expected by the rest of the engine. Win32-typed on
// Windows so DX8 / cursor / title-update call sites compile unchanged; SDL
// populates them after window creation.
#ifdef _WIN32
HINSTANCE ApplicationHInstance = nullptr;
HWND ApplicationHWnd = nullptr;
#endif
class Win32Mouse;
Win32Mouse *TheWin32Mouse = nullptr;
DWORD TheMessageTime = 0;

const Char *g_strFile = "data\\Generals.str";
const Char *g_csfFile = "data\\%s\\Generals.csf";
const char *gAppPrefix = "";

namespace
{
	// GameDefines.h defines DEFAULT_DISPLAY_WIDTH/HEIGHT as preprocessor macros,
	// which collides with naming an enum constant the same thing. Use distinct
	// names here.
	enum { APP_MAIN_DEFAULT_WIDTH = 800, APP_MAIN_DEFAULT_HEIGHT = 600 };
	bool s_appActive = true;

#if defined(_WIN32) && defined(RTS_ENABLE_CRASHDUMP)
	LONG WINAPI SdlUnhandledExceptionFilter(struct _EXCEPTION_POINTERS* e_info)
	{
		if (TheMiniDumper && TheMiniDumper->IsInitialized())
		{
			TheMiniDumper->TriggerMiniDumpForException(e_info, DumpType_Minimal);
			TheMiniDumper->TriggerMiniDumpForException(e_info, DumpType_Full);
		}
		MiniDumper::shutdownMiniDumper();
		return EXCEPTION_EXECUTE_HANDLER;
	}
#endif
}

GameEngine *CreateGameEngine()
{
	SDLGameEngine *engine = NEW SDLGameEngine;
	engine->setIsActive(s_appActive);
	return engine;
}

extern Int GameMain();

int main(int argc, char *argv[])
{
	int exitcode = 1;
	// Keep critical sections on main()'s stack rather than in file-scope static
	// storage: on normal/early return they are detached and destroyed before
	// __cxa_finalize_ranges, and on direct exit() (e.g. CommandLine -jobs) they
	// remain valid instead of being destroyed ahead of dylib static destructors
	// (such as libopenal's static std::ofstream calling global operator delete).
	struct CriticalSectionGuard
	{
		CriticalSection asciiString;
		CriticalSection unicodeString;
		CriticalSection dma;
		CriticalSection memoryPool;

		CriticalSectionGuard()
		{
			TheAsciiStringCriticalSection = &asciiString;
			TheUnicodeStringCriticalSection = &unicodeString;
			TheDmaCriticalSection = &dma;
			TheMemoryPoolCriticalSection = &memoryPool;
		}
		~CriticalSectionGuard()
		{
			TheAsciiStringCriticalSection = nullptr;
			TheUnicodeStringCriticalSection = nullptr;
			TheDmaCriticalSection = nullptr;
			TheMemoryPoolCriticalSection = nullptr;
		}
	} critSecGuard;

	try
	{
#if defined(_WIN32) && defined(RTS_ENABLE_CRASHDUMP)
		SetUnhandledExceptionFilter(SdlUnhandledExceptionFilter);
#endif
		initMemoryManager();

#if defined(RTS_DEBUG) && defined(_MSC_VER)
		int tmpFlag = _CrtSetDbgFlag(_CRTDBG_REPORT_FLAG);
		tmpFlag |= (_CRTDBG_LEAK_CHECK_DF | _CRTDBG_ALLOC_MEM_DF);
		tmpFlag &= ~_CRTDBG_CHECK_CRT_DF;
		_CrtSetDbgFlag(tmpFlag);
#endif

		CommandLine::parseCommandLineForStartup();
#if defined(_WIN32) && defined(RTS_ENABLE_CRASHDUMP)
		MiniDumper::initMiniDumper(TheGlobalData->getPath_UserData().str(), 'G');
#endif

		const Uint32 sdlInitFlags = TheGlobalData->m_headless
			? SDL_INIT_EVENTS
			: (SDL_INIT_VIDEO | SDL_INIT_EVENTS);
		if (!SDL_Init(sdlInitFlags))
		{
			DEBUG_LOG(("SDL_Init failed: %s", SDL_GetError()));
			shutdownMemoryManager();
			return exitcode;
		}

		if (!TheGlobalData->m_headless)
		{
			const Bool windowed = TheGlobalData->m_windowed;
			Uint32 flags = SDL_WINDOW_HIDDEN;
			if (!windowed)
				flags |= SDL_WINDOW_FULLSCREEN;
			// macOS Retina: without this flag SDL configures the NSView for
			// point-sized backing, which leaves the bgfx drawable at half the
			// real pixel count and collapses the render into the top-left
			// quadrant of the display. With the flag, SDL_GetWindowSizeInPixels
			// returns the true physical pixel count and bgfx fills the entire
			// surface.
			flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;

			// Apply the "-scale N" multiplier in windowed mode only; fullscreen sizes the
			// surface to the display, so the multiplier would have no meaningful effect.
			const Int windowScale = (windowed && TheGlobalData->m_windowScale > 0)
				? TheGlobalData->m_windowScale : 1;
			const Int baseW = (TheGlobalData->m_xResolution > 0)
				? TheGlobalData->m_xResolution : APP_MAIN_DEFAULT_WIDTH;
			const Int baseH = (TheGlobalData->m_yResolution > 0)
				? TheGlobalData->m_yResolution : APP_MAIN_DEFAULT_HEIGHT;
			SDLDevice::TheSDLWindow = SDL_CreateWindow(
				"Command and Conquer Generals",
				baseW * windowScale,
				baseH * windowScale,
				flags);

			if (!SDLDevice::TheSDLWindow)
			{
				DEBUG_LOG(("SDL_CreateWindow failed: %s", SDL_GetError()));
				SDL_Quit();
				shutdownMemoryManager();
				return exitcode;
			}

#ifdef _WIN32
			// Hand the SDL-owned HWND back to legacy DX8 / cursor / title code.
			ApplicationHWnd = static_cast<HWND>(SDLDevice::getNativeWindowHandle());
			ApplicationHInstance = GetModuleHandle(nullptr);
#endif

			SDL_ShowWindow(SDLDevice::TheSDLWindow);
			// macOS windowed mode: SDL_ShowWindow on a hidden window uses
			// orderFront: (not makeKeyAndOrderFront:), so the app may not be
			// frontmost when OpenAL's ALC context is created inside GameMain().
			// CoreAudio's default-device selection for a backgrounded app then
			// binds the context to a route that never produces audible output,
			// and focus events after the fact don't rebind it. Raise the window
			// and drain the stale window-event queue so we enter the main loop
			// as the key window, matching the fullscreen path.
			SDL_RaiseWindow(SDLDevice::TheSDLWindow);
			SDL_PumpEvents();
			SDL_FlushEvents(SDL_EVENT_WINDOW_FIRST, SDL_EVENT_WINDOW_LAST);
		}

		TheVersion = NEW Version;
		TheVersion->setVersion(VERSION_MAJOR, VERSION_MINOR, VERSION_BUILDNUM, VERSION_LOCALBUILDNUM,
			AsciiString(VERSION_BUILDUSER), AsciiString(VERSION_BUILDLOC),
			AsciiString(__TIME__), AsciiString(__DATE__));

		if (!rts::ClientInstance::initialize())
		{
			DEBUG_LOG(("Generals is already running...Bail!"));
			delete TheVersion;
			TheVersion = nullptr;
			if (SDLDevice::TheSDLWindow)
			{
				SDL_DestroyWindow(SDLDevice::TheSDLWindow);
				SDLDevice::TheSDLWindow = nullptr;
			}
			SDL_Quit();
			shutdownMemoryManager();
			return exitcode;
		}

		exitcode = GameMain();

		delete TheVersion;
		TheVersion = nullptr;

#ifdef MEMORYPOOL_DEBUG
		TheMemoryPoolFactory->debugMemoryReport(REPORT_POOLINFO | REPORT_POOL_OVERFLOW | REPORT_SIMPLE_LEAKS, 0, 0);
#endif
#if defined(RTS_DEBUG)
		TheMemoryPoolFactory->memoryPoolUsageReport("AAAMemStats");
#endif

		if (SDLDevice::TheSDLWindow)
		{
			SDL_DestroyWindow(SDLDevice::TheSDLWindow);
			SDLDevice::TheSDLWindow = nullptr;
		}
		SDL_Quit();

#if defined(_WIN32) && defined(RTS_ENABLE_CRASHDUMP)
		MiniDumper::shutdownMiniDumper();
#endif
		shutdownMemoryManager();
	}
	catch (...)
	{
		if (SDLDevice::TheSDLWindow)
		{
			SDL_DestroyWindow(SDLDevice::TheSDLWindow);
			SDLDevice::TheSDLWindow = nullptr;
		}
		SDL_Quit();
	}

	return exitcode;
}

#endif // RTS_PLATFORM_SDL
