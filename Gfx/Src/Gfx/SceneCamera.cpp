#include "Gfx/GfxPCH.h"
#include "Gfx/SceneCamera.h"
#include "Gfx/Camera.h"

float3 alm::gfx::SceneCamera::GetPosition() const
{
	const float4x4& worldMatrix = GetWorldTransform();
	return float3{ worldMatrix[3].x, worldMatrix[3].y, worldMatrix[3].z };
}

float3 alm::gfx::SceneCamera::GetForward() const
{
	constexpr float4 localForward{ 0.f, 0.f, -1.f, 0.f };
	return glm::normalize(float3{ GetWorldTransform() * localForward });
}

float3 alm::gfx::SceneCamera::GetUp() const
{
	constexpr float4 localUp{ 0.f, 1.f, 0.f, 0.f };
	return glm::normalize(float3{ GetWorldTransform() * localUp });
}

void alm::gfx::AdoptCamera(Camera& dstCamera, const SceneCamera& srcCamera)
{
	dstCamera.SetUpRef(srcCamera.GetUp());
	dstCamera.SetPosition(srcCamera.GetPosition());
	dstCamera.SetForward(srcCamera.GetForward());

	if (auto* perspective = dynamic_cast<const PerspectiveCamera*>(&srcCamera))
		dstCamera.SetVerticalFov(perspective->GetVerticalFOVRad());
}

alm::gfx::PerspectiveCamera& alm::gfx::PerspectiveCamera::SetFar(float _far)
{ 
	if (_far > 0.f)
		m_zFar = _far;
	else
		m_zFar.reset();
	
	return *this;
}

alm::gfx::PerspectiveCamera& alm::gfx::PerspectiveCamera::SetAspect(float aspect)
{ 
	if (aspect > 0.f)
		m_Aspect = aspect;
	else
		m_Aspect.reset();

	return *this;
}