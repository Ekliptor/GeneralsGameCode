set(UTILITY_SRC
    Allocator/SystemAllocator.h
    Utility/algorithm_adapter.h
    Utility/aligned_pod.h
    Utility/array_adapter.h
    Utility/atomic_adapter.h
    Utility/atomic_x86interlocked.inl
    Utility/bit_adapter.h
    Utility/cmath_adapter.h
    Utility/compat.h
    Utility/endian_compat.h
    Utility/erase_adapter.h
    Utility/fstream_adapter.h
    Utility/hash_map_adapter.h
    Utility/interlocked_adapter.h
    Utility/interlocked_x86asm.inl
    Utility/intrin_compat.h
    Utility/iostream_adapter.h
    Utility/lazy_static.h
    Utility/mem_compat.h
    Utility/numeric_adapter.h
    Utility/premultiply_alpha.h
    Utility/premultiply_alpha.inl
    Utility/premultiply_alpha_sse2.inl
    Utility/premultiply_alpha_x86asm.inl
    Utility/sstream_adapter.h
    Utility/stdio_adapter.h
    Utility/STLUtils.h
    Utility/string_adapter.h
    Utility/string_compat.h
    Utility/stringex.h
    Utility/stringex_memcchr.inl
    Utility/stringex_memcchr_sse2.inl
    Utility/stringex_memcchr_x86asm.inl
    Utility/tchar_compat.h
    Utility/thread_compat.h
    Utility/time_compat.h
    Utility/utility_adapter.h
    Utility/wchar_compat.h
)

add_library(deps_utility INTERFACE)
target_include_directories(deps_utility INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
target_sources(deps_utility PRIVATE ${UTILITY_SRC})

# Phase 5d: On non-Windows, also expose Utility/ directly so `#include "osdep.h"`
# resolves cleanly without VC6 STLport.
if(NOT WIN32)
    target_include_directories(deps_utility INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Utility)
    include(CheckSymbolExists)
    check_symbol_exists(strlcpy "string.h" HAVE_STRLCPY)
    check_symbol_exists(strlcat "string.h" HAVE_STRLCAT)
    check_symbol_exists(wcslcpy "wchar.h" HAVE_WCSLCPY)
    check_symbol_exists(wcslcat "wchar.h" HAVE_WCSLCAT)
    if(HAVE_STRLCPY)
        target_compile_definitions(deps_utility INTERFACE HAVE_STRLCPY=1)
    endif()
    if(HAVE_STRLCAT)
        target_compile_definitions(deps_utility INTERFACE HAVE_STRLCAT=1)
    endif()
    if(HAVE_WCSLCPY)
        target_compile_definitions(deps_utility INTERFACE HAVE_WCSLCPY=1)
    endif()
    if(HAVE_WCSLCAT)
        target_compile_definitions(deps_utility INTERFACE HAVE_WCSLCAT=1)
    endif()
    find_package(Threads REQUIRED)
    target_link_libraries(deps_utility INTERFACE Threads::Threads ${CMAKE_DL_LIBS})
endif()

target_link_libraries(deps_utility INTERFACE
    depsi_always # Gives force included headers. Link early.
)

# Compatibility aliases for cross-platform BGFX targets & standalone tests.
add_library(core_utility INTERFACE)
target_link_libraries(core_utility INTERFACE deps_utility)

add_library(core_utility_no_pch INTERFACE)
target_include_directories(core_utility_no_pch INTERFACE ${CMAKE_CURRENT_SOURCE_DIR})
if(NOT WIN32)
    target_include_directories(core_utility_no_pch INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/Utility)
endif()
