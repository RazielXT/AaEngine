#pragma once

#include "Resources/Animation/SkeletalAnimation.h"

namespace SkeletalAnimation
{
	class Animator
	{
	public:

		explicit Animator(std::shared_ptr<const Asset> asset);

		// Starts the clip immediately, replacing all other playing clips.
		bool play(std::string_view clip, bool loop = true, float speed = 1.f);
		// Fades the clip in and all other clips out over the duration.
		bool crossFade(std::string_view clip, float duration, bool loop = true, float speed = 1.f);
		// Fades all clips out towards the bind pose.
		void stop(float fadeDuration = 0.f);

		void setSpeed(float speed);
		float getSpeed() const;
		bool setClipSpeed(std::string_view clip, float speed);
		bool isPlaying(std::string_view clip) const;

		void update(float deltaTime);
		void evaluate(Pose& pose);

		const Asset& getAsset() const;

	private:

		struct Layer
		{
			const Clip* clip{};
			float time{};
			float speed = 1.f;
			float weight{};
			float targetWeight{};
			float fadeRate{};
			bool loop = true;
		};

		void fadeTo(Layer& layer, float target, float duration);

		std::shared_ptr<const Asset> asset;
		std::vector<Layer> layers;
		float globalSpeed = 1.f;
		Pose sample;
	};
}
