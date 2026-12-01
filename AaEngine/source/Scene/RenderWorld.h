#pragma once

#include "Scene/RenderQueue.h"
#include "Scene/RenderObject.h"
#include "Scene/SceneGraph.h"
#include <unordered_map>

class SceneObjectProvider
{
public:
	virtual ~SceneObjectProvider() = default;
	virtual RenderEntity* getEntity(ObjectId id) const = 0;
	virtual ObjectTransformation getTransformation(ObjectId id) const = 0;
	virtual void setTransformation(ObjectId id, const ObjectTransformation& transformation) = 0;
	virtual Vector3 getCenterPosition(ObjectId id) const = 0;
	virtual BoundingBox getBoundingBox(ObjectId id) const = 0;
};

struct SceneObject
{
	ObjectId id;
	ObjectType type;
	RenderEntity* entity{};
	SceneObjectProvider* provider{};

	operator bool() const { return entity; }

	ObjectTransformation getTransformation() const;
	void setTransformation(const ObjectTransformation&);

	Vector3 getCenterPosition() const;
	BoundingBox getBoundingBox() const;

	std::string getName() const;
};

struct EntityCreateProperties
{
	Order order = Order::Normal;
	uint16_t groupId = 0;
	int suborder = 0;
};

class RenderWorld
{
public:

	RenderWorld(GraphicsResources& r);
	~RenderWorld();

	void update();
	void clear();
	void provideObjects(ObjectType type, SceneObjectProvider& provider);
	void removeObjects(ObjectType type, SceneObjectProvider& provider);

	RenderEntity* createEntity(EntityCreateProperties props = {});
	RenderEntity* createEntity(const ObjectTransformation&, VertexBufferModel&, EntityCreateProperties = {});

	void removeEntity(RenderEntity* entity);
	void removeEntity(ObjectId id);

	RenderEntity* getEntity(ObjectId globalId) const;
	SceneObject getObject(ObjectId globalId);

	RenderQueue* createQueue(const std::vector<DXGI_FORMAT>& targets, MaterialTechnique technique = MaterialTechnique::Default, Order order = Order::Normal);
	RenderQueue* getQueue(MaterialTechnique technique = MaterialTechnique::Default, Order order = Order::Normal);
	RenderQueue createManualQueue(MaterialTechnique technique = MaterialTechnique::Default, Order order = Order::Normal);

	RenderObjectsStorage* getRenderables(Order order);
	SceneGraph graph;

private:
	
	GraphicsResources& resources;

	void updateQueues();
	void updateTransformations();

	std::vector<RenderObjectsStorage> renderables;
	Order getOrder(RenderEntity* entity);

	std::vector<EntityChangeDescritpion> changes;

	std::set<RenderEntity*> entities;

	std::vector<std::unique_ptr<RenderQueue>> queues;
	std::unordered_map<ObjectType, SceneObjectProvider*> objectProviders;
};