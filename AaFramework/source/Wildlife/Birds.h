#pragma once

#include "WildlifeSpecies.h"

#include <array>
#include <string_view>

class VertexBufferModel;
class MaterialInstance;

// Skinned birds flying generated splines, occasionally landing to idle and walk.
class Birds : public WildlifeSpecies
{
public:

	void loadResources(GraphicsResources& resources, DirectX::ResourceUploadBatch& batch, ID3D12Device& device) override;
	std::unique_ptr<Creature> spawn(Vector3 position, const WildlifeContext& context) override;
	void update(Creature& creature, const WildlifeContext& context) override;

private:

	enum class State { Flying, Landing, Idle, Walking, TakeOff };

	struct Bird : Creature
	{
		State state = State::Flying;
		// Catmull-Rom control points, flying the segment between the middle two.
		std::array<Vector3, 4> waypoints;
		// Bezier used by takeoff and landing.
		std::array<Vector3, 4> approach;
		Vector3 walkTarget;
		float progress{};
		float duration{};
		float timer{};
		float flightTime{};
		float groundTime{};
		float speed{};
		float yaw{};
		float pitch{};
		float roll{};
		float clipTimer{};
		std::string_view clip;
	};

	void startFlying(Bird& bird, Vector3 position, Vector3 direction, const WildlifeContext& context) const;
	void startIdle(Bird& bird, const WildlifeContext& context) const;
	void startWalking(Bird& bird, const WildlifeContext& context) const;
	void startTakeOff(Bird& bird, const Vector3* threat, const WildlifeContext& context) const;
	bool tryStartLanding(Bird& bird, const WildlifeContext& context) const;

	void updateFlying(Bird& bird, const WildlifeContext& context) const;
	void updateLanding(Bird& bird, const WildlifeContext& context) const;
	void updateWalking(Bird& bird, const WildlifeContext& context) const;

	Vector3 nextWaypoint(const Bird& bird, Vector3 from, Vector3 heading, const WildlifeContext& context) const;
	// Smoothly turns toward the travel direction, banking while airborne.
	void orient(Bird& bird, Vector3 direction, float pitchScale, const WildlifeContext& context) const;
	void setClip(Bird& bird, std::string_view clip, bool loop, const WildlifeContext& context) const;
	void apply(const Bird& bird, const WildlifeContext& context) const;
	const Vector3* findThreat(Vector3 position, float distance, const WildlifeContext& context) const;

	VertexBufferModel* model{};
	MaterialInstance* material{};
	// Height of the model origin above its feet, in unscaled mesh units.
	float footOffset{};
};
