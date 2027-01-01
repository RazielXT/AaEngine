#pragma once

enum class WildlifeType
{
	Butterfly,
	Bird,
	Count
};

constexpr const char* WildlifeTypeNames[] = { "Butterfly", "Bird" };

// Population rules shared by all species. Distances are horizontal, from the camera.
struct WildlifeSpawnSettings
{
	bool enabled = true;
	int maxCount = 10;
	float minSpawnDistance = 5.0f;
	float maxSpawnDistance = 40.0f;
	float despawnDistance = 60.0f;
	float spawnInterval = 0.5f;
};

struct ButterflySettings
{
	WildlifeSpawnSettings spawn{ true, 40, 4.0f, 35.0f, 50.0f, 0.2f };

	float maxSlopeDegrees = 30.0f;
	float minWingspan = 0.18f;
	float maxWingspan = 0.3f;
	float minHeight = 0.5f;
	float maxHeight = 1.6f;
	float orbitRadius = 0.9f;
	float flapSpeed = 24.0f;
	float minHopInterval = 4.0f;
	float maxHopInterval = 10.0f;
	float hopDistance = 5.0f;
	float homeRange = 12.0f;
};

struct BirdSettings
{
	WildlifeSpawnSettings spawn{ true, 6, 25.0f, 90.0f, 140.0f, 2.0f };

	float scale = 1.0f;
	float flyingSpawnChance = 0.5f;
	float minFlightHeight = 8.0f;
	float maxFlightHeight = 30.0f;
	float slowSpeed = 10.0f;
	float mediumSpeed = 15.0f;
	float fastSpeed = 20.0f;
	float minFlightTime = 12.0f;
	float landChance = 0.4f;
	float maxSlopeDegrees = 25.0f;
	float minGroundTime = 15.0f;
	float maxGroundTime = 45.0f;
	float walkSpeed = 0.35f;
	float spookDistance = 8.0f;
};

struct WildlifeSettings
{
	ButterflySettings butterfly;
	BirdSettings bird;

	const WildlifeSpawnSettings& spawn(WildlifeType type) const
	{
		return type == WildlifeType::Bird ? bird.spawn : butterfly.spawn;
	}
};
