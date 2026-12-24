#include "FileDialog.h"
#include <Windows.h>

std::optional<std::string> ShowOpenFileDialog(const char* title, const char* filter, const std::filesystem::path& initialDirectory)
{
	std::filesystem::create_directories(initialDirectory);

	char fileName[MAX_PATH] = {};
	OPENFILENAMEA openFileName{};
	openFileName.lStructSize = sizeof(openFileName);
	openFileName.lpstrTitle = title;
	openFileName.lpstrFilter = filter;
	openFileName.lpstrFile = fileName;
	openFileName.nMaxFile = MAX_PATH;
	const std::string initialDirectoryString = initialDirectory.string();
	openFileName.lpstrInitialDir = initialDirectoryString.c_str();
	openFileName.Flags = OFN_PATHMUSTEXIST | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR;
	if (!GetOpenFileNameA(&openFileName))
		return std::nullopt;

	return std::string(fileName);
}

std::future<std::optional<std::string>> ShowOpenFileDialogAsync(std::string title, std::string filter, std::filesystem::path initialDirectory)
{
	return std::async(
		std::launch::async,
		[title = std::move(title),
		filter = std::move(filter),
		dir = std::move(initialDirectory)]() -> std::optional<std::string>
		{
			return ShowOpenFileDialog(title.c_str(), filter.c_str(), dir);
		});
}