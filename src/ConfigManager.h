// ConfigManager.h
//
// Loads / saves the engine's settings (timing, toggle key, binds) from a
// flat key=value file next to the executable. No external dependencies.

#pragma once

#include <filesystem>

class MacroEngine;

class ConfigManager {
public:
    // hyperclicker.cfg in the same folder as the executable.
    static std::filesystem::path defaultPath();

    // Persist current engine state. Returns false on I/O failure.
    static bool save(const std::filesystem::path& path, const MacroEngine& engine);

    // Apply a config file to the engine. Missing or unrecognized lines
    // are skipped.
    // Returns false only if the file couldn't be opened.
    static bool load(const std::filesystem::path& path, MacroEngine& engine);
};
