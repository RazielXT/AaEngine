#pragma once

#include <vector>
#include <functional>
#include <span>
#include <cassert>
#include <cstdint>
#include <utility>

namespace ECS
{
	// ============================================================
	// Entity
	// ============================================================

	using EntityIndex = uint32_t;
	using Generation = uint32_t;

	struct Entity
	{
		uint32_t index = UINT32_MAX;
		Generation generation = 0;

		bool operator==(const Entity&) const = default;
	};

	struct EntityHash
	{
		size_t operator()(Entity entity) const
		{
			return (static_cast<size_t>(entity.generation) << 32) | entity.index;
		}
	};

	static constexpr uint32_t INVALID_INDEX = UINT32_MAX;

	template<typename T>
	struct ComponentEventBus
	{
		using Callback = std::function<void(Entity, T&)>;
		using SubscriptionId = uint64_t;

		SubscriptionId SubscribeAdded(Callback callback)
		{
			return Subscribe(onAdded, std::move(callback));
		}

		SubscriptionId SubscribeRemoved(Callback callback)
		{
			return Subscribe(onRemoved, std::move(callback));
		}

		SubscriptionId SubscribeChanged(Callback callback)
		{
			return Subscribe(onChanged, std::move(callback));
		}

		bool Unsubscribe(SubscriptionId id)
		{
			return RemoveSubscription(onAdded, id)
				|| RemoveSubscription(onRemoved, id)
				|| RemoveSubscription(onChanged, id);
		}

		void EmitAdded(Entity e, T& c)
		{
			Emit(onAdded, e, c);
		}

		void EmitRemoved(Entity e, T& c)
		{
			Emit(onRemoved, e, c);
		}

		void EmitChanged(Entity e, T& c)
		{
			Emit(onChanged, e, c);
		}

	private:
		struct Subscription
		{
			SubscriptionId id;
			Callback callback;
		};

		SubscriptionId Subscribe(std::vector<Subscription>& subscriptions, Callback callback)
		{
			const SubscriptionId id = nextSubscriptionId++;
			subscriptions.push_back({ id, std::move(callback) });
			return id;
		}

		static bool RemoveSubscription(std::vector<Subscription>& subscriptions, SubscriptionId id)
		{
			for (auto it = subscriptions.begin(); it != subscriptions.end(); ++it)
			{
				if (it->id == id)
				{
					subscriptions.erase(it);
					return true;
				}
			}

			return false;
		}

		static void Emit(const std::vector<Subscription>& subscriptions, Entity entity, T& component)
		{
			const auto snapshot = subscriptions;
			for (const auto& subscription : snapshot)
				subscription.callback(entity, component);
		}

		SubscriptionId nextSubscriptionId = 1;
		std::vector<Subscription> onAdded;
		std::vector<Subscription> onRemoved;
		std::vector<Subscription> onChanged;
	};

	struct IBusHolder
	{
		virtual ~IBusHolder() = default;
	};

	template<typename T>
	struct BusHolder : IBusHolder
	{
		ComponentEventBus<T> bus;
	};

	class IComponentStorage
	{
	public:

		virtual ~IComponentStorage() = default;

		virtual void Remove(Entity entity, IBusHolder* bus) = 0;
		virtual void Clear(IBusHolder* bus) = 0;
	};

	template<typename T>
	class ComponentStorage : public IComponentStorage
	{
	public:

		static constexpr uint32_t INVALID_INDEX = UINT32_MAX;

	public:

		template<typename... Args>
		T& Emplace(Entity entity, ComponentEventBus<T>& bus, Args&&... args)
		{
			EnsureSparseSize(entity.index);

			// Optional overwrite behavior
			if (Has(entity))
			{
				T& existing = components[sparse[entity.index]];
				existing = T(std::forward<Args>(args)...);
				bus.EmitChanged(entity, existing);
				return existing;
			}

			const uint32_t denseIndex = static_cast<uint32_t>(components.size());

			sparse[entity.index] = denseIndex;

			entities.push_back(entity);

			components.emplace_back(std::forward<Args>(args)...);

			bus.EmitAdded(entity, components.back());

			return components.back();
		}

		T& Add(Entity entity, const T& value, ComponentEventBus<T>& bus)
		{
			return Emplace(entity, bus, value);
		}

		void Remove(Entity entity, ComponentEventBus<T>& bus)
		{
			if (!Has(entity))
				return;

			const uint32_t index = sparse[entity.index];
			const uint32_t lastIndex = static_cast<uint32_t>(components.size() - 1);

			bus.EmitRemoved(entity, components[index]);

			// Swap-remove if not removing last
			if (index != lastIndex)
			{
				components[index] = std::move(components[lastIndex]);
				entities[index] = entities[lastIndex];

				// Repair sparse mapping for moved entity
				sparse[entities[index].index] = index;
			}

			components.pop_back();
			entities.pop_back();

			sparse[entity.index] = INVALID_INDEX;
		}

		void Remove(Entity entity, IBusHolder* bus) override
		{
			Remove(entity, static_cast<BusHolder<T>*>(bus)->bus);
		}

		void Clear(ComponentEventBus<T>& bus)
		{
			while (!components.empty())
				Remove(entities.back(), bus);
		}

		void Clear(IBusHolder* bus) override
		{
			Clear(static_cast<BusHolder<T>*>(bus)->bus);
		}

		bool Has(Entity entity) const
		{
			if (entity.index >= sparse.size())
				return false;

			const uint32_t denseIndex = sparse[entity.index];

			if (denseIndex == INVALID_INDEX)
				return false;

			if (denseIndex >= components.size())
				return false;

			return entities[denseIndex] == entity;
		}

		T& Get(Entity entity)
		{
			assert(Has(entity));
			return components[sparse[entity.index]];
		}

		const T& Get(Entity entity) const
		{
			assert(Has(entity));
			return components[sparse[entity.index]];
		}

		T* TryGet(Entity entity)
		{
			return Has(entity) ? &components[sparse[entity.index]] : nullptr;
		}

		const T* TryGet(Entity entity) const
		{
			return Has(entity) ? &components[sparse[entity.index]] : nullptr;
		}

		std::span<T> Components()
		{
			return components;
		}

		std::span<const T> Components() const
		{
			return components;
		}

		std::span<Entity> Entities()
		{
			return entities;
		}

		std::span<const Entity> Entities() const
		{
			return entities;
		}

		size_t Size() const
		{
			return components.size();
		}

		bool Empty() const
		{
			return components.empty();
		}

	private:

		void EnsureSparseSize(uint32_t index)
		{
			if (index < sparse.size())
				return;

			sparse.resize(index + 1, INVALID_INDEX);
		}

		std::vector<T> components;
		std::vector<Entity> entities;

		// entity.index -> dense index
		std::vector<uint32_t> sparse;
	};
}