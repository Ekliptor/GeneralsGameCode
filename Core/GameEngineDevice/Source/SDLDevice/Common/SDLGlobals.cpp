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

#include "SDLDevice/Common/SDLGlobals.h"

#include <SDL3/SDL.h>
#include <cstdint>

namespace SDLDevice
{
	SDL_Window *TheSDLWindow = nullptr;

	void *getNativeWindowHandle()
	{
		if (!TheSDLWindow)
			return nullptr;
		SDL_PropertiesID props = SDL_GetWindowProperties(TheSDLWindow);
#if defined(_WIN32)
		return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(__APPLE__)
		return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
#elif defined(__linux__)
		void *wl = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr);
		if (wl)
			return wl;
		// SDL3 stores X11 Window (XID) as a number property, not a pointer property.
		Sint64 xwin = SDL_GetNumberProperty(props, SDL_PROP_WINDOW_X11_WINDOW_NUMBER, 0);
		return xwin ? reinterpret_cast<void *>(static_cast<uintptr_t>(xwin)) : nullptr;
#else
		return nullptr;
#endif
	}

	void *getNativeDisplayHandle()
	{
		if (!TheSDLWindow)
			return nullptr;
#if defined(__linux__)
		SDL_PropertiesID props = SDL_GetWindowProperties(TheSDLWindow);
		void *wld = SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_DISPLAY_POINTER, nullptr);
		if (wld)
			return wld;
		return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_X11_DISPLAY_POINTER, nullptr);
#else
		return nullptr;
#endif
	}

	bool isWayland()
	{
		if (!TheSDLWindow)
			return false;
#if defined(__linux__)
		SDL_PropertiesID props = SDL_GetWindowProperties(TheSDLWindow);
		return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WAYLAND_SURFACE_POINTER, nullptr) != nullptr;
#else
		return false;
#endif
	}

	bool getWindowPixelSize(int &w, int &h)
	{
		if (!TheSDLWindow)
			return false;
		int pw = 0, ph = 0;
		if (!SDL_GetWindowSizeInPixels(TheSDLWindow, &pw, &ph))
			return false;
		if (pw <= 0 || ph <= 0)
			return false;
		w = pw;
		h = ph;
		return true;
	}

	void setWindowResolution(int w, int h, bool windowed)
	{
		if (!TheSDLWindow)
			return;
		SDL_SetWindowFullscreen(TheSDLWindow, !windowed);
		if (windowed && w > 0 && h > 0)
			SDL_SetWindowSize(TheSDLWindow, w, h);
	}
}
