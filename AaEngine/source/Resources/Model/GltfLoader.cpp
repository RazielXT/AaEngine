#include "Resources/Model/GltfLoader.h"
#include "Resources/Animation/SkeletalAnimation.h"
#include "Utils/Logger.h"
#include "Math.h"

#define TINYGLTF_IMPLEMENTATION
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define TINYGLTF_NOEXCEPTION
#include "tinygltf/tiny_gltf.h"
#include "RenderCore/RenderSystem.h"
#include "Resources/GraphicsResources.h"
#include "Scene/ObjectId.h"
#include "Scene/RenderWorld.h"
#include "App/Directories.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace
{
	constexpr size_t MaxSkinBones = 256;

	struct AccessorView
	{
		const tinygltf::Accessor* accessor{};
		const uint8_t* data{};
		size_t stride{};
		size_t count{};

		const uint8_t* at(size_t index) const { return data + index * stride; }
	};

	bool getAccessorView(const tinygltf::Model& model, int accessorIndex, int expectedType, AccessorView& out)
	{
		if (accessorIndex < 0 || static_cast<size_t>(accessorIndex) >= model.accessors.size())
			return false;

		const auto& acc = model.accessors[accessorIndex];
		if (acc.type != expectedType || acc.sparse.isSparse)
			return false;
		if (acc.bufferView < 0 || static_cast<size_t>(acc.bufferView) >= model.bufferViews.size())
			return false;

		const auto& bv = model.bufferViews[acc.bufferView];
		if (bv.buffer < 0 || static_cast<size_t>(bv.buffer) >= model.buffers.size())
			return false;

		const int compSize = tinygltf::GetComponentSizeInBytes(acc.componentType);
		const int numComps = tinygltf::GetNumComponentsInType(acc.type);
		if (compSize <= 0 || numComps <= 0)
			return false;

		const size_t elementSize = static_cast<size_t>(compSize) * static_cast<size_t>(numComps);
		const int byteStride = acc.ByteStride(bv);
		if (byteStride < 0 || static_cast<size_t>(byteStride) < elementSize)
			return false;

		const auto& buf = model.buffers[bv.buffer];
		if (bv.byteOffset > buf.data.size() || acc.byteOffset > buf.data.size() - bv.byteOffset)
			return false;

		const size_t start = bv.byteOffset + acc.byteOffset;
		const size_t remaining = buf.data.size() - start;
		if (acc.count > 0)
		{
			const size_t stride = static_cast<size_t>(byteStride);
			if (elementSize > remaining)
				return false;
			if (acc.count - 1 > (remaining - elementSize) / stride)
				return false;
		}

		out.accessor = &acc;
		out.data = buf.data.data() + start;
		out.stride = static_cast<size_t>(byteStride);
		out.count = acc.count;
		return true;
	}

	float readNormalizedFloat(const uint8_t* ptr, int componentType)
	{
		switch (componentType)
		{
		case TINYGLTF_COMPONENT_TYPE_FLOAT:
		{
			float v{};
			memcpy(&v, ptr, sizeof(v));
			return v;
		}
		case TINYGLTF_COMPONENT_TYPE_BYTE:
		{
			int8_t v{};
			memcpy(&v, ptr, sizeof(v));
			return std::max(static_cast<float>(v) / 127.f, -1.f);
		}
		case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
			return static_cast<float>(*ptr) / 255.f;
		case TINYGLTF_COMPONENT_TYPE_SHORT:
		{
			int16_t v{};
			memcpy(&v, ptr, sizeof(v));
			return std::max(static_cast<float>(v) / 32767.f, -1.f);
		}
		case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
		{
			uint16_t v{};
			memcpy(&v, ptr, sizeof(v));
			return static_cast<float>(v) / 65535.f;
		}
		default:
			return 0.f;
		}
	}

	bool readUnsignedComponent(const uint8_t* ptr, int componentType, uint32_t& out)
	{
		switch (componentType)
		{
		case TINYGLTF_COMPONENT_TYPE_UNSIGNED_BYTE:
			out = *ptr;
			return true;
		case TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT:
		{
			uint16_t v{};
			memcpy(&v, ptr, sizeof(v));
			out = v;
			return true;
		}
		case TINYGLTF_COMPONENT_TYPE_UNSIGNED_INT:
			memcpy(&out, ptr, sizeof(out));
			return true;
		default:
			return false;
		}
	}

	bool readMatrix(const uint8_t* ptr, Matrix& out)
	{
		float m[16];
		memcpy(m, ptr, sizeof(m));
		// glTF stores column-major matrices; the same layout is row-major transposed (row-vector convention).
		out = Matrix(
			m[0], m[1], m[2], m[3],
			m[4], m[5], m[6], m[7],
			m[8], m[9], m[10], m[11],
			m[12], m[13], m[14], m[15]);
		return true;
	}

	SkeletalAnimation::Transform readNodeTransform(const tinygltf::Node& node)
	{
		SkeletalAnimation::Transform transform;
		if (node.matrix.size() == 16)
		{
			const auto& m = node.matrix;
			Matrix matrix(
				static_cast<float>(m[0]), static_cast<float>(m[1]), static_cast<float>(m[2]), static_cast<float>(m[3]),
				static_cast<float>(m[4]), static_cast<float>(m[5]), static_cast<float>(m[6]), static_cast<float>(m[7]),
				static_cast<float>(m[8]), static_cast<float>(m[9]), static_cast<float>(m[10]), static_cast<float>(m[11]),
				static_cast<float>(m[12]), static_cast<float>(m[13]), static_cast<float>(m[14]), static_cast<float>(m[15]));
			Vector3 scale, translation;
			Quaternion rotation;
			if (matrix.Decompose(scale, rotation, translation))
			{
				rotation.Normalize();
				transform.translation = translation;
				transform.rotation = rotation;
				transform.scale = scale;
			}
			else
			{
				transform.translation = matrix.Translation();
			}
			return transform;
		}

		if (node.translation.size() == 3)
			transform.translation = { static_cast<float>(node.translation[0]), static_cast<float>(node.translation[1]), static_cast<float>(node.translation[2]) };
		if (node.rotation.size() == 4)
		{
			transform.rotation = { static_cast<float>(node.rotation[0]), static_cast<float>(node.rotation[1]), static_cast<float>(node.rotation[2]), static_cast<float>(node.rotation[3]) };
			transform.rotation.Normalize();
		}
		if (node.scale.size() == 3)
			transform.scale = { static_cast<float>(node.scale[0]), static_cast<float>(node.scale[1]), static_cast<float>(node.scale[2]) };

		return transform;
	}

	std::vector<int> buildNodeParents(const tinygltf::Model& data)
	{
		std::vector<int> parents(data.nodes.size(), -1);
		for (size_t i = 0; i < data.nodes.size(); i++)
		{
			for (int child : data.nodes[i].children)
			{
				if (child >= 0 && static_cast<size_t>(child) < data.nodes.size())
					parents[child] = static_cast<int>(i);
			}
		}
		return parents;
	}

	enum class Interpolation
	{
		Linear,
		Step,
		CubicSpline
	};

	struct ChannelData
	{
		Interpolation interpolation = Interpolation::Linear;
		std::vector<float> times;
		std::vector<Vector4> values;
	};

	bool readChannelData(const tinygltf::Model& data, const tinygltf::AnimationSampler& sampler, int expectedType, ChannelData& out)
	{
		AccessorView input;
		AccessorView output;
		if (!getAccessorView(data, sampler.input, TINYGLTF_TYPE_SCALAR, input)
			|| input.accessor->componentType != TINYGLTF_COMPONENT_TYPE_FLOAT)
			return false;
		if (!getAccessorView(data, sampler.output, expectedType, output))
			return false;

		if (sampler.interpolation == "STEP")
			out.interpolation = Interpolation::Step;
		else if (sampler.interpolation == "CUBICSPLINE")
			out.interpolation = Interpolation::CubicSpline;
		else
			out.interpolation = Interpolation::Linear;

		const size_t expectedOutputCount = out.interpolation == Interpolation::CubicSpline ? input.count * 3 : input.count;
		if (input.count == 0 || output.count < expectedOutputCount)
			return false;

		out.times.resize(input.count);
		for (size_t i = 0; i < input.count; i++)
			memcpy(&out.times[i], input.at(i), sizeof(float));

		const int compType = output.accessor->componentType;
		const int compSize = tinygltf::GetComponentSizeInBytes(compType);
		const int numComps = tinygltf::GetNumComponentsInType(expectedType);
		if (compSize <= 0 || numComps < 3 || numComps > 4)
			return false;

		out.values.resize(expectedOutputCount);
		for (size_t i = 0; i < expectedOutputCount; i++)
		{
			const uint8_t* ptr = output.at(i);
			Vector4 value(0.f, 0.f, 0.f, 1.f);
			value.x = readNormalizedFloat(ptr, compType);
			value.y = readNormalizedFloat(ptr + compSize, compType);
			value.z = readNormalizedFloat(ptr + compSize * 2, compType);
			if (numComps == 4)
				value.w = readNormalizedFloat(ptr + compSize * 3, compType);
			out.values[i] = value;
		}

		return true;
	}

	Vector4 sampleHermite(const Vector4& v0, const Vector4& outTangent, const Vector4& inTangent, const Vector4& v1, float dt, float s)
	{
		const float s2 = s * s;
		const float s3 = s2 * s;
		const float h00 = 2.f * s3 - 3.f * s2 + 1.f;
		const float h10 = s3 - 2.f * s2 + s;
		const float h01 = -2.f * s3 + 3.f * s2;
		const float h11 = s3 - s2;
		return v0 * h00 + outTangent * (dt * h10) + v1 * h01 + inTangent * (dt * h11);
	}

	bool findKeyInterval(const std::vector<float>& times, float time, size_t& index, float& t, float& dt)
	{
		if (time <= times.front())
		{
			index = 0;
			t = 0.f;
			dt = 0.f;
			return false;
		}
		if (time >= times.back())
		{
			index = times.size() - 1;
			t = 0.f;
			dt = 0.f;
			return false;
		}

		const auto next = std::upper_bound(times.begin(), times.end(), time);
		const size_t i0 = static_cast<size_t>((next - times.begin()) - 1);
		dt = times[i0 + 1] - times[i0];
		index = i0;
		t = dt > 0.f ? (time - times[i0]) / dt : 0.f;
		return true;
	}

	Vector3 sampleChannelVec3(const ChannelData& ch, float time)
	{
		const bool cubic = ch.interpolation == Interpolation::CubicSpline;
		auto valueAt = [&](size_t idx)
		{
			const auto& v = ch.values[cubic ? idx * 3 + 1 : idx];
			return Vector3(v.x, v.y, v.z);
		};

		size_t i0{};
		float s{};
		float dt{};
		if (!findKeyInterval(ch.times, time, i0, s, dt) || ch.interpolation == Interpolation::Step)
			return valueAt(i0);

		if (cubic)
		{
			const Vector4 v = sampleHermite(
				ch.values[i0 * 3 + 1],
				ch.values[i0 * 3 + 2],
				ch.values[(i0 + 1) * 3],
				ch.values[(i0 + 1) * 3 + 1],
				dt, s);
			return Vector3(v.x, v.y, v.z);
		}

		return Vector3::Lerp(valueAt(i0), valueAt(i0 + 1), s);
	}

	Quaternion sampleChannelQuat(const ChannelData& ch, float time)
	{
		const bool cubic = ch.interpolation == Interpolation::CubicSpline;
		auto valueAt = [&](size_t idx)
		{
			const auto& v = ch.values[cubic ? idx * 3 + 1 : idx];
			Quaternion q(v.x, v.y, v.z, v.w);
			q.Normalize();
			return q;
		};

		size_t i0{};
		float s{};
		float dt{};
		if (!findKeyInterval(ch.times, time, i0, s, dt) || ch.interpolation == Interpolation::Step)
			return valueAt(i0);

		if (cubic)
		{
			const Vector4 v = sampleHermite(
				ch.values[i0 * 3 + 1],
				ch.values[i0 * 3 + 2],
				ch.values[(i0 + 1) * 3],
				ch.values[(i0 + 1) * 3 + 1],
				dt, s);
			Quaternion q(v.x, v.y, v.z, v.w);
			q.Normalize();
			return q;
		}

		return Quaternion::Slerp(valueAt(i0), valueAt(i0 + 1), s);
	}

	struct SkinInfo
	{
		std::shared_ptr<SkeletalAnimation::Asset> skeleton;
		std::vector<uint32_t> jointToBone;
	};

	std::shared_ptr<SkinInfo> buildSkinInfo(const tinygltf::Model& data, int skinIndex, const std::vector<int>& nodeParents, const std::string& assetName)
	{
		if (skinIndex < 0 || static_cast<size_t>(skinIndex) >= data.skins.size())
			return nullptr;

		const auto& skin = data.skins[skinIndex];
		if (skin.joints.empty())
			return nullptr;

		// Include non-joint ancestor nodes so armature/parent transforms (including animated ones) are preserved.
		std::unordered_map<int, uint32_t> nodeToBone;
		std::vector<int> boneNodes;
		auto ensureNode = [&](int nodeIdx)
		{
			if (nodeIdx < 0 || static_cast<size_t>(nodeIdx) >= data.nodes.size())
				return;

			std::vector<int> chain;
			std::unordered_set<int> visited;
			for (int cur = nodeIdx; cur >= 0 && static_cast<size_t>(cur) < data.nodes.size(); cur = nodeParents[cur])
			{
				if (nodeToBone.contains(cur) || !visited.insert(cur).second)
					break;
				chain.push_back(cur);
			}
			for (auto it = chain.rbegin(); it != chain.rend(); ++it)
			{
				nodeToBone[*it] = static_cast<uint32_t>(boneNodes.size());
				boneNodes.push_back(*it);
			}
		};

		for (int jointNode : skin.joints)
			ensureNode(jointNode);

		if (boneNodes.empty())
			return nullptr;
		if (boneNodes.size() > MaxSkinBones)
		{
			Logger::logWarning("glTF skin exceeds max bone count (" + std::to_string(boneNodes.size()) + "): " + assetName);
			return nullptr;
		}

		auto asset = std::make_shared<SkeletalAnimation::Asset>();
		asset->name = skin.name.empty() ? assetName : skin.name;
		asset->bones.reserve(boneNodes.size());
		asset->inverseBindMatrices.assign(boneNodes.size(), Matrix::Identity);

		for (int nodeIdx : boneNodes)
		{
			const auto& node = data.nodes[nodeIdx];
			SkeletalAnimation::Bone bone;
			bone.name = node.name.empty() ? "bone_" + std::to_string(nodeIdx) : node.name;
			bone.sourceId = static_cast<uint32_t>(nodeIdx);
			bone.bind = readNodeTransform(node);

			const int parentNode = nodeParents[nodeIdx];
			if (auto parentIt = nodeToBone.find(parentNode); parentIt != nodeToBone.end())
				bone.parentIndex = static_cast<int32_t>(parentIt->second);

			asset->bones.push_back(std::move(bone));
		}

		if (skin.inverseBindMatrices >= 0)
		{
			AccessorView ibmView;
			if (!getAccessorView(data, skin.inverseBindMatrices, TINYGLTF_TYPE_MAT4, ibmView)
				|| ibmView.accessor->componentType != TINYGLTF_COMPONENT_TYPE_FLOAT
				|| ibmView.count < skin.joints.size())
			{
				Logger::logWarning("Invalid inverseBindMatrices in glTF skin: " + asset->name);
				return nullptr;
			}

			for (size_t j = 0; j < skin.joints.size(); j++)
			{
				auto it = nodeToBone.find(skin.joints[j]);
				if (it == nodeToBone.end())
					continue;
				readMatrix(ibmView.at(j), asset->inverseBindMatrices[it->second]);
			}
		}

		struct BoneChannels
		{
			bool hasTranslation{};
			bool hasRotation{};
			bool hasScale{};
			ChannelData translation;
			ChannelData rotation;
			ChannelData scale;
		};

		for (size_t animIdx = 0; animIdx < data.animations.size(); animIdx++)
		{
			const auto& anim = data.animations[animIdx];
			std::unordered_map<uint32_t, BoneChannels> boneChannels;
			float maxTime = 0.f;

			for (const auto& channel : anim.channels)
			{
				if (channel.sampler < 0 || static_cast<size_t>(channel.sampler) >= anim.samplers.size())
					continue;

				auto boneIt = nodeToBone.find(channel.target_node);
				if (boneIt == nodeToBone.end())
					continue;

				const auto& sampler = anim.samplers[channel.sampler];
				auto& bc = boneChannels[boneIt->second];

				if (channel.target_path == "translation")
				{
					if (readChannelData(data, sampler, TINYGLTF_TYPE_VEC3, bc.translation))
					{
						bc.hasTranslation = true;
						maxTime = std::max(maxTime, bc.translation.times.back());
					}
				}
				else if (channel.target_path == "rotation")
				{
					if (readChannelData(data, sampler, TINYGLTF_TYPE_VEC4, bc.rotation))
					{
						bc.hasRotation = true;
						maxTime = std::max(maxTime, bc.rotation.times.back());
					}
				}
				else if (channel.target_path == "scale")
				{
					if (readChannelData(data, sampler, TINYGLTF_TYPE_VEC3, bc.scale))
					{
						bc.hasScale = true;
						maxTime = std::max(maxTime, bc.scale.times.back());
					}
				}
			}

			if (boneChannels.empty())
				continue;

			SkeletalAnimation::Clip clip;
			clip.name = anim.name.empty() ? "animation_" + std::to_string(animIdx) : anim.name;
			clip.duration = maxTime;

			for (const auto& [boneIndex, bc] : boneChannels)
			{
				std::vector<float> times;
				if (bc.hasTranslation)
					times.insert(times.end(), bc.translation.times.begin(), bc.translation.times.end());
				if (bc.hasRotation)
					times.insert(times.end(), bc.rotation.times.begin(), bc.rotation.times.end());
				if (bc.hasScale)
					times.insert(times.end(), bc.scale.times.begin(), bc.scale.times.end());

				if (times.empty())
					continue;

				std::sort(times.begin(), times.end());
				std::vector<float> uniqueTimes;
				uniqueTimes.reserve(times.size());
				for (float t : times)
				{
					if (uniqueTimes.empty() || t - uniqueTimes.back() > 1e-6f)
						uniqueTimes.push_back(t);
				}

				SkeletalAnimation::BoneTrack track;
				track.boneIndex = boneIndex;
				track.keyframes.reserve(uniqueTimes.size());

				const auto& bind = asset->bones[boneIndex].bind;
				for (float t : uniqueTimes)
				{
					SkeletalAnimation::TransformKeyframe keyframe;
					keyframe.time = t;
					keyframe.transform = bind;
					if (bc.hasTranslation)
						keyframe.transform.translation = sampleChannelVec3(bc.translation, t);
					if (bc.hasRotation)
						keyframe.transform.rotation = sampleChannelQuat(bc.rotation, t);
					if (bc.hasScale)
						keyframe.transform.scale = sampleChannelVec3(bc.scale, t);
					track.keyframes.push_back(keyframe);
				}

				clip.tracks.push_back(std::move(track));
			}

			if (!clip.tracks.empty())
				asset->clips.push_back(std::move(clip));
		}

		if (!SkeletalAnimation::finalize(*asset))
		{
			Logger::logWarning("Invalid bone hierarchy in glTF skin: " + asset->name);
			return nullptr;
		}

		auto info = std::make_shared<SkinInfo>();
		info->skeleton = asset;
		info->jointToBone.assign(skin.joints.size(), std::numeric_limits<uint32_t>::max());

		std::unordered_map<uint32_t, uint32_t> sourceToFinalBone;
		for (size_t i = 0; i < asset->bones.size(); i++)
			sourceToFinalBone[asset->bones[i].sourceId] = static_cast<uint32_t>(i);

		for (size_t j = 0; j < skin.joints.size(); j++)
		{
			if (skin.joints[j] >= 0)
			{
				auto it = sourceToFinalBone.find(static_cast<uint32_t>(skin.joints[j]));
				if (it != sourceToFinalBone.end())
					info->jointToBone[j] = it->second;
			}
		}

		return info;
	}

	std::vector<SkeletalAnimation::VertexInfluence> readPrimitiveInfluences(
		const tinygltf::Model& data,
		const tinygltf::Primitive& prim,
		const SkinInfo& skinInfo,
		size_t vertexCount)
	{
		auto jointsIt = prim.attributes.find("JOINTS_0");
		auto weightsIt = prim.attributes.find("WEIGHTS_0");
		if (jointsIt == prim.attributes.end() || weightsIt == prim.attributes.end())
			return {};

		AccessorView jointsView;
		AccessorView weightsView;
		if (!getAccessorView(data, jointsIt->second, TINYGLTF_TYPE_VEC4, jointsView)
			|| !getAccessorView(data, weightsIt->second, TINYGLTF_TYPE_VEC4, weightsView))
			return {};

		if (jointsView.count < vertexCount || weightsView.count < vertexCount)
			return {};

		const int jointCompType = jointsView.accessor->componentType;
		const int jointCompSize = tinygltf::GetComponentSizeInBytes(jointCompType);
		const int weightCompType = weightsView.accessor->componentType;
		const int weightCompSize = tinygltf::GetComponentSizeInBytes(weightCompType);
		if (jointCompSize <= 0 || weightCompSize <= 0)
			return {};

		std::vector<SkeletalAnimation::VertexInfluence> influences;
		influences.reserve(vertexCount * 4);

		for (size_t v = 0; v < vertexCount; v++)
		{
			const uint8_t* jPtr = jointsView.at(v);
			const uint8_t* wPtr = weightsView.at(v);

			for (int k = 0; k < 4; k++)
			{
				uint32_t jointIdx{};
				if (!readUnsignedComponent(jPtr + k * jointCompSize, jointCompType, jointIdx))
					continue;
				if (jointIdx >= skinInfo.jointToBone.size())
					continue;

				const uint32_t boneIdx = skinInfo.jointToBone[jointIdx];
				if (boneIdx >= skinInfo.skeleton->bones.size())
					continue;

				const float weight = readNormalizedFloat(wPtr + k * weightCompSize, weightCompType);
				if (weight <= 0.f)
					continue;

				influences.push_back({ static_cast<uint32_t>(v), boneIdx, weight });
			}
		}

		return influences;
	}

	// Appends the 4 strongest influences per vertex as BLENDINDICES (uint8x4) and BLENDWEIGHT (unorm8x4).
	bool appendSkinningAttributes(
		std::vector<char>& vbData,
		uint32_t& vertexSize,
		size_t vertexCount,
		VertexBufferModel& model,
		const std::vector<SkeletalAnimation::VertexInfluence>& influences,
		size_t boneCount)
	{
		if (vbData.empty() || boneCount > MaxSkinBones)
			return false;

		struct Influence
		{
			uint32_t bone{};
			float weight{};
		};
		std::vector<std::array<Influence, 4>> perVertex(vertexCount);
		for (const auto& influence : influences)
		{
			if (influence.vertexIndex >= vertexCount || influence.weight <= 0.f)
				continue;

			auto& slots = perVertex[influence.vertexIndex];
			auto weakest = std::min_element(slots.begin(), slots.end(),
				[](const Influence& a, const Influence& b) { return a.weight < b.weight; });
			if (influence.weight > weakest->weight)
				*weakest = { influence.boneIndex, influence.weight };
		}

		const uint32_t sourceStride = vertexSize;
		const uint32_t stride = sourceStride + 8;
		std::vector<char> packed(size_t(stride) * vertexCount);

		for (size_t vertex = 0; vertex < vertexCount; vertex++)
		{
			memcpy(&packed[vertex * stride], &vbData[vertex * sourceStride], sourceStride);

			auto& slots = perVertex[vertex];
			std::sort(slots.begin(), slots.end(), [](const Influence& a, const Influence& b) { return a.weight > b.weight; });
			const float total = slots[0].weight + slots[1].weight + slots[2].weight + slots[3].weight;

			uint8_t indices[4]{};
			uint8_t weights[4]{};
			if (total > 0.f)
			{
				int quantizedSum{};
				for (int i = 0; i < 4; i++)
				{
					indices[i] = static_cast<uint8_t>(slots[i].bone);
					weights[i] = static_cast<uint8_t>(std::lround(slots[i].weight / total * 255.f));
					quantizedSum += weights[i];
				}
				weights[0] = static_cast<uint8_t>(std::clamp(weights[0] + 255 - quantizedSum, 0, 255));
			}

			memcpy(&packed[vertex * stride + sourceStride], indices, sizeof(indices));
			memcpy(&packed[vertex * stride + sourceStride + 4], weights, sizeof(weights));
		}

		model.addLayoutElement(0, sourceStride, DXGI_FORMAT_R8G8B8A8_UINT, VertexElementSemantic::BLEND_INDICES, 0);
		model.addLayoutElement(0, sourceStride + 4, DXGI_FORMAT_R8G8B8A8_UNORM, VertexElementSemantic::BLEND_WEIGHTS, 0);
		vbData = std::move(packed);
		vertexSize = stride;
		return true;
	}
}

static std::pair<const char*, DXGI_FORMAT> ParseGltfElement(const std::string& name, int type)
{
	auto format = DXGI_FORMAT_R32G32B32_FLOAT;
	if (type == TINYGLTF_TYPE_VEC2)
		format = DXGI_FORMAT_R32G32_FLOAT;
	if (type == TINYGLTF_TYPE_VEC4)
		format = DXGI_FORMAT_R32G32B32A32_FLOAT;

	const char* semanticName = nullptr;

	if (name == VertexElementSemantic::POSITION)
		semanticName = VertexElementSemantic::POSITION;
	else if (name == VertexElementSemantic::TANGENT)
		semanticName = VertexElementSemantic::TANGENT;
	else if (name == VertexElementSemantic::NORMAL)
		semanticName = VertexElementSemantic::NORMAL;
	else if (name.starts_with(VertexElementSemantic::TEXCOORD))
	{
		if (name.find('0') != std::string::npos)
			semanticName = VertexElementSemantic::TEXCOORD;
	}

	return { semanticName, format };
}

static SceneCollection::ResourceData ProcessGLTF(const tinygltf::Model& data, const std::string& path, SceneCollection::LoadCtx& ctx)
{
	SceneCollection::ResourceData loadInfo;
	loadInfo.path = path;
	loadInfo.name = path;

	const auto nodeParents = buildNodeParents(data);
	std::vector<int> meshSkinIndex(data.meshes.size(), -1);
	for (const auto& node : data.nodes)
	{
		if (node.mesh >= 0 && static_cast<size_t>(node.mesh) < data.meshes.size() && node.skin >= 0 && meshSkinIndex[node.mesh] < 0)
			meshSkinIndex[node.mesh] = node.skin;
	}

	std::unordered_map<int, std::shared_ptr<SkinInfo>> skinCache;
	auto getSkinInfo = [&](int skinIdx) -> std::shared_ptr<SkinInfo>
	{
		if (skinIdx < 0)
			return nullptr;
		if (auto it = skinCache.find(skinIdx); it != skinCache.end())
			return it->second;
		auto skin = buildSkinInfo(data, skinIdx, nodeParents, std::filesystem::path(path).stem().string());
		skinCache.emplace(skinIdx, skin);
		return skin;
	};

	std::vector<bool> entityIsSkinned;
	uint32_t meshIdx = 0;

	for (const auto& mesh : data.meshes)
	{
		const int currentMeshIdx = static_cast<int>(meshIdx);
		const auto skinInfo = getSkinInfo(meshSkinIndex[currentMeshIdx]);
		uint32_t idx = 0;

		std::string meshName = mesh.name;
		if (meshName.empty())
			meshName = std::to_string(meshIdx);
		meshIdx++;

		for (const auto& prim : mesh.primitives)
		{
			SceneCollection::Entity info;
			info.primitiveIdx = idx++;
			info.name = meshName;
			info.mesh.name = loadInfo.name + "/" + meshName;

			if (mesh.primitives.size() > 1)
				info.mesh.name += "/" + std::to_string(info.primitiveIdx);

			bool skinned = false;

			auto model = info.mesh.model = new VertexBufferModel(); // ctx.resources.models.addLoadedModel(info.mesh.name, path))
			{
				// Vertex buffer
				{
					size_t vertexCount{};
					std::vector<const uint8_t*> dataBuffers;

					for (const auto& attr : prim.attributes)
					{
						const tinygltf::Accessor& acc = data.accessors[attr.second];
						const tinygltf::BufferView& view = data.bufferViews[acc.bufferView];
						const tinygltf::Buffer& buf = data.buffers[view.buffer];

						auto e = ParseGltfElement(attr.first, acc.type);

						if (!e.first)
							continue;

						model->addLayoutElement(e.second, e.first);
						dataBuffers.push_back(buf.data.data() + view.byteOffset + acc.byteOffset);

						vertexCount = acc.count;
					}

					uint32_t vertexSize = model->getLayoutVertexSize(0);

					std::vector<char> vbData;
					vbData.resize(vertexSize * vertexCount);

					for (size_t i = 0; i < model->vertexLayout.size(); i++)
					{
						const auto& element = model->vertexLayout[i];
						auto elementSize = model->getFormatSize(element.Format);
						auto elementData = dataBuffers[i];

						for (size_t i = 0; i < vertexCount; i++)
						{
							memcpy(&vbData[i * vertexSize + element.AlignedByteOffset], &elementData[i * elementSize], elementSize);
						}
					}

					if (skinInfo)
					{
						auto influences = readPrimitiveInfluences(data, prim, *skinInfo, vertexCount);
						if (!influences.empty() && appendSkinningAttributes(vbData, vertexSize, vertexCount, *model, influences, skinInfo->skeleton->bones.size()))
						{
							model->skinning = std::make_shared<SkeletalAnimation::MeshBinding>();
							model->skinning->skeleton = skinInfo->skeleton;
							model->skinning->influences = std::move(influences);
							skinned = true;
						}
					}

					model->vertexCount = static_cast<uint32_t>(vertexCount);
					model->CreateVertexBuffer(&ctx.device, &ctx.batch, vbData.data(), static_cast<UINT>(vertexCount), vertexSize);

					if (skinned)
					{
						auto bounds = SkeletalAnimation::computeAnimatedBounds(*skinInfo->skeleton, model->positions, model->skinning->influences, 16);
						// Keyframe sampling misses in-between and blended poses.
						bounds.Extents = Vector3(bounds.Extents) * 1.1f;
						DirectX::BoundingBox::CreateMerged(model->bbox, model->bbox, bounds);
					}
				}

				// Index buffer
				{
					const tinygltf::Accessor& idxAcc = data.accessors[prim.indices];
					const tinygltf::BufferView& idxView = data.bufferViews[idxAcc.bufferView];
					const tinygltf::Buffer& idxBuf = data.buffers[idxView.buffer];

					model->indexCount = idxAcc.count;

					auto indices = idxBuf.data.data() + idxView.byteOffset + idxAcc.byteOffset;

					if (idxAcc.componentType == TINYGLTF_COMPONENT_TYPE_UNSIGNED_SHORT)
						model->CreateIndexBuffer(&ctx.device, &ctx.batch, (const uint16_t*)indices, idxAcc.count);
					else
						model->CreateIndexBuffer(&ctx.device, &ctx.batch, (const uint32_t*)indices, idxAcc.count);
				}

				model->calculateBounds();
			}		

			if (prim.material >= 0)
				info.materialName = data.materials[prim.material].name;

			loadInfo.entities.push_back(info);
			entityIsSkinned.push_back(skinned);
		}
	}

	for (size_t i = 0; i < loadInfo.entities.size(); i++)
	{
		if (!entityIsSkinned[i])
			continue;
		// Per glTF 2.0, skinned mesh node transforms are ignored because skinning drives vertices directly.
		auto& tr = loadInfo.entities[i].tr;
		tr.position = ctx.placement.position;
		tr.scale = ctx.placement.scale * 40.f;
	}

	for (const auto& node : data.nodes)
	{
		for (size_t i = 0; i < loadInfo.entities.size(); i++)
		{
			if (entityIsSkinned[i])
				continue;

			auto& e = loadInfo.entities[i];
			if (e.name != node.name)
				continue;

			ObjectTransformation& tr = e.tr;
			if (node.translation.size() == 3)
				tr.position = { (float)node.translation[0], (float)node.translation[1], (float)node.translation[2] };
			if (node.scale.size() == 3)
				tr.scale = { (float)node.scale[0], (float)node.scale[1], (float)node.scale[2] };
			if (node.rotation.size() == 4)
				tr.orientation = { (float)node.rotation[0], (float)node.rotation[1], (float)node.rotation[2], (float)node.rotation[3] };

			tr.position *= 40;
			tr.scale *= 40;

			tr.position += ctx.placement.position;
			tr.scale *= ctx.placement.scale;

			break;
		}
	}

	return loadInfo;
}

SceneCollection::ResourceData GltfLoader::load(const std::string& path, SceneCollection::LoadCtx ctx)
{
	tinygltf::TinyGLTF loader;
	tinygltf::Model gltfModel;
	std::string error;
	std::string warning;

	if (path.ends_with(".gltf") && !loader.LoadASCIIFromFile(&gltfModel, &error, &warning, path))
	{
		Logger::logError("Failed to load " + path + "\n" + error);
		return {};
	}
	if (path.ends_with(".glb") && !loader.LoadBinaryFromFile(&gltfModel, &error, &warning, path))
	{
		Logger::logError("Failed to load " + path + "\n" + error);
		return {};
	}

	auto loadFolder = path;

	if (loadFolder.starts_with(SCENE_DIRECTORY))
		loadFolder.erase(0, SCENE_DIRECTORY.length());

	return ProcessGLTF(gltfModel, loadFolder, ctx);
}
