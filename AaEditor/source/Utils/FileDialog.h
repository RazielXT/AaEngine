#pragma once

#include <optional>
#include <string>
#include <filesystem>

std::optional<std::string> ShowOpenFileDialog(const char* title, const char* filter, const std::filesystem::path& initialDirectory);
