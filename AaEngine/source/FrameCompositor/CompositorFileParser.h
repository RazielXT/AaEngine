#pragma once

#include <map>
#include <string>
#include <vector>
#include <set>
#include <optional>
#include <d3d12.h>

namespace Compositor
{
	enum UsageFlags : UINT { PixelShader = 1, ComputeShader = 2, DepthRead = 4, Read = 8, Write = 16, WriteFirst = 32, Async = 64 };
};

struct CompositorTextureInfo
{
	std::string name;
	float width{};
	float height{};
	bool targetScale = false;
	bool outputScale = false;
	DXGI_FORMAT format{};
	UINT arraySize = 1;
	UINT mipLevels = 1; // 0 = full mip chain
	bool uav = false;
};

struct CompositorTextureSlot
{
	std::string name;

	Compositor::UsageFlags flags = Compositor::PixelShader;
};

struct CompositorPassInfo
{
	std::string name;
	std::string task;

	std::vector<CompositorTextureSlot> inputs;
	std::vector<CompositorTextureSlot> targets;
	bool mrt{};

	std::string material;
	std::string entry;
	std::string after;
	Compositor::UsageFlags flags;

	struct Sync
	{
		std::string name;
		bool signal{};
		bool compute{};
	};
	std::vector<Sync> sync;
};

struct CompositorInfo
{
	std::string name;
	std::map<std::string, CompositorTextureInfo> textures;
	std::vector<CompositorPassInfo> passes;
	std::map<std::string, std::vector<std::string>> mrt;
};

namespace CompositorFileParser
{
	struct Input
	{
		std::set<std::string> defines;
		std::string scope;
		std::vector<std::string> textures;
	};

	CompositorInfo parseFile(std::string directory, std::string path, const Input& input);
};
