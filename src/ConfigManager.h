// ConfigManager.h
//
// Loads / saves the engine's settings (CPS, toggle key, binds) from a
// flat key=value file next to the executable. No external dependencies.

#pragma once

#include <string>

class MacroEngine;

class ConfigManager {
public:
    // The recommended file path: "<exe-folder>\hyperclicker.cfg".
    static std::string defaultPath();

    // Persist current engine state. Returns false on I/O failure.
    static bool save(const std::string& path, const MacroEngine& engine);

    // Apply a config file to the engine. Missing or unrecognized lines
    // are silently ignored — invalid configs never crash the app.
    // Returns false only if the file couldn't be opened.
    static bool load(const std::string& path, MacroEngine& engine);
};
