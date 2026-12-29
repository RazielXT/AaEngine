#include "VegetationPhysics.h"
#include "PhysicsManager.h"
#include "Resources/Shader/ShaderLibrary.h"
#include "Utils/Logger.h"
#include "directx/d3dx12.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace
{
	constexpr UINT HeaderBytes = 16;
	void check(HRESULT result, const char* message)
	{
		if (FAILED(result))
		{
			Logger::logErrorD3D(message, result);
			throw std::runtime_error(message);
		}
	}
	float distanceSquared(Vector3 a, Vector3 b)
	{
		const float x = a.x - b.x, z = a.z - b.z;
		return x * x + z * z;
	}
}

void VegetationPhysics::QueryShader::dispatch(ID3D12GraphicsCommandList* cmd, const void* constants, UINT constantBytes,
	ID3D12Resource* instances, ID3D12Resource* groups, ID3D12Resource* types, ID3D12Resource* result, UINT groupCount)
{
	cmd->SetPipelineState(pipelineState.Get());
	cmd->SetComputeRootSignature(signature);
	cmd->SetComputeRoot32BitConstants(0, constantBytes / sizeof(UINT), constants, 0);
	cmd->SetComputeRootShaderResourceView(1, instances->GetGPUVirtualAddress());
	cmd->SetComputeRootShaderResourceView(2, groups->GetGPUVirtualAddress());
	cmd->SetComputeRootShaderResourceView(3, types->GetGPUVirtualAddress());
	cmd->SetComputeRootUnorderedAccessView(4, result->GetGPUVirtualAddress());
	cmd->Dispatch(groupCount, 1, 1);
}

void VegetationPhysics::initialize(ID3D12Device& device, ShaderLibrary& shaders, ShaderDataBuffers& buffers)
{
	static_assert(sizeof(Record) == 32);
	auto shader = shaders.getShader("vegetationNearbyQuery", ShaderType::Compute,
		{ "terrain/vegetation/vegetationQueryCS.hlsl", "main", "cs_6_6" });
	if (!shader || !shader->blob)
		throw std::runtime_error("Could not compile vegetation placement query");
	const auto& reflection = shader->desc;
	if (reflection.cbuffers.size() != 1 || reflection.cbuffers[0].Slot != 0 || reflection.cbuffers[0].Size != 24
		|| reflection.structuredBuffers.size() != 3 || reflection.structuredBuffers[0].Slot != 0
		|| reflection.structuredBuffers[1].Slot != 1 || reflection.structuredBuffers[2].Slot != 2
		|| reflection.rwStructuredBuffers.size() != 1 || reflection.rwStructuredBuffers[0].Slot != 0
		|| !reflection.textures.empty() || !reflection.uavs.empty())
		throw std::runtime_error("Vegetation query shader has incompatible bindings");
	query.init(device, *shader);
	shaderBuffers = &buffers;
	const UINT bytes = HeaderBytes + Capacity * sizeof(Record);
	auto desc = CD3DX12_RESOURCE_DESC::Buffer(bytes, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	CD3DX12_HEAP_PROPERTIES gpuHeap(D3D12_HEAP_TYPE_DEFAULT);
	check(device.CreateCommittedResource(&gpuHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_SOURCE,
		nullptr, IID_PPV_ARGS(&output)), "Could not create vegetation query buffer");
	desc = CD3DX12_RESOURCE_DESC::Buffer(bytes);
	CD3DX12_HEAP_PROPERTIES readHeap(D3D12_HEAP_TYPE_READBACK);
	check(device.CreateCommittedResource(&readHeap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_COPY_DEST,
		nullptr, IID_PPV_ARGS(&readback)), "Could not create vegetation readback buffer");
	const UINT zeros[4]{};
	zero = buffers.CreateUploadStructuredBuffer(zeros, sizeof(zeros));
	if (!zero)
		throw std::runtime_error("Could not create vegetation query reset buffer");
	check(device.CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence)), "Could not create vegetation readback fence");
}

void VegetationPhysics::configure(std::vector<std::optional<VegetationTrunkCollider>> types)
{
	if (!shaderBuffers)
		throw std::logic_error("Initialize vegetation physics before configuration");
	if (!bodies.empty() || pendingFence || recorded)
		throw std::logic_error("Clear vegetation physics before reconfiguration");
	if (types.size() > UINT_MAX / sizeof(UINT))
		throw std::invalid_argument("Too many vegetation collider types");
	for (const auto& type : types)
		if (type && (!std::isfinite(type->radius) || !std::isfinite(type->height) || type->radius <= 0 || type->height <= 0
			|| !std::isfinite(type->center.x) || !std::isfinite(type->center.y) || !std::isfinite(type->center.z)))
			throw std::invalid_argument("Invalid vegetation trunk collider");
	colliderTypes = std::move(types);
	std::vector<UINT> flags;
	flags.reserve(colliderTypes.size());
	for (const auto& type : colliderTypes)
		flags.push_back(type.has_value() ? 1u : 0u);
	if (!flags.empty())
	{
		enabledTypes = shaderBuffers->CreateUploadStructuredBuffer(flags.data(), static_cast<UINT>(flags.size() * sizeof(UINT)));
		if (!enabledTypes)
			throw std::runtime_error("Could not create vegetation physics type filter");
	}
	else
		enabledTypes.Reset();
	timer = QueryInterval;
}

size_t VegetationPhysics::KeyHash::operator()(const Key& k) const
{
	size_t result = k.x;
	for (UINT value : { k.z, k.type, k.seed })
		result ^= size_t(value) + 0x9e3779b9 + (result << 6) + (result >> 2);
	return result;
}

VegetationPhysics::Key VegetationPhysics::keyOf(const Record& item)
{
	return { std::bit_cast<UINT>(item.position.x), std::bit_cast<UINT>(item.position.z), item.type, item.seed };
}

void VegetationPhysics::beginFrame(Vector3 position, float deltaTime, bool active, PhysicsManager& physics)
{
	center = position;
	const bool wasEnabled = enabled;
	enabled = active && std::any_of(colliderTypes.begin(), colliderTypes.end(), [](const auto& t) { return t.has_value(); });
	if (enabled != wasEnabled)
	{
		++epoch;
		timer = QueryInterval;
	}
	if (!enabled)
	{
		for (auto& [key, body] : bodies)
			physics.removeBody(body.id);
		bodies.clear();
		candidates.clear();
		snapshotKeys.clear();
		snapshotValid = false;
		requested = false;
	}
	consume();
	if (!enabled)
		return;
	if (snapshotValid && distanceSquared(center, snapshotCenter) > MaxSnapshotMovement * MaxSnapshotMovement)
	{
		snapshotValid = false;
		timer = QueryInterval;
	}
	timer += deltaTime;
	requested = !pendingFence && !recorded && timer >= QueryInterval;
	reconcile(physics);
}

void VegetationPhysics::recordQuery(ID3D12GraphicsCommandList* cmd, const Vegetation::PlacementBuffers& placement)
{
	if (!enabled || !requested)
		return;
	struct Constants { Vector2 center; float radius, chunkSize; UINT capacity, typeCount; };
	const Constants params{ { center.x, center.z }, QueryRadius, placement.chunkSize, Capacity,
		static_cast<UINT>(colliderTypes.size()) };
	auto barrier = CD3DX12_RESOURCE_BARRIER::Transition(output.Get(), D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COPY_DEST);
	cmd->ResourceBarrier(1, &barrier);
	cmd->CopyBufferRegion(output.Get(), 0, zero.Get(), 0, HeaderBytes);
	barrier = CD3DX12_RESOURCE_BARRIER::Transition(output.Get(), D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	cmd->ResourceBarrier(1, &barrier);
	query.dispatch(cmd, &params, sizeof(params), placement.instances, placement.subgroups, enabledTypes.Get(), output.Get(), placement.subgroupCount);
	barrier = CD3DX12_RESOURCE_BARRIER::Transition(output.Get(), D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
	cmd->ResourceBarrier(1, &barrier);
	cmd->CopyBufferRegion(readback.Get(), 0, output.Get(), 0, HeaderBytes + Capacity * sizeof(Record));
	queryCenter = center;
	queryEpoch = epoch;
	recorded = true;
	requested = false;
	timer = 0;
}

void VegetationPhysics::submitted(ID3D12CommandQueue* queue)
{
	if (!recorded)
		return;
	pendingFence = nextFence++;
	check(queue->Signal(fence.Get(), pendingFence), "Could not signal vegetation readback fence");
	recorded = false;
}

void VegetationPhysics::consume()
{
	if (!pendingFence)
		return;
	const UINT64 completed = fence->GetCompletedValue();
	if (completed == UINT64_MAX)
		throw std::runtime_error("Device removed during vegetation readback");
	if (completed < pendingFence)
		return;
	pendingFence = 0;
	if (!enabled || queryEpoch != epoch || distanceSquared(center, queryCenter) > MaxSnapshotMovement * MaxSnapshotMovement)
	{
		timer = QueryInterval;
		return;
	}
	void* mapped{};
	D3D12_RANGE readRange{ 0, HeaderBytes + Capacity * sizeof(Record) };
	check(readback->Map(0, &readRange, &mapped), "Could not map vegetation readback");
	UINT count;
	std::memcpy(&count, mapped, sizeof(count));
	if (count > Capacity)
	{
		D3D12_RANGE written{ 0, 0 };
		readback->Unmap(0, &written);
		Logger::logError("Vegetation physics query overflow; increase readback capacity");
		throw std::runtime_error("Vegetation physics query overflow");
	}
	candidates.resize(count);
	if (count)
		std::memcpy(candidates.data(), static_cast<const char*>(mapped) + HeaderBytes, count * sizeof(Record));
	D3D12_RANGE written{ 0, 0 };
	readback->Unmap(0, &written);
	snapshotKeys.clear();
	snapshotKeys.reserve(candidates.size());
	for (const auto& item : candidates)
	{
		if (item.type >= colliderTypes.size() || !colliderTypes[item.type]
			|| !std::isfinite(item.position.x) || !std::isfinite(item.position.y) || !std::isfinite(item.position.z)
			|| !std::isfinite(item.rotation) || !std::isfinite(item.scale) || item.scale <= 0)
			throw std::runtime_error("Invalid vegetation placement in physics readback");
		if (!snapshotKeys.insert(keyOf(item)).second)
			throw std::runtime_error("Duplicate vegetation placement identity in physics readback");
	}
	snapshotCenter = queryCenter;
	snapshotValid = true;
}

void VegetationPhysics::reconcile(PhysicsManager& physics)
{
	const bool usable = snapshotValid && distanceSquared(center, snapshotCenter) <= MaxSnapshotMovement * MaxSnapshotMovement;
	for (auto it = bodies.begin(); it != bodies.end(); )
	{
		if (distanceSquared(center, it->second.record.position) > RemoveRadius * RemoveRadius
			|| (usable && !snapshotKeys.contains(it->first)))
		{
			physics.removeBody(it->second.id);
			it = bodies.erase(it);
		}
		else
			++it;
	}
	if (!usable)
		return;
	std::sort(candidates.begin(), candidates.end(), [&](const Record& a, const Record& b)
		{ return distanceSquared(a.position, center) < distanceSquared(b.position, center); });
	UINT created = 0;
	for (const auto& item : candidates)
	{
		const float distance = distanceSquared(item.position, center);
		if (created == CreateBudget || distance > RemoveRadius * RemoveRadius)
			break;
		const auto key = keyOf(item);
		auto existing = bodies.find(key);
		if (existing != bodies.end())
		{
			const auto& old = existing->second.record;
			if (old.position.y == item.position.y && old.scale == item.scale && old.rotation == item.rotation)
				continue;
			physics.removeBody(existing->second.id);
			bodies.erase(existing);
		}
		else if (distance > CreateRadius * CreateRadius)
			continue;
		const auto& shape = *colliderTypes[item.type];
		ObjectTransformation transform;
		transform.position = item.position;
		transform.scale = Vector3(item.scale);
		transform.orientation = Quaternion::CreateFromAxisAngle(Vector3::UnitY, item.rotation);
		auto body = physics.createCylinder(shape.height, shape.radius, transform, shape.center);
		if (body.IsInvalid())
		{
			Logger::logError("Could not create vegetation trunk body");
			throw std::runtime_error("Could not create vegetation trunk body");
		}
		bodies.emplace(key, Body{ body, item });
		++created;
	}
}

void VegetationPhysics::clear(PhysicsManager& physics)
{
	if (recorded || (pendingFence && fence->GetCompletedValue() < pendingFence))
		throw std::logic_error("Wait for vegetation GPU queries before clearing physics");
	for (auto& [key, body] : bodies)
		physics.removeBody(body.id);
	bodies.clear();
	candidates.clear();
	snapshotKeys.clear();
	colliderTypes.clear();
	enabledTypes.Reset();
	pendingFence = 0;
	++epoch;
	recorded = requested = enabled = snapshotValid = false;
	timer = 0;
}
