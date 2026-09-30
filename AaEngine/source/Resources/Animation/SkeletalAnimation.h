#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <SimpleMath.h>

namespace SkeletalAnimation
{
	struct Bone
	{
		std::string name;
		uint32_t sourceId{};
		int32_t parentIndex = -1;
		DirectX::SimpleMath::Vector3 bindTranslation{};
		DirectX::SimpleMath::Quaternion bindRotation = DirectX::SimpleMath::Quaternion::Identity;
		DirectX::SimpleMath::Vector3 bindScale = DirectX::SimpleMath::Vector3::One;
	};

	struct TransformKeyframe
	{
		float time{};
		DirectX::SimpleMath::Vector3 translation{};
		DirectX::SimpleMath::Quaternion rotation = DirectX::SimpleMath::Quaternion::Identity;
		DirectX::SimpleMath::Vector3 scale = DirectX::SimpleMath::Vector3::One;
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
	};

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
}