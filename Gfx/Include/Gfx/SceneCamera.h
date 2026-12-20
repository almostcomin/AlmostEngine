#pragma once

#include "Gfx/SceneGraphLeaf.h"
#include <limits>
#include <optional>

namespace alm::gfx
{

class Camera;

class SceneCamera : public SceneGraphLeaf
{
public:

	SceneCamera() = default;

	bool HasBounds() const override { return false; }
	SceneContentFlags GetContentFlags() const override { return alm::gfx::SceneContentFlags::Cameras; }
	Type GetType() const override { return Type::Camera; }

	float3 GetPosition() const;
	float3 GetForward() const;
	float3 GetUp() const;

private:
};

class PerspectiveCamera : public SceneCamera
{
public:

	PerspectiveCamera& SetNear(float _near) { m_zNear = _near; return *this; }
	//! Negative to reset / not specified.
	PerspectiveCamera& SetFar(float _far);
	PerspectiveCamera& SetVerticalFOV(float fov) { m_VerticalFOV = fov; return *this; }
	//! Negative to reset / not specified.
	PerspectiveCamera& SetAspect(float aspect);

	float GetNear() const { return m_zNear; }
	float GetFar() const { return m_zFar.value_or(std::numeric_limits<float>::infinity()); }
	bool HasFar() const { return m_zFar.has_value(); }
	float GetVerticalFOVRad() const { return m_VerticalFOV; }
	float GetVerticalFOVDeg() const { return glm::degrees(m_VerticalFOV); }
	float GetAspect() const { return m_Aspect.value_or(0.f); }
	bool HasAspect() const { return m_Aspect.has_value(); }

private:

	float m_zNear = 1.f;
	std::optional<float> m_zFar; // use reverse infinite projection if not specified
	float m_VerticalFOV;
	std::optional<float> m_Aspect;
};

class OrthographicCamera : public SceneCamera
{
public:

	OrthographicCamera& SetNear(float _near) { m_zNear = _near; return *this; }
	OrthographicCamera& SetFar(float _far) { m_zFar = _far; return *this; }
	OrthographicCamera& SetXMag(float xMag) { m_xMag = xMag; return *this; }
	OrthographicCamera& SetYMag(float yMag) { m_yMag = yMag; return *this; }

	float GetNear() const { return m_zNear; }
	float GetFar() const { return m_zFar; }
	float GetXMag() const { return m_xMag; }
	float GetYMag() const { return m_yMag; }

private:

	float m_zNear = 0.f;
	float m_zFar = 1.f;
	float m_xMag = 1.f;
	float m_yMag = 1.f;
};

void AdoptCamera(Camera& dstCamera, const SceneCamera& srcCamera);

} // namespace st::gfx