#pragma once

#include "ComponentStorage.h"
#include "Scene/RenderWorld.h"

#include <string>

class MaterialInstance;
class VertexBufferModel;

namespace ECS
{
	struct NameComponent
	{
		std::string name;
	};

	struct TransformComponent
	{
		ObjectTransformation transformation;
	};

	struct ParentComponent
	{
		Entity parent;
	};

	struct RenderComponent
	{
		VertexBufferModel* model{};
		MaterialInstance* material{};
		EntityCreateProperties properties;
	};

	struct EntityRenderInfoComponent
	{
		RenderEntity* entity{};
		ObjectId objectId;
	};
}
