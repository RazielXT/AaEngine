#pragma once

#include "WildlifeSpecies.h"

class VertexBufferModel;
class MaterialInstance;

// Textured double quad flapped by the vertex shader, orbiting anchors above the ground.
class Butterflies : public WildlifeSpecies
{
public:

	void loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device) override;
	std::unique_ptr<Creature> spawn(Vector3 position, const WildlifeContext& context) override;
	void update(Creature& creature, const WildlifeContext& context) override;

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
	};

	static Vector3 flightOffset(const Butterfly& butterfly, const ButterflySettings& settings);
	void hop(Butterfly& butterfly, const WildlifeContext& context) const;

	VertexBufferModel* model{};
	MaterialInstance* material{};
};
