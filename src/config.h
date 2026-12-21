#pragma once

#include "common.h"

#include <filesystem>
#include <string>
#include <vector>

namespace config {

std::filesystem::path dataDir();
std::filesystem::path settingsPath();
std::filesystem::path presetsDir();

bool load(Settings& settings, const std::filesystem::path& path);
bool save(const Settings& settings, const std::filesystem::path& path);

std::vector<std::string> listPresets();
bool loadPreset(Settings& settings, const std::string& name);
bool savePreset(const Settings& settings, const std::string& name);
bool deletePreset(const std::string& name);

} // namespace config
