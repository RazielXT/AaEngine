#include "Resources/Animation/Animator.h"

#include <algorithm>
#include <cmath>

using namespace DirectX::SimpleMath;

namespace SkeletalAnimation
{
	Animator::Animator(std::shared_ptr<const Asset> a) : asset(std::move(a))
	{
	}

	bool Animator::play(std::string_view clipName, bool loop, float speed)
	{
		const auto* clip = asset->findClip(clipName);
		if (!clip)
			return false;

		layers.clear();
		layers.push_back({ clip, 0.f, speed, 1.f, 1.f, 0.f, loop });
		return true;
	}

	bool Animator::crossFade(std::string_view clipName, float duration, bool loop, float speed)
	{
		const auto* clip = asset->findClip(clipName);
		if (!clip)
			return false;

		auto it = std::find_if(layers.begin(), layers.end(), [clip](const Layer& l) { return l.clip == clip; });
		if (it == layers.end())
		{
			layers.push_back({ clip, 0.f, speed, 0.f, 0.f, 0.f, loop });
			it = layers.end() - 1;
		}
		it->loop = loop;
		it->speed = speed;

		for (auto& layer : layers)
			fadeTo(layer, layer.clip == clip ? 1.f : 0.f, duration);

		std::erase_if(layers, [](const Layer& l) { return l.weight <= 0.f && l.targetWeight <= 0.f; });
		return true;
	}

	void Animator::stop(float fadeDuration)
	{
		for (auto& layer : layers)
			fadeTo(layer, 0.f, fadeDuration);

		std::erase_if(layers, [](const Layer& l) { return l.weight <= 0.f; });
	}

	void Animator::setSpeed(float speed)
	{
		globalSpeed = speed;
	}

	float Animator::getSpeed() const
	{
		return globalSpeed;
	}

	bool Animator::setClipSpeed(std::string_view clipName, float speed)
	{
		bool found = false;
		for (auto& layer : layers)
		{
			if (layer.clip->name == clipName)
			{
				layer.speed = speed;
				found = true;
			}
		}
		return found;
	}

	bool Animator::isPlaying(std::string_view clipName) const
	{
		for (const auto& layer : layers)
		{
			if (layer.clip->name == clipName && layer.targetWeight > 0.f)
				return layer.loop || layer.time < layer.clip->duration;
		}
		return false;
	}

	void Animator::fadeTo(Layer& layer, float target, float duration)
	{
		layer.targetWeight = target;
		if (duration <= 0.f)
		{
			layer.weight = target;
			layer.fadeRate = 0.f;
		}
		else
			layer.fadeRate = std::abs(target - layer.weight) / duration;
	}

	void Animator::update(float deltaTime)
	{
		for (auto& layer : layers)
		{
			const float duration = layer.clip->duration;
			layer.time += deltaTime * layer.speed * globalSpeed;

			if (layer.loop && duration > 0.f)
			{
				layer.time = std::fmod(layer.time, duration);
				if (layer.time < 0.f)
					layer.time += duration;
			}
			else
				layer.time = std::clamp(layer.time, 0.f, duration);

			const float step = layer.fadeRate * deltaTime;
			if (layer.weight < layer.targetWeight)
				layer.weight = std::min(layer.targetWeight, layer.weight + step);
			else
				layer.weight = std::max(layer.targetWeight, layer.weight - step);
		}

		std::erase_if(layers, [](const Layer& l) { return l.weight <= 0.f && l.targetWeight <= 0.f; });
	}

	void Animator::evaluate(Pose& pose)
	{
		if (layers.size() == 1 && layers.front().weight >= 1.f)
		{
			setBindPose(*asset, pose);
			sampleClip(*layers.front().clip, layers.front().time, layers.front().loop, pose);
			return;
		}

		pose.assign(asset->bones.size(), { Vector3::Zero, Quaternion(0.f, 0.f, 0.f, 0.f), Vector3::Zero });

		auto accumulate = [&pose](const Pose& source, float weight)
		{
			for (size_t i = 0; i < pose.size(); i++)
			{
				pose[i].translation += source[i].translation * weight;
				pose[i].scale += source[i].scale * weight;

				// Keep rotations in one hemisphere so opposite-sign equivalents don't cancel out.
				auto rotation = source[i].rotation;
				if (pose[i].rotation.Dot(rotation) < 0.f)
					rotation = -rotation;
				pose[i].rotation += rotation * weight;
			}
		};

		float totalWeight{};
		for (const auto& layer : layers)
		{
			if (layer.weight <= 0.f)
				continue;

			setBindPose(*asset, sample);
			sampleClip(*layer.clip, layer.time, layer.loop, sample);
			accumulate(sample, layer.weight);
			totalWeight += layer.weight;
		}

		// Remaining weight goes to the bind pose, so fading out settles into it.
		if (totalWeight < 1.f)
		{
			setBindPose(*asset, sample);
			accumulate(sample, 1.f - totalWeight);
		}

		const float normalization = 1.f / std::max(totalWeight, 1.f);
		for (auto& transform : pose)
		{
			transform.translation *= normalization;
			transform.scale *= normalization;
			transform.rotation.Normalize();
		}
	}

	const Asset& Animator::getAsset() const
	{
		return *asset;
	}
}
