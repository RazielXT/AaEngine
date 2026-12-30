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

static WaterPaintTool* waterPaintTool;

SidePanel::SidePanel(ApplicationCore& a, EditorSelection& sel, DebugState& st, SceneTreePanel& tree, ViewportPanel& vp)
	: app(a), selection(sel), state(st), sceneTree(tree), viewportPanel(vp)
{
	waterPaintTool = new WaterPaintTool(a, viewportPanel);
	splineRoadTool = std::make_unique<SplineRoadTool>(a, viewportPanel);
	app.updateEnvironment(sceneEnvironment);
}

SidePanel::~SidePanel() = default;

void SidePanel::draw(Camera& camera)
{
	ImGui::Begin("SidePanel");
	selection.prune();

	if (ImGui::CollapsingHeader("Rendering", ImGuiTreeNodeFlags_DefaultOpen))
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

	if (ImGui::CollapsingHeader("Scene State"))
	{
		static char statePath[512] = "./editor-state.xml";
		ImGui::InputText("File", statePath, std::size(statePath));
		if (ImGui::Button("Save"))
			SceneState::save(statePath, app, camera, sceneEnvironment);
		ImGui::SameLine();
		if (ImGui::Button("Load") && SceneState::load(statePath, app, camera, sceneEnvironment))
		{
			selection.clear();
			VoxelizeSceneTask::Get().revoxelize();
		}
	}

	if (ImGui::CollapsingHeader("Scene"))
	{
		if (ImGui::Button("Draw water plane"))
			viewportPanel.beginWaterDrawing();
		sceneTree.draw();

		if (!selection.empty())
		{
			ImGui::Text("Selected count %d", selection.size());

			auto& selected = selection.back();
			if (selection.isEcsEntity(selected))
			{
				auto* name = app.scene.GetComponent<ECS::NameComponent>(selected.entity);
				ImGui::Text("Entity %u:%u", selected.entity.index, selected.entity.generation);
				ImGui::Text("Entity name %s", name ? name->name.c_str() : "");
			}
			else if (auto object = selection.getObject(selected))
			{
				ImGui::Text("ObjectId %#010x", object.id.value);
				ImGui::Text("Entity name %s", object.getName().c_str());
			}
			auto objTransformation = selection.getTransformation(selected);
			ImGui::Text("Entity pos %f %f %f", objTransformation.position.x, objTransformation.position.y, objTransformation.position.z);
			if (auto* entity = selection.getRenderEntity(selected))
			{
				ImGui::Text("Entity vertex count %d", entity->geometry.vertexCount ? entity->geometry.vertexCount : entity->geometry.indexCount);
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

	if (ImGui::CollapsingHeader("Material") && !selection.empty())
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
			if (ImGui::CollapsingHeader("Rigid Body Component", ImGuiTreeNodeFlags_DefaultOpen))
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
			if (ImGui::CollapsingHeader("Collider Component", ImGuiTreeNodeFlags_DefaultOpen))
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
			if (ImGui::CollapsingHeader("Water Component", ImGuiTreeNodeFlags_DefaultOpen))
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
			if (ImGui::CollapsingHeader("Terrain Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update LOD", &terrain->updateLod))
					app.scene.NotifyComponentChanged<ECS::TerrainComponent>(selectedEntity);

				if (ImGui::Button("Remove Terrain Component"))
					app.scene.RemoveComponent<ECS::TerrainComponent>(selectedEntity);
			}
		}

		if (auto* vegetation = app.scene.GetComponent<ECS::VegetationComponent>(selectedEntity))
		{
			if (ImGui::CollapsingHeader("Vegetation Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update vegetation", &vegetation->updating))
					app.scene.NotifyComponentChanged<ECS::VegetationComponent>(selectedEntity);

				if (ImGui::Button("Remove Vegetation Component"))
					app.scene.RemoveComponent<ECS::VegetationComponent>(selectedEntity);
			}
		}

		if (auto* grass = app.scene.GetComponent<ECS::GrassComponent>(selectedEntity))
		{
			if (ImGui::CollapsingHeader("Grass Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update grass", &grass->updating))
					app.scene.NotifyComponentChanged<ECS::GrassComponent>(selectedEntity);

				if (ImGui::Button("Remove Grass Component"))
					app.scene.RemoveComponent<ECS::GrassComponent>(selectedEntity);
			}
		}

		if (auto* instancing = app.scene.GetComponent<ECS::InstancingComponent>(selectedEntity))
		{
			if (ImGui::CollapsingHeader("Instancing Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				if (ImGui::Checkbox("Update instances", &instancing->updating))
					app.scene.NotifyComponentChanged<ECS::InstancingComponent>(selectedEntity);

				if (ImGui::Button("Remove Instancing Component"))
					app.scene.RemoveComponent<ECS::InstancingComponent>(selectedEntity);
			}
		}

		if (auto* animation = app.scene.GetComponent<ECS::AnimationComponent>(selectedEntity))
		{
			if (ImGui::CollapsingHeader("Animation Component", ImGuiTreeNodeFlags_DefaultOpen))
			{
				bool changed = false;
				if (auto* animator = app.animationSystem.getAnimator(selectedEntity))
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
				if (changed)
					app.scene.NotifyComponentChanged<ECS::AnimationComponent>(selectedEntity);

				if (ImGui::Button("Remove Animation Component"))
					app.scene.RemoveComponent<ECS::AnimationComponent>(selectedEntity);
			}
		}

		if (auto* t = app.scene.GetComponent<ECS::TransformComponent>(selectedEntity))
		{
			static bool follow = false;
			static auto lastEntity = selectedEntity;

			if (lastEntity != selectedEntity)
			{
				follow = false;
				lastEntity = selectedEntity;
			}

			if (ImGui::CollapsingHeader("Camera follow"))
			{
				if (ImGui::Checkbox("Follow", &follow) && !follow)
					camera.restoreYawPitchFromDirection();

				if (follow)
				{
					if (auto* s = app.scene.GetComponent<ECS::WildlifeSystemComponent>(selectedEntity))
						s->settings.bird.spookDistance = 0;

					static bool heading = false;
					ImGui::Checkbox("Heading", &heading);

					const Vector3 p = t->transformation.position;
					Vector3 cam{};

					if (heading)
					{
						static Vector3 prev = p;
						static Vector3 heading(0, 0, 1);
						if ((p - prev).LengthSquared() > 1e-6f) { heading = p - prev; heading.Normalize(); }
						prev = p;
						cam = p + heading * -2.2f + Vector3(0, 0.6f, 0);
					}
					else
					{
						static Vector3 offset(0, 1, 0);
						if (ImGui::DragFloat3("Direction", &offset.x, 0.01f, -1.0f, 1.0f))
							offset.Normalize();

						static float distance = 2.0f;
						ImGui::DragFloat("Distance", &distance);

						cam = p + offset * distance;
					}

					camera.setPosition(cam);
					camera.lookAt(p);
				}
			}
		}

		if (auto* wildlife = app.scene.GetComponent<ECS::WildlifeSystemComponent>(selectedEntity))
		{
			if (ImGui::CollapsingHeader("Wildlife System Component", ImGuiTreeNodeFlags_DefaultOpen))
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
			if (ImGui::CollapsingHeader("Wildlife Spawner Component", ImGuiTreeNodeFlags_DefaultOpen))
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
		if ((canAddTerrain || canAddVegetation || canAddGrass || canAddInstancing || canAddRigidBody || canAddCollider || canAddAnimation
			|| canAddWildlifeSystem || canAddSpawner)
			&& ImGui::CollapsingHeader("Add Component"))
		{
			if (canAddWildlifeSystem && ImGui::Button("Wildlife System Component"))
				app.scene.AddComponent(selectedEntity, ECS::WildlifeSystemComponent{});
			if (canAddSpawner && ImGui::Button("Wildlife Spawner Component"))
				app.scene.AddComponent(selectedEntity, ECS::WildlifeSpawnerComponent{});
			if (canAddRigidBody && ImGui::Button("Rigid Body Component"))
				app.scene.AddComponent(selectedEntity, ECS::RigidBodyComponent{});
			if (canAddCollider && ImGui::Button("Collider Component"))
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
			if (canAddTerrain && ImGui::Button("Terrain Component"))
				app.scene.AddComponent(selectedEntity, ECS::TerrainComponent{});
			if (canAddVegetation && ImGui::Button("Vegetation Component"))
				app.scene.AddComponent(selectedEntity, ECS::VegetationComponent{});
			if (canAddGrass && ImGui::Button("Grass Component"))
				app.scene.AddComponent(selectedEntity, ECS::GrassComponent{});
			if (canAddInstancing && ImGui::Button("Instancing Component"))
				app.scene.AddComponent(selectedEntity, ECS::InstancingComponent{});
			if (canAddAnimation && ImGui::Button("Animation Component"))
			{
				ECS::AnimationComponent animation;
				if (const auto& clips = renderComponent->model->skinning->skeleton->clips; !clips.empty())
					animation.clip = clips.front().name;
				app.scene.AddComponent(selectedEntity, animation);
			}
		}
	}

	if (ImGui::CollapsingHeader("Wildlife"))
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

	if (ImGui::CollapsingHeader("Defines"))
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

	if (ImGui::CollapsingHeader("Terrain"))
	{
		static bool debugLod = false;
		if (ImGui::Checkbox("Debug LOD", &debugLod))
		{
			app.resources.shaderDefines.setDefine("GRID_LOD_DEBUG", debugLod);
		}

		static bool debugIndex = false;
		if (ImGui::Checkbox("Debug grid Index", &debugIndex))
		{
			app.resources.shaderDefines.setDefine("GRID_INDEX_DEBUG", debugIndex);
		}

		static bool debugVegIndex = false;
		if (ImGui::Checkbox("Debug vegetation Index", &debugVegIndex))
		{
			app.resources.shaderDefines.setDefine("CHUNK_DEBUG_COLOR", debugVegIndex);
		}
		
		bool waterPaintActive = viewportPanel.getActiveTool() == waterPaintTool;
		if (ImGui::Checkbox("Water paint mode", &waterPaintActive))
		{
			viewportPanel.setActiveTool(waterPaintActive ? waterPaintTool : nullptr);
		}

		if (waterPaintActive)
		{
			const char* modeLabel = waterPaintTool->getMode() == WaterPaintTool::Mode::Add ? "Add" : "Remove";
			ImGui::Text("  Mode: %s", modeLabel);
		}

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
		{
			((SceneRenderTask*)app.compositor->getTask("SceneRender"))->setViewOverride(viewIdValues[viewIdIdx]);
		}
	}

	if (ImGui::CollapsingHeader("Spline roads"))
	{
		splineRoadSection.draw(*splineRoadTool, viewportPanel);
	}

	if (ImGui::CollapsingHeader("VGI"))
	{
		vgiSection.draw(app, state);
	}

	if (ImGui::CollapsingHeader("Physics"))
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

	if (ImGui::CollapsingHeader("Texture overlay"))
	{
		textureOverlaySection.draw();
	}

	if (ImGui::CollapsingHeader("Sky"))
	{
		skySection.draw(app, sceneEnvironment);
	}

	if (ImGui::CollapsingHeader("Interaction"))
	{
		const char* modes[] = { "Editor", "Motorbike", "Walking (1st Person)", "Walking (3rd Person)" };
		int currentMode = (int)state.interactionMode;

		if (ImGui::Combo("Mode", &currentMode, modes, std::size(modes)))
		{
			state.interactionMode = (InteractionMode)currentMode;
			state.interactionModeChanged = true;
		}

		if (state.interactionMode == InteractionMode::WalkingFirstPerson || state.interactionMode == InteractionMode::WalkingThirdPerson)
		{
			ImGui::Checkbox("Show player body", &state.showPlayerBody);
		}
	}

	ImGui::End();
}
