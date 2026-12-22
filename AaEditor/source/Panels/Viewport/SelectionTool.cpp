#include "SelectionTool.h"
#include "Editor/EditorSelection.h"
#include "ApplicationCore.h"
#include "Scene/Camera.h"
#include "ImGuizmo.h"
#include "FrameCompositor/Tasks/VoxelizeSceneTask.h"
#include "Utils/Logger.h"
#include "../data/editor/fonts/IconsFontAwesome7.h"

struct ImageButtonCombo
{
	struct Option
	{
		const char* iconName;
		int value;
	};
	std::vector<Option> options;

	ImageButtonCombo()
	{
		options = {
			{ ICON_FA_ARROW_POINTER " ##Select", ImGuizmo::OPERATION::BOUNDS },
			{ ICON_FA_ARROWS_UP_DOWN_LEFT_RIGHT " ##Move", ImGuizmo::OPERATION::TRANSLATE },
			{ ICON_FA_ARROWS_ROTATE " ##Rotate", ImGuizmo::OPERATION::ROTATE },
			{ ICON_FA_PICTURE_IN_PICTURE " ##Scale", ImGuizmo::OPERATION::SCALE }
		};
	}

	bool render(bool primary)
	{
		ImGui::BeginGroup();

		UINT selected = current;
		bool clicked = false;

		for (UINT i = 0; i < options.size(); i++)
		{
			ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(8, 8));

			ImGui::PushStyleColor(ImGuiCol_Button, ItemBg(primary && current == i));

			if (ImGui::Button(options[i].iconName, ImVec2(40, 40)))
			{
				selected = i;
				clicked = true;
			}
			ImGui::PopStyleColor();

			ImGui::PopStyleVar();
		}

		ImGui::EndGroup();

		active = ImGui::IsItemHovered();
		current = selected;

		return clicked;
	}

	ImVec4 ItemBg(bool active)
	{
		auto activeBg = ImGui::GetStyle().Colors[ImGuiCol_ButtonActive];
		auto inactiveBg = ImGui::GetStyle().Colors[ImGuiCol_FrameBg];

		return active ? activeBg : inactiveBg;
	}

	UINT current{};
	bool active{};
}
transformButtons;

SelectionTool::SelectionTool(ApplicationCore& a, EditorSelection& sel)
	: app(a), selection(sel)
{
}

void SelectionTool::onPick(const EntityPicker::PickInfo& pickInfo, bool ctrlActive, Camera& camera)
{
	if (auto selectedId = pickInfo.id)
	{
		auto obj = app.renderWorld.getObject(selectedId);
		Logger::log(std::format("Picked '{}' at ({:.2f}, {:.2f}, {:.2f})", obj.getName(), pickInfo.position.x, pickInfo.position.y, pickInfo.position.z));
		selection.select(selectedId, ctrlActive);
	}
	else if (!ctrlActive)
	{
		selection.clear();
	}
}

bool SelectionTool::drawModeIcon(bool primary)
{
	bool changed = transformButtons.render(primary);

	overlayActive = transformButtons.active;
	modeIconMin = ImGui::GetItemRectMin();
	modeIconMax = ImGui::GetItemRectMax();

	return changed; // returns true when any mode button was clicked (tool should become active)
}

bool SelectionTool::isModeIconAt(float x, float y) const
{
	return x >= modeIconMin.x && x < modeIconMax.x && y >= modeIconMin.y && y < modeIconMax.y;
}

void SelectionTool::draw(const ViewportToolContext& ctx)
{
	if (ImGui::IsKeyPressed(ImGuiKey_Delete))
	{
		selection.remove();
	}

	auto gizmoType = (ImGuizmo::OPERATION)transformButtons.options[transformButtons.current].value;
	if (gizmoType == ImGuizmo::OPERATION::ROTATE)
		for (const auto& entry : selection)
			if (selection.isEcsEntity(entry) && app.scene.HasComponent<ECS::WaterComponent>(entry.entity))
			{
				gizmoActive = false;
				return;
			}

	if (gizmoReset || gizmoResetCache)
	{
		if (gizmoReset)
			for (auto& s : selection)
			{
				selection.setTransformation(s, s.origin);
			}

		ImGuizmo::Enable(false); //reset gizmo cache
		gizmoReset = gizmoResetCache = false;
	}
	else
		ImGuizmo::Enable(true);

	if (!selection.empty())
	{
		ImGuizmo::SetOrthographic(false);
		ImGuizmo::SetDrawlist();

		ImGuizmo::SetRect((float)ctx.viewportBounds[0].x, (float)ctx.viewportBounds[0].y, (float)ctx.viewportBounds[1].x - ctx.viewportBounds[0].x, (float)ctx.viewportBounds[1].y - ctx.viewportBounds[0].y);

		float snapValue = 0.5f; // Snap to 0.5m for translation/scale

		// Snap to 45 degrees for rotation
		if (gizmoType == ImGuizmo::OPERATION::ROTATE)
			snapValue = 45.0f;

		float snapValues[3] = { snapValue, snapValue, snapValue };

		XMFLOAT4X4 cameraView;
		XMStoreFloat4x4(&cameraView, ctx.camera.getViewMatrix());
		XMFLOAT4X4 cameraProjection;
		XMStoreFloat4x4(&cameraProjection, ctx.camera.getProjectionMatrixNoReverse());

		auto objTransformation = selection.getTransformation(selection.back());
		auto gizmoCenter = objTransformation.position;

		XMFLOAT4X4 transform;

		//centered gizmo
		{
			gizmoCenter = {};
			for (auto& s : selection)
			{
				gizmoCenter += selection.getCenterPosition(s);
			}
			gizmoCenter /= (float)selection.size();

			objTransformation.position = gizmoCenter;
			XMStoreFloat4x4(&transform, objTransformation.createWorldMatrix());
		}

		XMStoreFloat4x4(&transform, objTransformation.createWorldMatrix());

		XMFLOAT4X4 transformDelta{};

		static bool manipulated{};
		bool currentlyManipulated = ImGuizmo::Manipulate(&cameraView._11, &cameraProjection._11,
			gizmoType, selection.size() == 1 ? ImGuizmo::LOCAL : ImGuizmo::WORLD, &transform._11,
			&transformDelta._11, nullptr);

		if (gizmoActive)
		{
			XMMATRIX postTransform = XMLoadFloat4x4(&transformDelta);
			XMVECTOR translation, rotation, scale;
			XMMatrixDecompose(&scale, &rotation, &translation, postTransform);

			objTransformation = {};

			if (gizmoType == ImGuizmo::OPERATION::TRANSLATE)
				XMStoreFloat3(&objTransformation.position, translation);
			if (gizmoType == ImGuizmo::OPERATION::ROTATE)
				XMStoreFloat4(&objTransformation.orientation, rotation);
			if (gizmoType == ImGuizmo::OPERATION::SCALE)
				XMStoreFloat3(&objTransformation.scale, scale);

			for (auto& s : selection)
			{
				auto newTransform = selection.getTransformation(s) + objTransformation;

				if (gizmoType == ImGuizmo::OPERATION::ROTATE)
				{
					auto offCenter = newTransform.position - gizmoCenter;
					offCenter = objTransformation.orientation * offCenter;

					newTransform.position = gizmoCenter + offCenter;
				}

				if (gizmoType == ImGuizmo::OPERATION::SCALE)
				{
					auto offCenter = newTransform.position - gizmoCenter;
					offCenter = objTransformation.scale * offCenter;

					newTransform.position = gizmoCenter + offCenter;
				}

				selection.setTransformation(s, newTransform);
			}
		}

		bool wasActive = gizmoActive;
		gizmoActive = ImGuizmo::IsOver() || ImGuizmo::IsUsing();

		if (!currentlyManipulated && manipulated)
			VoxelizeSceneTask::Get().revoxelize();

		manipulated = currentlyManipulated;
	}

	if (selection.empty())
		gizmoActive = false;
}

void SelectionTool::reset()
{
}
