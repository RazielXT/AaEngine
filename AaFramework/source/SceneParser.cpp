#pragma once

#include "SceneParser.h"
#include "App/Directories.h"
#include "Utils/Logger.h"
#include "Resources/GraphicsResources.h"
#include "Managers/EntityRenderManager.h"
#include <filesystem>
#include <algorithm>

#define PUGIXML_HEADER_ONLY
#include "pugixml.hpp"
#include "Resources/Model/OgreMeshFileParser.h"

using namespace pugi;

static SceneParser::Ctx* ctx{};
static SceneParser::Result* parseResult{};
static std::string loadFolder;
static std::string sceneName;

struct SceneNode
{
	ObjectTransformation transformation;
	ECS::Entity entity;
};

bool getBool(std::string_view value)
{
	if (value == "false" || value == "no" || value == "0")
		return false;

	return true;
}

float GetFloatAttribute(const xml_node& node, const char* name, float defaultValue = 0)
{
	return node.attribute(name).as_float(defaultValue);
}

std::string GetStringAttribute(const xml_node& node, const char* name)
{
	return node.attribute(name).value();
}

XMFLOAT3 LoadXYZ(const xml_node& node)
{
	XMFLOAT3 xyz;
	xyz.x = GetFloatAttribute(node, "x");
	xyz.y = GetFloatAttribute(node, "y");
	xyz.z = GetFloatAttribute(node, "z");
	return xyz;
}

// LightType ParseLightType(std::string_view type)
// {
// 	std::string typeLower(type.begin(), type.end());
// 	std::transform(typeLower.begin(), typeLower.end(), typeLower.begin(), ::tolower);
// 
// 	if (typeLower == "point")
// 		return LightType_Point;
// 	if (typeLower == "directional")
// 		return LightType_Directional;
// 	if (typeLower == "spot")
// 		return LightType_Spotlight;
// 
// 	return LightType_Point;
// }

XMFLOAT4 LoadRotation(const xml_node& node)
{
	XMFLOAT4 rotation(0, 0, 0, 1);

	rotation.x = GetFloatAttribute(node, "qx", 1);
	rotation.y = GetFloatAttribute(node, "qy", 0);
	rotation.z = GetFloatAttribute(node, "qz", 1);
	rotation.w = GetFloatAttribute(node, "qw", 0);

	return rotation;
}

XMFLOAT3 LoadColor(const xml_node& node)
{
	XMFLOAT3 color;
	color.x = GetFloatAttribute(node, "r", 0);
	color.y = GetFloatAttribute(node, "g", 0);
	color.z = GetFloatAttribute(node, "b", 0);
	return color;
}

bool AllDigits(std::string text)
{
	for (char i : text)
	{
		if (!isdigit(i))
			return false;
	}

	return true;
}

Order ParseRenderQueue(std::string_view renderQueue)
{
	if (renderQueue == "skiesEarly")
		return Order(5);

	if (renderQueue == "Water")
		return Order::Transparent;

	if (auto q = strtoul(renderQueue.data(), 0, 10))
	{
		if (q <= 100)
			return Order(q);
	}

	return Order::Normal;
}

// void loadLight(const XmlParser::Element* lightElement, SceneNode* node, AaSceneManager* renderWorld)
// {
// 	Light light{};
// 	light.type = ParseLightType(lightElement->attribute("type"));
// 	light.position = node->position;
// 	XMFLOAT3 unitV(0, 0, 1);
// 	XMVECTOR v = XMVector3Rotate(XMLoadFloat3(&unitV), XMLoadFloat4(&node->orientation));
// 	XMStoreFloat3(&light.direction, v);
// 
// 	const XmlParser::Element* childElement = {};
// 	while (childElement = IterateChildElements(lightElement, childElement))
// 	{
// 		auto elementName = childElement->value();
// 
// 		if (elementName == "colourDiffuse")
// 			light.color = LoadColor(childElement);
// 	}
// }

struct ExtensionFunction
{
	std::string name;
	std::map<std::string, std::string> parameters;
};

std::vector<ExtensionFunction> parseExtensionFunctions(const std::string& input)
{
	std::vector<ExtensionFunction> functions;
	std::stringstream ss(input);
	std::string line;

	while (std::getline(ss, line, ';'))
	{
		std::stringstream lineStream(line);
		std::string functionName;
		std::getline(lineStream, functionName, '(');

		std::string params;
		std::getline(lineStream, params, ')');

		ExtensionFunction func;
		func.name = functionName;

		std::stringstream paramStream(params);
		std::string param;

		while (std::getline(paramStream, param, ','))
		{
			param.erase(std::remove_if(param.begin(), param.end(), ::isspace), param.end());

			size_t colonPos = param.find(':');
			if (colonPos != std::string::npos)
			{
				auto type = param.substr(0, colonPos);
				auto value = param.substr(colonPos + 1);

				func.parameters[type] = value;
			}
			else
			{
				func.parameters[std::to_string(func.parameters.size())] = param;
			}
		}

		functions.push_back(func);
	}

	return functions;
}

void loadExtensions(const xml_node& element, RenderEntity* ent, SceneNode* node)
{
	auto extensions = parseExtensionFunctions(element.text().get());

	for (auto& e : extensions)
	{
// 		if (e.name == "addGrass")
// 		{
// 			parseResult->grassTasks.emplace_back(ent, ent->getWorldBoundingBox());
// 		}
	}
}

void loadEntityUserData(const xml_node& element, RenderEntity* ent, ECS::Entity entity)
{
	if (!ent || !ctx->scene.IsAlive(entity))
		return;

	pugi::xml_document subdoc;
	if (subdoc.load_string(element.text().get()))
	{
		if (auto physicalElement = subdoc.child("PhysicalBody"))
		{
			if (auto extensionElement = physicalElement.child("Extension"))
				loadExtensions(extensionElement, ent, nullptr);

			std::string_view type = physicalElement.child("BodyType").child_value();
			auto mass = physicalElement.child("Mass").text().as_float();
			ECS::RigidBodyComponent rigidBody;
			rigidBody.motionType = mass > 0 ? ECS::PhysicsMotionType::Dynamic : ECS::PhysicsMotionType::Static;
			rigidBody.mass = mass;
			ECS::ColliderComponent collider;

			if (type == "box")
			{
				auto bbox = ent->getBoundingBox();
				collider.type = ECS::ColliderType::Box;
				collider.extents = bbox.Extents;
				collider.offset = bbox.Center;
			}
			else if (type == "sphere")
			{
				collider.type = ECS::ColliderType::Sphere;
				collider.radius = ent->getBoundingBox().Extents.x;
				collider.offset = ent->getBoundingBox().Center;
			}
			else if (type == "conv")
			{
				collider.type = ECS::ColliderType::Convex;
				collider.model = ent->geometry.getModel();
			}
			else if (type == "tree")
			{
				collider.type = ECS::ColliderType::Mesh;
				collider.model = ent->geometry.getModel();
				rigidBody.motionType = ECS::PhysicsMotionType::Static;
				rigidBody.mass = 0.0f;
			}
			else
				return;

			ctx->scene.AddComponent(entity, collider);
			ctx->scene.AddComponent(entity, rigidBody);
		}
	}
}

void loadEntity(const xml_node& entityElement, SceneNode* node, bool visible)
{
	auto name = GetStringAttribute(entityElement, "name");
	auto meshFile = GetStringAttribute(entityElement, "meshFile");

	const auto order = ParseRenderQueue(entityElement.attribute("renderQueue").value());

	Logger::log("Loading entity " + name + " with mesh file " + meshFile);
	const auto models = ctx->resources.models.getModelBatch(meshFile, ctx->batch, { loadFolder });

	for (const auto& element : entityElement.child("subentities").children())
	{
		auto index = element.attribute("index").as_int();
		if (index >= models.size())
		{
			Logger::log("Missing submesh in " + meshFile);
			break;
		}

		const auto& model = models[index].model;
		auto materialName = GetStringAttribute(element, "materialName");
		auto material = ctx->resources.materials.getMaterial(materialName, ctx->batch);

		if (!material)
		{
			Logger::logWarning("Missing material " + materialName);
			continue;
		}

		if (material->HasInstancing())
		{
			auto& instanceDescription = parseResult->instanceDescriptions[material];
			instanceDescription.material = material;
			instanceDescription.model = model;
			instanceDescription.objects.emplace_back(node->transformation);

			continue;
		}

		EntityCreateProperties props;
		props.order = order;
		props.groupId = 0;
		if (material->IsTransparent() && props.order < Order::Transparent)
			props.order = Order::Transparent;

		ECS::RenderComponent renderComponent;
		renderComponent.model = model;
		renderComponent.material = material;
		renderComponent.properties = props;

		auto entityName = models.size() == 1 ? name : name + "/" + std::to_string(index);
		auto entity = ctx->entityRenderManager.create(entityName, node->transformation, renderComponent, node->entity);
		auto ent = ctx->entityRenderManager.getRenderEntity(entity);
		//ent->setVisible(visible);

		if (const auto& element = entityElement.child("userData"))
			loadEntityUserData(element, ent, entity);
	}
}

void loadNode(const xml_node& nodeElement, SceneNode* parentNode = nullptr, ECS::Entity rootParent = {})
{
	SceneNode node;

	if (!parentNode)
	{
		node.transformation.position = LoadXYZ(nodeElement.child("position")) + ctx->placement.position;
		node.transformation.orientation = LoadRotation(nodeElement.child("rotation"));
		node.transformation.scale = LoadXYZ(nodeElement.child("scale")) * ctx->placement.scale;
	}
	else
		node = *parentNode;

	bool visible = nodeElement.attribute("visibility").value() != std::string("hidden");
	node.entity = rootParent;

	for (const auto& element : nodeElement.children())
	{
		std::string elementName = element.name();

		if (elementName == "entity")
			loadEntity(element, &node, visible);
		if (elementName == "node")
		{
			auto name = nodeElement.attribute("name").value();
			loadNode(element, &node, ctx->entityRenderManager.create(name, node.transformation, rootParent));
		}
// 		else if (elementName == "light")
// 			loadLight(childElement, &node, renderWorld);
	}
}

SceneParser::Result SceneParser::load(std::filesystem::path path, Ctx parseCtx)
{
	SceneParser::Result result;
	parseResult = &result;
	ctx = &parseCtx;

 	loadFolder = path.parent_path().string();

	if (loadFolder.starts_with(SCENE_DIRECTORY))
		loadFolder.erase(0, SCENE_DIRECTORY.length());

	if (xml_document doc; doc.load_file(path.c_str()))
	{
		const auto& scene = doc.child("scene");
		const auto& rootNodes = scene.child("nodes");
		if (rootNodes.first_child())
		{
			auto sceneRoot = ctx->entityRenderManager.create(path.parent_path().stem().string(), parseCtx.placement);
			result.root = sceneRoot;

			for (const auto& node : rootNodes.children())
				loadNode(node, nullptr, sceneRoot);
		}
	}

	return result;
}
