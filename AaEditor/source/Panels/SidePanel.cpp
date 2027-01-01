#include "SidePanel.h"
#include "SceneTreePanel.h"
#include "Editor/DebugState.h"
#include "Viewport/ViewportPanel.h"
#include "Viewport/SplineRoadTool.h"
#include "WaterPaintTool.h"
#include "ApplicationCore.h"
#include "Editor/EditorSelection.h"
#include "imgui.h"
#include "RenderCore/UpscaleTypes.h"
#include "Physics/Render/PhysicsRenderTask.h"
#include "Resources/Shader/ShaderResources.h"
#include "FrameCompositor/Tasks/SceneRenderTask.h"
#include "FrameCompositor/Tasks/VoxelizeSceneTask.h"
#include "SceneState.h"
#include "Utils/FileDialog.h"
#include "Utils/SystemUtils.h"

static WaterPaintTool* waterPaintTool;
extern std::vector<float> bikeDistances;

SidePanel::SidePanel(ApplicationCore& a, EditorSelection& sel, DebugState& st, SceneTreePanel& tree, ViewportPanel& vp)
	: app(a), selection(sel), state(st), sceneTree(tree), viewportPanel(vp)
{
	waterPaintTool = new WaterPaintTool(a, viewportPanel);
	splineRoadTool = std::make_unique<SplineRoadTool>(a, viewportPanel);
	app.updateEnvironment(sceneEnvironment);
}

SidePanel::~SidePanel() = default;

void SidePanel::updateCamera(Camera& camera)
{
	if (!cameraFollow || cameraFollowEntity == ECS::Entity{})
		return;

	const auto* transform = app.scene.GetComponent<ECS::TransformComponent>(cameraFollowEntity);
	if (!transform || !app.scene.IsAlive(cameraFollowEntity))
	{
		cameraFollow = false;
		return;
	}

	const Vector3 position = transform->transformation.position;
	Vector3 cameraPosition{};
	if (cameraFollowHeading)
	{
		const Vector3 movement = position - cameraFollowPreviousPosition;
		if (movement.LengthSquared() > 1e-6f)
		{
			cameraFollowHeadingDirection = movement;
			cameraFollowHeadingDirection.Normalize();
		}
		cameraFollowPreviousPosition = position;
		cameraPosition = position - cameraFollowHeadingDirection * 2.2f + Vector3(0, 0.6f, 0);
	}
	else
	{
		cameraPosition = position + cameraFollowOffset * cameraFollowDistance;
	}

	camera.setPosition(cameraPosition);
	camera.lookAt(position);
}

void SidePanel::drawAddComponent(ECS::Entity selectedEntity)
{
	auto componentExists = [this]<typename T>()
	{
		for (ECS::Entity entity : app.scene.Entities())
			if (app.scene.HasComponent<T>(entity))
				return true;
		return false;
	};

	const bool canAddTerrain = !componentExists.operator()<ECS::TerrainComponent>();
	const bool canAddVegetation = !componentExists.operator()<ECS::VegetationComponent>();
	const bool canAddGrass = !componentExists.operator()<ECS::GrassComponent>();
	const bool canAddInstancing = !componentExists.operator()<ECS::InstancingComponent>();
	const bool canAddRigidBody = !app.scene.HasComponent<ECS::RigidBodyComponent>(selectedEntity);
	const bool canAddCollider = !app.scene.HasComponent<ECS::ColliderComponent>(selectedEntity);
	const bool canAddWildlifeSystem = !componentExists.operator()<ECS::WildlifeSystemComponent>();
	const bool canAddSpawner = !app.scene.HasComponent<ECS::WildlifeSpawnerComponent>(selectedEntity)
		&& !app.scene.HasComponent<ECS::WildlifeSystemComponent>(selectedEntity);
	const auto* renderComponent = app.scene.GetComponent<ECS::RenderComponent>(selectedEntity);
	const bool canAddAnimation = !app.scene.HasComponent<ECS::AnimationComponent>(selectedEntity)
		&& renderComponent && renderComponent->model && renderComponent->model->skinning;

	const bool canAddComponent = canAddTerrain || canAddVegetation || canAddGrass || canAddInstancing
		|| canAddRigidBody || canAddCollider || canAddAnimation || canAddWildlifeSystem || canAddSpawner;

	ImGui::BeginDisabled(!canAddComponent);
	if (ImGui::Button("Add Component", ImVec2(-1, 0)))
		ImGui::OpenPopup("AddComponentPopup");
	ImGui::EndDisabled();

	if (!ImGui::BeginPopup("AddComponentPopup"))
		return;

	if (canAddWildlifeSystem && ImGui::Selectable("Wildlife System Component"))
		app.scene.AddComponent(selectedEntity, ECS::WildlifeSystemComponent{});
	if (canAddSpawner && ImGui::Selectable("Wildlife Spawner Component"))
		app.scene.AddComponent(selectedEntity, ECS::WildlifeSpawnerComponent{});
	if (canAddRigidBody && ImGui::Selectable("Rigid Body Component"))
		app.scene.AddComponent(selectedEntity, ECS::RigidBodyComponent{});
	if (canAddCollider && ImGui::Selectable("Collider Component"))
	{
		ECS::ColliderComponent collider;
		if (auto* renderEntity = app.entityRenderManager.getRenderEntity(selectedEntity))
		{
			collider.extents = renderEntity->getBoundingBox().Extents;
			collider.offset = renderEntity->getBoundingBox().Center;
		}
		if (auto* render = app.scene.GetComponent<ECS::RenderComponent>(selectedEntity))
			collider.model = render->model;
		app.scene.AddComponent(selectedEntity, collider);
	}
	if (canAddTerrain && ImGui::Selectable("Terrain Component"))
		app.scene.AddComponent(selectedEntity, ECS::TerrainComponent{});
	if (canAddVegetation && ImGui::Selectable("Vegetation Component"))
		app.scene.AddComponent(selectedEntity, ECS::VegetationComponent{});
	if (canAddGrass && ImGui::Selectable("Grass Component"))
		app.scene.AddComponent(selectedEntity, ECS::GrassComponent{});
	if (canAddInstancing && ImGui::Selectable("Instancing Component"))
		app.scene.AddComponent(selectedEntity, ECS::InstancingComponent{});
	if (canAddAnimation && ImGui::Selectable("Animation Component"))
	{
		ECS::AnimationComponent animation;
		if (const auto& clips = renderComponent->model->skinning->skeleton->clips; !clips.empty())
			animation.clip = clips.front().name;
		app.scene.AddComponent(selectedEntity, animation);
	}
	ImGui::EndPopup();
}

void SidePanel::drawRuntimePanel(Camera& camera)
{
	auto width = 300.f;
	//if (ImGui::CollapsingHeader("Interaction", ImGuiTreeNodeFlags_DefaultOpen))
	{
		const char* modes[] = { "Editor", "Motorbike", "Walking (1st Person)", "Walking (3rd Person)" };
		int currentMode = (int)state.interactionMode;

		ImGui::SetNextItemWidth(width);
		if (ImGui::Combo("Mode", &currentMode, modes, std::size(modes)))
		{
			state.interactionMode = (InteractionMode)currentMode;
			state.interactionModeChanged = true;
		}

		if (state.interactionMode == InteractionMode::WalkingFirstPerson || state.interactionMode == InteractionMode::WalkingThirdPerson)
			ImGui::Checkbox("Show player body", &state.showPlayerBody);
	}

	//if (ImGui::CollapsingHeader("Scene State", ImGuiTreeNodeFlags_DefaultOpen))
	{
		static char statePath[512] = "./editor-state.xml";
		ImGui::SetNextItemWidth(width);
		ImGui::InputText("File", statePath, std::size(statePath));
		ImGui::SameLine();
		if (ImGui::Button("Save"))
			SceneState::save(statePath, app, camera, sceneEnvironment);
		ImGui::SameLine();
		if (ImGui::Button("Load") && SceneState::load(statePath, app, camera, sceneEnvironment))
		{
			selection.clear();
			VoxelizeSceneTask::Get().revoxelize();
		}
	}

	if (!bikeDistances.empty())
	{
		if (bikeDistances.size() > 100)
			bikeDistances.erase(bikeDistances.begin(), bikeDistances.begin() + bikeDistances.size() - 100);

		float dmax = 0.1f;
		for (auto distance : bikeDistances)
			dmax = (std::max)(dmax, distance);

		ImGui::PlotHistogram("Histogram", bikeDistances.data(), (int)bikeDistances.size(), 0, nullptr, 0.0f, dmax, ImVec2(0, 80.0f));
	}

}

void SidePanel::draw(Camera& camera)
{
	ImGui::Begin("SidePanel");
	selection.prune();

	enum class Tab
	{
		Scene,
		World,
		Rendering,
	};
	static Tab activeTab = Tab::Scene;

	if (ImGui::BeginTabBar("SidePanelTabs"))
	{
		if (ImGui::BeginTabItem("Scene"))
		{
			activeTab = Tab::Scene;
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("World"))
		{
			activeTab = Tab::World;
			ImGui::EndTabItem();
		}
		if (ImGui::BeginTabItem("Rendering"))
		{
			activeTab = Tab::Rendering;
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}

	const float footerHeight = ImGui::GetFrameHeightWithSpacing();
	ImGui::BeginChild("SidePanelTabContent", ImVec2(0, -footerHeight));

	if (activeTab == Tab::Scene)
		ImGui::BeginChild("SceneInspectorContent", ImVec2(0, -ImGui::GetFrameHeightWithSpacing()));

	if (activeTab == Tab::Rendering)
	{
		static float frameTimes[120]{};
		static int frameTimeOffset = 0;
		static float frameTimeScale = 16.67f;
		const float currentFrameTime = ImGui::GetIO().DeltaTime * 1000.0f;
		frameTimes[frameTimeOffset] = currentFrameTime;
		frameTimeOffset = (frameTimeOffset + 1) % static_cast<int>(std::size(frameTimes));
		frameTimeScale = (std::max)(frameTimeScale, currentFrameTime);

		ImGui::PlotHistogram("##ViewportFrameTime", frameTimes, static_cast<int>(std::size(frameTimes)),
			frameTimeOffset, nullptr, 0.0f, frameTimeScale, ImVec2(-1, 22.0f));

		static const char* LimitNames[] = { "None", "Light", "Heavy" };
		ImGui::SliderInt("Limit framerate", (int*)&state.limitFrameRate, 0, 2, LimitNames[state.limitFrameRate]);
		ImGui::Text("VRAM used %uMB", GetGpuMemoryUsage());
		ImGui::Text("RAM used %uMB", GetSystemMemoryUsage());
	}

	if (activeTab == Tab::Rendering && ImGui::CollapsingHeader("Rendering", ImGuiTreeNodeFlags_DefaultOpen))
	{
		if (ImGui::Button("Reload shaders"))
			state.reloadShaders = true;

		state.wireframeChange = ImGui::Checkbox("Render wireframe", &state.wireframe);

		ImGui::Combo("DLSS", &state.DlssMode, UpscaleModeNames, std::size(UpscaleModeNames));
		ImGui::Combo("FSR", &state.FsrMode, UpscaleModeNames, std::size(UpscaleModeNames));

		static bool lowGraphics = false;
		if (ImGui::Checkbox("Low graphics", &lowGraphics))
			state.compositorDefine = { "LOW_GRAPHICS", lowGraphics };
	}

	if (activeTab == Tab::Scene)
	{
		sceneTree.draw();
		ImGui::Separator();

		if (selection.empty())
		{
			ImGui::TextDisabled("No object selected");
		}
		else
		{
			auto& selected = selection.back();
			const auto transformation = selection.getTransformation(selected);

			if (selection.size() > 1)
				ImGui::Text("%zu objects selected", selection.size());
			if (selection.isEcsEntity(selected))
			{
				auto* name = app.scene.GetComponent<ECS::NameComponent>(selected.entity);
				ImGui::SeparatorText(name ? name->name.c_str() : "Selected object");
			}
			else if (auto object = selection.getObject(selected))
				ImGui::SeparatorText(object.getName().c_str());

			ImGui::SeparatorText("Transform");
			ObjectTransformation editedTransformation = transformation;
			Vector3 rotation = transformation.orientation.ToEuler();
			rotation.x = XMConvertToDegrees(rotation.x);
			rotation.y = XMConvertToDegrees(rotation.y);
			rotation.z = XMConvertToDegrees(rotation.z);
			bool transformChanged = ImGui::DragFloat3("Position", &editedTransformation.position.x, 0.05f);
			if (ImGui::DragFloat3("Rotation", &rotation.x, 0.5f))
			{
				editedTransformation.orientation = Quaternion::CreateFromYawPitchRoll(
					XMConvertToRadians(rotation.y),
					XMConvertToRadians(rotation.x),
					XMConvertToRadians(rotation.z));
				transformChanged = true;
			}
			transformChanged |= ImGui::DragFloat3("Scale", &editedTransformation.scale.x, 0.01f);
			if (transformChanged)
				selection.setTransformation(selected, editedTransformation);

			if (auto* entity = selection.getRenderEntity(selected))
			{
				ImGui::TextDisabled("Vertices: %u", entity->geometry.vertexCount ? entity->geometry.vertexCount : entity->geometry.indexCount);
				bool voxelize = !entity->hasFlag(RenderObjectFlag::NoVoxelization);
				if (ImGui::Checkbox("Voxelize", &voxelize))
				{
					if (voxelize)
						entity->clearFlag(RenderObjectFlag::NoVoxelization);
					else
						entity->setFlag(RenderObjectFlag::NoVoxelization);
					VoxelizeSceneTask::Get().revoxelize();
				}
			}
		}
	}

	if (activeTab == Tab::Scene && !selection.empty() && ImGui::CollapsingHeader("Material"))
	{
		auto& selected = selection.back();
		auto* entity = selection.getRenderEntity(selected);
		auto* material = entity ? entity->material : nullptr;

		if (material)
		{
			auto showParamEdit = [entity](const ResourcesInfo::ParamInfo& param)
				{
					if (param.type == D3D_SVT_FLOAT)
					{
						UINT floatCount = param.size / sizeof(float);
						float values[4]{};
						entity->GetMaterialParam(param.name, values);

						bool changed = false;
						if (floatCount == 1)
							changed = ImGui::DragFloat(param.name.c_str(), values, 0.01f);
						else if (floatCount == 2)
							changed = ImGui::DragFloat2(param.name.c_str(), values, 0.01f);
						else if (floatCount == 3 && param.name.size() >= 5 && param.name.compare(param.name.size() - 5, 5, "Color") == 0)
							changed = ImGui::ColorEdit3(param.name.c_str(), values);
						else if (floatCount == 3)
							changed = ImGui::DragFloat3(param.name.c_str(), values, 0.01f);
						else if (floatCount == 4)
							changed = ImGui::DragFloat4(param.name.c_str(), values, 0.01f);

						if (changed)
							entity->Material().setParam(param.name, values, param.size);
					}
					else if (param.type == D3D_SVT_UINT)
					{
						UINT uintCount = param.size / sizeof(UINT);
						UINT values[4]{};
						entity->GetMaterialParam(param.name, values);

						bool changed = false;
						if (uintCount == 1)
							changed = ImGui::DragInt(param.name.c_str(), (int*)values);
						else if (uintCount == 2)
							changed = ImGui::DragInt2(param.name.c_str(), (int*)values);
						else if (uintCount == 3)
							changed = ImGui::DragInt3(param.name.c_str(), (int*)values);
						else if (uintCount == 4)
							changed = ImGui::DragInt4(param.name.c_str(), (int*)values);

						if (changed)
							entity->Material().setParam(param.name, values, param.size);
					}
				};

			auto& params = material->GetParamsBuffer();

			std::unordered_set<std::string> shownParams;

			for (auto& param : params)
			{
				shownParams.insert(param.name);
				showParamEdit(param);
			}

// 			if (entity->materialOverride)
// 				for (auto& edit : entity->materialOverride->params)
// 				{
// 					if (shownParams.find(edit.name) == shownParams.end())
// 					{
// 						shownParams.insert(edit.name);
// 						showParamEdit(ResourcesInfo::ParamInfo{ edit.name, "", edit.sizeBytes});
// 					}
// 				}

			for (auto& [name, values] : material->GetBase()->GetDefaultParams())
			{
				if (shownParams.find(name) == shownParams.end())
				{
					shownParams.insert(name);
					showParamEdit(ResourcesInfo::ParamInfo{ name, "", (UINT)(values.size() * sizeof(float)), {}, D3D_SVT_FLOAT });
				}
			}
		}
	}

	if (!selection.empty() && selection.isEcsEntity(selection.back()))
	{
		const ECS::Entity selectedEntity = selection.back().entity;
		if (auto* rigidBody = app.scene.GetComponent<ECS::RigidBodyComponent>(selectedEntity))
		{
			if (activeTab == Tab::Scene && ImGui::CollapsingHeader("Rigid Body Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				const char* motionTypes[] = { "Static", "Kinematic", "Dynamic" };
				int motionType = static_cast<int>(rigidBody->motionType);
				bool changed = ImGui::Combo("Motion type", &motionType, motionTypes, static_cast<int>(std::size(motionTypes)));
				if (changed)
				{
					rigidBody->motionType = static_cast<ECS::PhysicsMotionType>(motionType);
					if (rigidBody->motionType == ECS::PhysicsMotionType::Dynamic && rigidBody->mass <= 0.0f)
						rigidBody->mass = 1.0f;
				}
				changed |= ImGui::DragFloat("Mass", &rigidBody->mass, 0.05f, 0.01f, 10000.0f);
				changed |= ImGui::SliderFloat("Friction", &rigidBody->friction, 0.0f, 1.0f);
				changed |= ImGui::SliderFloat("Restitution", &rigidBody->restitution, 0.0f, 1.0f);
				changed |= ImGui::DragFloat("Linear damping", &rigidBody->linearDamping, 0.01f, 0.0f, 10.0f);
				changed |= ImGui::DragFloat("Angular damping", &rigidBody->angularDamping, 0.01f, 0.0f, 10.0f);
				if (changed)
					app.scene.NotifyComponentChanged<ECS::RigidBodyComponent>(selectedEntity);

				if (ImGui::Button("Remove Rigid Body Component"))
					app.scene.RemoveComponent<ECS::RigidBodyComponent>(selectedEntity);
			}
		}

		if (auto* collider = app.scene.GetComponent<ECS::ColliderComponent>(selectedEntity))
		{
			if (activeTab == Tab::Scene && ImGui::CollapsingHeader("Collider Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				const char* colliderTypes[] = { "Box", "Sphere", "Cylinder", "Convex", "Mesh" };
				int colliderType = static_cast<int>(collider->type);
				bool changed = ImGui::Combo("Shape", &colliderType, colliderTypes, static_cast<int>(std::size(colliderTypes)));
				if (changed)
				{
					collider->type = static_cast<ECS::ColliderType>(colliderType);
					if ((collider->type == ECS::ColliderType::Convex || collider->type == ECS::ColliderType::Mesh) && !collider->model)
						if (auto* render = app.scene.GetComponent<ECS::RenderComponent>(selectedEntity))
							collider->model = render->model;
				}

				if (collider->type == ECS::ColliderType::Box)
					changed |= ImGui::DragFloat3("Extents", &collider->extents.x, 0.05f, 0.01f, 10000.0f);
				if (collider->type == ECS::ColliderType::Sphere || collider->type == ECS::ColliderType::Cylinder)
					changed |= ImGui::DragFloat("Radius", &collider->radius, 0.05f, 0.01f, 10000.0f);
				if (collider->type == ECS::ColliderType::Cylinder)
					changed |= ImGui::DragFloat("Height", &collider->height, 0.05f, 0.01f, 10000.0f);
				changed |= ImGui::DragFloat3("Offset", &collider->offset.x, 0.05f);
				if (changed)
					app.scene.NotifyComponentChanged<ECS::ColliderComponent>(selectedEntity);

				if (ImGui::Button("Remove Collider Component"))
					app.scene.RemoveComponent<ECS::ColliderComponent>(selectedEntity);
			}
		}

		if (auto* water = app.scene.GetComponent<ECS::WaterComponent>(selectedEntity))
		{
			if (activeTab == Tab::World && ImGui::CollapsingHeader("Selected water", ImGuiTreeNodeFlags_DefaultOpen))
			{
				bool changed = ImGui::Checkbox("Update simulation", &water->updateSimulation);
				changed |= ImGui::Checkbox("Update LOD", &water->updateLod);
				if (changed)
					app.scene.NotifyComponentChanged<ECS::WaterComponent>(selectedEntity);

				auto* transform = app.scene.GetComponent<ECS::TransformComponent>(selectedEntity);
				if (transform)
				{
					float level = transform->transformation.position.y;
					if (ImGui::DragFloat("Water level", &level, 1.0f))
					{
						transform->transformation.position.y = level;
						app.scene.NotifyComponentChanged<ECS::TransformComponent>(selectedEntity);
					}
				}
				static ECS::Entity pathEntity{};
				if (pathEntity != selectedEntity)
				{
					pathEntity = selectedEntity;
				}

				static AsyncFileDialogResult pathDialog;

				if (ImGui::Button("Load height texture"))
				{
					if (!pathDialog.valid())
					{
						char dir[MAX_PATH];
						GetCurrentDirectoryA(MAX_PATH, dir);
						pathDialog = ShowOpenFileDialogAsync("Load height texture", "*.*", dir);
					}
				}

				if (pathDialog.valid() && pathDialog.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
				{
					if (auto path = pathDialog.get())
						app.waterSystem.setHeightTexture(*path);

					pathDialog = {};
				}

				ImGui::SameLine();
				if (ImGui::Button("Flat height"))
					app.waterSystem.setHeightTexture("");
				float minHeight = water->minimumHeightOffset;
				float maxHeight = water->maximumHeightOffset;
				bool rangeChanged = ImGui::DragFloat("Minimum height offset", &minHeight, 0.5f);
				rangeChanged |= ImGui::DragFloat("Maximum height offset", &maxHeight, 0.5f);
				if (rangeChanged)
					app.waterSystem.setHeightRange(minHeight, maxHeight);
				ImGui::TextDisabled("Texture red channel maps from minimum to maximum, relative to water level.");

				if (ImGui::Button("Remove Water Component"))
					app.scene.RemoveComponent<ECS::WaterComponent>(selectedEntity);
			}
		}

		if (auto* terrain = app.scene.GetComponent<ECS::TerrainComponent>(selectedEntity))
		{
			if (activeTab == Tab::World && ImGui::CollapsingHeader("Terrain Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update LOD", &terrain->updateLod))
					app.scene.NotifyComponentChanged<ECS::TerrainComponent>(selectedEntity);

				if (ImGui::Button("Remove Terrain Component"))
					app.scene.RemoveComponent<ECS::TerrainComponent>(selectedEntity);
			}
		}

		if (auto* vegetation = app.scene.GetComponent<ECS::VegetationComponent>(selectedEntity))
		{
			if (activeTab == Tab::World && ImGui::CollapsingHeader("Vegetation Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update vegetation", &vegetation->updating))
					app.scene.NotifyComponentChanged<ECS::VegetationComponent>(selectedEntity);

				if (ImGui::Button("Remove Vegetation Component"))
					app.scene.RemoveComponent<ECS::VegetationComponent>(selectedEntity);
			}
		}

		if (auto* grass = app.scene.GetComponent<ECS::GrassComponent>(selectedEntity))
		{
			if (activeTab == Tab::World && ImGui::CollapsingHeader("Grass Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update grass", &grass->updating))
					app.scene.NotifyComponentChanged<ECS::GrassComponent>(selectedEntity);

				if (ImGui::Button("Remove Grass Component"))
					app.scene.RemoveComponent<ECS::GrassComponent>(selectedEntity);
			}
		}

		if (auto* instancing = app.scene.GetComponent<ECS::InstancingComponent>(selectedEntity))
		{
			if (activeTab == Tab::World && ImGui::CollapsingHeader("Instancing Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update instances", &instancing->updating))
					app.scene.NotifyComponentChanged<ECS::InstancingComponent>(selectedEntity);

				if (ImGui::Button("Remove Instancing Component"))
					app.scene.RemoveComponent<ECS::InstancingComponent>(selectedEntity);
			}
		}

		if (auto* animation = app.scene.GetComponent<ECS::AnimationComponent>(selectedEntity))
		{
			if (activeTab == Tab::Scene && ImGui::CollapsingHeader("Animation Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				bool changed = false;
				auto* animator = app.animationSystem.getAnimator(selectedEntity);
				if (animator)
				{
					if (ImGui::BeginCombo("Clip", animation->clip.empty() ? "<none>" : animation->clip.c_str()))
					{
						if (ImGui::Selectable("<none>", animation->clip.empty()))
						{
							animation->clip.clear();
							changed = true;
						}
						for (const auto& clip : animator->getAsset().clips)
						{
							if (ImGui::Selectable(clip.name.c_str(), clip.name == animation->clip))
							{
								animation->clip = clip.name;
								changed = true;
							}
						}
						ImGui::EndCombo();
					}
				}
				else
					ImGui::TextDisabled("Render model has no skeleton");

				changed |= ImGui::Checkbox("Loop", &animation->loop);
				changed |= ImGui::DragFloat("Speed", &animation->speed, 0.01f, 0.0f, 10.0f);
				changed |= ImGui::DragFloat("Cross-fade", &animation->crossFadeDuration, 0.01f, 0.0f, 5.0f);

				if (animator && !animator->getAsset().clips.empty() && ImGui::TreeNode("Clip speeds"))
				{
					for (const auto& clip : animator->getAsset().clips)
					{
						float clipSpeed = AnimationSystem::getClipSpeed(*animation, clip.name);
						if (ImGui::DragFloat(clip.name.c_str(), &clipSpeed, 0.01f, 0.0f, 10.0f))
						{
							if (clipSpeed == 1.0f)
							{
								if (auto it = animation->clipSpeeds.find(clip.name); it != animation->clipSpeeds.end())
									animation->clipSpeeds.erase(it);
							}
							else
								animation->clipSpeeds[clip.name] = clipSpeed;
							changed = true;
						}
					}
					ImGui::TreePop();
				}

				if (changed)
					app.scene.NotifyComponentChanged<ECS::AnimationComponent>(selectedEntity);

				if (ImGui::Button("Remove Animation Component"))
					app.scene.RemoveComponent<ECS::AnimationComponent>(selectedEntity);
			}
		}

		if (auto* t = app.scene.GetComponent<ECS::TransformComponent>(selectedEntity))
		{
			if (activeTab == Tab::Scene && ImGui::CollapsingHeader("Camera follow"))
			{
				const bool selectionChanged = cameraFollow && cameraFollowEntity != selectedEntity;
				if (selectionChanged)
				{
					cameraFollow = false;
					camera.restoreYawPitchFromDirection();
				}

				if (ImGui::Checkbox("Follow", &cameraFollow))
				{
					if (cameraFollow)
					{
						cameraFollowEntity = selectedEntity;
						cameraFollowPreviousPosition = t->transformation.position;
						cameraFollowHeadingDirection = Vector3(0, 0, 1);
					}
					else
						camera.restoreYawPitchFromDirection();
				}

				if (cameraFollow)
				{
					cameraFollowEntity = selectedEntity;

					const auto* wildlifeStorage = app.scene.FindStorage<ECS::WildlifeSystemComponent>();
					if (wildlifeStorage && !wildlifeStorage->Entities().empty())
					{
						if (auto* wildlife = app.scene.GetComponent<ECS::WildlifeSystemComponent>(wildlifeStorage->Entities().front()))
							wildlife->settings.bird.spookDistance = 0;
					}

					ImGui::Checkbox("Heading", &cameraFollowHeading);
					if (!cameraFollowHeading)
					{
						if (ImGui::DragFloat3("Direction", &cameraFollowOffset.x, 0.01f, -1.0f, 1.0f))
							cameraFollowOffset.Normalize();

						ImGui::DragFloat("Distance", &cameraFollowDistance, 0.5f, 1.0f);
					}
				}
			}
		}

		if (auto* wildlife = app.scene.GetComponent<ECS::WildlifeSystemComponent>(selectedEntity))
		{
			if (activeTab == Tab::Scene && ImGui::CollapsingHeader("Wildlife System Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				auto populationEdit = [](WildlifeSpawnSettings& rules)
				{
					ImGui::Checkbox("Spawn around camera", &rules.enabled);
					ImGui::DragInt("Max count", &rules.maxCount, 0.2f, 0, 500);
					ImGui::DragFloatRange2("Spawn distance", &rules.minSpawnDistance, &rules.maxSpawnDistance, 0.5f, 0.0f, 500.0f);
					ImGui::DragFloat("Despawn distance", &rules.despawnDistance, 0.5f, 1.0f, 600.0f);
					ImGui::DragFloat("Spawn interval", &rules.spawnInterval, 0.01f, 0.0f, 30.0f);
				};

				auto& butterfly = wildlife->settings.butterfly;
				ImGui::PushID("Butterfly");
				ImGui::SeparatorText("Butterfly");
				populationEdit(butterfly.spawn);
				ImGui::DragFloatRange2("Wingspan", &butterfly.minWingspan, &butterfly.maxWingspan, 0.005f, 0.02f, 2.0f);
				ImGui::DragFloatRange2("Height above ground", &butterfly.minHeight, &butterfly.maxHeight, 0.05f, 0.1f, 10.0f);
				ImGui::DragFloat("Orbit radius", &butterfly.orbitRadius, 0.02f, 0.0f, 10.0f);
				ImGui::PopID();

				auto& bird = wildlife->settings.bird;
				ImGui::PushID("Bird");
				ImGui::SeparatorText("Bird");
				populationEdit(bird.spawn);
				ImGui::DragFloat("Scale", &bird.scale, 0.005f, 0.01f, 5.0f);
				ImGui::SliderFloat("Flying spawn chance", &bird.flyingSpawnChance, 0.0f, 1.0f);
				ImGui::DragFloatRange2("Flight height", &bird.minFlightHeight, &bird.maxFlightHeight, 0.2f, 2.0f, 200.0f);
				ImGui::SliderFloat("Landing chance", &bird.landChance, 0.0f, 1.0f);
				ImGui::DragFloatRange2("Ground time", &bird.minGroundTime, &bird.maxGroundTime, 0.5f, 1.0f, 300.0f);
				ImGui::DragFloat("Spook distance", &bird.spookDistance, 0.1f, 0.0f, 100.0f);
				ImGui::PopID();

				if (ImGui::Button("Remove Wildlife System Component"))
					app.scene.RemoveComponent<ECS::WildlifeSystemComponent>(selectedEntity);
			}
		}

		if (auto* spawner = app.scene.GetComponent<ECS::WildlifeSpawnerComponent>(selectedEntity))
		{
			if (activeTab == Tab::Scene && ImGui::CollapsingHeader("Wildlife Spawner Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				int type = static_cast<int>(spawner->type);
				if (ImGui::Combo("Species", &type, WildlifeTypeNames, static_cast<int>(std::size(WildlifeTypeNames))))
					spawner->type = static_cast<WildlifeType>(type);
				ImGui::DragInt("Count", &spawner->count, 0.1f, 0, 200);
				ImGui::DragFloat("Radius", &spawner->radius, 0.1f, 0.0f, 200.0f);

				if (ImGui::Button("Remove Wildlife Spawner Component"))
					app.scene.RemoveComponent<ECS::WildlifeSpawnerComponent>(selectedEntity);
			}
		}

	}

	if (activeTab == Tab::World && ImGui::CollapsingHeader("Wildlife"))
	{
		for (int i = 0; i < static_cast<int>(WildlifeType::Count); i++)
		{
			const auto type = static_cast<WildlifeType>(i);
			const std::string label = std::string("Place ") + WildlifeTypeNames[i] + " spawner";
			if (ImGui::Button(label.c_str()))
			{
				const float distance = type == WildlifeType::Bird ? 15.0f : 6.0f;
				app.wildlifeSystem.createSpawner(type, camera.getPosition() + camera.getCameraDirection() * distance);
			}
			ImGui::SameLine();
			ImGui::Text("%zu alive (%zu active)", app.wildlifeSystem.getCount(type), app.wildlifeSystem.getActiveCount(type));
		}
		ImGui::TextDisabled("Population settings are on the Wildlife entity.");
	}

	if (activeTab == Tab::Rendering && ImGui::CollapsingHeader("Defines"))
	{
		auto knownDefines = app.resources.shaders.getKnownDefines();
		auto setDefines = app.resources.shaderDefines.getDefines();

		for (const auto& value : knownDefines)
		{
			bool isActive = setDefines.contains(value);

			if (ImGui::Checkbox(value.c_str(), &isActive))
			{
				app.resources.shaderDefines.setDefine(value, isActive);
			}
		}
	}

	if (activeTab == Tab::World && ImGui::CollapsingHeader("Water"))
	{
		if (ImGui::Button("Draw water plane"))
			viewportPanel.beginWaterDrawing();

		bool waterPaintActive = viewportPanel.getActiveTool() == waterPaintTool;
		if (ImGui::Checkbox("Water paint mode", &waterPaintActive))
			viewportPanel.setActiveTool(waterPaintActive ? waterPaintTool : nullptr);

		if (waterPaintActive)
		{
			const char* modeLabel = waterPaintTool->getMode() == WaterPaintTool::Mode::Add ? "Add" : "Remove";
			ImGui::Text("  Mode: %s", modeLabel);
		}
	}

	if (activeTab == Tab::World && ImGui::CollapsingHeader("Spline roads"))
	{
		splineRoadSection.draw(*splineRoadTool, viewportPanel);
	}

	if (activeTab == Tab::Rendering && ImGui::CollapsingHeader("VGI"))
	{
		vgiSection.draw(app, state);
	}

	if (activeTab == Tab::Rendering && ImGui::CollapsingHeader("Debug views"))
	{
		static bool debugLod = false;
		if (ImGui::Checkbox("Debug terrain LOD", &debugLod))
			app.resources.shaderDefines.setDefine("GRID_LOD_DEBUG", debugLod);

		static bool debugIndex = false;
		if (ImGui::Checkbox("Debug terrain grid index", &debugIndex))
			app.resources.shaderDefines.setDefine("GRID_INDEX_DEBUG", debugIndex);

		static bool debugVegIndex = false;
		if (ImGui::Checkbox("Debug vegetation index", &debugVegIndex))
			app.resources.shaderDefines.setDefine("CHUNK_DEBUG_COLOR", debugVegIndex);

		const char* viewId[] = {
			"Default",
			"ShadowCascade0",
			"ShadowCascade1",
			"ShadowCascade2",
			"ShadowCascade3",
		};
		const RenderViewId viewIdValues[] = {
			RenderViewId_Default,
			RenderViewId_ShadowCascade0,
			RenderViewId_ShadowCascade1,
			RenderViewId_ShadowCascade2,
			RenderViewId_ShadowCascade3,
		};
		static int viewIdIdx = 0;
		if (ImGui::Combo("Draw view", &viewIdIdx, viewId, std::size(viewId)))
			((SceneRenderTask*)app.compositor->getTask("SceneRender"))->setViewOverride(viewIdValues[viewIdIdx]);
	}

	if (activeTab == Tab::World && ImGui::CollapsingHeader("Physics"))
	{
		static bool updatePhysics = true;
		if (ImGui::Checkbox("Update physics", &updatePhysics))
			app.physicsMgr.enableUpdate(updatePhysics);

		const char* physicsDraw[] = {
			"Off",
			"Wireframe",
			"Solid"
		};
		static int physicsDrawIdx = 0;
		if (ImGui::Combo("Draw physics", &physicsDrawIdx, physicsDraw, std::size(physicsDraw)))
		{
			state.wireframePhysicsChange = physicsDrawIdx;
		}

		if (ImGui::Button("Big physics"))
			app.physicsMgr.test();
	}

	if (activeTab == Tab::Rendering && ImGui::CollapsingHeader("Texture view"))
	{
		textureOverlaySection.draw();
	}

	if (activeTab == Tab::World && ImGui::CollapsingHeader("Sky"))
	{
		skySection.draw(app, sceneEnvironment);
	}

	if (activeTab == Tab::Scene)
	{
		ImGui::EndChild();
		if (!selection.empty() && selection.isEcsEntity(selection.back()))
			drawAddComponent(selection.back().entity);
		else
		{
			ImGui::BeginDisabled();
			ImGui::Button("Add Component", ImVec2(-1, 0));
			ImGui::EndDisabled();
		}
	}

	ImGui::EndChild();
	ImGui::Separator();
	if (selection.empty())
		ImGui::TextDisabled("No selection");
	else if (selection.size() > 1)
		ImGui::Text("%zu objects selected", selection.size());
	else
	{
		const auto& selected = selection.back();
		std::string selectedName = "Unnamed";
		if (selection.isEcsEntity(selected))
		{
			if (auto* name = app.scene.GetComponent<ECS::NameComponent>(selected.entity))
				selectedName = name->name;
		}
		else if (auto object = selection.getObject(selected))
			selectedName = object.getName();
		ImGui::Text("Selected: %s", selectedName.c_str());
	}

	ImGui::End();
}
