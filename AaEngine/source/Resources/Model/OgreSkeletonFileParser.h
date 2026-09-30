#pragma once

#include <memory>
#include <string>

namespace SkeletalAnimation
{
	struct Asset;
}

namespace OgreSkeletonFileParser
{
	std::shared_ptr<SkeletalAnimation::Asset> load(const std::string& filename);
}