#include "Resources/Shader/ShaderFileParser.h"
#include "Utils/Logger.h"
#include <filesystem>
#include "Utils/ConfigParser.h"

using ParsedObjects = ShaderTypesArray<std::map<std::string, const Config::Object*>>;

void ShaderFileParser::ParseShaderParams(ShaderRef& shader, const Config::Object& obj)
{
	for (auto& param : obj.children)
	{
		if (param.type == "file")
		{
			shader.file = param.value;
		}
		else if (param.type == "entry")
		{
			shader.entry = param.value;
		}
		else if (param.type == "profile")
		{
			shader.profile = param.value;
		}
		else if (param.type == "defines")
		{
			ParseShaderDefines(shader.defines, param);
		}
	}
}

void ShaderFileParser::ParseShaderDefines(ShaderRef::Defines& defines, const Config::Object& param)
{
	auto addDefine = [&](const std::string& token)
		{
			size_t pos = token.find('=');
			if (pos != std::string::npos) {
				std::string key = token.substr(0, pos);
				std::string value = token.substr(pos + 1);
				defines[key] = value;
			}
			else {
				defines[token] = "1";
			}
		};

	addDefine(param.value);
	for (auto& p : param.params)
		addDefine(p);
}

void ShaderFileParser::ParseShaderDefines(ShaderRef::Defines& defines, const std::set<std::string>& obj)
{
	for (auto& token : obj)
	{
		size_t pos = token.find('=');
		if (pos != std::string::npos) {
			std::string key = token.substr(0, pos);
			std::string value = token.substr(pos + 1);
			defines[key] = value;
		}
		else {
			defines[token] = "1";
		}
	}
}

static void ParseShaderParams(ShaderRef& shader, ShaderType type, const Config::Object& obj, const ParsedObjects& previous)
{
	if (obj.params.size() > 1 && obj.params[0] == ":")
	{
		for (size_t i = 1; i < obj.params.size(); i++)
		{
			auto parentName = obj.params[i];
			if (!parentName.empty())
			{
				for (auto& [name, parent] : previous[type])
				{
					if (name == parentName)
						ParseShaderParams(shader, type, *parent, previous);
				}
			}
		}
	}

	ShaderFileParser::ParseShaderParams(shader, obj);
}

void parseShaderFile(shaderRefMaps& shds, const std::string& file)
{
	auto objects = Config::Parse(file);

	ParsedObjects parsed;
	for (auto& obj : objects)
	{
		auto type = ShaderTypeString::Parse(obj.type);
		
		if (type != ShaderType::None)
		{
			ShaderRef shader;
			ParseShaderParams(shader, type, obj, parsed);

			shds.shaderRefs[type][obj.value] = shader;
			parsed[type][obj.value] = &obj;
		}
	}
}

void parseAllShaderFiles(shaderRefMaps& shaders, std::string directory, bool subFolders /*= false*/)
{
	for (const auto& entry : std::filesystem::directory_iterator(directory))
	{
		if (entry.is_directory() && subFolders)
		{
			parseAllShaderFiles(shaders, entry.path().generic_string(), subFolders);
		}
		else if (entry.is_regular_file() && entry.path().generic_string().ends_with(".shader"))
		{
			Logger::log("Parsing " + entry.path().generic_string());
			parseShaderFile(shaders, entry.path().generic_string());
		}
	}
}

shaderRefMaps ShaderFileParser::parseAllShaderFiles(std::string directory, bool subFolders)
{
	shaderRefMaps shaders;

	if (!std::filesystem::exists(directory))
		return shaders;

	parseAllShaderFiles(shaders, directory, subFolders);

	size_t c = 0;
	for (const auto& s : shaders.shaderRefs.data)
		c += s.size();

	Logger::log("Total shaders found: " + std::to_string(c));

	return shaders;
}
