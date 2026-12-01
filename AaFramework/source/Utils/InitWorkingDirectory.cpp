#pragma once

#include "InitWorkingDirectory.h"
#include "Utils/Logger.h"
#include <filesystem>

InitWorkingDirectory::InitWorkingDirectory()
{
	const int max_levels_up = 3;

	namespace fs = std::filesystem;
	std::error_code ec;
	fs::path cwd = fs::current_path(ec);
	if (ec)
	{
		Logger::logError("Failed to get current working directory");
		return;
	}

	// Expected layout: <dir>/exe and <dir>/data (cwd is <dir>)
	for (int step = 0; step <= max_levels_up; ++step)
	{
		if (cwd.empty())
			break;

		fs::path candidate_data = cwd / "data";
		if (fs::exists(candidate_data, ec) && fs::is_directory(candidate_data, ec))
		{
			if (step > 0)
			{
				fs::current_path(cwd, ec);
				if (ec) {
					Logger::logError("Failed to set current working directory");
					return;
				}
			}
			return;
		}

		// Not found next to current directory -> move up one folder
		fs::path next_cwd = cwd.parent_path();
		if (next_cwd.empty() || next_cwd == cwd)
			break; // Reached filesystem root

		cwd = next_cwd;
	}

	Logger::logError("Could not find './data' relative to current working directory.");
}