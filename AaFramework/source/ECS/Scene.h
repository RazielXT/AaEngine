#pragma once

#include "ComponentStorage.h"
#include <vector>
#include <string>
#include <unordered_map>
#include <memory>
#include <typeindex>
#include <span>
#include <cassert>

namespace ECS
{
	class Scene
	{
	public:

		Scene() = default;

		~Scene()
		{
			Clear();
		}

		Scene(const Scene&) = delete;
		Scene& operator=(const Scene&) = delete;
		Scene(Scene&&) = delete;
		Scene& operator=(Scene&&) = delete;


		// --------------------------------------------------------
		// Entity Lifetime
		// --------------------------------------------------------

		Entity CreateEntity()
		{
			Entity entity;

			if (!freeList.empty())
			{
				entity.index = freeList.back();
				freeList.pop_back();

				entity.generation = entitySlots[entity.index].generation;
			}
			else
			{
				entity.index =
					static_cast<uint32_t>(entitySlots.size());

				entity.generation = 1;

				entitySlots.push_back({});
			}

			entitySlots[entity.index].alive = true;
			entitySlots[entity.index].denseIndex = static_cast<uint32_t>(entities.size());
			entities.push_back(entity);
			version++;
			structureVersion++;

			return entity;
		}

		void DestroyEntity(Entity entity)
		{
			if (!IsAlive(entity))
				return;

			// remove from all component storages

			for (auto it = storageOrder.rbegin(); it != storageOrder.rend(); ++it)
			{
				auto& storage = storages.at(*it);
				auto& bus = buses.at(*it);
				storage->Remove(entity, bus.get());
			}

			const uint32_t denseIndex = entitySlots[entity.index].denseIndex;
			const Entity movedEntity = entities.back();
			entities[denseIndex] = movedEntity;
			entitySlots[movedEntity.index].denseIndex = denseIndex;
			entities.pop_back();

			entitySlots[entity.index].alive = false;
			entitySlots[entity.index].denseIndex = INVALID_INDEX;
			entitySlots[entity.index].generation++;

			freeList.push_back(entity.index);
			version++;
			structureVersion++;
		}

		bool IsAlive(Entity entity) const
		{
			if (entity.index >= entitySlots.size())
				return false;

			const EntitySlot& slot =
				entitySlots[entity.index];

			return
				slot.alive &&
				slot.generation == entity.generation;
		}

		std::span<const Entity> Entities() const
		{
			return entities;
		}

		size_t EntityCount() const
		{
			return entities.size();
		}

		uint64_t Version() const
		{
			return version;
		}

		uint64_t StructureVersion() const
		{
			return structureVersion;
		}

		void Clear()
		{
			while (!entities.empty())
				DestroyEntity(entities.back());
		}

		// --------------------------------------------------------
		// Component events registration
		// --------------------------------------------------------

		template<typename T>
		ComponentEventBus<T>& Events()
		{
			auto type = std::type_index(typeid(T));

			if (!buses.contains(type))
			{
				buses[type] = std::make_unique<BusHolder<T>>();
			}

			return static_cast<BusHolder<T>*>(buses[type].get())->bus;
		}

		// --------------------------------------------------------
		// Components
		// --------------------------------------------------------

		template<typename T>
		T& AddComponent(Entity entity, const T& value = {})
		{
			assert(IsAlive(entity));
			auto& storage = GetStorage<T>();
			auto& bus = Events<T>();
			const bool hasComponent = storage.Has(entity);

			T& component = storage.Add(entity, value, bus);
			version++;
			if (!hasComponent)
				structureVersion++;
			return component;
		}

		template<typename T, typename... Args>
		T& EmplaceComponent(Entity entity, Args&&... args)
		{
			assert(IsAlive(entity));
			auto& storage = GetStorage<T>();
			auto& bus = Events<T>();
			const bool hasComponent = storage.Has(entity);

			T& component = storage.Emplace(entity, bus, std::forward<Args>(args)...);
			version++;
			if (!hasComponent)
				structureVersion++;
			return component;
		}

		template<typename T>
		void RemoveComponent(Entity entity)
		{
			if (!IsAlive(entity))
				return;

			auto& storage = GetStorage<T>();
			if (!storage.Has(entity))
				return;

			auto& bus = Events<T>();

			storage.Remove(entity, bus);
			version++;
			structureVersion++;
		}

		template<typename T>
		T* GetComponent(Entity e)
		{
			if (!IsAlive(e))
				return nullptr;

			auto* storage = FindStorage<T>();
			return storage ? storage->TryGet(e) : nullptr;
		}

		template<typename T>
		const T* GetComponent(Entity e) const
		{
			if (!IsAlive(e))
				return nullptr;

			const auto* storage = FindStorage<T>();
			return storage ? storage->TryGet(e) : nullptr;
		}

		template<typename T>
		bool HasComponent(Entity entity) const
		{
			return GetComponent<T>(entity) != nullptr;
		}

		template<typename T>
		void NotifyComponentChanged(Entity entity)
		{
			auto* component = GetComponent<T>(entity);
			if (!component)
				return;

			Events<T>().EmitChanged(entity, *component);
			version++;
		}

		template<typename T>
		ComponentStorage<T>& GetStorage()
		{
			const std::type_index type =
				std::type_index(typeid(T));

			auto it = storages.find(type);

			if (it != storages.end())
			{
				return *static_cast<ComponentStorage<T>*>(
					it->second.get());
			}

			auto storage =
				std::make_unique<ComponentStorage<T>>();

			ComponentStorage<T>* ptr = storage.get();

			storages[type] = std::move(storage);
			storageOrder.push_back(type);
			Events<T>();

			return *ptr;
		}

		template<typename T>
		ComponentStorage<T>* FindStorage()
		{
			const auto it = storages.find(std::type_index(typeid(T)));
			return it == storages.end() ? nullptr : static_cast<ComponentStorage<T>*>(it->second.get());
		}

		template<typename T>
		const ComponentStorage<T>* FindStorage() const
		{
			const auto it = storages.find(std::type_index(typeid(T)));
			return it == storages.end() ? nullptr : static_cast<const ComponentStorage<T>*>(it->second.get());
		}

	private:

		struct EntitySlot
		{
			Generation generation = 1;
			bool alive = false;
			uint32_t denseIndex = INVALID_INDEX;
		};

		std::vector<EntitySlot> entitySlots;

		std::vector<EntityIndex> freeList;
		std::vector<Entity> entities;

		std::unordered_map<std::type_index, std::unique_ptr<IComponentStorage>> storages;

		std::unordered_map<std::type_index, std::unique_ptr<IBusHolder>> buses;
		std::vector<std::type_index> storageOrder;
		uint64_t version = 0;
		uint64_t structureVersion = 0;
	};
}