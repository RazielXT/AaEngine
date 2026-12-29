#pragma once

#include "RenderObject/Vegetation/Vegetation.h"
#include "JoltHeader.h"
#include <Jolt/Physics/Body/BodyID.h>
#include <optional>
#include <unordered_map>
#include <unordered_set>

class PhysicsManager;
class ShaderDataBuffers;
class ShaderLibrary;

// Indexed by the flattened layer/type order passed to Vegetation::setLayers.
struct VegetationTrunkCollider
{
	float radius{};
	float height{};
	Vector3 center{};
};

class VegetationPhysics
{
public:
	void initialize(ID3D12Device&, ShaderLibrary&, ShaderDataBuffers&);
	void configure(std::vector<std::optional<VegetationTrunkCollider>> types);
	void beginFrame(Vector3 center, float deltaTime, bool enabled, PhysicsManager&);
	void recordQuery(ID3D12GraphicsCommandList*, const Vegetation::PlacementBuffers&);
	void submitted(ID3D12CommandQueue*);
	void clear(PhysicsManager&);

private:
	struct QueryShader : ComputeShader
	{
		void dispatch(ID3D12GraphicsCommandList*, const void*, UINT, ID3D12Resource*, ID3D12Resource*, ID3D12Resource*, ID3D12Resource*, UINT);
	};
	struct Record
	{
		Vector3 position;
		float rotation;
		float scale;
		UINT type;
		UINT seed;
		UINT padding;
	};
	struct Key
	{
		UINT x, z, type, seed;
		bool operator==(const Key&) const = default;
	};
	struct KeyHash
	{
		size_t operator()(const Key& key) const;
	};
	struct Body
	{
		JPH::BodyID id;
		Record record;
	};
	static constexpr UINT Capacity = 32768;
	static constexpr float CreateRadius = 80;
	static constexpr float RemoveRadius = 100;
	static constexpr float QueryRadius = 120;
	static constexpr float MaxSnapshotMovement = 15;
	static constexpr UINT CreateBudget = 128;
	static constexpr float QueryInterval = 0.25f;

	static Key keyOf(const Record&);
	void consume();
	void reconcile(PhysicsManager&);

	QueryShader query;
	ComPtr<ID3D12Resource> output, readback, zero, enabledTypes;
	ComPtr<ID3D12Fence> fence;
	ShaderDataBuffers* shaderBuffers{};
	std::vector<std::optional<VegetationTrunkCollider>> colliderTypes;
	std::vector<Record> candidates;
	std::unordered_set<Key, KeyHash> snapshotKeys;
	std::unordered_map<Key, Body, KeyHash> bodies;
	Vector3 center{}, queryCenter{}, snapshotCenter{};
	float timer{};
	UINT64 nextFence = 1, pendingFence{};
	UINT64 epoch{}, queryEpoch{};
	bool enabled{}, requested{}, recorded{}, snapshotValid{};
};
