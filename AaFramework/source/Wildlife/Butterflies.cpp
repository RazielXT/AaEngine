#include "Butterflies.h"

#include "Managers/EntityRenderManager.h"
#include "Resources/GraphicsResources.h"
#include "Resources/Model/VertexBufferModel.h"
#include "Utils/Logger.h"

#include <cmath>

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

void Butterflies::loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device)
{
	if (auto* created = resources.models.addLoadedModel("butterfly", "wildlife"))
	{
		createMesh(*created, device, batch);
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

	ObjectTransformation transform;
	transform.position = butterfly->position;
	transform.orientation = Quaternion::CreateFromYawPitchRoll(butterfly->yaw, 0, 0);
	transform.scale = Vector3(butterfly->wingspan);

	ECS::RenderComponent render;
	render.model = model;
	render.material = material;
	butterfly->entity = context.renderManager.create("Butterfly", transform, render, context.parent);

	if (auto* entity = context.renderManager.getRenderEntity(butterfly->entity))
	{
		entity->setFlag(RenderObjectFlag::NoVoxelization);
		entity->Material().setParam("FlapPhase", getRandomFloat(0, DirectX::XM_2PI));
		entity->Material().setParam("FlapSpeed", settings.flapSpeed * getRandomFloat(0.85f, 1.15f));
		entity->Material().setParam("Variation", getRandomIndex());
	}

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
	applyTransform(butterfly, transform, context);
}
