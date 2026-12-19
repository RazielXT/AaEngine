#include "PlayerBodyVisual.h"
#include "Objects/PlayerBody.h"
#include "Scene/RenderWorld.h"
#include "Resources/GraphicsResources.h"

using namespace BodyMath;

namespace
{
	enum class Shape { Box, Cylinder, Sphere };

	struct PartDesc
	{
		Shape shape;
		BodyRig::Bone bone;
		BodyRig::Bone end;
		Vector3 size;
		Vector3 offset;
		Vector3 color;
		bool firstPersonHidden = false;
	};

	const Vector3 TorsoColor(0.55f, 0.56f, 0.6f);
	const Vector3 HeadColor(0.85f, 0.72f, 0.6f);
	const Vector3 LeftColor(0.2f, 0.45f, 0.9f);
	const Vector3 RightColor(0.95f, 0.45f, 0.15f);
	constexpr auto None = BodyRig::BoneCount;
}

PlayerBodyVisual::PlayerBodyVisual(RenderWorld& w, GraphicsResources& resources) : world(w)
{
	using B = BodyRig;

	std::vector<PartDesc> descs =
	{
		{ Shape::Box, B::Pelvis, None, { 0.32f, 0.18f, 0.2f }, { 0, -0.02f, 0 }, TorsoColor },
		{ Shape::Cylinder, B::Pelvis, B::Chest, { 0.24f, 0, 0.18f }, {}, TorsoColor },
		{ Shape::Box, B::Chest, None, { 0.36f, 0.3f, 0.2f }, { 0, 0.13f, 0 }, TorsoColor },
		{ Shape::Cylinder, B::Neck, B::Head, { 0.1f, 0, 0.1f }, {}, HeadColor, true },
		{ Shape::Box, B::Head, None, { 0.18f, 0.23f, 0.21f }, { 0, 0.1f, 0.01f }, HeadColor, true },
		{ Shape::Box, B::Head, None, { 0.14f, 0.04f, 0.04f }, { 0, 0.11f, 0.11f }, TorsoColor, true },	// visor, facing cue
	};

	for (bool left : { true, false })
	{
		Vector3 color = left ? LeftColor : RightColor;
		auto pick = [left](B::Bone l, B::Bone r) { return left ? l : r; };

		descs.push_back({ Shape::Sphere, pick(B::UpperArmL, B::UpperArmR), None, Vector3(0.11f), {}, color });
		descs.push_back({ Shape::Cylinder, pick(B::UpperArmL, B::UpperArmR), pick(B::LowerArmL, B::LowerArmR), { 0.1f, 0, 0.1f }, {}, color });
		descs.push_back({ Shape::Sphere, pick(B::LowerArmL, B::LowerArmR), None, Vector3(0.09f), {}, color });
		descs.push_back({ Shape::Cylinder, pick(B::LowerArmL, B::LowerArmR), pick(B::HandL, B::HandR), { 0.085f, 0, 0.085f }, {}, color });
		descs.push_back({ Shape::Box, pick(B::HandL, B::HandR), None, { 0.09f, 0.17f, 0.04f }, { 0, 0.07f, 0 }, color });

		descs.push_back({ Shape::Cylinder, pick(B::ThighL, B::ThighR), pick(B::CalfL, B::CalfR), { 0.15f, 0, 0.15f }, {}, color });
		descs.push_back({ Shape::Sphere, pick(B::CalfL, B::CalfR), None, Vector3(0.12f), {}, color });
		descs.push_back({ Shape::Cylinder, pick(B::CalfL, B::CalfR), pick(B::FootL, B::FootR), { 0.11f, 0, 0.11f }, {}, color });
		descs.push_back({ Shape::Box, pick(B::FootL, B::FootR), None, { 0.1f, 0.08f, 0.26f }, { 0, -0.04f, 0.06f }, color });
	}

	auto material = resources.materials.getMaterial("General");

	for (auto& d : descs)
	{
		const char* meshName = d.shape == Shape::Box ? "centeredBox.mesh" : d.shape == Shape::Cylinder ? "cylinder.mesh" : "sphere.mesh";
		auto model = resources.models.getCoreModel(meshName);
		if (!model)
			continue;

		Part part;
		part.bone = d.bone;
		part.end = d.end;
		part.size = d.size;
		part.offset = d.offset;
		part.firstPersonHidden = d.firstPersonHidden;
		part.meshCenter = model->bbox.Center;
		part.meshSize = Vector3(model->bbox.Extents) * 2.f;
		part.meshSize = Vector3::Max(part.meshSize, Vector3(1e-4f));

		part.entity = world.createEntity(ObjectTransformation{}, *model);
		part.entity->material = material;
		part.entity->setFlag(RenderObjectFlag::NoVoxelization);
		part.entity->Material().setParam("MaterialColor", d.color);

		parts.push_back(part);
	}
}

PlayerBodyVisual::~PlayerBodyVisual()
{
	for (auto& p : parts)
		world.removeEntity(p.entity);
}

void PlayerBodyVisual::update(float dt, const PlayerBody& body, bool firstPerson)
{
	driver.settings.firstPerson = firstPerson;
	driver.update(dt, body, rig.proportions, input);
	rig.solve(input);

	for (auto& p : parts)
	{
		auto& bone = rig.get(p.bone);

		Vector3 center;
		Quaternion rotation;
		Vector3 size = p.size;

		if (p.end != BodyRig::BoneCount)
		{
			Vector3 a = bone.position;
			Vector3 b = rig.get(p.end).position;
			center = (a + b) * 0.5f;
			size.y = (b - a).Length();
			rotation = fromYZ(b - a, rotate(bone.rotation, Vector3::UnitZ));
		}
		else
		{
			rotation = bone.rotation;
			center = bone.position + rotate(rotation, p.offset);
		}

		ObjectTransformation t;
		t.scale = size / p.meshSize;
		t.orientation = rotation;
		t.position = center - rotate(rotation, p.meshCenter * t.scale);
		p.entity->setTransformation(t, false);
	}

	if (hiddenParts != firstPerson)
	{
		hiddenParts = firstPerson;
		for (auto& p : parts)
		{
			if (!p.firstPersonHidden)
				continue;

			if (firstPerson)
				p.entity->setFlag(RenderObjectFlag::ShadowOnly);
			else
				p.entity->clearFlag(RenderObjectFlag::ShadowOnly);
		}
	}
}
