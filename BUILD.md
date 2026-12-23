# Building HyperClicker

## With Visual Studio

You need:

- Windows 10 or 11, 64-bit
- [Visual Studio 2022](https://visualstudio.microsoft.com/downloads/) or its Build Tools, with the **Desktop development with C++** workload
- [CMake](https://cmake.org/download/) 3.15 or newer (the workload above includes it)

From the repository root:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

This gives you two programs in `build\bin`:

| File                  | What it is          |
|-----------------------|---------------------|
| `HyperClickerGUI.exe` | The main window     |
| `HyperClickerCPP.exe` | The console version |

Both link the C++ runtime statically, so you can copy them to another PC and run them as they are.

## With MinGW-w64

GCC 13 also works, including as a cross-compiler from Linux. It has to be the `posix` threads variant. Point CMake at it as usual; the project adds the flags it needs.

## Source map

| Path                          | What it does                                                    |
|-------------------------------|-----------------------------------------------------------------|
| `src/MacroEngine.*`           | Tracks held keys and runs one repeating thread for each         |
| `src/HookManager.*`           | Receives keyboard and mouse input from Windows on its own thread |
| `src/InputSimulator.*`        | Sends the repeated presses                                      |
| `src/KeyMap.*`                | Key codes, scan codes and key names                             |
| `src/ConfigManager.*`         | Reads and writes `hyperclicker.cfg`                             |
| `src/gui_main.cpp`            | The window: layout, drawing, mouse and keyboard                 |
| `src/Theme.*`, `src/Canvas.*` | Colours, and drawing helpers                                    |
| `src/main.cpp`                | The console version                                             |
| `src/app.rc`                  | Icon, version details and manifest for both programs            |
| `tools/screenshot.ps1`        | Checks that the window starts, and takes the README pictures    |

If you change `MacroEngine`, never wait on a repeating thread from a hook callback. That thread may be inside `SendInput`, which waits for the hook callback to return, so input across Windows stalls until the hook times out.
