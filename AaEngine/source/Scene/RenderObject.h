#pragma once

#include "Utils/MathUtils.h"
#include "Scene/ObjectId.h"

struct ObjectTransformation
{
	Quaternion orientation;
	Vector3 position;
	Vector3	scale{1, 1, 1};

	XMMATRIX createWorldMatrix() const;
	void fromWorldMatrix(const XMMATRIX&);
	ObjectTransformation operator+(const ObjectTransformation& rhs) const
	{
		ObjectTransformation obj{};
		obj.position = position + rhs.position;
		obj.orientation = orientation * rhs.orientation;
		obj.scale = scale * rhs.scale;

		return obj;
	}
};

using RenderObjectsVisibilityState = std::vector<bool>;
using RenderObjectFlags = uint8_t;

namespace RenderObjectFlag
{
	enum Value : RenderObjectFlags
	{
		NoShadow = 1,
		NoShadowCascade0 = NoShadow,
		NoShadowCascade1 = 1 << 1,
		NoShadowCascade2 = 1 << 2,
		NoShadowCascade3 = 1 << 3,
		OnlyFirstCascade = NoShadowCascade2 | NoShadowCascade3,
		NoVoxelization = 1 << 4,
		Disabled = 1 << 5,
		ShadowOnly = 1 << 6, // rendered only into shadow maps, can be toggled any time
		VoxelizationOnly = 1 << 7, // voxel cascades and their shadow map only
	};
}

struct RenderObjectsVisibilityData
{
	std::vector<bool> visibility;
};

class RenderObject;
class Camera;

class RenderObjectsStorage
{
public:

	RenderObjectsStorage(Order o = Order::Normal);
	~RenderObjectsStorage();

	UINT createId(RenderObject*);
	void deleteId(UINT);

	void updateTransformation();
	void updateTransformation(UINT id, ObjectTransformation& transformation);
	void initializeTransformation(UINT id, ObjectTransformation& transformation);

	void updateVisibility(const Camera& camera, RenderObjectsVisibilityData&) const;
	void updateVisibility(const Camera& camera, const std::vector<UINT>& ids, RenderObjectsVisibilityData&) const;

	void createFilteredIds(uint8_t flag, std::vector<UINT>& ids) const;

	struct
	{
		std::vector<ObjectTransformation> transformation;
		std::vector<uint8_t> dirtyTransformation;
		std::vector<XMMATRIX> worldMatrix;
		std::vector<XMMATRIX> prevWorldMatrix;
		std::vector<BoundingBox> worldBbox;
		std::vector<BoundingBox> bbox;
		std::vector<RenderObject*> objects;
		std::vector<RenderObjectFlags> flags;
	}
	objectsData;

	RenderObject* getObject(UINT id) const;
	void iterateObjects(std::function<void(RenderObject&)>) const;

	Order order;

private:

	void updateVisibility(const BoundingFrustum&, RenderObjectsVisibilityState&, const std::vector<UINT>& ids) const;
	void updateVisibility(const BoundingOrientedBox&, RenderObjectsVisibilityState&, const std::vector<UINT>& ids) const;

	void reset();

	std::vector<UINT> ids;
	std::vector<UINT> freeIds;
};

class RenderObject
{
public:

	RenderObject(RenderObjectsStorage&, uint16_t groupId);
	~RenderObject();

	void setPosition(Vector3 position);
	void setScale(Vector3 scale);

	Vector3 getPosition() const;
	Vector3 getScale() const;
	Quaternion getOrientation() const;

	void setOrientation(Quaternion orientation);
	void yaw(float yaw);
	void pitch(float pitch);
	void roll(float roll);
	void resetRotation();

	void setPositionOrientation(Vector3 position, Quaternion orientation);

	void setTransformation(const ObjectTransformation& transformation, bool initialize);
	void setWorldMatrix(const XMMATRIX& transformation);
	const ObjectTransformation& getTransformation() const;

	bool isVisible(const RenderObjectsVisibilityState&) const;
	bool isVisible(const BoundingFrustum&) const;
	bool isVisible(const BoundingOrientedBox&) const;

	XMMATRIX getWorldMatrix() const;
	XMMATRIX getPreviousWorldMatrix() const;
	void updateWorldMatrix();

	void setBoundingBox(const BoundingBox& bbox);
	const BoundingBox& getBoundingBox() const;
	const BoundingBox& getWorldBoundingBox() const;

	UINT getId() const;
	ObjectId getGlobalId() const;

	RenderObjectsStorage& getStorage() const;

	RenderObjectFlags getFlags() const;
	bool hasFlag(RenderObjectFlag::Value) const;
	void setFlag(RenderObjectFlag::Value);
	void clearFlag(RenderObjectFlag::Value);

private:

	UINT id;
	RenderObjectFlags flags{};
	uint16_t groupId{};
	RenderObjectsStorage& source;
};
