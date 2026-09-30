#pragma once

#include <string>
#include <memory>
#include <DirectXCollision.h>
#include <format>
#include <SimpleMath.h>
#include "Resources/Model/VertexBufferModel.h"
#include "Resources/Model/ModelParseOptions.h"

using namespace DirectX::SimpleMath;

namespace SkeletalAnimation
{
	struct Asset;
}

namespace OgreMeshFileParser
{
	struct BoneAssignment
	{
		uint32_t vertexIndex{};
		uint16_t boneHandle{};
		float weight{};
	};

	struct SubmeshInfo
	{
		VertexBufferModel* model;

		std::string name;
		std::string materialName;
		bool usesSharedVertices{};
		std::vector<BoneAssignment> boneAssignments;

		// Interleaved CPU vertex data, released once the GPU buffer is created.
		std::vector<char> vertexData;
		uint32_t vertexStride{};
	};
	struct MeshInfo
	{
		std::vector<SubmeshInfo> submeshes;
		std::vector<BoneAssignment> sharedBoneAssignments;
		std::shared_ptr<SkeletalAnimation::Asset> skeleton;
		std::string skeletonName;

		DirectX::BoundingBox boundingBox;
		DirectX::BoundingSphere boundingSphere;
	};

	MeshInfo load(std::string filename, ModelParseOptions);
};
