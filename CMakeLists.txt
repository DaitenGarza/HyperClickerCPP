cmake_minimum_required(VERSION 3.15)
project(HyperClicker
    VERSION 1.1.0
    DESCRIPTION "Repeats a key or mouse button for as long as you hold it"
    LANGUAGES CXX RC
)

if(NOT WIN32)
    message(FATAL_ERROR "HyperClicker only builds for Windows.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Static runtime, so the .exe runs on its own with nothing to install.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

configure_file(src/version.h.in version.h @ONLY)

add_executable(HyperClickerGUI WIN32
    src/Canvas.cpp
    src/ConfigManager.cpp
    src/HookManager.cpp
    src/InputSimulator.cpp
    src/KeyMap.cpp
    src/MacroEngine.cpp
    src/Theme.cpp
    src/gui_main.cpp
    src/app.rc
)
target_include_directories(HyperClickerGUI PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
target_link_libraries(HyperClickerGUI PRIVATE advapi32 dwmapi gdi32 gdiplus user32 winmm)
target_compile_definitions(HyperClickerGUI PRIVATE
    UNICODE _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    WINVER=0x0A00 _WIN32_WINNT=0x0A00
)

if(MSVC)
    target_compile_options(HyperClickerGUI PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:/W4 /permissive- /utf-8 /Zc:__cplusplus>
        $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:/GL>
    )
    target_link_options(HyperClickerGUI PRIVATE
        /MANIFEST:NO   # app.rc has ours
        $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
    )
else()
    target_compile_options(HyperClickerGUI PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
    target_link_options(HyperClickerGUI PRIVATE -static -municode $<$<CONFIG:Release>:-s>)
endif()

set_target_properties(HyperClickerGUI PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY         "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_RELEASE "${CMAKE_BINARY_DIR}/bin"
    RUNTIME_OUTPUT_DIRECTORY_DEBUG   "${CMAKE_BINARY_DIR}/bin"
)
