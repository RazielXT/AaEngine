#include "Resources/Animation/SkeletalAnimation.h"

#include <algorithm>
#include <cfloat>
#include <cmath>

using namespace DirectX::SimpleMath;

namespace SkeletalAnimation
{
	Matrix Transform::toMatrix() const
	{
		return Matrix::CreateScale(scale) * Matrix::CreateFromQuaternion(rotation) * Matrix::CreateTranslation(translation);
	}

	const Clip* Asset::findClip(std::string_view clipName) const
	{
		for (const auto& clip : clips)
			if (clip.name == clipName)
				return &clip;

		return nullptr;
	}

	bool finalize(Asset& asset)
	{
		const auto count = static_cast<uint32_t>(asset.bones.size());
		std::vector<std::vector<uint32_t>> children(count);
		std::vector<uint32_t> order;
		order.reserve(count);

		for (uint32_t i = 0; i < count; i++)
		{
			const auto parent = asset.bones[i].parentIndex;
			if (parent < 0)
				order.push_back(i);
			else if (static_cast<uint32_t>(parent) >= count)
				return false;
			else
				children[parent].push_back(i);
		}

		for (size_t i = 0; i < order.size(); i++)
			for (auto child : children[order[i]])
				order.push_back(child);

		// Bones unreachable from a root are part of a cycle.
		if (order.size() != count)
			return false;

		std::vector<uint32_t> remap(count);
		for (uint32_t i = 0; i < count; i++)
			remap[order[i]] = i;

		std::vector<Bone> sorted;
		sorted.reserve(count);
		for (auto index : order)
		{
			auto& bone = sorted.emplace_back(std::move(asset.bones[index]));
			if (bone.parentIndex >= 0)
				bone.parentIndex = static_cast<int32_t>(remap[bone.parentIndex]);
		}
		asset.bones = std::move(sorted);

		for (auto& clip : asset.clips)
		{
			for (auto& track : clip.tracks)
			{
				if (track.boneIndex >= count)
					return false;

				track.boneIndex = remap[track.boneIndex];
				std::stable_sort(track.keyframes.begin(), track.keyframes.end(),
					[](const TransformKeyframe& a, const TransformKeyframe& b) { return a.time < b.time; });
			}
		}

		if (asset.inverseBindMatrices.size() == count)
		{
			std::vector<Matrix> sortedInverseBind;
			sortedInverseBind.reserve(count);
			for (auto index : order)
				sortedInverseBind.push_back(asset.inverseBindMatrices[index]);
			asset.inverseBindMatrices = std::move(sortedInverseBind);
		}
		else
		{
			std::vector<Matrix> model(count);
			asset.inverseBindMatrices.resize(count);
			for (uint32_t i = 0; i < count; i++)
			{
				const auto& bone = asset.bones[i];
				model[i] = bone.bind.toMatrix();
				if (bone.parentIndex >= 0)
					model[i] *= model[bone.parentIndex];

				asset.inverseBindMatrices[i] = model[i].Invert();
			}
		}

		return true;
	}

	void setBindPose(const Asset& asset, Pose& pose)
	{
		pose.resize(asset.bones.size());
		for (size_t i = 0; i < pose.size(); i++)
			pose[i] = asset.bones[i].bind;
	}

	static Transform interpolate(const Transform& a, const Transform& b, float t)
	{
		return {
			Vector3::Lerp(a.translation, b.translation, t),
			Quaternion::Slerp(a.rotation, b.rotation, t),
			Vector3::Lerp(a.scale, b.scale, t)
		};
	}

	static Transform sampleTrack(const BoneTrack& track, float time, float duration, bool loop)
	{
		const auto& keys = track.keyframes;
		const auto& first = keys.front();
		const auto& last = keys.back();

		if (time < first.time || time >= last.time)
		{
			// Looping clips blend from the last key back to the first across the clip boundary.
			const float wrapSpan = duration - last.time + first.time;
			if (!loop || keys.size() < 2 || wrapSpan <= 0.f)
				return time < first.time ? first.transform : last.transform;

			const float elapsed = time >= last.time ? time - last.time : time + duration - last.time;
			return interpolate(last.transform, first.transform, std::clamp(elapsed / wrapSpan, 0.f, 1.f));
		}

		const auto next = std::upper_bound(keys.begin(), keys.end(), time,
			[](float value, const TransformKeyframe& key) { return value < key.time; });
		const auto previous = next - 1;
		const float span = next->time - previous->time;

		return interpolate(previous->transform, next->transform, span > 0.f ? (time - previous->time) / span : 0.f);
	}

	void sampleClip(const Clip& clip, float time, bool loop, Pose& pose)
	{
		if (loop && clip.duration > 0.f)
		{
			time = std::fmod(time, clip.duration);
			if (time < 0.f)
				time += clip.duration;
		}
		else
			time = std::clamp(time, 0.f, clip.duration);

		for (const auto& track : clip.tracks)
		{
			if (track.boneIndex < pose.size() && !track.keyframes.empty())
				pose[track.boneIndex] = sampleTrack(track, time, clip.duration, loop);
		}
	}

	void buildPalette(const Asset& asset, const Pose& pose, std::vector<Matrix>& palette)
	{
		const auto count = std::min(asset.bones.size(), pose.size());
		palette.resize(count);

		for (size_t i = 0; i < count; i++)
		{
			palette[i] = pose[i].toMatrix();
			if (const auto parent = asset.bones[i].parentIndex; parent >= 0)
				palette[i] *= palette[parent];
		}

		for (size_t i = 0; i < count; i++)
			palette[i] = asset.inverseBindMatrices[i] * palette[i];
	}

	DirectX::BoundingBox computeAnimatedBounds(const Asset& asset, const std::vector<Vector3>& positions,
		const std::vector<VertexInfluence>& influences, uint32_t samplesPerClip)
	{
		if (positions.empty())
			return {};

		Vector3 minimum(FLT_MAX, FLT_MAX, FLT_MAX);
		Vector3 maximum(-FLT_MAX, -FLT_MAX, -FLT_MAX);
		std::vector<Vector3> skinned(positions.size());
		std::vector<float> weights(positions.size());
		std::vector<Matrix> palette;
		Pose pose;

		auto extend = [&]()
		{
			buildPalette(asset, pose, palette);
			std::fill(skinned.begin(), skinned.end(), Vector3::Zero);
			std::fill(weights.begin(), weights.end(), 0.f);

			for (const auto& influence : influences)
			{
				if (influence.vertexIndex >= positions.size() || influence.boneIndex >= palette.size())
					continue;

				skinned[influence.vertexIndex] += Vector3::Transform(positions[influence.vertexIndex], palette[influence.boneIndex]) * influence.weight;
				weights[influence.vertexIndex] += influence.weight;
			}

			for (size_t i = 0; i < positions.size(); i++)
			{
				const auto position = weights[i] > 0.f ? skinned[i] / weights[i] : positions[i];
				minimum = Vector3::Min(minimum, position);
				maximum = Vector3::Max(maximum, position);
			}
		};

		setBindPose(asset, pose);
		extend();

		for (const auto& clip : asset.clips)
		{
			for (uint32_t sample = 0; sample <= samplesPerClip; sample++)
			{
				setBindPose(asset, pose);
				sampleClip(clip, clip.duration * sample / std::max(samplesPerClip, 1u), false, pose);
				extend();
			}
		}

		DirectX::BoundingBox bounds;
		DirectX::BoundingBox::CreateFromPoints(bounds, minimum, maximum);
		return bounds;
	}
}
