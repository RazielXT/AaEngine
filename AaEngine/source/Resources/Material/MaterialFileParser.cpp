#include "Resources/Material/MaterialFileParser.h"
#include "Utils/Logger.h"
#include <filesystem>
#include "Utils/ConfigParser.h"
#include "Resources/Shader/ShaderFileParser.h"

static bool parseToggleValue(const std::string& value)
{
	return value == "on" || value == "1" || value.empty();
}

struct ParsedShaderInfo
{
	ShaderTypesArray<std::string> shaderSource;
	ShaderTypesArray<const Config::Object*> shaderRef;
	ShaderTypesArray<std::string> shaderEntryOverride;
	std::set<std::string> defines;
};

using ParsedObjects = std::vector<std::pair<std::string, const Config::Object*>>;

static void UpdateShaderUsageInfo(MaterialRef& mat, ShaderRef& ref, ShaderType shaderType)
{
	if (shaderType == ShaderType::Pixel)
	{
		for (auto& d : ref.defines)
		{
			if (d.first == "ALPHA_TEST")
				mat.alphaTest = true;
		}
	}
}

static void ParseMaterialObject(MaterialRef& mat, ParsedShaderInfo& shaderInfo, const Config::Object& obj, const ParsedObjects& previous, const std::string nameOverride = {})
{
	if (!obj.params.empty() && obj.params.front() == "template")
		return;

	if (obj.params.size() > 1 && obj.params[0] == ":")
	{
		for (size_t i = 1; i < obj.params.size(); i++)
		{
			auto parentName = obj.params[i];
			if (!parentName.empty())
			{
				for (auto& [name, parent] : previous)
				{
					if (name == parentName)
						ParseMaterialObject(mat, shaderInfo, *parent, previous);
				}
			}
		}

		mat.abstract = false;
	}
	else if (!obj.params.empty())
		mat.abstract = obj.params.front() == "abstract";

	mat.name = obj.value;

	if (!nameOverride.empty())
		mat.name = nameOverride;

	if (mat.base.empty())
		mat.base = mat.name;

	for (auto& member : obj.children)
	{
		bool parentInvalidated = true;

		if (member.type.ends_with("_shader"))
		{
			auto shaderType = ShaderTypeString::Parse(member.type);

			if (shaderType != ShaderType::None)
			{
				shaderInfo.shaderRef[shaderType] = &member;
				shaderInfo.shaderEntryOverride[shaderType].clear();
				shaderInfo.shaderSource[shaderType] = mat.name;
			}
		}
		else if (member.type.ends_with("_shader_entry"))
		{
			auto shaderType = ShaderTypeString::Parse(member.type.substr(0, member.type.length() - 6));

			if (shaderType != ShaderType::None)
			{
				shaderInfo.shaderEntryOverride[shaderType] = member.value;
				shaderInfo.shaderSource[shaderType] = mat.name;
			}
		}
		else if (member.type == "shader_defines")
		{
			shaderInfo.defines.insert(member.value);
			for (auto& p : member.params)
				shaderInfo.defines.insert(p);

			for (auto& s : shaderInfo.shaderSource.data)
				if (!s.empty())
					s = mat.name;
		}
		else if (member.type == "depth")
		{
			mat.pipeline.depth.check = mat.pipeline.depth.write = parseToggleValue(member.value);
		}
		else if (member.type == "depth_write")
		{
			mat.pipeline.depth.write = parseToggleValue(member.value);
		}
		else if (member.type == "depth_check")
		{
			mat.pipeline.depth.check = parseToggleValue(member.value);
		}
		else if (member.type == "conservative_rasterization")
		{
			if (parseToggleValue(member.value))
				mat.pipeline.conservativeRasterization = D3D12_CONSERVATIVE_RASTERIZATION_MODE_ON;
			else
				mat.pipeline.conservativeRasterization = D3D12_CONSERVATIVE_RASTERIZATION_MODE_OFF;
		}
		else if (member.type == "culling")
		{
			if (member.value == "none")
				mat.pipeline.culling = D3D12_CULL_MODE_NONE;
			else if (member.value == "front")
				mat.pipeline.culling = D3D12_CULL_MODE_FRONT;
			else if (member.value == "back")
				mat.pipeline.culling = D3D12_CULL_MODE_BACK;
		}
		else if (member.type == "blend")
		{
			if (member.value == "alpha")
				mat.pipeline.blend.alphaBlend = true;
			else
				mat.pipeline.blend.alphaBlend = false;
		}
		else if (member.type == "wireframe")
		{
			mat.pipeline.fill = D3D12_FILL_MODE_WIREFRAME;
		}
		else if (member.type == "depth_bias")
		{
			mat.pipeline.depthBias = std::stoi(member.value);
		}
		else if (member.type == "depth_slope_bias")
		{
			mat.pipeline.slopeScaledDepthBias = std::stof(member.value);
		}
		else
		{
			parentInvalidated = false;
		}

		if (parentInvalidated)
			mat.base = mat.name;

		// resources
		if (member.type == "default_params")
		{
			//get const value
			for (auto& param : member.children)
			{
				if (param.params.empty())
					continue;

				std::vector<float> values;
				enum class Type { Floats, Color } type = Type::Floats;
				if (param.type == "color")
					type = Type::Color;

				for (auto& value : param.params)
				{
					if (value.starts_with("0x") || value.starts_with("#"))
					{
						auto hexStr = value.starts_with("#") ? value.substr(1) : value.substr(2);

						if (type == Type::Color || value.starts_with("#"))
						{
							for (size_t i = 0; i < hexStr.size(); i += 2)
							{
								std::string byteString = hexStr.substr(i, 2);
								values.push_back(std::stoi(byteString, nullptr, 16) / 255.f);
							}
						}
						else
							values.push_back(std::stoi(hexStr, nullptr, 16));
					}
					else
						values.push_back(std::stof(value));
				}

				if (type == Type::Color)
				{
					// interpret as srgb, convert to linear
					for (auto& f : values)
						f = pow(f, 2.233333333);//from: max(1.055 * pow(f, 0.416666667) - 0.055, 0);
				}

				mat.resources.defaultParams.emplace_back(param.value, values);
			}
		}
		else if (member.type == "UAV")
		{
			mat.resources.uavs.push_back(member.value);
		}
		else if (member.type == "texture")
		{
			auto& texturesTarget = mat.resources.textures;

			std::optional<size_t> prevTextureIndex;
			if (!member.value.empty())
			{
				for (size_t i = 0; i < texturesTarget.size(); i++)
				{
					if (texturesTarget[i].id == member.value)
						prevTextureIndex = i;
				}
			}

			TextureRef newTex;
			TextureRef& tex = prevTextureIndex ? texturesTarget[*prevTextureIndex] : newTex;
			tex.id = member.value;

			for (auto& param : member.children)
			{
				if (param.type == "file")
				{
					tex.file = param.value;
					tex.forceSrgb = tex.id == "Diffuse";

					for (auto& p : param.params)
					{
						if (p == "srgb")
							tex.forceSrgb = true;
					}
				}
				else if (param.type == "compositor" || param.type == "name")
				{
					tex.id = param.value;
					tex.file.clear();
				}
			}

			if (!prevTextureIndex)
				texturesTarget.push_back(tex);
		}
		else if (member.type == "sampler")
		{
			SamplerRef sampler;
			auto sparams = member.params;
			sparams.push_back(member.value);

			for (auto& param : sparams)
			{
				if (param == "bilinear")
					sampler.filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
				else if (param == "point")
					sampler.filter = D3D12_FILTER_MIN_MAG_MIP_POINT;
				else if (param == "wrap")
					sampler.bordering = D3D12_TEXTURE_ADDRESS_MODE_WRAP;
				else if (param == "clamp")
					sampler.bordering = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
				else if (param == "border_black")
				{
					sampler.bordering = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
					sampler.borderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_BLACK;
				}
				else if (param == "border_white")
				{
					sampler.bordering = D3D12_TEXTURE_ADDRESS_MODE_BORDER;
					sampler.borderColor = D3D12_STATIC_BORDER_COLOR_OPAQUE_WHITE;
				}
			}

			mat.resources.samplers.push_back(sampler);
		}
		else if (member.type == "technique")
		{
			auto technique = MaterialTechnique::Default;
			if (member.value == "Depth")
				technique = MaterialTechnique::Depth;
			else if (member.value == "Voxelize")
				technique = MaterialTechnique::Voxelize;
			else if (member.value == "EntityId")
				technique = MaterialTechnique::EntityId;
			else if (member.value == "TerrainScan")
				technique = MaterialTechnique::TerrainScan;
			else if (member.value == "Wireframe")
				technique = MaterialTechnique::Wireframe;
			else
				__debugbreak();

			if (!member.params.empty())
			{
				std::string value = (member.params.front() == "skip") ? "" : member.params.front();

				mat.techniqueMaterial[int(technique)] = value;

				if (technique == MaterialTechnique::Depth)
					mat.techniqueMaterial[int(MaterialTechnique::DepthShadowmap)] = value;
			}
		}
	}
}

using TemplateValues = std::map<std::string, std::string>;
using TemplatedObjects = std::vector<std::unique_ptr<Config::Object>>;

static void ParseMaterialSetObject(std::vector<MaterialRef>& mats, std::map<std::string, ParsedShaderInfo>& materialShaderRefs, const Config::Object& obj, ParsedObjects& knownObjects, TemplatedObjects& templatedObjects)
{
	if (obj.params.size() < 2 || obj.params[0] != ":" || obj.params[1].empty())
	{
		return;
	}

	TemplateValues remapValues;
	for (auto& member : obj.children)
	{
		if (member.type == "set" && member.params.size() == 1)
			remapValues[member.value] = member.params.front();
	}

	auto remapParam = [&remapValues](std::string& param)
		{
			if (auto it = remapValues.find(param); it != remapValues.end())
				param = it->second;
		};

	auto remapObject = [&](auto&& self, Config::Object& obj) -> void
		{
			remapParam(obj.value);
			for (auto& p : obj.params)
				remapParam(p);

			for (auto& o : obj.children)
			{
				self(self, o);
			}
		};

	std::set<std::string> todo = { obj.params[1] };
	std::map<std::string, std::string> done;

	for (size_t i = 0; i < knownObjects.size(); i++)
	{
		auto& [name, o] = knownObjects[i];

		if (todo.contains(name))
		{
			templatedObjects.push_back(std::make_unique<Config::Object>(*o));
			Config::Object& finalParent = *templatedObjects.back();

			remapObject(remapObject, finalParent);

			if (!finalParent.params.empty() && done.contains(finalParent.params[1]))
				finalParent.params[1] = done[finalParent.params[1]];

			MaterialRef mat;
			mat.name = obj.value + "_" + name;
			auto& shaderInfo = materialShaderRefs[mat.name];

			ParseMaterialObject(mat, shaderInfo, finalParent, knownObjects, mat.name);

			for (auto& t : mat.techniqueMaterial)
			{
				if (t && !t->empty() && !done.contains(*t))
				{
					todo.insert(*t);
					t = obj.value + "_" + *t;
				}
			}

			mats.push_back(mat);

			todo.erase(name);
			done[name] = mat.name;
			knownObjects.emplace_back(mat.name, &finalParent);
		}
	}
}

void generateMaterialShaders(std::vector<MaterialRef>& mats, shaderRefMaps& shaders, std::map<std::string, ParsedShaderInfo>& materialShaderRefs)
{
	for (auto& mat : mats)
	{
		auto& shaderInfo = materialShaderRefs[mat.name];

		for (auto shader : shaderInfo.shaderRef.data)
		{
			if (shader && shader->value != "skip")
			{
				auto shaderType = ShaderTypeString::Parse(shader->type);
				const auto& source = shaderInfo.shaderSource[shaderType];
				auto generatedName = ShaderTypeString::ShortName(shaderType) + "_" + source;
				mat.pipeline.shaders[shaderType] = generatedName;
				auto& ref = shaders.shaderRefs[shaderType][generatedName];

				if (source == mat.name)
					ShaderFileParser::ParseShaderParams(ref, *shader);

				if (auto& entry = shaderInfo.shaderEntryOverride[shaderType]; !entry.empty())
					ref.entry = entry;

				ShaderFileParser::ParseShaderDefines(ref.defines, shaderInfo.defines);
				UpdateShaderUsageInfo(mat, ref, shaderType);
			}
		}
	}
}

void parseMaterialFile(std::vector<MaterialRef>& mats, shaderRefMaps& shaders, std::filesystem::path file)
{
	std::map<std::string, Config::Data> imports;
	std::map<std::string, ParsedShaderInfo> materialShaderRefs;

	auto matsStartCount = mats.size();
	auto objects = Config::Parse(file.generic_string());

	ParsedObjects parsed;
	TemplatedObjects templatedObjects;

	for (auto& obj : objects)
	{
		if (obj.type == "import")
		{
			auto importFile = (file.parent_path() / obj.value).string();
			imports[importFile] = Config::Parse(importFile);

			for (auto& obj : imports[importFile])
				parsed.emplace_back(obj.value, &obj);
		}

		if (obj.type == "material")
		{
			MaterialRef mat;
			auto& shaderInfo = materialShaderRefs[obj.value];

			ParseMaterialObject(mat, shaderInfo, obj, parsed);

			if (!mat.name.empty())
				mats.push_back(mat);

			parsed.emplace_back(obj.value, &obj);
		}

		if (obj.type == "material_set")
		{
			ParseMaterialSetObject(mats, materialShaderRefs, obj, parsed, templatedObjects);
		}
	}

	generateMaterialShaders(mats, shaders, materialShaderRefs);
}

void MaterialFileParser::parseAllMaterialFiles(std::vector<MaterialRef>& mats, shaderRefMaps& shaders, std::string directory, bool subFolders)
{
	std::error_code ec;

	for (const auto& entry : std::filesystem::directory_iterator(directory, ec))
	{
		if (entry.is_directory() && subFolders)
		{
			parseAllMaterialFiles(mats, shaders, entry.path().generic_string(), subFolders);
		}
		else if (entry.is_regular_file() && entry.path().generic_string().ends_with(".material"))
		{
			Logger::log("Parsing " + entry.path().generic_string());
			parseMaterialFile(mats, shaders, entry.path());
		}
	}

	if (ec)
		Logger::logWarning(ec.message());
}
