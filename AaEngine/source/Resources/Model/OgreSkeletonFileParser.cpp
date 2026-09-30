#include "Resources/Model/OgreSkeletonFileParser.h"
#include "Resources/Animation/SkeletalAnimation.h"
#include "Utils/Logger.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <unordered_map>

namespace
{
	constexpr uint16_t HeaderId = 0x1000;
	constexpr uint16_t BlendModeId = 0x1010;
	constexpr uint16_t BoneId = 0x2000;
	constexpr uint16_t BoneParentId = 0x3000;
	constexpr uint16_t AnimationId = 0x4000;
	constexpr uint16_t AnimationBaseInfoId = 0x4010;
	constexpr uint16_t AnimationTrackId = 0x4100;
	constexpr uint16_t AnimationKeyframeId = 0x4110;
	constexpr uint16_t AnimationLinkId = 0x5000;

	constexpr uint32_t ChunkHeaderSize = sizeof(uint16_t) + sizeof(uint32_t);
	// Ogre excludes the bone name from the bone chunk length.
	constexpr uint32_t BoneSizeWithoutScale = ChunkHeaderSize + sizeof(uint16_t) + sizeof(float) * 7;
	constexpr uint32_t KeyframeSizeWithoutScale = ChunkHeaderSize + sizeof(float) * 8;

	struct Chunk
	{
		uint16_t id{};
		uint32_t length{};
		std::streampos start{};
	};

	template<typename T>
	bool read(std::ifstream& stream, T& value)
	{
		return bool(stream.read(reinterpret_cast<char*>(&value), sizeof(T)));
	}

	bool readString(std::ifstream& stream, std::string& value)
	{
		value.clear();
		char character{};
		while (stream.read(&character, 1))
		{
			if (character == '\0' || character == '\n')
				return true;
			if (character != '\r')
				value.push_back(character);
		}
		return false;
	}

	bool atEnd(std::ifstream& stream)
	{
		return stream.peek() == std::char_traits<char>::eof();
	}

	bool readChunk(std::ifstream& stream, Chunk& chunk)
	{
		chunk.start = stream.tellg();
		return read(stream, chunk.id) && read(stream, chunk.length) && chunk.length >= ChunkHeaderSize;
	}

	void backpedal(std::ifstream& stream, const Chunk& chunk)
	{
		stream.seekg(chunk.start);
	}

	bool readVector3(std::ifstream& stream, DirectX::SimpleMath::Vector3& value)
	{
		return read(stream, value.x) && read(stream, value.y) && read(stream, value.z);
	}

	// Ogre serializes quaternions as x,y,z,w.
	bool readQuaternion(std::ifstream& stream, DirectX::SimpleMath::Quaternion& value)
	{
		return read(stream, value.x) && read(stream, value.y) && read(stream, value.z) && read(stream, value.w);
	}

	bool parseKeyframe(std::ifstream& stream, const Chunk& chunk, SkeletalAnimation::TransformKeyframe& keyframe)
	{
		auto& transform = keyframe.transform;
		if (!read(stream, keyframe.time) || !readQuaternion(stream, transform.rotation)
			|| !readVector3(stream, transform.translation))
			return false;

		if (chunk.length > KeyframeSizeWithoutScale)
			return readVector3(stream, transform.scale);

		return true;
	}

	bool parseTrack(std::ifstream& stream, SkeletalAnimation::BoneTrack& track,
		const std::unordered_map<uint16_t, uint32_t>& boneIndices)
	{
		uint16_t boneHandle{};
		if (!read(stream, boneHandle))
			return false;

		const auto bone = boneIndices.find(boneHandle);
		if (bone == boneIndices.end())
			return false;
		track.boneIndex = bone->second;

		while (!atEnd(stream))
		{
			Chunk child;
			if (!readChunk(stream, child))
				return false;

			if (child.id != AnimationKeyframeId)
			{
				backpedal(stream, child);
				break;
			}

			if (!parseKeyframe(stream, child, track.keyframes.emplace_back()))
				return false;
		}
		return true;
	}

	bool parseAnimation(std::ifstream& stream, SkeletalAnimation::Clip& clip,
		const std::unordered_map<uint16_t, uint32_t>& boneIndices)
	{
		if (!readString(stream, clip.name) || !read(stream, clip.duration))
			return false;

		while (!atEnd(stream))
		{
			Chunk child;
			if (!readChunk(stream, child))
				return false;

			if (child.id == AnimationBaseInfoId)
			{
				std::string baseName;
				float baseTime{};
				if (!readString(stream, baseName) || !read(stream, baseTime))
					return false;
			}
			else if (child.id == AnimationTrackId)
			{
				if (!parseTrack(stream, clip.tracks.emplace_back(), boneIndices))
					return false;
			}
			else
			{
				backpedal(stream, child);
				break;
			}
		}
		return true;
	}
}

std::shared_ptr<SkeletalAnimation::Asset> OgreSkeletonFileParser::load(const std::string& filename)
{
	std::ifstream stream(filename, std::ios::binary);
	if (!stream)
		return {};

	uint16_t header{};
	std::string version;
	if (!read(stream, header) || header != HeaderId || !readString(stream, version))
	{
		Logger::logWarning("Invalid Ogre skeleton file " + filename);
		return {};
	}

	auto asset = std::make_shared<SkeletalAnimation::Asset>();
	asset->name = std::filesystem::path(filename).stem().string();
	std::unordered_map<uint16_t, uint32_t> boneIndices;
	std::vector<std::pair<uint16_t, uint16_t>> parents;

	while (!atEnd(stream))
	{
		Chunk chunk;
		if (!readChunk(stream, chunk))
		{
			Logger::logWarning("Invalid chunk in Ogre skeleton file " + filename);
			return {};
		}

		if (chunk.id == BoneId)
		{
			SkeletalAnimation::Bone bone;
			uint16_t handle{};
			if (!readString(stream, bone.name) || !read(stream, handle)
				|| !readVector3(stream, bone.bind.translation) || !readQuaternion(stream, bone.bind.rotation))
				return {};

			if (chunk.length > BoneSizeWithoutScale && !readVector3(stream, bone.bind.scale))
				return {};

			if (boneIndices.contains(handle))
				return {};

			bone.sourceId = handle;
			boneIndices[handle] = static_cast<uint32_t>(asset->bones.size());
			asset->bones.push_back(std::move(bone));
		}
		else if (chunk.id == BoneParentId)
		{
			uint16_t child{};
			uint16_t parent{};
			if (!read(stream, child) || !read(stream, parent))
				return {};
			parents.emplace_back(child, parent);
		}
		else if (chunk.id == AnimationId)
		{
			if (!parseAnimation(stream, asset->clips.emplace_back(), boneIndices))
				return {};
		}
		else if (chunk.id == BlendModeId)
		{
			uint16_t blendMode{};
			if (!read(stream, blendMode))
				return {};
		}
		else if (chunk.id == AnimationLinkId)
		{
			std::string linkedSkeleton;
			DirectX::SimpleMath::Vector3 linkScale;
			if (!readString(stream, linkedSkeleton) || !readVector3(stream, linkScale))
				return {};
			Logger::logWarning("Skeleton animation links are not supported: " + linkedSkeleton);
		}
		else
			stream.seekg(chunk.start + std::streamoff(chunk.length));
	}

	for (const auto& [childHandle, parentHandle] : parents)
	{
		const auto child = boneIndices.find(childHandle);
		const auto parent = boneIndices.find(parentHandle);
		if (child == boneIndices.end() || parent == boneIndices.end())
			return {};
		asset->bones[child->second].parentIndex = static_cast<int32_t>(parent->second);
	}

	// Ogre keyframes are offsets applied on top of the bone's bind transform.
	for (auto& clip : asset->clips)
	{
		for (auto& track : clip.tracks)
		{
			const auto& bind = asset->bones[track.boneIndex].bind;
			for (auto& keyframe : track.keyframes)
			{
				auto& t = keyframe.transform;
				t.translation = bind.translation + t.translation;
				// Ogre's bind * key (Hamilton product); SimpleMath's a * b applies a first.
				t.rotation = t.rotation * bind.rotation;
				t.scale = bind.scale * t.scale;
			}
		}
	}

	if (!SkeletalAnimation::finalize(*asset))
	{
		Logger::logWarning("Invalid bone hierarchy in Ogre skeleton file " + filename);
		return {};
	}

	return asset;
}