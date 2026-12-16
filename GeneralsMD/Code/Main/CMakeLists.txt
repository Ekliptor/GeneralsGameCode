if(WIN32)
    add_executable(z_generals WIN32)
elseif(APPLE)
    add_executable(z_generals MACOSX_BUNDLE)
    include(${CMAKE_SOURCE_DIR}/cmake/macos/bundle.cmake)
    rts_configure_macos_bundle(z_generals "Generals Zero Hour" "com.community.generalszh")
else()
    add_executable(z_generals)
endif()

# RTS.RC is compiled only with MSVC, see below. Other compilers get the generated FileInfo.rc on its own.
if(MSVC)
    set(rts_rc_file RC_FILE RTS.RC)
endif()

# Use a binary name that doesn't conflict with original game.
set_target_file_info(z_generals
    OUTPUT_NAME generalszh
    OUTPUT_SUFFIX
    DESCRIPTION "Game App"
    ${rts_rc_file}
    VERSION_HEADERS
)

target_link_libraries(z_generals PRIVATE
    z_gameenginedevice
    zi_always
)

# Platform-conditional link libraries (Phase 5d).
if(RTS_RENDERER_LOWER STREQUAL "dx8")
    target_link_libraries(z_generals PRIVATE d3d8 d3dx8)
endif()
if(RTS_PLATFORM_LOWER STREQUAL "win32")
    target_link_libraries(z_generals PRIVATE dinput8 dxguid)
endif()
if(WIN32)
    target_link_libraries(z_generals PRIVATE comctl32 imm32 vfw32 winmm)
endif()
if(RTS_RENDERER_LOWER STREQUAL "bgfx")
    target_link_libraries(z_generals PRIVATE corei_bgfx)
endif()
if(MSVC)
    target_link_options(z_generals PRIVATE "/NODEFAULTLIB:libci.lib")
endif()

target_include_directories(z_generals PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

if(RTS_PLATFORM_LOWER STREQUAL "sdl")
    target_sources(z_generals PRIVATE
        AppMain.cpp
    )
    target_link_libraries(z_generals PRIVATE SDL3::SDL3)
else()
    target_sources(z_generals PRIVATE
        WinMain.cpp
        WinMain.h
    )
endif()

# RTS.RC is optional for MinGW builds
# Icon: LoadIcon() handles missing resource gracefully (uses default system icon)
# Manifest: DPI awareness metadata (nice to have but not essential)
if(MSVC)
    # VS2005 and later adds default manifest, we need to turn it off to prevent conflict with custom manifest
    if(NOT IS_VS6_BUILD)
        target_link_options(z_generals PRIVATE
            "/MANIFEST:NO"
        )
    endif()

    target_sources(z_generals PRIVATE
        RTS.RC
    )
endif()

# Strip debug symbols to separate file for MinGW Release builds
# This creates generalszh${RTS_BUILD_OUTPUT_SUFFIX}.exe.debug (similar to MSVC .pdb files)
if(MINGW AND COMMAND add_debug_strip_target)
    add_debug_strip_target(z_generals)
endif()
