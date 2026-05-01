cmake_minimum_required(VERSION 3.15)
project(HyperClickerCPP
    VERSION 1.0.0
    DESCRIPTION "Low-level Windows rapid-fire input simulator"
    LANGUAGES CXX
)

# ─── Language settings ───────────────────────────────────────────
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to Release if no build type was given
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# ─── Windows-only project ────────────────────────────────────────
if(NOT WIN32)
    message(FATAL_ERROR "HyperClickerCPP only supports Windows.")
endif()

# Static CRT → single-file .exe with no MSVC redistributable dependency
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# ─── Sources ─────────────────────────────────────────────────────
# ─── Shared core (used by both console and GUI builds) ──────────
set(HC_CORE_SOURCES
    src/KeyMap.cpp
    src/InputSimulator.cpp
    src/HookManager.cpp
    src/MacroEngine.cpp
    src/ConfigManager.cpp
)

# ─── Console build ──────────────────────────────────────────────
add_executable(HyperClickerCPP
    src/main.cpp
    ${HC_CORE_SOURCES}
)

# ─── GUI build (WIN32 subsystem → no console window pops up) ────
add_executable(HyperClickerGUI WIN32
    src/gui_main.cpp
    ${HC_CORE_SOURCES}
)

# ─── Common settings for both targets ───────────────────────────
foreach(_tgt HyperClickerCPP HyperClickerGUI)
    target_include_directories(${_tgt} PRIVATE src)

    if(MSVC)
        target_compile_options(${_tgt} PRIVATE
            /W4 /permissive- /Zc:__cplusplus /Zc:preprocessor
            $<$<CONFIG:Release>:/O2 /Oi /GL>
        )
        target_link_options(${_tgt} PRIVATE
            $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
        )
        target_compile_definitions(${_tgt} PRIVATE
            UNICODE _UNICODE
            WIN32_LEAN_AND_MEAN
            NOMINMAX
            _CRT_SECURE_NO_WARNINGS
        )
    endif()

    target_link_libraries(${_tgt} PRIVATE
        user32      # SetWindowsHookEx, SendInput, MapVirtualKey, etc.
        winmm       # timeBeginPeriod / timeEndPeriod
        gdi32       # custom drawing (GUI build, harmless for console)
        comctl32    # common controls (GUI)
        dwmapi      # dark titlebar (GUI)
    )
endforeach()

# ─── Output ──────────────────────────────────────────────────────
set_target_properties(HyperClickerCPP HyperClickerGUI PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG   "${CMAKE_BINARY_DIR}/bin"
)

message(STATUS "HyperClickerCPP ${PROJECT_VERSION}")
message(STATUS "  Build type:    ${CMAKE_BUILD_TYPE}")
message(STATUS "  C++ standard:  ${CMAKE_CXX_STANDARD}")
message(STATUS "  Static CRT:    yes")
