#pragma once

#include "WildlifeSpecies.h"
#include "Utils/Directx.h"

class RenderEntity;
class VertexBufferModel;
class MaterialInstance;

// Textured double quad flapped by the vertex shader, orbiting anchors above the ground.
class Butterflies : public WildlifeSpecies
{
public:

	~Butterflies() override;

	void loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device) override;
	std::unique_ptr<Creature> spawn(Vector3 position, const WildlifeContext& context) override;
	void update(Creature& creature, const WildlifeContext& context) override;
	void syncRender(std::span<const std::unique_ptr<Creature>> creatures, const WildlifeContext& context) override;
	size_t getActiveCount(std::span<const std::unique_ptr<Creature>> creatures) const override;
	void clear(RenderWorld& renderWorld) override;

private:

	struct Butterfly : Creature
	{
		Vector3 anchor;
		Vector3 targetAnchor;
		float time{};
		float hopTimer{};
		float wingspan = 0.25f;
		float yaw{};
		// Random frequencies and phases that make each flight path distinct.
		Vector3 frequency;
		Vector3 phase;
		float flapPhase{};
		float flapSpeed{};
		uint32_t variation{};
		Matrix worldMatrix = Matrix::Identity;
		Matrix previousWorldMatrix = Matrix::Identity;
		bool visible = true;
	};

	struct InstanceData
	{
		DirectX::XMFLOAT4X4 worldMatrix;
		DirectX::XMFLOAT4X4 previousWorldMatrix;
		float flapPhase;
		float flapSpeed;
		uint32_t variation;
		float padding{};
	};

	static Vector3 flightOffset(const Butterfly& butterfly, const ButterflySettings& settings);
	void hop(Butterfly& butterfly, const WildlifeContext& context) const;
	void ensureInstanceBuffer(size_t count);

	ID3D12Device* device{};
	VertexBufferModel* model{};
	MaterialInstance* material{};
	RenderEntity* batchEntity{};

	ComPtr<ID3D12Resource> instanceBuffer;
	uint8_t* mappedInstances{};
	size_t instanceCapacity{};
	UINT frameRegionSize{};
};
