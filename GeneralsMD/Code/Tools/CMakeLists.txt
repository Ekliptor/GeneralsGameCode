# Build tools (Windows-only — MFC/DirectX dependencies).

# Build useful tool binaries (32-bit Windows DX8 only — MFC/DirectX dependencies).
if(RTS_BUILD_ZEROHOUR_TOOLS AND WIN32 AND NOT RTS_RENDERER_LOWER STREQUAL "bgfx" AND CMAKE_SIZEOF_VOID_P EQUAL 4)
    add_subdirectory(GUIEdit)
    add_subdirectory(ImagePacker)
    add_subdirectory(MapCacheBuilder)
    add_subdirectory(W3DView)
    add_subdirectory(wdump)
    add_subdirectory(WorldBuilder)
endif()

# Build less useful tool/test binaries.
if(RTS_BUILD_ZEROHOUR_EXTRAS)
    add_subdirectory(Autorun)
    add_subdirectory(Launcher)
    add_subdirectory(PATCHGET)
endif()
