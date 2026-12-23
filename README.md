# HyperClicker

Hold a key or mouse button and HyperClicker repeats it for you, as fast as you set it to. It's a small native Windows app: one `.exe`, nothing to install.

**[Download HyperClickerGUI.exe](https://github.com/DaitenGarza/HyperClickerCPP/releases/latest/download/HyperClickerGUI.exe)** for Windows 10 and 11 (64-bit), or see [all releases](https://github.com/DaitenGarza/HyperClickerCPP/releases).

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/window-dark.png">
  <img src="docs/images/window-light.png" width="440" alt="The HyperClicker window, turned on. It shows 20 presses per second, a diagram of the press timing, sliders for key down and key up, and three keys to repeat: Space, Left click and E.">
</picture>

## Using it

1. Run `HyperClickerGUI.exe`. Space is already on the list, so you can try it straight away.
2. Press **F6** to turn it on. This works from any window, including a game.
3. Hold **Space**. It repeats until you let go.
4. Choose **Add** for more keys or mouse buttons. You can hold several at once, and each repeats on its own.

The app isn't code-signed, so Windows may warn you the first time. Choose **More info**, then **Run anyway**, or [build it yourself](BUILD.md).

## Setting the speed

| Setting      | What it does                                  | Range    |
|--------------|-----------------------------------------------|----------|
| **Key down** | How long each press is held                   | 1–500 ms |
| **Key up**   | How long to wait before the next press        | 1–500 ms |

The two add up to one full press, so 5 ms down and 5 ms up gives 100 presses per second. Each one varies by up to 5%.

If a game misses presses, raise **Key down** first. Many games check the keyboard once per frame, which at 60 fps is every 17 ms, and a shorter press can fall between two checks.

## Will it work in my game?

It has been tested with Geometry Dash, Roblox, Firefox and Notepad. HyperClicker sends [hardware scan codes](docs/scan-codes.md), which many games accept when they ignore other kinds of simulated input.

- **Check the rules first.** Some games treat macros as cheating. Windows marks this input as simulated and HyperClicker doesn't hide that, so anti-cheat software can see it.
- **If nothing happens in one particular app,** it may be running as administrator. Run HyperClicker as administrator too.

## Settings file

Your settings are saved in `hyperclicker.cfg`, next to the `.exe`. Delete it to start over.

## Console version

`HyperClickerCPP.exe` does the same job from a command prompt and shares the same settings file. It's also the better choice with a screen reader, which can't read the main window yet.

| Command                | What it does                                      |
|------------------------|---------------------------------------------------|
| `on`, `off`            | Turn repeating on or off                          |
| `add`                  | Add the next key you press                        |
| `addmouse <l\|r\|m>`   | Add the left, right or middle mouse button        |
| `list`                 | List the keys being repeated, with their ids      |
| `remove <id>`          | Remove one, such as `remove kb:32`                |
| `press <1-500>`        | Set key down, in ms                               |
| `release <1-500>`      | Set key up, in ms                                 |
| `cps <1-1000>`         | Set both from a rate per second                   |
| `toggle`               | Change the on/off key to the next key you press   |
| `status`               | Show the current settings                         |
| `save`                 | Save now (also happens on exit)                   |
| `quit`                 | Save and exit                                     |

## Building

You need Visual Studio 2022 with C++ and CMake:

```bat
cmake -S . -B build -A x64
cmake --build build --config Release
```

[BUILD.md](BUILD.md) has the details, along with a map of the source.

## License

[MIT](LICENSE)
