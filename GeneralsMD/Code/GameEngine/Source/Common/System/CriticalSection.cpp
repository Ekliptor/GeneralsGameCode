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


#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine
#include "Common/CriticalSection.h"

// Definitions.
CriticalSection *TheAsciiStringCriticalSection = nullptr;
CriticalSection *TheUnicodeStringCriticalSection = nullptr;
CriticalSection *TheDmaCriticalSection = nullptr;
CriticalSection *TheMemoryPoolCriticalSection = nullptr;

CriticalSection::~CriticalSection()
{
	// Clear any global pointer referencing this instance before m_mutex is
	// destroyed, so late static destructors (e.g. during exit() /
	// __cxa_finalize_ranges) never lock a destroyed std::recursive_mutex.
	if (TheAsciiStringCriticalSection == this)
		TheAsciiStringCriticalSection = nullptr;
	if (TheUnicodeStringCriticalSection == this)
		TheUnicodeStringCriticalSection = nullptr;
	if (TheDmaCriticalSection == this)
		TheDmaCriticalSection = nullptr;
	if (TheMemoryPoolCriticalSection == this)
		TheMemoryPoolCriticalSection = nullptr;
}

