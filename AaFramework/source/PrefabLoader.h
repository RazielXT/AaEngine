#pragma once

#include "ECS/Scene.h"
#include "Scene/RenderObject.h"
#include <string>
#include <vector>

class EntityRenderManager;
struct GraphicsResources;

namespace DirectX
{
	class ResourceUploadBatch;
}

namespace PrefabLoader
{
	struct Ctx
	{
		DirectX::ResourceUploadBatch& batch;
		GraphicsResources& resources;
		ECS::Scene& scene;
		EntityRenderManager& entityRenderManager;
		ObjectTransformation placement = {};
	};

	// Creates an ECS entity per prefab object; startAnimation plays looped when the model has that clip.
	std::vector<ECS::Entity> load(const std::string& path, Ctx ctx);
}
