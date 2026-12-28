#pragma once

#include <map>
#include <string>
#include <vector>
#include "Utils/ConfigParser.h"
#include "Resources/Shader/ShaderType.h"
#include <set>

struct ConstantDefault
{
	std::string name;
	std::vector<float> data;
};

struct ShaderRef
{
	std::string file;
	std::string entry;
	std::string profile;

	using Defines = std::map<std::string, std::string>;
	Defines defines;
};

struct shaderRefMaps
{
	ShaderTypesArray<std::map<std::string, ShaderRef>> shaderRefs;
};

namespace ShaderFileParser
{
	void ParseShaderParams(ShaderRef& ref, const Config::Object& obj);
	void ParseShaderDefines(ShaderRef::Defines&, const Config::Object& obj);
	void ParseShaderDefines(ShaderRef::Defines&, const std::set<std::string>& obj);

	shaderRefMaps parseAllShaderFiles(std::string directory, bool subFolders = false);
};
