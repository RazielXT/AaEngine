#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <DirectXCollision.h>
#include <SimpleMath.h>

namespace SkeletalAnimation
{
	struct Transform
	{
		DirectX::SimpleMath::Vector3 translation{};
		DirectX::SimpleMath::Quaternion rotation = DirectX::SimpleMath::Quaternion::Identity;
		DirectX::SimpleMath::Vector3 scale = DirectX::SimpleMath::Vector3::One;

		DirectX::SimpleMath::Matrix toMatrix() const;
	};

	struct Bone
	{
		std::string name;
		uint32_t sourceId{};
		// Parents always precede children after finalize().
		int32_t parentIndex = -1;
		Transform bind;
	};

	// Keyframe transforms are absolute bone-local transforms, not offsets from the bind pose.
	struct TransformKeyframe
	{
		float time{};
		Transform transform;
	};

	struct BoneTrack
	{
		uint32_t boneIndex{};
		std::vector<TransformKeyframe> keyframes;
	};

	struct Clip
	{
		std::string name;
		float duration{};
		std::vector<BoneTrack> tracks;
	};

	struct Asset
	{
		std::string name;
		std::vector<Bone> bones;
		std::vector<Clip> clips;
		std::vector<DirectX::SimpleMath::Matrix> inverseBindMatrices;

		const Clip* findClip(std::string_view name) const;
	};

	// Sorts bones parents-first and computes inverse bind matrices when not already provided; fails on broken hierarchy.
	bool finalize(Asset& asset);

	using Pose = std::vector<Transform>;

	void setBindPose(const Asset& asset, Pose& pose);
	// Overwrites only bones animated by the clip.
	void sampleClip(const Clip& clip, float time, bool loop, Pose& pose);
	// Skinning matrices: inverse bind * bone model-space transform (row-vector convention).
	void buildPalette(const Asset& asset, const Pose& pose, std::vector<DirectX::SimpleMath::Matrix>& palette);

	struct VertexInfluence
	{
		uint32_t vertexIndex{};
		uint32_t boneIndex{};
		float weight{};
	};

	struct MeshBinding
	{
		std::shared_ptr<const Asset> skeleton;
		std::vector<VertexInfluence> influences;
	};

	// Bounds of skinned positions over the bind pose and evenly spaced samples of every clip.
	DirectX::BoundingBox computeAnimatedBounds(const Asset& asset, const std::vector<DirectX::SimpleMath::Vector3>& positions,
		const std::vector<VertexInfluence>& influences, uint32_t samplesPerClip);
}