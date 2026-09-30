#pragma once

#include "RenderCore/RenderSystem.h"
#include "Scene/FrameParameters.h"
#include "Resources/GraphicsResources.h"
#include <typeindex>
#include <unordered_map>

class Camera;
class RenderObjectsStorage;

class RenderServices
{
public:
	template<typename T>
	void provide(T& service)
	{
		services[std::type_index(typeid(T))] = &service;
	}

	template<typename T>
	void remove(T& service)
	{
		const auto type = std::type_index(typeid(T));
		auto it = services.find(type);
		if (it != services.end() && it->second == &service)
			services.erase(it);
	}

	template<typename T>
	T* get() const
	{
		auto it = services.find(std::type_index(typeid(T)));
		return it == services.end() ? nullptr : static_cast<T*>(it->second);
	}

private:
	std::unordered_map<std::type_index, void*> services;
};

struct RenderProvider
{
	const FrameParameters& params;
	RenderSystem& renderSystem;
	GraphicsResources& resources;
	RenderServices& services;
};

struct RenderContext
{
	Camera* camera{};
};

struct AsyncTaskInfo
{
	HANDLE finishEvent;
	CommandsData commands;
};

using AsyncTasksInfo = std::vector<AsyncTaskInfo>;
