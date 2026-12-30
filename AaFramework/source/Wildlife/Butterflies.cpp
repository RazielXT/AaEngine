#include "Butterflies.h"

#include "Managers/EntityRenderManager.h"
#include "Resources/GraphicsResources.h"
#include "Resources/Model/VertexBufferModel.h"
#include "Resources/Model/VertexBufferModelGarbageCollector.h"
#include "Scene/RenderWorld.h"
#include "Utils/Logger.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <directx/d3dx12.h>

namespace
{
	struct Vertex
	{
		Vector3 position;
		// normal.x holds the wing side so the vertex shader can hinge it around the body.
		Vector3 normal;
		Vector2 uv;
	};

	// Unit wingspan, facing -Z, with the texture head at v = 0.
	void createMesh(VertexBufferModel& model, ID3D12Device& device, DirectX::ResourceUploadBatch& batch)
	{
		std::vector<Vertex> vertices;
		std::vector<uint16_t> indices;
		for (float side : { -1.0f, 1.0f })
		{
			const uint16_t base = static_cast<uint16_t>(vertices.size());
			const Vector3 normal(side, 0, 0);
			const float u = 0.5f + side * 0.5f;
			vertices.push_back({ { 0, 0, -0.5f }, normal, { 0.5f, 0 } });
			vertices.push_back({ { side * 0.5f, 0, -0.5f }, normal, { u, 0 } });
			vertices.push_back({ { side * 0.5f, 0, 0.5f }, normal, { u, 1 } });
			vertices.push_back({ { 0, 0, 0.5f }, normal, { 0.5f, 1 } });
			for (uint16_t i : { 0, 1, 2, 0, 2, 3 })
				indices.push_back(base + i);
		}

		model.addLayoutElement(DXGI_FORMAT_R32G32B32_FLOAT, VertexElementSemantic::POSITION);
		model.addLayoutElement(DXGI_FORMAT_R32G32B32_FLOAT, VertexElementSemantic::NORMAL);
		model.addLayoutElement(DXGI_FORMAT_R32G32_FLOAT, VertexElementSemantic::TEXCOORD);
		model.CreateVertexBuffer(&device, &batch, vertices.data(), static_cast<UINT>(vertices.size()), sizeof(Vertex));
		model.CreateIndexBuffer(&device, &batch, indices.data(), indices.size());
		// Covers wings raised by the flapping.
		model.bbox = { { 0, 0, 0 }, { 0.5f, 0.5f, 0.5f } };
	}

	float wrapAngle(float angle)
	{
		return std::remainder(angle, DirectX::XM_2PI);
	}
}

Butterflies::~Butterflies()
{
	if (instanceBuffer)
		VertexBufferModelGarbageCollector::Get().enqueue(instanceBuffer.Detach());
}

void Butterflies::loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& d)
{
	device = &d;

	if (auto* created = resources.models.addLoadedModel("butterfly", "wildlife"))
	{
		createMesh(*created, d, batch);
		model = created;
	}

	material = resources.materials.getMaterial("Butterfly", batch);
	if (!material)
		Logger::logError("Missing Butterfly material");
}

std::unique_ptr<Creature> Butterflies::spawn(Vector3 position, const WildlifeContext& context)
{
	const auto& settings = context.settings.butterfly;
	if (!model || !material)
		return nullptr;

	const auto ground = context.world.findSuitableGround(position, settings.maxSlopeDegrees);
	if (!ground)
		return nullptr;

	auto butterfly = std::make_unique<Butterfly>();
	butterfly->home = ground->position;
	butterfly->anchor = ground->position + Vector3(0, getRandomFloat(settings.minHeight, settings.maxHeight), 0);
	butterfly->targetAnchor = butterfly->anchor;
	butterfly->time = getRandomFloat(0, 100);
	butterfly->hopTimer = getRandomFloat(0, settings.maxHopInterval);
	butterfly->wingspan = getRandomFloat(settings.minWingspan, settings.maxWingspan);
	butterfly->yaw = getRandomFloat(-DirectX::XM_PI, DirectX::XM_PI);
	butterfly->frequency = { getRandomFloat(0.6f, 1.4f), getRandomFloat(1.6f, 2.8f), getRandomFloat(0.6f, 1.4f) };
	butterfly->phase = { getRandomFloat(0, DirectX::XM_2PI), getRandomFloat(0, DirectX::XM_2PI), getRandomFloat(0, DirectX::XM_2PI) };
	butterfly->position = butterfly->anchor + flightOffset(*butterfly, settings);

	butterfly->flapPhase = getRandomFloat(0, DirectX::XM_2PI);
	butterfly->flapSpeed = settings.flapSpeed * getRandomFloat(0.85f, 1.15f);
	butterfly->variation = getRandomIndex();

	ObjectTransformation transform;
	transform.position = butterfly->position;
	transform.orientation = Quaternion::CreateFromYawPitchRoll(butterfly->yaw, 0, 0);
	transform.scale = Vector3(butterfly->wingspan);
	butterfly->worldMatrix = transform.createWorldMatrix();
	butterfly->previousWorldMatrix = butterfly->worldMatrix;

	butterfly->entity = context.renderManager.create("Butterfly", transform, context.parent);

	return butterfly;
}

Vector3 Butterflies::flightOffset(const Butterfly& b, const ButterflySettings& settings)
{
	const float t = b.time;
	const float r = settings.orbitRadius;
	const Vector3& f = b.frequency;
	const Vector3& p = b.phase;

	// Layered sines give a wandering loop; the faster vertical terms make it bob.
	return {
		r * (std::sin(t * f.x + p.x) + 0.35f * std::sin(t * f.x * 3.1f + p.z)),
		0.18f * std::sin(t * f.y + p.y) + 0.07f * std::sin(t * f.y * 3.7f + p.x),
		r * (std::cos(t * f.z + p.z) + 0.35f * std::sin(t * f.z * 2.6f + p.y)) };
}

void Butterflies::hop(Butterfly& butterfly, const WildlifeContext& context) const
{
	const auto& settings = context.settings.butterfly;
	const float angle = getRandomFloat(0, DirectX::XM_2PI);
	Vector3 candidate = butterfly.anchor
		+ Vector3(std::cos(angle), 0, std::sin(angle)) * getRandomFloat(settings.hopDistance * 0.4f, settings.hopDistance);

	// Head back once drifting away from where it was spawned.
	if (Vector3::Distance(candidate, butterfly.home) > settings.homeRange)
		candidate = Vector3::Lerp(butterfly.anchor, butterfly.home, 0.5f);

	const auto ground = context.world.findSuitableGround(candidate, settings.maxSlopeDegrees);
	if (!ground)
		return;

	const Vector3 anchor = ground->position + Vector3(0, getRandomFloat(settings.minHeight, settings.maxHeight), 0);
	if (context.world.isPathClear(butterfly.anchor, anchor))
		butterfly.targetAnchor = anchor;
}

void Butterflies::update(Creature& creature, const WildlifeContext& context)
{
	auto& butterfly = static_cast<Butterfly&>(creature);
	const auto& settings = context.settings.butterfly;

	// Fast proximity + orbit-bounded frustum cull; skip simulation and GPU upload when unseen.
	constexpr float CloseProximityDistance = 4.0f;
	const float cullRadius = settings.orbitRadius * 2.0f + butterfly.wingspan + 0.5f;
	const bool isClose = Vector3::DistanceSquared(butterfly.anchor, context.viewer) <= CloseProximityDistance * CloseProximityDistance;
	butterfly.visible = isClose	|| context.viewerFrustum.Intersects(DirectX::BoundingSphere(butterfly.anchor, cullRadius));
	if (!butterfly.visible)
		return;

	const float dt = context.deltaTime;

	butterfly.time += dt;
	butterfly.hopTimer -= dt;
	if (butterfly.hopTimer <= 0)
	{
		butterfly.hopTimer = getRandomFloat(settings.minHopInterval, settings.maxHopInterval);
		hop(butterfly, context);
	}

	Vector3 toTarget = butterfly.targetAnchor - butterfly.anchor;
	const float distance = toTarget.Length();
	constexpr float HopSpeed = 1.4f;
	if (distance > 0.001f)
		butterfly.anchor += toTarget * std::min(1.0f, HopSpeed * dt / distance);

	const Vector3 previous = butterfly.position;
	butterfly.position = butterfly.anchor + flightOffset(butterfly, settings);
	const Vector3 movement = butterfly.position - previous;

	if (movement.x * movement.x + movement.z * movement.z > 1e-8f)
	{
		const float heading = std::atan2(-movement.x, -movement.z);
		butterfly.yaw += wrapAngle(heading - butterfly.yaw) * std::min(1.0f, dt * 5.0f);
	}

	ObjectTransformation transform;
	transform.position = butterfly.position;
	transform.orientation = Quaternion::CreateFromYawPitchRoll(butterfly.yaw, 0.35f, 0);
	transform.scale = Vector3(butterfly.wingspan);

	butterfly.previousWorldMatrix = butterfly.worldMatrix;
	butterfly.worldMatrix = transform.createWorldMatrix();

	if (auto* component = context.scene.GetComponent<ECS::TransformComponent>(butterfly.entity))
		component->transformation = transform;
}

void Butterflies::ensureInstanceBuffer(size_t count)
{
	if (!device || count <= instanceCapacity)
		return;

	static_assert(sizeof(InstanceData) == 144);

	if (instanceBuffer)
		VertexBufferModelGarbageCollector::Get().enqueue(instanceBuffer.Detach());

	size_t newCapacity = std::max<size_t>(64, instanceCapacity);
	while (newCapacity < count)
		newCapacity *= 2;

	constexpr UINT alignment = D3D12_CONSTANT_BUFFER_DATA_PLACEMENT_ALIGNMENT;
	const UINT bytes = static_cast<UINT>(newCapacity * sizeof(InstanceData));
	frameRegionSize = (bytes + alignment - 1) & ~(alignment - 1);

	auto heap = CD3DX12_HEAP_PROPERTIES(D3D12_HEAP_TYPE_UPLOAD);
	auto desc = CD3DX12_RESOURCE_DESC::Buffer(UINT64(frameRegionSize) * FrameCount);
	device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&instanceBuffer));
	instanceBuffer->SetName(L"ButterflyInstances");

	D3D12_RANGE readRange{};
	instanceBuffer->Map(0, &readRange, reinterpret_cast<void**>(&mappedInstances));
	instanceCapacity = newCapacity;
}

size_t Butterflies::getActiveCount(std::span<const std::unique_ptr<Creature>> creatures) const
{
	size_t active = 0;
	for (const auto& creature : creatures)
		if (static_cast<const Butterfly&>(*creature).visible)
			active++;
	return active;
}

void Butterflies::syncRender(std::span<const std::unique_ptr<Creature>> creatures, const WildlifeContext& context)
{
	if (!model || !material || !device)
		return;

	const size_t visibleCount = getActiveCount(creatures);

	if (visibleCount == 0)
	{
		if (batchEntity)
		{
			batchEntity->geometry.instanceCount = 0;
			batchEntity->setFlag(RenderObjectFlag::Disabled);
		}
		return;
	}

	ensureInstanceBuffer(visibleCount);

	if (!batchEntity)
	{
		batchEntity = context.renderManager.getRenderWorld().createEntity();
		batchEntity->material = material;
		batchEntity->geometry.fromInstancedModel(*model, 0, instanceBuffer->GetGPUVirtualAddress());
		batchEntity->setFlag(RenderObjectFlag::NoVoxelization);
	}

	const UINT frameOffset = context.frameIndex * frameRegionSize;
	auto* out = reinterpret_cast<InstanceData*>(mappedInstances + frameOffset);

	BoundingBox mergedBounds;
	UINT written = 0;
	for (const auto& creature : creatures)
	{
		const auto& butterfly = static_cast<const Butterfly&>(*creature);
		if (!butterfly.visible)
			continue;

		XMStoreFloat4x4(&out[written].worldMatrix, XMMatrixTranspose(butterfly.worldMatrix));
		XMStoreFloat4x4(&out[written].previousWorldMatrix, XMMatrixTranspose(butterfly.previousWorldMatrix));
		out[written].flapPhase = butterfly.flapPhase;
		out[written].flapSpeed = butterfly.flapSpeed;
		out[written].variation = butterfly.variation;
		out[written].padding = 0.0f;

		BoundingBox instanceBounds;
		model->bbox.Transform(instanceBounds, butterfly.worldMatrix);
		if (written == 0)
			mergedBounds = instanceBounds;
		else
			BoundingBox::CreateMerged(mergedBounds, mergedBounds, instanceBounds);

		written++;
	}

	batchEntity->geometry.geometryCustomBuffer = instanceBuffer->GetGPUVirtualAddress() + frameOffset;
	batchEntity->geometry.instanceCount = written;
	batchEntity->clearFlag(RenderObjectFlag::Disabled);

	batchEntity->setPosition(mergedBounds.Center);
	batchEntity->setOrientation(Quaternion::Identity);
	batchEntity->setScale(Vector3::One);
	mergedBounds.Center = {};
	batchEntity->setBoundingBox(mergedBounds);
	batchEntity->updateWorldMatrix();
}

void Butterflies::clear(RenderWorld& renderWorld)
{
	if (batchEntity)
	{
		renderWorld.removeEntity(batchEntity);
		batchEntity = nullptr;
	}
}
