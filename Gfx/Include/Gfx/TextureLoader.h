#pragma once

#include "Core/Blob.h"
#include "Gfx/TextureData.h"
#include "Gfx/TextureLoadFlags.h"
#include "RHI/ResourceState.h"

namespace DirectX
{
	class ScratchImage;
}

namespace alm::gfx
{

std::expected<TextureData, std::string> LoadDDSTexture(const alm::WeakBlob& fileData,
	bool forceSRGB);

std::expected<TextureData, std::string> LoadKTXTexture(const alm::WeakBlob& fileData,
	TextureLoadFlags flags, rhi::Device* device);

std::expected<TextureData, std::string> LoadImageTexture(const alm::WeakBlob& fileData,
	bool forceSRGB);

std::expected<TextureData, std::string> LoadEXRTexture(const alm::WeakBlob& fileData);

// Saves a GPU texture to a DDS file (captures it back from the GPU first).
bool SaveDDSTexture(rhi::TextureHandle texture, rhi::ResourceState currentState, rhi::ResourceState targetState, rhi::Device* device,
	const std::string& filename);

// Saves CPU-side image data to a DDS file. Creates parent directories as needed.
bool SaveScratchImageToDDS(const DirectX::ScratchImage& image, const std::string& filename);

} // namespace st::gfx