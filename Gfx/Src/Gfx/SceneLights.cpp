#include "Gfx/GfxPCH.h"
#include "Gfx/SceneLights.h"
#include "Gfx/SceneGraphNode.h"

void alm::gfx::SceneLight::SetDirection(float3 worldDir)
{
	auto node = GetNode();
	if (node->IsWorldTransformDirty())
	{
		LOG_ERROR("World transform is dirty");
		return;
	}

	constexpr float3 forwardWorldDir{ 0.0f, 0.0f, -1.0f };
	worldDir = glm::normalize(worldDir);

	// Extract the world rotation of the node normalizing the basis vectors, so
	// parent / local scales do not skew the quaternion.
	const glm::mat3 worldBasis{ glm::mat3{ node->GetWorldTransform() } };
	const glm::quat worldRotation = glm::quat_cast(glm::mat3{
		glm::normalize(worldBasis[0]), glm::normalize(worldBasis[1]), glm::normalize(worldBasis[2]) });

	const glm::quat parentRotation = worldRotation * glm::inverse(node->GetLocalTransform().GetRotation());

	float3 localDir = glm::inverse(parentRotation) * worldDir;
	localDir = glm::normalize(localDir);
	const glm::quat rotation = glm::rotation(forwardWorldDir, localDir);

	Transform t = node->GetLocalTransform();
	t.SetRotation(rotation);
	node->SetLocalTransform(t);
}

float3 alm::gfx::SceneLight::GetDirection() const
{
	constexpr float3 localDir = float3{ 0.0f, 0.0f, -1.0f };

	const float4x4& worldMatrix = GetNode()->GetWorldTransform();
	float3 worldDir = glm::normalize(worldMatrix * float4{ localDir, 0.f });
	return worldDir;
}

alm::gfx::ScenePointLight::ScenePointLight() :
	m_Intensity{ 1.f }, m_Range { 0.f }, m_Radius{ 0.f }
{}

void alm::gfx::ScenePointLight::SetRange(float v)
{ 
	assert(v >= 1.0e-05f);

	m_Range = v; 
	m_Bounds.min = float3{ -m_Range };
	m_Bounds.max = float3{ m_Range };

	OnBoundsChanged();
}

alm::gfx::SceneSpotLight::SceneSpotLight() :
	m_Intensity{ 1.f }, m_Range{ 0.f }, m_Radius{ 0.f }, m_InnerAngleRad{ 0.f }, m_OuterAngleRad{ 0.f }
{}

void alm::gfx::SceneSpotLight::SetRange(float v)
{
	assert(v >= 1.0e-05f);

	m_Range = v;
	m_Bounds.min = float3{ -m_Range };
	m_Bounds.max = float3{ m_Range };

	OnBoundsChanged();
}
