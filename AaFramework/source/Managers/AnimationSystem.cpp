#include "AnimationSystem.h"
#include "EntityRenderManager.h"
#include "Resources/Model/VertexBufferModel.h"

AnimationSystem::AnimationSystem(ECS::Scene& s, EntityRenderManager& manager, ID3D12Device& d)
	: scene(s), renderManager(manager), device(d)
{
	addedSubscription = scene.Events<ECS::AnimationComponent>().SubscribeAdded(
		[this](ECS::Entity entity, ECS::AnimationComponent&)
		{
			if (!getOrCreate(entity))
				pending.insert(entity);
		});
	changedSubscription = scene.Events<ECS::AnimationComponent>().SubscribeChanged(
		[this](ECS::Entity entity, ECS::AnimationComponent& component)
		{
			if (auto* instance = find(entity))
				applyComponent(*instance, component);
		});
	removedSubscription = scene.Events<ECS::AnimationComponent>().SubscribeRemoved(
		[this](ECS::Entity entity, ECS::AnimationComponent&)
		{
			pending.erase(entity);
			destroy(entity);
		});
}

AnimationSystem::~AnimationSystem()
{
	scene.Events<ECS::AnimationComponent>().Unsubscribe(addedSubscription);
	scene.Events<ECS::AnimationComponent>().Unsubscribe(changedSubscription);
	scene.Events<ECS::AnimationComponent>().Unsubscribe(removedSubscription);
}

bool AnimationSystem::play(ECS::Entity entity, std::string_view clip, bool loop)
{
	auto* instance = getOrCreate(entity);
	return instance && instance->animator->play(clip, loop, getClipSpeed(entity, clip));
}

bool AnimationSystem::crossFade(ECS::Entity entity, std::string_view clip, float duration, bool loop)
{
	auto* instance = getOrCreate(entity);
	return instance && instance->animator->crossFade(clip, duration, loop, getClipSpeed(entity, clip));
}

void AnimationSystem::stop(ECS::Entity entity, float fadeDuration)
{
	if (auto* instance = find(entity))
		instance->animator->stop(fadeDuration);
}

void AnimationSystem::setSpeed(ECS::Entity entity, float speed)
{
	if (auto* instance = getOrCreate(entity))
		instance->animator->setSpeed(speed);
}

void AnimationSystem::setClipSpeed(ECS::Entity entity, std::string_view clip, float speed)
{
	if (auto* component = scene.GetComponent<ECS::AnimationComponent>(entity))
	{
		if (speed == 1.0f)
		{
			if (auto it = component->clipSpeeds.find(clip); it != component->clipSpeeds.end())
				component->clipSpeeds.erase(it);
		}
		else
			component->clipSpeeds[std::string(clip)] = speed;
	}

	if (auto* instance = find(entity))
		instance->animator->setClipSpeed(clip, speed);
}

float AnimationSystem::getClipSpeed(ECS::Entity entity, std::string_view clip) const
{
	if (const auto* component = scene.GetComponent<ECS::AnimationComponent>(entity))
		return getClipSpeed(*component, clip);

	return 1.0f;
}

float AnimationSystem::getClipSpeed(const ECS::AnimationComponent& component, std::string_view clip)
{
	if (const auto it = component.clipSpeeds.find(clip); it != component.clipSpeeds.end())
		return it->second;

	return 1.0f;
}

SkeletalAnimation::Animator* AnimationSystem::getAnimator(ECS::Entity entity)
{
	auto* instance = getOrCreate(entity);
	return instance ? instance->animator.get() : nullptr;
}

void AnimationSystem::update(float deltaTime, UINT frameIndex)
{
	retired.clear();

	for (auto it = pending.begin(); it != pending.end();)
	{
		if (!scene.IsAlive(*it) || !scene.HasComponent<ECS::AnimationComponent>(*it) || getOrCreate(*it))
			it = pending.erase(it);
		else
			++it;
	}

	for (auto it = instances.begin(); it != instances.end();)
	{
		const auto entity = it->first;
		auto& instance = it->second;

		if (!scene.IsAlive(entity))
		{
			retired.push_back(std::move(instance));
			it = instances.erase(it);
			continue;
		}

		// The render model was replaced by one with another skeleton.
		const auto skeleton = findSkeleton(entity);
		if (skeleton && skeleton.get() != &instance.animator->getAsset())
		{
			unbindRenderEntities(entity, instance.buffer.get());
			retired.push_back(std::move(instance));
			it = instances.erase(it);
			if (scene.HasComponent<ECS::AnimationComponent>(entity))
				pending.insert(entity);
			continue;
		}

		const auto& asset = instance.animator->getAsset();
		instance.animator->update(deltaTime);
		instance.animator->evaluate(instance.pose);
		SkeletalAnimation::buildPalette(asset, instance.pose, instance.palette);
		instance.buffer->write(instance.palette, frameIndex);
		bindRenderEntities(entity, asset, instance.buffer.get());
		++it;
	}
}

AnimationSystem::Instance* AnimationSystem::find(ECS::Entity entity)
{
	auto it = instances.find(entity);
	return it == instances.end() ? nullptr : &it->second;
}

AnimationSystem::Instance* AnimationSystem::getOrCreate(ECS::Entity entity)
{
	if (auto* instance = find(entity))
		return instance;

	if (!scene.IsAlive(entity))
		return nullptr;

	auto skeleton = findSkeleton(entity);
	if (!skeleton)
		return nullptr;

	Instance instance;
	instance.buffer = std::make_unique<SkinningBuffer>(device, static_cast<uint32_t>(skeleton->bones.size()));
	instance.animator = std::make_unique<SkeletalAnimation::Animator>(std::move(skeleton));

	auto& created = instances.emplace(entity, std::move(instance)).first->second;
	if (auto* component = scene.GetComponent<ECS::AnimationComponent>(entity))
		applyComponent(created, *component);

	return &created;
}

void AnimationSystem::destroy(ECS::Entity entity)
{
	auto it = instances.find(entity);
	if (it == instances.end())
		return;

	unbindRenderEntities(entity, it->second.buffer.get());
	retired.push_back(std::move(it->second));
	instances.erase(it);
}

void AnimationSystem::applyComponent(Instance& instance, const ECS::AnimationComponent& component)
{
	const float clipSpeed = getClipSpeed(component, component.clip);
	if (component.clip != instance.appliedClip || component.loop != instance.appliedLoop)
	{
		if (component.clip.empty())
			instance.animator->stop(component.crossFadeDuration);
		else
		{
			// The first clip starts immediately instead of fading in from the bind pose.
			const float fade = instance.appliedClip.empty() ? 0.f : component.crossFadeDuration;
			instance.animator->crossFade(component.clip, fade, component.loop, clipSpeed);
		}

		instance.appliedClip = component.clip;
		instance.appliedLoop = component.loop;
	}
	else if (!component.clip.empty())
	{
		instance.animator->setClipSpeed(component.clip, clipSpeed);
	}

	instance.animator->setSpeed(component.speed);
}

std::shared_ptr<const SkeletalAnimation::Asset> AnimationSystem::findSkeleton(ECS::Entity entity) const
{
	if (const auto* bindings = renderManager.getRenderBindings(entity))
	{
		for (const auto& binding : *bindings)
		{
			const auto* model = binding.entity ? binding.entity->geometry.getModel() : nullptr;
			if (model && model->skinning && model->skinning->skeleton)
				return model->skinning->skeleton;
		}
	}

	return {};
}

void AnimationSystem::bindRenderEntities(ECS::Entity entity, const SkeletalAnimation::Asset& skeleton, const SkinningBuffer* buffer)
{
	if (const auto* bindings = renderManager.getRenderBindings(entity))
	{
		for (const auto& binding : *bindings)
		{
			const auto* model = binding.entity ? binding.entity->geometry.getModel() : nullptr;
			if (model && model->skinning && model->skinning->skeleton.get() == &skeleton)
				binding.entity->skinning = buffer;
		}
	}
}

void AnimationSystem::unbindRenderEntities(ECS::Entity entity, const SkinningBuffer* buffer)
{
	if (const auto* bindings = renderManager.getRenderBindings(entity))
	{
		for (const auto& binding : *bindings)
		{
			if (binding.entity && binding.entity->skinning == buffer)
				binding.entity->skinning = nullptr;
		}
	}
}
