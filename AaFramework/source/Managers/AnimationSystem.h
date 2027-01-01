#pragma once

#include "../ECS/Scene.h"
#include "../ECS/Components.h"
#include "Resources/Animation/Animator.h"
#include "Resources/Animation/SkinningBuffer.h"

#include <memory>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

class EntityRenderManager;

class AnimationSystem
{
public:
	AnimationSystem(ECS::Scene& scene, EntityRenderManager& renderManager, ID3D12Device& device);
	~AnimationSystem();

	// Return false when the entity has no skinned model or the clip does not exist.
	bool play(ECS::Entity entity, std::string_view clip, bool loop = true);
	bool crossFade(ECS::Entity entity, std::string_view clip, float duration, bool loop = true);
	void stop(ECS::Entity entity, float fadeDuration = 0.f);
	void setSpeed(ECS::Entity entity, float speed);
	void setClipSpeed(ECS::Entity entity, std::string_view clip, float speed);
	float getClipSpeed(ECS::Entity entity, std::string_view clip) const;
	static float getClipSpeed(const ECS::AnimationComponent& component, std::string_view clip);

	SkeletalAnimation::Animator* getAnimator(ECS::Entity entity);

	void update(float deltaTime, UINT frameIndex);

private:
	struct Instance
	{
		std::unique_ptr<SkeletalAnimation::Animator> animator;
		std::unique_ptr<SkinningBuffer> buffer;
		SkeletalAnimation::Pose pose;
		std::vector<DirectX::SimpleMath::Matrix> palette;
		std::string appliedClip;
		bool appliedLoop = true;
	};

	Instance* find(ECS::Entity entity);
	Instance* getOrCreate(ECS::Entity entity);
	void destroy(ECS::Entity entity);
	void applyComponent(Instance& instance, const ECS::AnimationComponent& component);
	std::shared_ptr<const SkeletalAnimation::Asset> findSkeleton(ECS::Entity entity) const;
	void bindRenderEntities(ECS::Entity entity, const SkeletalAnimation::Asset& skeleton, const SkinningBuffer* buffer);
	void unbindRenderEntities(ECS::Entity entity, const SkinningBuffer* buffer);

	ECS::Scene& scene;
	EntityRenderManager& renderManager;
	ID3D12Device& device;

	std::unordered_map<ECS::Entity, Instance, ECS::EntityHash> instances;
	// Entities with an AnimationComponent whose skinned render entity does not exist yet.
	std::unordered_set<ECS::Entity, ECS::EntityHash> pending;
	// Released on the next update, after render entities stopped referencing their buffers.
	std::vector<Instance> retired;

	uint64_t addedSubscription{};
	uint64_t changedSubscription{};
	uint64_t removedSubscription{};
};
