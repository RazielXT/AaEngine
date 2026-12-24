#pragma once

#include <optional>
#include <string>
#include <filesystem>
#include <future>

std::optional<std::string> ShowOpenFileDialog(const char* title, const char* filter, const std::filesystem::path& initialDirectory);

using AsyncFileDialogResult = std::future<std::optional<std::string>>;
AsyncFileDialogResult ShowOpenFileDialogAsync(std::string title, std::string filter, std::filesystem::path initialDirectory);
