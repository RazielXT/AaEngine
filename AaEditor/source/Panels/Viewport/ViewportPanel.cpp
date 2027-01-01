#include "ViewportPanel.h"
#include "Editor/EditorSelection.h"
#include "Editor/ImguiPanelViewport.h"
#include "ViewportTool.h"
#include "AssetPlacementOperation.h"
#include "SelectionTool.h"
#include "SplineRoadTool.h"
#include "imgui.h"
#include "Editor/EntityPicker.h"
#include "Scene/Camera.h"
#include "Utils/Logger.h"
#include <algorithm>
#include <cmath>

void ViewportPanel::DescriptorHeapAllocator::Create(ID3D12Device* device, ID3D12DescriptorHeap* heap)
{
	IM_ASSERT(Heap == nullptr && FreeIndices.empty());
	Heap = heap;
	D3D12_DESCRIPTOR_HEAP_DESC desc = heap->GetDesc();
	HeapType = desc.Type;
	HeapStartCpu = Heap->GetCPUDescriptorHandleForHeapStart();
	HeapStartGpu = Heap->GetGPUDescriptorHandleForHeapStart();
	HeapHandleIncrement = device->GetDescriptorHandleIncrementSize(HeapType);
	FreeIndices.reserve((int)desc.NumDescriptors);
	for (int n = desc.NumDescriptors; n > 0; n--)
		FreeIndices.push_back(n);
}

void ViewportPanel::DescriptorHeapAllocator::Destroy()
{
	Heap = nullptr;
	FreeIndices.clear();
}

void ViewportPanel::DescriptorHeapAllocator::Alloc(D3D12_CPU_DESCRIPTOR_HANDLE* out_cpu_desc_handle, D3D12_GPU_DESCRIPTOR_HANDLE* out_gpu_desc_handle)
{
	IM_ASSERT(FreeIndices.Size > 0);
	int idx = FreeIndices.back();
	FreeIndices.pop_back();
	out_cpu_desc_handle->ptr = HeapStartCpu.ptr + (idx * HeapHandleIncrement);
	out_gpu_desc_handle->ptr = HeapStartGpu.ptr + (idx * HeapHandleIncrement);
}

void ViewportPanel::DescriptorHeapAllocator::Free(D3D12_CPU_DESCRIPTOR_HANDLE out_cpu_desc_handle, D3D12_GPU_DESCRIPTOR_HANDLE out_gpu_desc_handle)
{
	int cpu_idx = (int)((out_cpu_desc_handle.ptr - HeapStartCpu.ptr) / HeapHandleIncrement);
	int gpu_idx = (int)((out_gpu_desc_handle.ptr - HeapStartGpu.ptr) / HeapHandleIncrement);
	IM_ASSERT(cpu_idx == gpu_idx);
	FreeIndices.push_back(cpu_idx);
}

ViewportPanel::ViewportPanel(ApplicationCore& a, EditorSelection& sel, ImguiPanelViewport& rpv, DescriptorHeapAllocator& alloc, RenderCore& r)
	: app(a), selection(sel), renderPanelViewport(rpv), srvDescHeapAlloc(alloc), renderer(r)
{
	selectionTool = std::make_unique<SelectionTool>(a, sel);
	activeTool = selectionTool.get();
}

void ViewportPanel::scheduleViewportPick(bool transparent)
{
	auto [mx, my] = ImGui::GetMousePos();
	scheduleViewportPickAt(mx, my, transparent);
}

void ViewportPanel::scheduleViewportPickAt(float mx, float my, bool transparent)
{
	mx -= viewportBounds[0].x;
	my -= viewportBounds[0].y;
	XMUINT2 viewportSize = { viewportBounds[1].x - viewportBounds[0].x, viewportBounds[1].y - viewportBounds[0].y };
	if (mx >= 0 && my >= 0 && mx < viewportSize.x && my < viewportSize.y)
	{
		EntityPicker::Get().scheduleNextPick({ { static_cast<UINT>(mx), static_cast<UINT>(my) }, transparent });
	}
}

void ViewportPanel::beginPlacement(ViewportPlacementRequest request)
{
	drawingWater = false;
	waterDragStarted = false;
	waterPickRequestId = 0;
	pendingViewportPick.reset();
	cancelPlacement();
	placement = std::move(request);
	placementPickRequestId = 0;
}

void ViewportPanel::beginWaterDrawing()
{
	cancelPlacement();
	pendingViewportPick.reset();
	setActiveTool(nullptr);
	drawingWater = true;
	waterDragStarted = false;
	waterPickRequestId = 0;
}

void ViewportPanel::placeAtCursor(ViewportPlacementRequest request)
{
	beginPlacement(std::move(request));
	schedulePlacementPick();
}

void ViewportPanel::cancelPlacement()
{
	if (placement && placement->cancel)
		placement->cancel();
	placement.reset();
	placementPickRequestId = 0;
}

bool ViewportPanel::isPlacingFor(const ViewportTool* owner) const
{
	return placement && placement->owner == owner;
}

void ViewportPanel::schedulePlacementPick()
{
	if (!placement || placementPickRequestId)
		return;

	auto [mouseX, mouseY] = ImGui::GetMousePos();
	mouseX -= viewportBounds[0].x;
	mouseY -= viewportBounds[0].y;
	const XMUINT2 viewportSize = { viewportBounds[1].x - viewportBounds[0].x, viewportBounds[1].y - viewportBounds[0].y };
	if (mouseX < 0 || mouseY < 0 || mouseX >= viewportSize.x || mouseY >= viewportSize.y)
		return;

	placementPickRequestId = EntityPicker::Get().scheduleNextPick({ { static_cast<UINT>(mouseX), static_cast<UINT>(mouseY) }, false });
	placementPickRequestIds.insert(placementPickRequestId);
}

void ViewportPanel::drawPlacementHint() const
{
	if (!placement || !hovered)
		return;

	const ImVec2 mousePosition = ImGui::GetMousePos();
	const ImVec2 textSize = ImGui::CalcTextSize(placement->hint.c_str());
	const ImVec2 padding(8.0f, 5.0f);
	const ImVec2 minimum(mousePosition.x + 18.0f, mousePosition.y + 18.0f);
	const ImVec2 maximum(minimum.x + textSize.x + padding.x * 2.0f, minimum.y + textSize.y + padding.y * 2.0f);
	ImDrawList* drawList = ImGui::GetForegroundDrawList();
	drawList->AddRectFilled(minimum, maximum, ImGui::GetColorU32(ImGuiCol_PopupBg), 3.0f);
	drawList->AddRect(minimum, maximum, ImGui::GetColorU32(ImGuiCol_Border), 3.0f);
	drawList->AddText(ImVec2(minimum.x + padding.x, minimum.y + padding.y), ImGui::GetColorU32(ImGuiCol_Text), placement->hint.c_str());
}

void ViewportPanel::resetOutputDescriptor()
{
	if (renderOutputHandleGpu.ptr)
	{
		srvDescHeapAlloc.Free(renderOutputHandleCpu, renderOutputHandleGpu);

		renderOutputHandleGpu = {};
		renderOutputHandleCpu = {};
	}
}

bool ViewportPanel::onClick(MouseButton button)
{
	const auto mouse = InputHandler::getMouseButtonPosition();
	const bool insideViewport = mouse.x >= static_cast<LONG>(viewportBounds[0].x) &&
		mouse.y >= static_cast<LONG>(viewportBounds[0].y) &&
		mouse.x < static_cast<LONG>(viewportBounds[1].x) && mouse.y < static_cast<LONG>(viewportBounds[1].y);
	if (drawingWater && (insideViewport || waterDragStarted))
	{
		if (button == MouseButton::Right)
		{
			drawingWater = false;
			waterDragStarted = false;
			waterPickRequestId = 0;
			return true;
		}
		if (button == MouseButton::Left)
		{
			if (insideViewport && !waterDragStarted &&
				!selectionTool->isModeIconAt(static_cast<float>(mouse.x), static_cast<float>(mouse.y)))
			{
				waterDragStartPosition = ImVec2(static_cast<float>(mouse.x), static_cast<float>(mouse.y));
				waterDragStarted = true;
				waterDragReady = false;
				waterDragReleased = false;
				waterPickRequestId = 0;
			}
			return true;
		}
	}
	if (button == MouseButton::Right)
	{
		if (placement)
		{
			cancelPlacement();
			return true;
		}

		if (activeTool && activeTool->isInteracting())
		{
			activeTool->cancel();
			return true;
		}
	}

	if (button == MouseButton::Left && placement && insideViewport)
	{
		schedulePlacementPick();
		return true;
	}

	if (button == MouseButton::Left && selectionTool->isModeIconAt(static_cast<float>(mouse.x), static_cast<float>(mouse.y)))
		return false;

	if (button == MouseButton::Left && insideViewport)
	{
		pendingViewportPick = ImVec2(static_cast<float>(mouse.x), static_cast<float>(mouse.y));

		return true;
	}

	if (activeTool && (activeTool->isInteracting() || activeTool->isOverlayActive()))
		return false;

	return false;
}

void ViewportPanel::reset()
{
	cancelPlacement();
	pendingViewportPick.reset();
	drawingWater = false;
	waterDragStarted = false;
	waterPickRequestId = 0;
	if (activeTool)
		activeTool->reset();
}

void ViewportPanel::setActiveTool(ViewportTool* tool)
{
	drawingWater = false;
	waterDragStarted = false;
	waterPickRequestId = 0;
	ViewportTool* nextTool = tool ? tool : selectionTool.get();
	if (placement && placement->owner != nextTool)
		cancelPlacement();
	if (activeTool == nextTool)
		return;

	if (activeTool)
		activeTool->onDeactivated();

	activeTool = nextTool;

	if (activeTool)
		activeTool->onActivated();
}

void ViewportPanel::drawWaterPlane(Camera& camera)
{
	if (!drawingWater)
		return;

	const auto& terrain = app.terrain;
	const float tile = terrain.params.tileSize;
	const auto boundsMin = terrain.getResidentWorldMin();
	const float margin = tile * 32.0f / (WaterSim::HeightmapSize - 64.0f);
	const float extent = tile * ProgressiveTerrain::GridsSize;
	const float width = static_cast<float>(viewportBounds[1].x - viewportBounds[0].x);
	const float height = static_cast<float>(viewportBounds[1].y - viewportBounds[0].y);
	if (width <= 0.0f || height <= 0.0f || tile <= 0.0f)
		return;

	if (!waterDragStarted)
	{
		if (hovered)
			ImGui::SetTooltip("Drag to draw water at the clicked height. Right click cancels.");
		return;
	}

	if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
	{
		waterDragEndPosition = ImGui::GetMousePos();
		waterDragReleased = true;
	}

	auto mouse = waterDragReleased ? waterDragEndPosition : ImGui::GetMousePos();
	mouse.x = std::clamp(mouse.x, static_cast<float>(viewportBounds[0].x), static_cast<float>(viewportBounds[1].x));
	mouse.y = std::clamp(mouse.y, static_cast<float>(viewportBounds[0].y), static_cast<float>(viewportBounds[1].y));
	const XMMATRIX projection = camera.getProjectionMatrixNoReverse();
	const XMMATRIX view = camera.getViewMatrix();
	auto unproject = [&](ImVec2 position, float depth)
	{
		return XMVector3Unproject(XMVectorSet(position.x, position.y, depth, 1),
			static_cast<float>(viewportBounds[0].x), static_cast<float>(viewportBounds[0].y), width, height,
			0, 1, projection, view, XMMatrixIdentity());
	};

	if (!waterPickRequestId && !waterDragReady)
	{
		Vector3 nearStart, farStart;
		XMStoreFloat3(&nearStart, unproject(waterDragStartPosition, 0));
		XMStoreFloat3(&farStart, unproject(waterDragStartPosition, 1));
		Vector3 ray = farStart - nearStart;
		ray.Normalize();
		waterDragOrigin = camera.getPosition() + ray * 50.0f;
		if (std::abs(waterDragOrigin.y - camera.getPosition().y) < 1.0f)
			waterDragOrigin.y = camera.getPosition().y + (ray.y > 0.0f ? 1.0f : -1.0f);

		waterPickRequestId = EntityPicker::Get().scheduleNextPick({
			{ static_cast<UINT>(waterDragStartPosition.x - viewportBounds[0].x),
			  static_cast<UINT>(waterDragStartPosition.y - viewportBounds[0].y) }, false });
		waterPickRequestIds.insert(waterPickRequestId);
	}
	if (!waterDragReady)
		return;

	waterDragOrigin.x = std::clamp(waterDragOrigin.x, boundsMin.x + margin, boundsMin.x + extent - margin);
	waterDragOrigin.z = std::clamp(waterDragOrigin.z, boundsMin.y + margin, boundsMin.y + extent - margin);
	const float level = waterDragOrigin.y;
	Vector3 nearPoint, farPoint;
	XMStoreFloat3(&nearPoint, unproject(mouse, 0));
	XMStoreFloat3(&farPoint, unproject(mouse, 1));
	const Vector3 direction = farPoint - nearPoint;
	bool valid = std::abs(direction.y) > 0.00001f;
	Vector3 point{};
	if (valid)
	{
		const float distance = (level - nearPoint.y) / direction.y;
		valid = std::isfinite(distance) && distance >= 0.0f;
		if (valid)
		{
			point = nearPoint + direction * distance;
			valid = std::isfinite(point.x) && std::isfinite(point.z);
		}
	}
	if (valid)
	{
		point.x = std::clamp(point.x, boundsMin.x + margin, boundsMin.x + extent - margin);
		point.z = std::clamp(point.z, boundsMin.y + margin, boundsMin.y + extent - margin);
		point.x = std::clamp(point.x, waterDragOrigin.x - tile, waterDragOrigin.x + tile);
		point.z = std::clamp(point.z, waterDragOrigin.z - tile, waterDragOrigin.z + tile);
	}

	if (valid)
	{
		const Vector3 corners[] = {
			waterDragOrigin, { point.x, level, waterDragOrigin.z },
			point, { waterDragOrigin.x, level, point.z }
		};
		ImVec2 projected[4];
		bool visible = true;
		for (int i = 0; i < 4; ++i)
		{
			if ((corners[i] - camera.getPosition()).Dot(camera.getCameraDirection()) <= 0.0f)
				visible = false;
			Vector3 p;
			XMStoreFloat3(&p, XMVector3Project(XMLoadFloat3(&corners[i]),
				static_cast<float>(viewportBounds[0].x), static_cast<float>(viewportBounds[0].y), width, height,
				0, 1, projection, view, XMMatrixIdentity()));
			projected[i] = { p.x, p.y };
		}
		if (visible)
		{
			auto* draw = ImGui::GetWindowDrawList();
			draw->AddConvexPolyFilled(projected, 4, IM_COL32(40, 150, 230, 60));
			draw->AddPolyline(projected, 4, IM_COL32(80, 190, 255, 255), ImDrawFlags_Closed, 2.0f);
		}
	}

	if (waterDragReleased)
	{
		if (valid)
		{
			ObjectTransformation t{};
			t.position = (waterDragOrigin + point) * 0.5f;
			t.position.y = level;
			t.scale = { std::abs(point.x - waterDragOrigin.x), 1.0f, std::abs(point.z - waterDragOrigin.z) };
			if (auto entity = app.waterSystem.create(t); app.scene.IsAlive(entity))
			{
				selection.select(entity, false);
				drawingWater = false;
			}
		}
		waterDragStarted = false;
		waterPickRequestId = 0;
	}
	if (hovered)
		ImGui::SetTooltip("Drag to draw water at %.1f. Right click cancels.", level);
}

void ViewportPanel::ensureOutputDescriptor()
{
	if (!renderOutputHandleGpu.ptr)
	{
		auto renderOutput = app.compositor->getTexture("Output");
		srvDescHeapAlloc.Alloc(&renderOutputHandleCpu, &renderOutputHandleGpu);

		D3D12_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
		srvDesc.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		srvDesc.Texture2D.MipLevels = 1;
		srvDesc.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Format = renderOutput->texture->GetDesc().Format;

		renderer.device->CreateShaderResourceView(renderOutput->texture.Get(), &srvDesc, renderOutputHandleCpu);
	}
}

void ViewportPanel::draw(Camera& camera)
{
	ObjectTransformation objTransformation{};

	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 0, 0 });
	ImGui::Begin("Viewport", nullptr, ImGuiWindowFlags_NoDecoration);

	auto viewportMinRegion = ImGui::GetWindowContentRegionMin();
	auto viewportMaxRegion = ImGui::GetWindowContentRegionMax();
	auto viewportOffset = ImGui::GetWindowPos();
	viewportBounds[0] = { UINT(viewportMinRegion.x + viewportOffset.x), UINT(viewportMinRegion.y + viewportOffset.y) };
	viewportBounds[1] = { UINT(viewportMaxRegion.x + viewportOffset.x), UINT(viewportMaxRegion.y + viewportOffset.y) };

	auto viewportContent = ImGui::GetContentRegionAvail();
	viewportPanelSize = { (UINT)viewportContent.x, (UINT)viewportContent.y };

	hovered = ImGui::IsWindowHovered();
	active = hovered || ImGui::IsWindowFocused();

	ensureOutputDescriptor();

	ImGui::Image(ImTextureID(renderOutputHandleGpu.ptr), ImVec2{ (float)renderPanelViewport.getWidth(), (float)renderPanelViewport.getHeight() });

	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("ASSET_MODEL"))
		{
			std::string assetPath(static_cast<const char*>(payload->Data));
			setActiveTool(selectionTool.get());
			placeAtCursor(createAssetPlacementRequest(app, std::move(assetPath)));
		}

		ImGui::EndDragDropTarget();
	}

	const ImVec2 overlaySize{ 190.0f, 38.0f };
	const ImVec2 contentMax = ImGui::GetWindowContentRegionMax();
	const ImVec2 windowPos = ImGui::GetWindowPos();
	ImGui::SetNextWindowPos(ImVec2(
		windowPos.x + contentMax.x - overlaySize.x - 8.0f,
		windowPos.y + ImGui::GetWindowContentRegionMin().y + 8.0f));
	ImGui::SetNextWindowBgAlpha(0.35f);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
	ImGui::BeginChild("ViewportPerformance", overlaySize, true,
		ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoScrollbar);
	ImGui::Text("FPS %.1f (%.2f ms)", ImGui::GetIO().Framerate, 1000.0f / ImGui::GetIO().Framerate);
	ImGui::EndChild();
	ImGui::PopStyleVar();

	bool ctrlActive = ImGui::IsKeyDown(ImGuiKey_LeftCtrl) || ImGui::IsKeyDown(ImGuiKey_RightCtrl);

	if (EntityPicker::Get().hasPreparedPick())
	{
		auto pickInfo = EntityPicker::Get().getLastPick();
		if (waterPickRequestIds.erase(pickInfo.requestId))
		{
			if (drawingWater && waterDragStarted && pickInfo.requestId == waterPickRequestId)
			{
				if (pickInfo.id)
				{
					if (std::isfinite(pickInfo.position.x) && std::isfinite(pickInfo.position.y) &&
						std::isfinite(pickInfo.position.z))
						waterDragOrigin = pickInfo.position;
					else
						Logger::logWarning("Water placement pick returned a non-finite position; using the camera fallback");
				}
				waterDragReady = true;
			}
		}
		else if (placementPickRequestIds.erase(pickInfo.requestId))
		{
			if (placement && pickInfo.requestId == placementPickRequestId)
			{
				auto completedPlacement = std::move(*placement);
				placement.reset();
				placementPickRequestId = 0;
				if (completedPlacement.place)
					completedPlacement.place(pickInfo, camera);
			}
		}
		else if (placement || drawingWater)
		{
			// Ignore an ordinary pick that was already in flight when placement started.
		}
		else if (activeTool == selectionTool.get() && splineRoadTool && splineRoadTool->selectPathForMovement(pickInfo.id, pickInfo.position))
			setActiveTool(splineRoadTool);
		else
			activeTool->onPick(pickInfo, ctrlActive, camera);
	}

	drawPlacementHint();
	drawWaterPlane(camera);

	// on top of viewport - always draw selection tool mode icon
	ImGui::SetCursorPosY(ImGui::GetCursorStartPos().y + 5);
	ImGui::SetCursorPosX(ImGui::GetCursorStartPos().x + 5);

	if (selectionTool->drawModeIcon(activeTool == selectionTool.get()))
		setActiveTool(selectionTool.get());

	// active tool draws its overlay/gizmo
	ViewportToolContext ctx{ { viewportBounds[0], viewportBounds[1] }, camera };
	if (!drawingWater)
		activeTool->draw(ctx);

	if (pendingViewportPick)
	{
		if (!drawingWater && !placement && !activeTool->isInteracting() &&
			!selectionTool->isModeIconAt(pendingViewportPick->x, pendingViewportPick->y))
			scheduleViewportPickAt(pendingViewportPick->x, pendingViewportPick->y, false);
		pendingViewportPick.reset();
	}

	ImGui::End();
	ImGui::PopStyleVar();
}
