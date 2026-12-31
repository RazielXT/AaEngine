#pragma once

#include <string>
#include <vector>
#include "Scene/RenderObject.h"
#include "Resources/Model/VertexBufferModel.h"

class RenderWorld;
class RenderSystem;
struct GraphicsResources;

namespace SceneCollection
{
	struct Mesh
	{
		std::string name;
		VertexBufferModel* model{};
	};

	struct Entity
	{
		std::string name;
		std::string materialName;
		Mesh mesh;
		ObjectTransformation tr;
		uint32_t primitiveIdx{};
	};

	struct ResourceData
	{
		std::string name;
		std::string path;
		std::vector<Entity> entities;
	};

	struct LoadCtx
	{
		ResourceUploadBatch& batch;
		ID3D12Device& device;
		ObjectTransformation placement = {};
	};

	void loadResource(const ResourceData& data, LoadCtx, RenderWorld& renderWorld, GraphicsResources& resources);
	void loadResources(const std::vector<ResourceData>& data, LoadCtx, RenderWorld& renderWorld, GraphicsResources& resources);
};