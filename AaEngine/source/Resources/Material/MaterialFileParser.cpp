#include "Resources/Material/MaterialFileParser.h"
#include "Utils/Logger.h"
#include <filesystem>
#include "Utils/ConfigParser.h"
#include "Resources/Shader/ShaderFileParser.h"

static bool parseToggleValue(const std::string& value)
{
	return value == "on" || value == "1" || value.empty();
}

using ParsedObjects = std::map<std::string, const Config::Object*>;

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

static void ParseMaterialObject(MaterialRef& mat, shaderRefMaps& shaders, const Config::Object& obj, const ParsedObjects& previous)
{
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
						ParseMaterialObject(mat, shaders, *parent, previous);
				}
			}
		}

		mat.abstract = false;
	}
	else if (!obj.params.empty())
		mat.abstract = obj.params.front() == "abstract";

	mat.name = obj.value;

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
				auto& target = mat.pipeline.shaders[shaderType];

				if (!member.value.empty())
					target = member.value == "skip" ? "" : member.value;
				else
				{
					if (member.value.empty() && !member.children.empty())
					{
						auto generatedName = target = ShaderTypeString::ShortName(shaderType) + "_" + mat.name;
						auto& ref = shaders.shaderRefs[shaderType][generatedName];
						ShaderFileParser::ParseShaderParams(ref, member);
						UpdateShaderUsageInfo(mat, ref, shaderType);
					}
				}
			}
		}
		else if (member.type.ends_with("_shader_entry"))
		{
			auto shaderType = ShaderTypeString::Parse(member.type.substr(0, member.type.length() - 6));

			if (shaderType != ShaderType::None)
			{
				auto& sourceShader = mat.pipeline.shaders[shaderType];

				if (!sourceShader.empty())
				{
					auto customizedName = ShaderTypeString::ShortName(shaderType) + "_" + mat.name;

					auto& customization = shaders.shaderCustomizations[shaderType][customizedName];
					customization.customization.entry = member.value;

					if (customization.sourceName.empty())
					{
						customization.sourceName = sourceShader;
					}

					sourceShader = customizedName;
				}
			}
		}
		else if (member.type == "shader_defines")
		{
			auto addCustomizationDefines = [&](std::string& sourceShader, ShaderType shaderType)
				{
					if (!sourceShader.empty())
					{
						auto customizedName = ShaderTypeString::ShortName(shaderType) + "_" + mat.name;

						auto& customization = shaders.shaderCustomizations[shaderType][customizedName];
						ShaderFileParser::ParseShaderDefines(customization.customization.defines, member);

						if (customization.sourceName.empty())
						{
							customization.sourceName = sourceShader;
						}

						sourceShader = customizedName;
						UpdateShaderUsageInfo(mat, customization.customization, shaderType);
					}
				};

			for (auto type : ShaderTypes())
				addCustomizationDefines(mat.pipeline.shaders[type], type);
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

				if (member.params.back() == "override")
				{
					mat.techniqueOverrides.push_back({ technique, value });

					if (technique == MaterialTechnique::Depth)
						mat.techniqueOverrides.push_back({ MaterialTechnique::DepthShadowmap, value });
				}
				else
				{
					mat.techniqueMaterial[int(technique)] = value;

					if (technique == MaterialTechnique::Depth)
						mat.techniqueMaterial[int(MaterialTechnique::DepthShadowmap)] = value;
				}
			}
		}
	}
}

void PostProcessMaterial(MaterialRef& ref, shaderRefMaps& shaders, const ParsedObjects& parsed, std::vector<MaterialRef>& mats)
{
	for (auto& to : ref.techniqueOverrides)
	{
		if (ref.techniqueMaterial[int(to.technique)])
			continue;

		auto& overrideObj = *parsed.find(to.overrideMaterial)->second;

		MaterialRef techniqueRef = ref;
		ParseMaterialObject(techniqueRef, shaders, overrideObj, parsed);

		std::string name = ref.name + "_" + overrideObj.value;
		ref.techniqueMaterial[int(to.technique)] = name;
		techniqueRef.name = name;
		techniqueRef.abstract = ref.abstract;

		// all materials that use this override would share same base if possible
		techniqueRef.base = ref.base + "_" + overrideObj.value;

		mats.push_back(techniqueRef);
	}
}

void parseMaterialFile(std::vector<MaterialRef>& mats, shaderRefMaps& shaders, std::filesystem::path file)
{
	std::map<std::string, Config::Data> imports;

	auto matsStartCount = mats.size();
	auto objects = Config::Parse(file.generic_string());

	ParsedObjects parsed;
	for (auto& obj : objects)
	{
		if (obj.type == "import")
		{
			auto importFile = (file.parent_path() / obj.value).string();
			imports[importFile] = Config::Parse(importFile);

			for (auto& obj : imports[importFile])
				parsed[obj.value] = &obj;
		}

		if (obj.type == "material")
		{
			MaterialRef mat;

			ParseMaterialObject(mat, shaders, obj, parsed);

			mats.push_back(mat);
			parsed[obj.value] = &obj;
		}
	}

	size_t baseMatsSize = mats.size();
	for (size_t i = matsStartCount; i < baseMatsSize; i++)
	{
		PostProcessMaterial(mats[i], shaders, parsed, mats);
	}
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
