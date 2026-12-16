/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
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

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

#include <Utility/endian_compat.h>
#include <Utility/hresult_compat.h>
#include <Utility/socket_compat.h>

#include "Common/GlobalData.h"
#include "Common/RegistryStore.h"
#include "Common/UnicodeString.h"
#include "Common/UserPreferences.h"
#include "Common/WorkingDirectory.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/NetworkDefs.h"
#include "GameNetwork/Transport.h"
#include "GameNetwork/udp.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/ringobj.h"
#include "WW3D2/sphereobj.h"
#include "WWLib/TARGA.h"

TEST(PortAuditRegression, EndianCompatRoundTripsAllWidthsAndFloats)
{
	const int16_t s16 = -12345;
	EXPECT_EQ(letoh(htole(s16)), s16);
	EXPECT_EQ(Endian::letohHelper<int16_t>::swap(Endian::htoleHelper<int16_t>::swap(s16)), s16);

	const uint32_t u32 = 0x12345678u;
	EXPECT_EQ(letoh(htole(u32)), u32);
	EXPECT_EQ(Endian::letohHelper<uint32_t>::swap(Endian::htoleHelper<uint32_t>::swap(u32)), u32);

	const uint64_t u64 = 0x1122334455667788ULL;
	EXPECT_EQ(letoh(htole(u64)), u64);
	EXPECT_EQ(Endian::letohHelper<uint64_t>::swap(Endian::htoleHelper<uint64_t>::swap(u64)), u64);

	const float f32 = -1234.5625f;
	EXPECT_FLOAT_EQ(letoh(htole(f32)), f32);

	const double f64 = -987654321.125;
	EXPECT_DOUBLE_EQ(letoh(htole(f64)), f64);
}

TEST(PortAuditRegression, HResultSigned32BitSemanticsOnLP64)
{
	static_assert(sizeof(HRESULT) == 4, "HRESULT must be 32-bit");
	EXPECT_TRUE(SUCCEEDED(S_OK));
	EXPECT_FALSE(FAILED(S_OK));
	EXPECT_TRUE(FAILED(E_FAIL));
	EXPECT_FALSE(SUCCEEDED(E_FAIL));
	EXPECT_TRUE(FAILED(static_cast<HRESULT>(0x80004005u)));
}

TEST(PortAuditRegression, BinaryFormatStructSizesOnLP64)
{
	static_assert(sizeof(TGA2Footer) == 26, "TGA2Footer must match 26-byte TGA 2.0 spec");
	static_assert(sizeof(TGA2Extension) == 495, "TGA2Extension must match 495-byte TGA 2.0 spec");

	// W3dSphereStruct & W3dRingStruct version/attributes must remain 32-bit uint32_t on LP64.
	static_assert(sizeof(W3dSphereStruct::Version) == 4, "W3dSphereStruct::Version must be 4 bytes");
	static_assert(sizeof(W3dSphereStruct::Attributes) == 4, "W3dSphereStruct::Attributes must be 4 bytes");
	static_assert(sizeof(W3dRingStruct::Version) == 4, "W3dRingStruct::Version must be 4 bytes");
	static_assert(sizeof(W3dRingStruct::Attributes) == 4, "W3dRingStruct::Attributes must be 4 bytes");

	FVFInfoClass fvf(D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1);
	EXPECT_EQ(fvf.Get_FVF_Size(), 24u);
}

TEST(PortAuditRegression, UnicodeStringNextTokenAndFormat)
{
	UnicodeString input(L"Alpha=Beta=Gamma");
	UnicodeString token;

	EXPECT_TRUE(input.nextToken(&token, L"="));
	EXPECT_EQ(token, UnicodeString(L"Alpha"));

	EXPECT_TRUE(input.nextToken(&token, L"="));
	EXPECT_EQ(token, UnicodeString(L"Beta"));

	EXPECT_TRUE(input.nextToken(&token, L"="));
	EXPECT_EQ(token, UnicodeString(L"Gamma"));

	EXPECT_FALSE(input.nextToken(&token, L"="));

	UnicodeString formatted;
	formatted.format(L"%s:%d", L"Score", 42);
	EXPECT_EQ(formatted, UnicodeString(L"Score:42"));
}

TEST(PortAuditRegression, PosixUdpSocketNonBlockingAndLanPacketBudget)
{
	UDP sock;
	EXPECT_EQ(sock.Bind(static_cast<UnsignedInt>(INADDR_LOOPBACK), static_cast<UnsignedShort>(0)), UDP::OK);

	UnsignedInt boundIP = 0;
	UnsignedShort boundPort = 0;
	EXPECT_EQ(sock.getLocalAddr(boundIP, boundPort), UDP::OK);
	EXPECT_EQ(boundIP, static_cast<UnsignedInt>(INADDR_LOOPBACK));
	EXPECT_NE(boundPort, 0u);

	// Verify ioctlsocket(FIONBIO) works on a real socket descriptor.
	unsigned long nonBlock = 1;
	EXPECT_EQ(ioctlsocket(sock.getFD(), FIONBIO, &nonBlock), 0);

	// Verify LANMessage fits within Transport::queueSend's buffer budget.
	static_assert(sizeof(LANMessage) <= MAX_LANAPI_PACKET_SIZE, "LANMessage must fit in MAX_LANAPI_PACKET_SIZE");
	static_assert(MAX_LANAPI_PACKET_SIZE <= sizeof(TransportMessage::data), "LAN packet must fit in TransportMessage::data");

	Transport transport;
	ASSERT_TRUE(transport.init(static_cast<UnsignedInt>(INADDR_LOOPBACK), static_cast<UnsignedShort>(0)));
	LANMessage msg;
	std::memset(&msg, 0, sizeof(msg));
	msg.messageType = LANMessage::MSG_REQUEST_LOCATIONS;
	EXPECT_TRUE(transport.queueSend(static_cast<UnsignedInt>(INADDR_LOOPBACK), boundPort,
		reinterpret_cast<const UnsignedByte *>(&msg), static_cast<Int>(sizeof(LANMessage))));
}

TEST(PortAuditRegression, UserPreferencesHandlesMalformedLinesAndNestedWrite)
{
	ASSERT_NE(TheGlobalData, nullptr);

	const std::string subDirName = "PortAuditPrefs_" + std::to_string(std::random_device()());
	const AsciiString relPrefPath((subDirName + "\\Prefs.ini").c_str());

	std::string baseDir = TheGlobalData->getPath_UserData().str();
	const std::filesystem::path createdSubDir = baseDir.empty()
		? std::filesystem::path(subDirName)
		: (std::filesystem::path(baseDir) / subDirName);
	struct CleanupDir {
		std::filesystem::path dir;
		~CleanupDir() {
			std::error_code ec;
			std::filesystem::remove_all(dir, ec);
		}
	} guard{createdSubDir};

	// Write via real UserPreferences::write() into a nested Windows-style relative path.
	UserPreferences writer;
	writer.load(relPrefPath);
	writer.setAsciiString(AsciiString("SavedKey"), AsciiString("SavedVal"));
	ASSERT_TRUE(writer.write());

	// Append malformed lines (no '=', empty key, empty value) and reload via real UserPreferences::load().
	const std::filesystem::path prefPath = createdSubDir / "Prefs.ini";
	ASSERT_TRUE(std::filesystem::exists(prefPath));
	{
		std::ofstream out(prefPath, std::ios::app);
		out << "LineWithoutEquals\n";
		out << "EmptyValue =\n";
		out << "=EmptyKey\n";
		out << "ValidKey = ValidValue\n";
	}

	UserPreferences reader;
	ASSERT_TRUE(reader.load(relPrefPath));
	EXPECT_EQ(reader.getAsciiString(AsciiString("SavedKey"), AsciiString("")), AsciiString("SavedVal"));
	EXPECT_EQ(reader.getAsciiString(AsciiString("ValidKey"), AsciiString("")), AsciiString("ValidValue"));
	EXPECT_EQ(reader.getAsciiString(AsciiString("LineWithoutEquals"), AsciiString("missing")), AsciiString("missing"));
}

TEST(PortAuditRegression, RegistryStoreAndUserDataDirPaths)
{
	ASSERT_NE(TheGlobalData, nullptr);
	// Both Generals and Zero Hour must initialize a non-empty user data dir before INI parsing
	// so early crash logs never write into the app bundle or working directory.
	EXPECT_FALSE(TheGlobalData->getPath_UserData().isEmpty());

	RegistryStore* primary = RegistryStore::get();
	RegistryStore* generals = RegistryStore::getGenerals();
	ASSERT_NE(primary, nullptr);
	ASSERT_NE(generals, nullptr);
#if defined(RTS_ZEROHOUR)
	EXPECT_NE(primary, generals);
#else
	EXPECT_EQ(primary, generals);
#endif

	const std::filesystem::path prevCwd = std::filesystem::current_path();
	EXPECT_TRUE(rts::WorkingDirectory::setStartupWorkingDirectory());
	std::filesystem::current_path(prevCwd);
}
