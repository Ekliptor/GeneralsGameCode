# Core GameEngine code needs a game to compile, so g_googletest and z_googletest compile these sources.
set(COREI_GOOGLETEST_SRC
    GoogleTestMain.cpp
    PortAuditRegressionTest.cpp
    GameEngine/Common/AsciiStringTest.cpp
    GameEngine/Common/FileSystemTest.cpp
    GameEngine/Common/FileSystemTestFixture.h
    GameEngine/Common/INITest.cpp
    GameEngine/GameClient/DisplayStringDummyTest.cpp
    GameEngine/GameLogic/PathfindTieBreakingTest.cpp
    GameEngineDevice/StdDevice/Common/StdLocalFileSystemTest.cpp
    Libraries/Compression/CompressionManagerTest.cpp
    Libraries/WWVegas/WW3D2/TextureAtlasTest.cpp
    Libraries/WWVegas/WW3D2/hlod_test.cpp
    Libraries/WWVegas/WW3D2/soundrobj_test.cpp
    Libraries/WWVegas/WWMath/WWMathCalls.h
    Libraries/WWVegas/WWMath/WWMathDumps.h
    Libraries/WWVegas/WWMath/WWMathKeys.h
    Libraries/WWVegas/WWMath/WWMathTest.cpp
    Libraries/WWVegas/WWMath/WWMathTestCase.h
)

add_library(corei_googletest INTERFACE)

target_sources(corei_googletest INTERFACE ${COREI_GOOGLETEST_SRC})

target_link_libraries(corei_googletest INTERFACE
    depsi_googletest
    GTest::gtest
)
if(WIN32)
    target_link_libraries(corei_googletest INTERFACE
        comctl32
        imm32
        vfw32
        winmm
    )
endif()
if(RTS_RENDERER_LOWER STREQUAL "bgfx")
    target_link_libraries(corei_googletest INTERFACE corei_bgfx)
endif()
if(RTS_PLATFORM_LOWER STREQUAL "sdl")
    target_link_libraries(corei_googletest INTERFACE SDL3::SDL3)
endif()
