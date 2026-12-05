#pragma once

#include "Gfx/SceneGraphLeaf.h"

namespace alm::gfx
{

class SceneLight : public SceneGraphLeaf
{
public:

	enum class LightType
	{
		Directional,
		Point,
		Spot
	};

public:

	SceneLight() : m_Enabled{ true }, m_ShadowsEnabled{ false }, m_Name { "<noname>" }, m_Color{ 1.f }
	{}
	
	virtual LightType	GetLightType() const = 0;

	// Direction of travel of the light (where it points at), in world space.
	// The light points along the -Z axis of its node. Shared by all light types.
	void				SetDirection(float3 worldDir);
	float3				GetDirection() const;

	// Setters
	void				SetEnabled(bool b)					{ m_Enabled = b; }
	void				SetShadowsEnabled(bool b)			{ m_ShadowsEnabled = b; }
	void				SetColor(const float3& c)			{ m_Color = c; }
	void				SetName(const std::string& name)	{ m_Name = name; }

	// Getters
	bool				IsEnabled() const					{ return m_Enabled; }
	bool				ShadowsEnabled() const				{ return m_ShadowsEnabled; }
	const float3&		GetColor() const					{ return m_Color; }
	const std::string&	GetName() const						{ return m_Name; }

protected:

	bool m_Enabled;
	float3 m_Color;
	bool m_ShadowsEnabled;
	std::string m_Name;
};

class SceneDirectionalLight : public SceneLight
{
public:

	SceneDirectionalLight() = default;

	// Overrides
	bool				HasBounds()			const override	{ return false; }
	SceneContentFlags	GetContentFlags()	const override	{ return alm::gfx::SceneContentFlags::DirectionalLights; }
	Type				GetType()			const override	{ return Type::DirectionalLight; }
	LightType			GetLightType()		const override	{ return LightType::Directional; }

	// Setters
	void				SetIlluminance(float v)				{ m_Illuminance = v; }
	void				SetAngularSizeDeg(float v)			{ m_AngularSizeDeg = v; }

	// Getters
	float				GetIlluminance() const				{ return m_Illuminance; }
	float				GetAngularSizeDeg() const			{ return m_AngularSizeDeg; }

private:

	// Illuminance on a surface perpendicular to the light (lux = lm/m^2)
	float				m_Illuminance = 1.f;

	float				m_AngularSizeDeg = 0.53f;
};

class ScenePointLight : public SceneLight
{
public:

	ScenePointLight();

	// Overrides
	bool				HasBounds()			const override	{ return true; }
	const alm::aabox3f& GetBounds()	const override	{ return m_Bounds; }
	SceneContentFlags	GetContentFlags()	const override	{ return alm::gfx::SceneContentFlags::PointLights; }
	Type				GetType()			const override	{ return Type::PointLight; }
	LightType			GetLightType()		const override	{ return LightType::Point; }

	// Setters
	void				SetIntensity(float v)				{ m_Intensity = v; }
	void				SetRange(float v);
	void				SetRadius(float v)					{ m_Radius = v; }

	// Getters
	float				GetIntensity() const				{ return m_Intensity; }
	float				GetRange() const					{ return m_Range; }
	float				GetRadius() const					{ return m_Radius; }

private:

	float m_Intensity;	// Candela (lumen per steradian)
	float m_Range;
	float m_Radius;		// Radius of the light source sphere in world units. 0 means punctual.

	alm::aabox3f m_Bounds;
};

class SceneSpotLight : public SceneLight
{
public:

	SceneSpotLight();

	// Overrides
	bool				HasBounds()			const override	{ return true; }
	const alm::aabox3f& GetBounds()	const override	{ return m_Bounds; }
	SceneContentFlags	GetContentFlags()	const override	{ return alm::gfx::SceneContentFlags::SpotLights; }
	Type				GetType()			const override	{ return Type::SpotLight; }
	LightType			GetLightType()		const override	{ return LightType::Spot; }

	// Setters
	void				SetIntensity(float v)				{ m_Intensity = v; }
	void				SetRange(float v);
	void				SetRadius(float v)					{ m_Radius = v; }
	void				SetInnerConeAngleRad(float v)		{ m_InnerAngleRad = v; }
	void				SetOuterConeAngleRad(float v)		{ m_OuterAngleRad = v; }

	// Getters
	float				GetIntensity() const				{ return m_Intensity; }
	float				GetRange() const					{ return m_Range; }
	float				GetRadius() const					{ return m_Radius; }
	float				GetInnerConeAngleRad() const		{ return m_InnerAngleRad; }
	float				GetOuterConeAngleRad() const		{ return m_OuterAngleRad; }

private:

	float m_Intensity;	// Candela (lumen per steradian)
	float m_Range;
	float m_Radius;		// Radius of the light source sphere in world units. 0 means punctual.
	float m_InnerAngleRad;
	float m_OuterAngleRad;

	alm::aabox3f m_Bounds;
};

} // namespace alm::gfx