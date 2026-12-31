#pragma once

#include "Core/Common.h"
#include "RHI/Device.h"

namespace alm::gfx
{
	// Mesh vertex/index buffers are consumed by the HLSL vertex-fetch helpers as StructuredBuffer<uint>
	// (dword element indexing): the SRV descriptor must be structured with stride 4 or the fetch breaks
	// (the DXR path of some drivers applies the descriptor stride to byte-offset coordinates).
	// These factories bake that invariant in so creation sites cannot forget it.
	[[nodiscard]] inline rhi::BufferDesc CreateVertexBufferDesc(uint64_t sizeBytes)
	{
		rhi::BufferDesc desc;
		desc.memoryAccess = rhi::MemoryAccess::Default;
		desc.shaderUsage = rhi::BufferShaderUsage::ReadOnly;
		desc.sizeBytes = sizeBytes;
		desc.stride = sizeof(uint32_t);
		return desc;
	}

	[[nodiscard]] inline rhi::BufferDesc CreateIndexBufferDesc(uint64_t sizeBytes)
	{
		rhi::BufferDesc desc;
		desc.memoryAccess = rhi::MemoryAccess::Default;
		desc.shaderUsage = rhi::BufferShaderUsage::ReadOnly;
		desc.sizeBytes = AlignUp(sizeBytes, uint64_t(sizeof(uint32_t))); // odd 16-bit index counts: make the last index pair readable
		desc.stride = sizeof(uint32_t);
		return desc;
	}
} // namespace alm::gfx
