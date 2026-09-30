#pragma once

#include "ECS/Components.h"
#include "imgui.h"
#include <unordered_map>

class ApplicationCore;
class EditorSelection;

class SceneTreePanel
{
public:

	SceneTreePanel(ApplicationCore& app, EditorSelection& selection);

	void draw();

private:

	bool nodeMatchesFilter(ECS::Entity entity, ImGuiTextFilter& filter) const;
	bool renderNodeMatchesFilter(const SceneGraphNode& node, ImGuiTextFilter& filter) const;
	bool hasUnmappedRenderNode(const SceneGraphNode& node) const;
	void rebuildTree();
	void drawNode(ECS::Entity entity, ImGuiTextFilter& filter, ECS::Entity& selectedEntity);
	void drawRenderNode(const SceneGraphNode& node, ImGuiTextFilter& filter, ObjectId& selectedObjectId);
	void removeRenderNode(const SceneGraphNode& node);

	ApplicationCore& app;
	EditorSelection& selection;
	std::vector<ECS::Entity> roots;
	std::unordered_map<ECS::Entity, std::vector<ECS::Entity>, ECS::EntityHash> children;
	uint64_t cachedStructureVersion = UINT64_MAX;
};
