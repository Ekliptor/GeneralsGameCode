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
#include <Utility/osdep.h>
#include <Utility/socket_compat.h>

#include "Common/CriticalSection.h"
#include "Common/FrameRateLimit.h"
#include "Common/GlobalData.h"
#include "Common/RegistryStore.h"
#include "Common/UnicodeString.h"
#include "Common/UserPreferences.h"
#include "Common/WorkingDirectory.h"
#include "GameNetwork/LANAPI.h"
#include "GameNetwork/NetworkDefs.h"
#include "GameNetwork/Transport.h"
#include "GameNetwork/udp.h"
#include "StdDevice/Common/StdLocalFileSystem.h"
#include "WW3D2/dx8fvf.h"
#include "WW3D2/ringobj.h"
#include "WW3D2/shader.h"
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

	// Win32 POINT/RECT must stay 32-bit fields on LP64 so binary/UI layouts match Win32.
	static_assert(sizeof(POINT) == 8, "POINT must be 8 bytes (two 32-bit coordinates)");
	static_assert(sizeof(RECT) == 16, "RECT must be 16 bytes (four 32-bit coordinates)");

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

	// Win32 vs POSIX wide printf format specifiers (%S, %hs, %ls, %c, %C, %hc, %%).
	formatted.format(L"[%s|%S|%hs|%ls|%c|%C|%hc|100%%|%04x]",
		L"Wide", "Narrow", "Half", L"LongW", L'W', 'N', 'h', 0x2au);
	EXPECT_EQ(formatted, UnicodeString(L"[Wide|Narrow|Half|LongW|W|N|h|100%|002a]"));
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

	// Verify LANMessageWire fits within Transport::queueSend's buffer budget
	// and uses 16-bit UTF-16LE wide char arrays for cross-platform LAN parity.
	static_assert(sizeof(LANMessageWire) <= MAX_LANAPI_PACKET_SIZE, "LANMessageWire must fit in MAX_LANAPI_PACKET_SIZE");
	static_assert(MAX_LANAPI_PACKET_SIZE <= sizeof(TransportMessage::data), "LAN packet must fit in TransportMessage::data");
	static_assert(sizeof(LANMessageWire::name) == (g_lanPlayerNameLength + 1) * 2, "LANMessageWire::name must be UTF-16");

	// Verify encode/decode round-trip with Unicode characters across LANMessageWire.
	LANMessage srcChat{};
	srcChat.messageType = LANMessage::MSG_CHAT;
	std::wcsncpy(srcChat.name, L"G\u00e9n\u00e9ral", ARRAY_SIZE(srcChat.name) - 1);
	std::strncpy(srcChat.userName, "u", sizeof(srcChat.userName) - 1);
	std::strncpy(srcChat.hostName, "h", sizeof(srcChat.hostName) - 1);
	std::wcsncpy(srcChat.Chat.gameName, L"Room\u26051", ARRAY_SIZE(srcChat.Chat.gameName) - 1);
	srcChat.Chat.chatType = LANAPIInterface::LANCHAT_EMOTE;
	std::wcsncpy(srcChat.Chat.message, L"Hello \u2605 world!", ARRAY_SIZE(srcChat.Chat.message) - 1);

	LANMessageWire wire{};
	encodeLANMessageToWire(srcChat, wire);

	LANMessage dstChat{};
	decodeLANMessageFromWire(wire, dstChat);
	EXPECT_EQ(dstChat.messageType, LANMessage::MSG_CHAT);
	EXPECT_EQ(UnicodeString(dstChat.name), UnicodeString(L"G\u00e9n\u00e9ral"));
	EXPECT_EQ(UnicodeString(dstChat.Chat.gameName), UnicodeString(L"Room\u26051"));
	EXPECT_EQ(dstChat.Chat.chatType, LANAPIInterface::LANCHAT_EMOTE);
	EXPECT_EQ(UnicodeString(dstChat.Chat.message), UnicodeString(L"Hello \u2605 world!"));

	Transport transport;
	ASSERT_TRUE(transport.init(static_cast<UnsignedInt>(INADDR_LOOPBACK), static_cast<UnsignedShort>(0)));
	EXPECT_TRUE(transport.queueSend(static_cast<UnsignedInt>(INADDR_LOOPBACK), boundPort,
		reinterpret_cast<const UnsignedByte *>(&wire), static_cast<Int>(sizeof(LANMessageWire))));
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

TEST(PortAuditRegression, StdLocalFileSystemGetFileInfoDeterministicTimestamps)
{
	const std::filesystem::path tempFile = std::filesystem::temp_directory_path() /
		("PortAuditFileInfo_" + std::to_string(std::random_device()()) + ".bin");
	struct CleanupFile {
		std::filesystem::path file;
		~CleanupFile() {
			std::error_code ec;
			std::filesystem::remove(file, ec);
		}
	} guard{tempFile};

	{
		std::ofstream out(tempFile, std::ios::binary);
		out << "0123456789abcdef";
	}

	StdLocalFileSystem fs;
	FileInfo info1{};
	FileInfo info2{};
	ASSERT_TRUE(fs.getFileInfo(AsciiString(tempFile.string().c_str()), &info1));
	ASSERT_TRUE(fs.getFileInfo(AsciiString(tempFile.string().c_str()), &info2));

	EXPECT_EQ(info1.sizeHigh, 0);
	EXPECT_EQ(info1.sizeLow, 16);
	EXPECT_EQ(info1.timestampHigh, info2.timestampHigh);
	EXPECT_EQ(info1.timestampLow, info2.timestampLow);
	EXPECT_NE(info1.timestampHigh | info1.timestampLow, 0);
}

TEST(PortAuditRegression, FrameRateLimitResetDoesNotStall)
{
	FrameRateLimit limiter;
	limiter.reset();
	const Real elapsed = limiter.wait(1000);
	EXPECT_GE(elapsed, 0.0f);
	EXPECT_LT(elapsed, 500.0f);
}

TEST(PortAuditRegression, ShaderClassMethodsActiveOnBgfx)
{
	// Verify ShaderClass backface culling inversion, sort-level guessing,
	// SS category, and fog helpers work (not stubbed out on BGFX).
	ShaderClass::Invert_Backface_Culling(false);
	EXPECT_FALSE(ShaderClass::Is_Backface_Culling_Inverted());
	ShaderClass::Invert_Backface_Culling(true);
	EXPECT_TRUE(ShaderClass::Is_Backface_Culling_Inverted());
	ShaderClass::Invert_Backface_Culling(false);
	EXPECT_FALSE(ShaderClass::Is_Backface_Culling_Inverted());

	ShaderClass opaque = ShaderClass::_PresetOpaqueShader;
	EXPECT_EQ(opaque.Get_SS_Category(), ShaderClass::SSCAT_OPAQUE);
	EXPECT_EQ(opaque.Guess_Sort_Level(), SORT_LEVEL_NONE);

	ShaderClass alpha = ShaderClass::_PresetAlphaShader;
	EXPECT_EQ(alpha.Get_SS_Category(), ShaderClass::SSCAT_OTHER);
	EXPECT_GT(alpha.Guess_Sort_Level(), SORT_LEVEL_NONE);

	ShaderClass atest = ShaderClass::_PresetATestSpriteShader;
	EXPECT_EQ(atest.Get_SS_Category(), ShaderClass::SSCAT_ALPHA_TEST);

	ShaderClass additive = ShaderClass::_PresetAdditiveShader;
	EXPECT_EQ(additive.Get_SS_Category(), ShaderClass::SSCAT_ADDITIVE);

	opaque.Enable_Fog("PortAuditRegression");
	EXPECT_EQ(opaque.Get_Fog_Func(), ShaderClass::FOG_ENABLE);
	additive.Enable_Fog("PortAuditRegression");
	EXPECT_EQ(additive.Get_Fog_Func(), ShaderClass::FOG_SCALE_FRAGMENT);
}

TEST(PortAuditRegression, CriticalSectionDestructorClearsGlobalPointers)
{
	struct RestoreGlobals
	{
		CriticalSection* ascii = TheAsciiStringCriticalSection;
		CriticalSection* unicode = TheUnicodeStringCriticalSection;
		CriticalSection* dma = TheDmaCriticalSection;
		CriticalSection* pool = TheMemoryPoolCriticalSection;

		~RestoreGlobals()
		{
			TheAsciiStringCriticalSection = ascii;
			TheUnicodeStringCriticalSection = unicode;
			TheDmaCriticalSection = dma;
			TheMemoryPoolCriticalSection = pool;
		}
	} restore;

	{
		CriticalSection csAscii;
		CriticalSection csUnicode;
		CriticalSection csDma;
		CriticalSection csPool;

		TheAsciiStringCriticalSection = &csAscii;
		TheUnicodeStringCriticalSection = &csUnicode;
		TheDmaCriticalSection = &csDma;
		TheMemoryPoolCriticalSection = &csPool;

		// Allocate/free while pointing at temporary critical sections.
		int* p = new int(42);
		EXPECT_EQ(*p, 42);
		delete p;
	}

	EXPECT_EQ(TheAsciiStringCriticalSection, nullptr);
	EXPECT_EQ(TheUnicodeStringCriticalSection, nullptr);
	EXPECT_EQ(TheDmaCriticalSection, nullptr);
	EXPECT_EQ(TheMemoryPoolCriticalSection, nullptr);

	// Subsequent global new/delete must succeed cleanly instead of locking a destroyed mutex.
	int* q = new int(99);
	EXPECT_EQ(*q, 99);
	delete q;
}
