#include "InputHandler.h"
#include "App/TargetWindow.h"
#include "FreeCamera.h"
#include "FollowCamera.h"
#include "FirstPersonCamera.h"
#include "ApplicationCore.h"
#include <shellscalingapi.h>
#include "Editor/Editor.h"
#include "Utils/ColorUtils.h"
#include "imgui.h"
#include "Physics/Render/PhysicsRenderTask.h"
#include "Objects/Vehicle/JoltMotorcycle.h"
#include "Objects/Vehicle/ArcadeMotorcycle.h"
#include "Objects/PlayerBody.h"
#include "Objects/BodyVisual/PlayerBodyVisual.h"

// Forward declare message handler from imgui_impl_win32.cpp
extern LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

class ApplicationObject : public InputListener, public ViewportListener
{
public:

	ApplicationObject(HINSTANCE hInstance) : app(renderPanelViewport), editorUi(app, renderPanelViewport)
	{
		window = std::make_unique<TargetWindow>("AaEngine", hInstance, 1800, 1080, false);

		InputHandler::registerWindow(window->getHwnd());

		editorUi.initializeUi(*window);

		window->eventHandler = [](HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) -> bool
			{
				ImGui_ImplWin32_WndProcHandler(hwnd, message, wParam, lParam);

				return InputHandler::handleMessage(message, wParam, lParam);
			};

		window->listeners.push_back(this);

		ApplicationCore::InitParams params;
		params.compositor.renderToBackbuffer = false;
		app.initialize(*window, params);

		editorUi.initializeRenderer(app.compositor->getColorSpace().outputFormat);

		camera.setPosition(XMFLOAT3(0, 0, 0));
		camera.lookAt(Vector3(0, -1, 0));

		activeCameraHandler = std::make_unique<FreeCamera>(camera);
		activeCameraHandler->activate(renderPanelViewport);

		app.loadScene();
	}

	~ApplicationObject()
	{
		editorUi.deinit();
	}

	bool isPlayMode() const
	{
		return editorUi.state.interactionMode != InteractionMode::Editor;
	}

	bool isWalkingMode() const
	{
		return editorUi.state.interactionMode == InteractionMode::WalkingFirstPerson
			|| editorUi.state.interactionMode == InteractionMode::WalkingThirdPerson;
	}

	void start()
	{
		app.beginRendering([this](float timeSinceLastFrame)
			{
				handleModeChange();
				updateDebugState();

				if (isPlayMode())
					InputHandler::consumeInput(*this);
				else
					editorUi.isRendererActive() ? InputHandler::consumeInput(*this) : InputHandler::clearInput();

				if (motorcycle)
					motorcycle->update(timeSinceLastFrame);

				if (playerBody && walkCamera)
					playerBody->update(timeSinceLastFrame, *walkCamera);

				app.physicsMgr.update(timeSinceLastFrame);

				editorUi.updateViewportSize();

				if (editorUi.state.interactionMode == InteractionMode::Editor)
				{
					if (!editorUi.isRendererHovered())
					{
						auto* freeCamera = dynamic_cast<FreeCamera*>(activeCameraHandler.get());
						if (freeCamera)
							freeCamera->stop();
					}
				}

				// Handle visual body toggle
				if (playerBody)
				{
					if (editorUi.state.showPlayerBody && !playerVisual)
						playerVisual = std::make_unique<PlayerBodyVisual>(app.renderWorld, app.resources);
					else if (!editorUi.state.showPlayerBody)
						playerVisual.reset();
				}

				activeCameraHandler->update(timeSinceLastFrame);

				// Body pose follows final camera state
				if (playerBody && playerVisual)
					playerVisual->update(timeSinceLastFrame, *playerBody, walkCamera && !walkCamera->thirdPerson);

				std::optional<Vector3> playerPosition;
				if (playerBody)
					playerPosition = playerBody->getPosition();
				else if (motorcycle)
					playerPosition = motorcycle->getPosition();
				app.wildlifeSystem.setPlayerPosition(playerPosition);

				app.renderFrame(camera, [this] { editorUi.updateCamera(camera); });

				editorUi.render(camera);

				auto presentResult = app.present();

				if (editorUi.state.limitFrameRate)
				{
					UINT sleepTime = 10 * editorUi.state.limitFrameRate * editorUi.state.limitFrameRate;

					//locked
					if (presentResult == DXGI_STATUS_OCCLUDED)
						sleepTime += 1000;
					//minimized
					if (IsIconic(window->getHwnd()))
						sleepTime += 100;

					Sleep(sleepTime);
				}

				return continueRendering;
			});
	}

	void handleModeChange()
	{
		if (!editorUi.state.interactionModeChanged)
			return;

		editorUi.state.interactionModeChanged = false;

		auto spawnPos = camera.getPosition();

		if (activeCameraHandler)
			activeCameraHandler->deactivate(renderPanelViewport);

		// Cleanup previous play mode objects
		activePlayInputListener = nullptr;
		walkCamera = nullptr;
		playerVisual.reset();
		if (motorcycle)
			motorcycle->detachAsWreck(app.scene, app.entityRenderManager, app.physicsSystem, app.renderWorld);
		motorcycle.reset();
		playerBody.reset();

		// Restore cursor when returning to editor
		ShowCursor(TRUE);

		switch (editorUi.state.interactionMode)
		{
		case InteractionMode::Editor:
			activeCameraHandler = std::make_unique<FreeCamera>(camera, false);
			activeCameraHandler->activate(renderPanelViewport);
			break;

		case InteractionMode::Motorbike:
		{
			motorcycle = std::make_unique<ArcadeMotorcycle>(app.physicsMgr);

			ResourceUploadBatch batch(app.renderSystem.core.device);
			batch.Begin();
			motorcycle->initialize(app.renderWorld, app.resources, batch);
			motorcycle->setPositionOrientation(spawnPos, camera.getOrientation());
			auto uploadResourcesFinished = batch.End(app.renderSystem.core.commandQueue);
			uploadResourcesFinished.wait();

			auto cameraHandler = std::make_unique<FollowCamera>(camera, app.physicsMgr);
			cameraHandler->setTarget(motorcycle.get());
			cameraHandler->activate(renderPanelViewport);
			activeCameraHandler = std::move(cameraHandler);
			activePlayInputListener = motorcycle.get();
			ShowCursor(FALSE);
			break;
		}

		case InteractionMode::WalkingFirstPerson:
		case InteractionMode::WalkingThirdPerson:
		{
			playerBody = std::make_unique<PlayerBody>(app.physicsMgr);
			playerBody->initialize(spawnPos);

			auto cameraHandler = std::make_unique<FirstPersonCamera>(camera, app.physicsMgr);
			cameraHandler->thirdPerson = (editorUi.state.interactionMode == InteractionMode::WalkingThirdPerson);
			cameraHandler->setTarget(playerBody.get());
			cameraHandler->activate(renderPanelViewport);
			walkCamera = cameraHandler.get();
			activeCameraHandler = std::move(cameraHandler);
			activePlayInputListener = playerBody.get();
			ShowCursor(FALSE);
			break;
		}
		}
	}

	void updateDebugState()
	{
		if (editorUi.state.reloadShaders)
		{
			app.resources.materials.reloadChangedShaders();
			editorUi.state.reloadShaders = false;
		}
		if (editorUi.state.DlssMode != (int)app.renderSystem.upscale.dlss.selectedMode())
		{
			if (!app.renderSystem.upscale.dlss.selectMode((UpscaleMode)editorUi.state.DlssMode))
				editorUi.state.DlssMode = (int)UpscaleMode::Off;
			else
				app.compositor->reloadPasses();

			editorUi.resetViewportOutput();
		}
		if (editorUi.state.FsrMode != (int)app.renderSystem.upscale.fsr.selectedMode())
		{
			app.renderSystem.upscale.fsr.selectMode((UpscaleMode)editorUi.state.FsrMode);
			app.compositor->reloadPasses();

			editorUi.resetViewportOutput();
		}
		if (editorUi.state.wireframeChange)
		{
			app.compositor->setDefine("WIREFRAME", editorUi.state.wireframe);
			editorUi.resetViewportOutput();
		}
		if (editorUi.state.wireframePhysicsChange)
		{
			app.compositor->setDefine("RENDER_PHYSICS", true);
			((PhysicsRenderTask*)app.compositor->getTask("RenderPhysics"))->setMode(PhysicsRenderTask::Mode(*editorUi.state.wireframePhysicsChange));
			editorUi.resetViewportOutput();

			editorUi.state.wireframePhysicsChange.reset();
		}
		if (editorUi.state.compositorDefine)
		{
			app.compositor->setDefine(editorUi.state.compositorDefine->first, editorUi.state.compositorDefine->second);
			editorUi.resetViewportOutput();

			editorUi.state.compositorDefine.reset();
		}
	}

	bool keyPressed(int key) override
	{
		if (isPlayMode())
		{
			if (key == VK_ESCAPE)
			{
				editorUi.state.interactionMode = InteractionMode::Editor;
				editorUi.state.interactionModeChanged = true;
				return true;
			}

			if (activePlayInputListener)
				activePlayInputListener->keyPressed(key);

			if (activeCameraHandler)
				activeCameraHandler->keyPressed(key);

			return true;
		}

		if (key == VK_ESCAPE)
			continueRendering = false;

		editorUi.keyPressed(key);

		if (key == 'F')
		{
			auto pos = camera.getPosition();
			auto shootVelocity = camera.getCameraDirection() * 10.f;
			shootVelocity += camera.getOrientation() * Vector3(0,3,0);

			enum Type { Sphere, Box, Cylinder, Tire } type{};
			const char* meshes[] = { "sphere.mesh", "centeredBox.mesh", "cylinder.mesh", "wheel.mesh" };

			type = (Type) int(getRandomFloat01() * (float)std::size(meshes));
			const char* meshName = meshes[type];
			auto model = app.resources.models.getCoreModel(meshName);
			auto material = app.resources.materials.getMaterial(type == Tire ? "Tire" : "General");

			Vector3 scale;

			if (type == Sphere)
				scale = Vector3(getRandomFloat(0.5f, 1.0f));
			else if (type == Cylinder)
			{
				float xz = getRandomFloat(0.5f, 1.0f);
				scale = Vector3(xz, getRandomFloat(0.5f, 1.0f), xz);
			}
			else if (type == Tire)
			{
				float yz = getRandomFloat(0.5f, 1.0f);
				scale = Vector3(getRandomFloat(0.2f, 0.5f), yz, yz);

			}
			else
				scale = Vector3(getRandomFloat(0.5f, 1.0f), getRandomFloat(0.5f, 1.0f), getRandomFloat(0.5f, 1.0f));

			ObjectTransformation transformation;
			transformation.position = pos;
			transformation.orientation = getRandomQuaternion();
			transformation.scale = scale;

			ECS::RenderComponent render;
			render.model = model;
			render.material = material;
			auto entity = app.entityRenderManager.create("Physics Object", transformation, render);
			auto* ent = app.entityRenderManager.getRenderEntity(entity);
			ent->setFlag(RenderObjectFlag::NoVoxelization);

			if (type != Tire)
				ent->Material().setParam("MaterialColor", getRandomSrgbColor());

			ECS::RigidBodyComponent rigidBody;
			rigidBody.motionType = ECS::PhysicsMotionType::Dynamic;
			rigidBody.mass = getRandomFloat(1.0f, 3.0f);
			rigidBody.velocity = shootVelocity;
			if (type == Tire)
				rigidBody.restitution = 0.6f;

			ECS::ColliderComponent collider;

			if (type == Sphere)
			{
				collider.type = ECS::ColliderType::Sphere;
				collider.radius = model->bbox.Extents.x * scale.x;
			}
			else if (type == Cylinder)
			{
				collider.type = ECS::ColliderType::Cylinder;
				collider.height = 1.0f;
				collider.radius = 1.0f;
			}
			else if (type == Tire)
			{
				collider.type = ECS::ColliderType::Convex;
				collider.model = model;
			}
			else //box
			{
				collider.type = ECS::ColliderType::Box;
				collider.extents = { 0.5f, 0.5f, 0.5f };
			}

			app.scene.AddComponent(entity, collider);
			app.scene.AddComponent(entity, rigidBody);
		}

		if (activeCameraHandler)
			return activeCameraHandler->keyPressed(key);

		return false;
	}

	bool keyReleased(int key) override
	{
		if (isPlayMode())
		{
			if (activePlayInputListener)
				activePlayInputListener->keyReleased(key);

			if (activeCameraHandler)
				activeCameraHandler->keyReleased(key);

			return true;
		}

		editorUi.keyReleased(key);

		if (activeCameraHandler)
			return activeCameraHandler->keyReleased(key);

		return false;
	}

	bool mousePressed(MouseButton button) override
	{
		bool handled = false;
		if (!isPlayMode())
			handled = editorUi.onClick(button);

		if (activeCameraHandler && !handled)
			handled = activeCameraHandler->mousePressed(button) || handled;
		if (activePlayInputListener && !handled)
			handled = activePlayInputListener->mousePressed(button) || handled;

		return handled;
	}

	bool mouseReleased(MouseButton button) override
	{
		bool handled = false;
		if (activeCameraHandler)
			handled = activeCameraHandler->mouseReleased(button) || handled;
		if (activePlayInputListener)
			handled = activePlayInputListener->mouseReleased(button) || handled;

		return handled;
	}

	bool mouseMoved(int x, int y) override
	{
		bool handled = false;
		if (activeCameraHandler)
			handled = activeCameraHandler->mouseMoved(x, y) || handled;
		if (activePlayInputListener)
			handled = activePlayInputListener->mouseMoved(x, y) || handled;

		return handled;
	}

	bool mouseWheel(float change) override
	{
		if (!isPlayMode() && !editorUi.isRendererHovered())
			return false;

		bool handled = false;
		if (activeCameraHandler)
			handled = activeCameraHandler->mouseWheel(change) || handled;
		if (activePlayInputListener)
			handled = activePlayInputListener->mouseWheel(change) || handled;

		return handled;
	}

	std::unique_ptr<TargetWindow> window;

	ImguiPanelViewport renderPanelViewport;

	ApplicationCore app;
	Camera camera;
	std::unique_ptr<CameraHandler> activeCameraHandler;

	Editor editorUi;

	std::unique_ptr<ArcadeMotorcycle> motorcycle;
	std::unique_ptr<PlayerBody> playerBody;
	std::unique_ptr<PlayerBodyVisual> playerVisual;
	FirstPersonCamera* walkCamera{};
	InputListener* activePlayInputListener{};

	bool continueRendering = true;

	void onViewportResize(UINT, UINT) override
	{
	}

	void onScreenResize(UINT w, UINT h) override
	{
		for (auto l : renderPanelViewport.listeners)
		{
			l->onScreenResize(w, h);
		}
	}
};

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE prevInstance, LPWSTR cmdLine, int cmdShow)
{
	SetProcessDpiAwareness(PROCESS_PER_MONITOR_DPI_AWARE);

	ApplicationObject app(hInstance);
	app.start();

	return 0;
}
