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

#include "GameNetwork/networkutil.h"
#include "GameNetwork/NetworkInit.h"
#include <Utility/socket_compat.h>

#include <Utility/algorithm_adapter.h>

#ifdef DEBUG_LOGGING

void dumpBufferToLog(const void *vBuf, Int len, const char *fname, Int line)
{
	DEBUG_LOG(("======= dumpBufferToLog() %d bytes =======", len));
	DEBUG_LOG(("Source: %s:%d", fname, line));
	const char *buf = (const char *)vBuf;
	Int numLines = len / 8;
	if ((len % 8) != 0)
	{
		++numLines;
	}
	for (Int dumpindex = 0; dumpindex < numLines; ++dumpindex)
	{
		Int offset = dumpindex*8;
		DEBUG_LOG_RAW(("\t%5.5d\t", offset));
		Int dumpindex2;
		Int numBytesThisLine = std::min(len - offset, 8);
		for (dumpindex2 = 0; dumpindex2 < numBytesThisLine; ++dumpindex2)
		{
			Int c = (buf[offset + dumpindex2] & 0xff);
			DEBUG_LOG_RAW(("%02X ", c));
		}
		for (; dumpindex2 < 8; ++dumpindex2)
		{
			DEBUG_LOG_RAW(("   "));
		}
		DEBUG_LOG_RAW((" | "));
		for (dumpindex2 = 0; dumpindex2 < numBytesThisLine; ++dumpindex2)
		{
			char c = buf[offset + dumpindex2];
			DEBUG_LOG_RAW(("%c", (isprint(c)?c:'.')));
		}
		DEBUG_LOG_RAW(("\n"));
	}
	DEBUG_LOG(("End of packet dump"));
}

#endif // DEBUG_LOGGING

/**
 * Resolve an IPv4 host (numeric or DNS name) to a host-order 32-bit IP.
 * Returns TRUE on success. Uses getaddrinfo so the same code works on
 * Windows (via Winsock 2) and POSIX.
 */
Bool resolveHostIPv4(const char *host, UnsignedInt &outHostOrderIP)
{
	if (host == nullptr || *host == '\0')
	{
		return FALSE;
	}

	NetworkInit::ensureStarted();

	struct addrinfo hints;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;

	struct addrinfo *res = nullptr;
	const int err = getaddrinfo(host, nullptr, &hints, &res);
	if (err != 0 || res == nullptr)
	{
		DEBUG_LOG(("resolveHostIPv4(): getaddrinfo failed for '%s' (err=%d)", host, err));
		if (res != nullptr)
		{
			freeaddrinfo(res);
		}
		return FALSE;
	}

	const struct sockaddr_in *addr = reinterpret_cast<const sockaddr_in *>(res->ai_addr);
	outHostOrderIP = ntohl(addr->sin_addr.s_addr);
	freeaddrinfo(res);
	return TRUE;
}

/**
 * ResolveIP turns a string ("games2.westwood.com", or "192.168.0.1") into
 * a 32-bit unsigned integer.
 */
UnsignedInt ResolveIP(AsciiString host)
{
	if (host.isEmpty())
	{
		DEBUG_LOG(("ResolveIP(): Can't resolve null"));
		return 0;
	}

	UnsignedInt ip = 0;
	if (!resolveHostIPv4(host.str(), ip))
	{
		DEBUG_LOG(("ResolveIP(): Can't resolve %s", host.str()));
		return 0;
	}
	return ip;
}

/**
 * Returns the next network command ID.
 */
static UnsignedShort s_commandID = 0;
UnsignedShort GenerateNextCommandID()
{
	return s_commandID++;
}

/**
 * Returns true if this type of command requires a unique command ID.
 */
Bool DoesCommandRequireACommandID(NetCommandType type)
{
	switch (type) {
	case NETCOMMANDTYPE_FRAMEINFO:
	case NETCOMMANDTYPE_GAMECOMMAND:
	case NETCOMMANDTYPE_PLAYERLEAVE:
	case NETCOMMANDTYPE_RUNAHEADMETRICS:
	case NETCOMMANDTYPE_RUNAHEAD:
	case NETCOMMANDTYPE_DESTROYPLAYER:
	case NETCOMMANDTYPE_CHAT:
	case NETCOMMANDTYPE_LOADCOMPLETE:
	case NETCOMMANDTYPE_TIMEOUTSTART:
	case NETCOMMANDTYPE_WRAPPER:
	case NETCOMMANDTYPE_FILE:
	case NETCOMMANDTYPE_FILEANNOUNCE:
	case NETCOMMANDTYPE_FILEPROGRESS:
	case NETCOMMANDTYPE_FRAMERESENDREQUEST:
	case NETCOMMANDTYPE_DISCONNECTPLAYER:
	case NETCOMMANDTYPE_DISCONNECTVOTE:
	case NETCOMMANDTYPE_DISCONNECTFRAME:
	case NETCOMMANDTYPE_DISCONNECTSCREENOFF:
		return TRUE;
	default:
		return FALSE;
	}
}

/**
 * Returns true if this type of network command requires an ack.
 */
Bool CommandRequiresAck(const NetCommandMsg* msg)
{
	return DoesCommandRequireACommandID(msg->getNetCommandType());
}

Bool IsCommandSynchronized(NetCommandType type)
{
	switch (type) {
	case NETCOMMANDTYPE_FRAMEINFO:
	case NETCOMMANDTYPE_GAMECOMMAND:
	case NETCOMMANDTYPE_PLAYERLEAVE:
	case NETCOMMANDTYPE_RUNAHEAD:
	case NETCOMMANDTYPE_DESTROYPLAYER:
		return TRUE;
	default:
		return FALSE;
	}
}

/**
 * Returns true if this type of network command requires the ack to be sent directly to the player
 * rather than going through the packet router.  This should really only be used by commands
 * used on the disconnect screen.
 */
Bool CommandRequiresDirectSend(const NetCommandMsg* msg)
{
	switch (msg->getNetCommandType()) {
	case NETCOMMANDTYPE_LOADCOMPLETE:
	case NETCOMMANDTYPE_TIMEOUTSTART:
	case NETCOMMANDTYPE_FILE:
	case NETCOMMANDTYPE_FILEANNOUNCE:
	case NETCOMMANDTYPE_FILEPROGRESS:
	case NETCOMMANDTYPE_FRAMERESENDREQUEST:
	case NETCOMMANDTYPE_DISCONNECTPLAYER:
	case NETCOMMANDTYPE_DISCONNECTVOTE:
	case NETCOMMANDTYPE_DISCONNECTFRAME:
	case NETCOMMANDTYPE_DISCONNECTSCREENOFF:
		return TRUE;
	default:
		return FALSE;
	}
}

const char* GetNetCommandTypeAsString(NetCommandType type)
{
#define CASE_LABEL(x) case x: return #x;

	switch (type) {
	CASE_LABEL(NETCOMMANDTYPE_UNKNOWN)
	CASE_LABEL(NETCOMMANDTYPE_ACKBOTH)
	CASE_LABEL(NETCOMMANDTYPE_ACKSTAGE1)
	CASE_LABEL(NETCOMMANDTYPE_ACKSTAGE2)
	CASE_LABEL(NETCOMMANDTYPE_FRAMEINFO)
	CASE_LABEL(NETCOMMANDTYPE_GAMECOMMAND)
	CASE_LABEL(NETCOMMANDTYPE_PLAYERLEAVE)
	CASE_LABEL(NETCOMMANDTYPE_RUNAHEADMETRICS)
	CASE_LABEL(NETCOMMANDTYPE_RUNAHEAD)
	CASE_LABEL(NETCOMMANDTYPE_DESTROYPLAYER)
	CASE_LABEL(NETCOMMANDTYPE_KEEPALIVE)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTCHAT)
	CASE_LABEL(NETCOMMANDTYPE_CHAT)
	CASE_LABEL(NETCOMMANDTYPE_MANGLERQUERY)
	CASE_LABEL(NETCOMMANDTYPE_MANGLERRESPONSE)
	CASE_LABEL(NETCOMMANDTYPE_PROGRESS)
	CASE_LABEL(NETCOMMANDTYPE_LOADCOMPLETE)
	CASE_LABEL(NETCOMMANDTYPE_TIMEOUTSTART)
	CASE_LABEL(NETCOMMANDTYPE_WRAPPER)
	CASE_LABEL(NETCOMMANDTYPE_FILE)
	CASE_LABEL(NETCOMMANDTYPE_FILEANNOUNCE)
	CASE_LABEL(NETCOMMANDTYPE_FILEPROGRESS)
	CASE_LABEL(NETCOMMANDTYPE_FRAMERESENDREQUEST)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTSTART)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTKEEPALIVE)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTPLAYER)
	CASE_LABEL(NETCOMMANDTYPE_PACKETROUTERQUERY)
	CASE_LABEL(NETCOMMANDTYPE_PACKETROUTERACK)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTVOTE)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTFRAME)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTSCREENOFF)
	CASE_LABEL(NETCOMMANDTYPE_DISCONNECTEND)
	default:
		DEBUG_CRASH(("Unhandled NetCommandType in GetNetCommandTypeAsString"));
		return "<NETCOMMANDTYPE_INVALID>";
	}

#undef CASE_LABEL
}
