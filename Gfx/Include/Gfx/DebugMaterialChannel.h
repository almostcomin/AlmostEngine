#pragma once

namespace alm::gfx
{
	enum class DebugMaterialChannel
	{
		Disabled,
		BaseColor,
		Metalness,
		Anisotropy,
		Roughness,
		Scattering,
		Translucency,
		NormalMap,
		OcclusionMap,
		Emissive,
		SpecularF0,
		AmbientOcclusion,
		ShadowOcclusion
	};
};