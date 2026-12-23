cmake_minimum_required(VERSION 3.15)
project(HyperClickerCPP
    VERSION 1.1.0
    DESCRIPTION "Repeats a key or mouse button for as long as you hold it"
    LANGUAGES CXX RC
)

if(NOT WIN32)
    message(FATAL_ERROR "HyperClickerCPP only builds for Windows.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Static runtime, so each .exe runs on its own with nothing to install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

# Shared by both front ends.
add_library(hyperclicker_core STATIC
    src/ConfigManager.cpp
    src/HookManager.cpp
    src/InputSimulator.cpp
    src/KeyMap.cpp
    src/MacroEngine.cpp
)
target_include_directories(hyperclicker_core PUBLIC src)
target_link_libraries(hyperclicker_core PUBLIC user32 winmm)
target_compile_definitions(hyperclicker_core PUBLIC
    UNICODE _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    WINVER=0x0A00 _WIN32_WINNT=0x0A00
)
if(MSVC)
    target_compile_options(hyperclicker_core PUBLIC
        /W4 /permissive- /utf-8 /Zc:__cplusplus
        $<$<CONFIG:Release>:/GL>
    )
    target_link_options(hyperclicker_core PUBLIC
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
else()
    target_compile_options(hyperclicker_core PUBLIC -Wall -Wextra)
    target_link_options(hyperclicker_core PUBLIC -static $<$<CONFIG:Release>:-s>)
endif()

# Icon, version details and manifest.
configure_file(src/version.h.in version.h @ONLY)

add_executable(HyperClickerCPP
    src/main.cpp
    src/app.rc
)

add_executable(HyperClickerGUI WIN32
    src/Canvas.cpp
    src/Theme.cpp
    src/gui_main.cpp
    src/app.rc
)
target_link_libraries(HyperClickerGUI PRIVATE advapi32 dwmapi gdi32 gdiplus)
if(MINGW)
    target_link_options(HyperClickerGUI PRIVATE -municode)
endif()

foreach(target HyperClickerCPP HyperClickerGUI)
    target_link_libraries(${target} PRIVATE hyperclicker_core)
    target_include_directories(${target} PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    if(MSVC)
        target_link_options(${target} PRIVATE /MANIFEST:NO)   # app.rc has ours
    endif()
endforeach()

set_target_properties(HyperClickerCPP HyperClickerGUI PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY         "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG   "${CMAKE_BINARY_DIR}/bin"
)
