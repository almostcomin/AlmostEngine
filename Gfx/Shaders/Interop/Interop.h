#ifndef __SHADER_INTEROP_INTEROP_H__
#define __SHADER_INTEROP_INTEROP_H__

#ifdef __cplusplus // not invoking shader compiler, but included in engine source

#include "Core/Math.h"
#include "Binding.h"

using uint = uint32_t;

static constexpr uint INVALID_DESCRIPTOR_INDEX = 0xFFFFFFFFu;

static_assert(sizeof(float4x4) == 64);

#define column_major
#define row_major

#define ConstantBufferStruct struct alignas(256)

#define SHADER_CONSTANT(name, value) static constexpr uint32_t name = value;

#else

static const uint INVALID_DESCRIPTOR_INDEX = 0xFFFFFFFFu;

#define ConstantBufferStruct struct

#define TextureSampledViewIndex uint
#define TextureStorageViewIndex uint
#define BufferUniformIndex uint
#define BufferReadOnlyIndex uint
#define BufferReadWriteIndex uint
#define BufferASIndex uint

#define SHADER_CONSTANT(name, value) static const uint name = value;

#endif // __cplusplus
#endif // __SHADER_SHADERINTEROP_H__