#pragma once

#include "RHI/Resource.h"
#include <string>
#include "Core/Common.h"
#include "Core/Blob.h"

namespace alm::rhi
{
    // Shader type mask. The values match ones used in Vulkan.
    enum class ShaderTypeMask : uint16_t
    {
        None = 0x0000,

        Compute = 0x0020,

        Vertex = 0x0001,
        Hull = 0x0002,
        Domain = 0x0004,
        Geometry = 0x0008,
        Pixel = 0x0010,
        Amplification = 0x0040,
        Mesh = 0x0080,
        AllGraphics = 0x00DF,

        RayGeneration = 0x0100,
        AnyHit = 0x0200,
        ClosestHit = 0x0400,
        Miss = 0x0800,
        Intersection = 0x1000,
        Callable = 0x2000,
        AllRayTracing = 0x3F00,

        All = 0x3FFF
    };
    ALM_ENUM_CLASS_FLAG_OPERATORS(ShaderTypeMask)

    enum class ShaderType : uint8_t
	{
		None = 0,
		Compute = 1,
		Vertex = 2,
		Hull = 3,
		Domain = 4,
		Geometry = 5,
		Pixel = 6,
		Amplification = 7,
		Mesh = 8,
		RayGeneration = 9,
		AnyHit = 10,
		ClosestHit = 11,
		Miss = 12,
		Intersection = 13,
		Callable = 14,
        _Count
	};

	inline const char* GetShaderTypeString(ShaderType type)
	{
		static_assert(static_cast<int>(ShaderType::_Count) == 15,
			"GetShaderTypeString needs to be updated for new shader types");
		switch (type)
		{
		case ShaderType::Compute: return "Compute";
		case ShaderType::Vertex: return "Vertex";
		case ShaderType::Hull: return "Hull";
		case ShaderType::Domain: return "Domain";
		case ShaderType::Geometry: return "Geometry";
		case ShaderType::Pixel: return "Pixel";
		case ShaderType::Amplification: return "Amplification";
		case ShaderType::Mesh: return "Mesh";
		case ShaderType::RayGeneration: return "RayGeneration";
		case ShaderType::AnyHit: return "AnyHit";
		case ShaderType::ClosestHit: return "ClosestHit";
		case ShaderType::Miss: return "Miss";
		case ShaderType::Intersection: return "Intersection";
		case ShaderType::Callable: return "Callable";
		default:
			assert(0);
			return "<unknown>";
		}
	}

    inline const char* GetShaderStageMarker(ShaderType type)
    {
		static_assert(static_cast<int>(ShaderType::_Count) == 15,
			"GetShaderStageMarker needs to be updated for new shader types");

        switch (type)
        {
        case ShaderType::Compute: return "compute";
        case ShaderType::Vertex: return "vertex";
        case ShaderType::Hull: return "hull";
        case ShaderType::Domain: return "domain";
        case ShaderType::Geometry: return "geometry";
        case ShaderType::Pixel: return "pixel";
        case ShaderType::Amplification: return "amplification";
        case ShaderType::Mesh: return "mesh";
        case ShaderType::RayGeneration: return "raygeneration";
        case ShaderType::AnyHit: return "anyhit";
        case ShaderType::ClosestHit: return "closesthit";
        case ShaderType::Miss: return "miss";
        case ShaderType::Intersection: return "intersection";
        case ShaderType::Callable: return "callable";
        default:
            assert(0);
            return "<unknown>";
        }
    }

	inline const char* GetShaderTypeProfileString(ShaderType type)
	{
		static_assert(static_cast<int>(ShaderType::_Count) == 15,
			"GetShaderTypeProfileString needs to be updated for new shader types");

		switch (type)
		{
		case ShaderType::Compute: return "cs";
		case ShaderType::Vertex: return "vs";
		case ShaderType::Hull: return "hs";
		case ShaderType::Domain: return "ds";
		case ShaderType::Geometry: return "gs";
		case ShaderType::Pixel: return "ps";
		case ShaderType::Amplification: return "as";
		case ShaderType::Mesh: return "ms";
		case ShaderType::RayGeneration: return "rgen";
		case ShaderType::AnyHit: return "ahs";
		case ShaderType::ClosestHit: return "chs";
		case ShaderType::Miss: return "miss";
		case ShaderType::Intersection: return "is";
		case ShaderType::Callable: return "call";
		default:
			assert(0);
			return "<unknown>";
		}
	}

	inline const char* GetRayTracingShaderFunctionName(ShaderType type)
	{
		static_assert(static_cast<int>(ShaderType::_Count) == 15,
			"GetRayTracingShaderFunctionName needs to be updated for new shader types");

		switch (type)
		{
		case ShaderType::RayGeneration: return "RayGenMain";
		case ShaderType::AnyHit: return "AnyHitMain";
		case ShaderType::ClosestHit: return "ClosestHitMain";
		case ShaderType::Miss: return "MissMain";
		case ShaderType::Intersection: return "IntersectionMain";
		case ShaderType::Callable: return "CallableMain";
		default:
			assert(0);
			return "<unknown>";
		}
	}

    struct ShaderDesc
    {
        ShaderType Type = ShaderType::None;
        std::string EntryPoint = "main";
    };

	class IShader : public IResource
	{
    public:

		virtual const ShaderDesc& GetDesc() const = 0;
		virtual const WeakBlob& GetBytecode() const = 0;

        ResourceType GetResourceType() const override { return ResourceType::Shader; }
        uint64_t GetSizeInBytes() const override { return uint64_t(GetBytecode().size()); }

    protected:

        IShader(Device* device, const std::string& debugName) : IResource{ device, debugName } {};
	};
}