#include "SceneTreePanel.h"
#include "Editor/EditorSelection.h"
#include "ApplicationCore.h"
#include "../data/editor/fonts/IconsFontAwesome7.h"

SceneTreePanel::SceneTreePanel(ApplicationCore& a, EditorSelection& sel) : app(a), selection(sel)
{
}

bool SceneTreePanel::nodeMatchesFilter(ECS::Entity entity, ImGuiTextFilter& filter) const
{
	auto* name = app.scene.GetComponent<ECS::NameComponent>(entity);
	if (name && filter.PassFilter(name->name.c_str()))
		return true;

	auto it = children.find(entity);
	if (it != children.end())
		for (ECS::Entity child : it->second)
			if (nodeMatchesFilter(child, filter))
				return true;

	return false;
}

bool SceneTreePanel::renderNodeMatchesFilter(const SceneGraphNode& node, ImGuiTextFilter& filter) const
{
	const bool mapped = app.scene.IsAlive(app.entityRenderManager.getEntity(node.id));
	if (!mapped && node.children.empty() && filter.PassFilter(node.name.c_str()))
		return true;

	for (const SceneGraphNode& child : node.children)
		if (renderNodeMatchesFilter(child, filter))
			return true;

	return false;
}

bool SceneTreePanel::hasUnmappedRenderNode(const SceneGraphNode& node) const
{
	if (node.children.empty())
		return !app.scene.IsAlive(app.entityRenderManager.getEntity(node.id));

	for (const SceneGraphNode& child : node.children)
		if (hasUnmappedRenderNode(child))
			return true;

	return false;
}

void SceneTreePanel::rebuildTree()
{
	roots.clear();
	children.clear();

	for (ECS::Entity entity : app.scene.Entities())
	{
		if (!app.scene.HasComponent<ECS::NameComponent>(entity))
			continue;

		auto* parent = app.scene.GetComponent<ECS::ParentComponent>(entity);
		if (parent && app.scene.IsAlive(parent->parent)
			&& app.scene.HasComponent<ECS::NameComponent>(parent->parent))
		{
			children[parent->parent].push_back(entity);
		}
		else
		{
			roots.push_back(entity);
		}
	}

	cachedStructureVersion = app.scene.StructureVersion();
}

void SceneTreePanel::drawNode(ECS::Entity entity, ImGuiTextFilter& filter, ECS::Entity& selectedEntity)
{
	if (filter.IsActive() && !nodeMatchesFilter(entity, filter))
		return;

	auto* name = app.scene.GetComponent<ECS::NameComponent>(entity);
	if (!name)
		return;

	auto childrenIt = children.find(entity);
	const bool hasChildren = childrenIt != children.end() && !childrenIt->second.empty();

	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
	if (!hasChildren)
		flags |= ImGuiTreeNodeFlags_Leaf;
	if (selection.isSelected(entity))
		flags |= ImGuiTreeNodeFlags_Selected;
	if (filter.IsActive())
		ImGui::SetNextItemOpen(true);

	const char* icon = hasChildren ? ICON_FA_FOLDER : ICON_FA_CUBE;
	ImGui::PushID(static_cast<int>(entity.index));
	ImGui::PushID(static_cast<int>(entity.generation));
	const bool open = ImGui::TreeNodeEx("##Entity", flags, "%s %s", icon, name->name.c_str());

	if (ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		selectedEntity = entity;
	if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !selection.isSelected(entity))
		selectedEntity = entity;

	if (ImGui::BeginPopupContextItem())
	{
		const bool instanceItem = app.scene.HasComponent<ECS::InstanceComponent>(entity)
			|| app.scene.HasComponent<ECS::InstanceGroupComponent>(entity);
		if (ImGui::MenuItem("Delete", nullptr, false, !instanceItem))
		{
			selection.removeNode(entity);
			selection.clear();
			ImGui::EndPopup();
			if (open)
				ImGui::TreePop();
			ImGui::PopID();
			ImGui::PopID();
			return;
		}

		ImGui::EndPopup();
	}

	if (open)
	{
		if (hasChildren)
			for (ECS::Entity child : childrenIt->second)
				drawNode(child, filter, selectedEntity);

		ImGui::TreePop();
	}

	ImGui::PopID();
	ImGui::PopID();
}

void SceneTreePanel::drawRenderNode(const SceneGraphNode& node, ImGuiTextFilter& filter, ObjectId& selectedObjectId)
{
	if (!hasUnmappedRenderNode(node))
		return;
	if (filter.IsActive() && !renderNodeMatchesFilter(node, filter))
		return;

	const bool isGroup = !node.children.empty();
	ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick;
	if (!isGroup)
		flags |= ImGuiTreeNodeFlags_Leaf;
	if (!isGroup && selection.isSelected(node.id))
		flags |= ImGuiTreeNodeFlags_Selected;
	if (filter.IsActive())
		ImGui::SetNextItemOpen(true);

	ImGui::PushID(static_cast<int>(node.id.value));
	const char* icon = isGroup ? ICON_FA_FOLDER : ICON_FA_CUBE;
	const bool open = ImGui::TreeNodeEx("##RenderNode", flags, "%s %s", icon, node.name.c_str());

	if (!isGroup && ImGui::IsItemClicked(ImGuiMouseButton_Left) && !ImGui::IsItemToggledOpen())
		selectedObjectId = node.id;
	if (!isGroup && ImGui::IsItemClicked(ImGuiMouseButton_Right) && !selection.isSelected(node.id))
		selectedObjectId = node.id;

	if (ImGui::BeginPopupContextItem())
	{
		if (ImGui::MenuItem("Delete", nullptr, false, node.id.getObjectType() != ObjectType::Instanced))
		{
			removeRenderNode(node);
			selection.clear();
		}
		ImGui::EndPopup();
	}

	if (open)
	{
		for (const SceneGraphNode& child : node.children)
			drawRenderNode(child, filter, selectedObjectId);
		ImGui::TreePop();
	}

	ImGui::PopID();
}

void SceneTreePanel::removeRenderNode(const SceneGraphNode& node)
{
	if (node.children.empty())
	{
		if (!app.scene.IsAlive(app.entityRenderManager.getEntity(node.id)))
			app.renderWorld.removeEntity(node.id);
		return;
	}

	for (const SceneGraphNode& child : node.children)
		removeRenderNode(child);
}

void SceneTreePanel::draw()
{
	selection.prune();
	if (cachedStructureVersion != app.scene.StructureVersion())
		rebuildTree();

	static ImGuiTextFilter filter;
	filter.Draw("Search");

	ECS::Entity selectedEntity;
	ObjectId selectedObjectId;

	float height = ImGui::GetContentRegionAvail().y * 0.5f;
	ImGui::BeginChild("SceneTreeRegion", ImVec2(0, height), true);

	for (ECS::Entity root : roots)
		drawNode(root, filter, selectedEntity);

	bool hasUnmappedObjects = false;
	for (const SceneGraphNode& node : app.renderWorld.graph.nodes)
		hasUnmappedObjects |= hasUnmappedRenderNode(node);

	if (hasUnmappedObjects && ImGui::TreeNodeEx("Renderer Objects", ImGuiTreeNodeFlags_DefaultOpen))
	{
		for (const SceneGraphNode& node : app.renderWorld.graph.nodes)
			drawRenderNode(node, filter, selectedObjectId);
		ImGui::TreePop();
	}

	ImGui::EndChild();

	if (app.scene.IsAlive(selectedEntity))
		selection.select(selectedEntity, ImGui::IsKeyDown(ImGuiKey_LeftCtrl));
	else if (selectedObjectId)
		selection.select(selectedObjectId, ImGui::IsKeyDown(ImGuiKey_LeftCtrl));
}
