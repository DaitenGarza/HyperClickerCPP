# Build instructions

## Prerequisites

* **Windows 10 / 11** (x64)
* **Visual Studio 2022 Build Tools** (or full IDE) with the
  *"Desktop development with C++"* workload — provides MSVC, the Windows SDK,
  and MSBuild.
* **CMake ≥ 3.15** — install from <https://cmake.org/> or `scoop install cmake`.

## Configure & build

From a Git Bash / PowerShell / cmd prompt at the repository root:

```bat
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

The output binary is:

```
build\bin\HyperClickerCPP.exe
```

It is statically linked against the MSVC CRT (`/MT`), so it runs on any
Windows 10/11 machine with no redistributable installs.

## Run

```bat
build\bin\HyperClickerCPP.exe
```

For input simulation in elevated apps (some games, anything launched as
admin), launch the console *as Administrator*:

```bat
runas /user:Administrator build\bin\HyperClickerCPP.exe
```

## Test the SPACE rapid-fire

1. Run `HyperClickerCPP.exe`.
2. Open Notepad and click into the document so it has focus.
3. Press **F6** — the console window prints `[ACTIVATED]`.
4. Hold **SPACE**. Notepad fills with spaces at ~99 / second.
5. Release SPACE — firing stops immediately.
6. Press **F6** again to deactivate, then type `quit` in the console to exit.

## Clean build

```bat
rmdir /s /q build
```
