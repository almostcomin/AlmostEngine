#include "Gfx/GfxPCH.h"
#include "Gfx/SceneImport.h"
#include "SceneImportShared.h"
#include "ufbx/ufbx.h"
#include "Core/Log.h"
#include "Core/File.h"
#include "Gfx/Material.h"
#include "Gfx/MaterialManager.h"
#include "Gfx/TextureCache.h"
#include "Gfx/LoadedTexture.h"
#include "Gfx/DataUploader.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/SceneGraphNode.h"
#include "Gfx/MeshInstance.h"
#include "Gfx/SceneCamera.h"
#include "Gfx/SceneLights.h"
#include "Gfx/TextureLoader.h"
#include "RHI/Device.h"
#include <stb/stb_image.h>
#include <cstring>
#include <fstream>
#include <filesystem>
#include <cmath>

static_assert(sizeof(ufbx_real) == 4, "ufbx_real must be single precision, check UFBX_CONFIG_HEADER (ufbxConfig.h) is applied to every TU");

namespace alm::gfx
{

namespace
{

struct FbxTextureCache
{
    std::filesystem::path path; // path of the FBX file being imported
    TextureCache* textureCache = nullptr;
    std::unordered_map<std::string, std::shared_ptr<LoadedTexture>> textures;

    // Referenced texture folder (as baked in the FBX, normalized) -> actual folder found by
    // searching the FBX folder tree. Reused for further textures referencing the same folder.
    std::unordered_map<std::string, std::filesystem::path> resolvedFolders;
};

// Safety cap for the recursive texture search, avoids scanning huge folder trees when
// the FBX is loaded from a location with a lot of content.
constexpr size_t kTextureSearchFileBudget = 65536;

// Case-insensitive search for a file by name, recursively inside `folder`.
bool SearchFileRecursive(const std::filesystem::path& folder, const std::string& lowerName,
    std::filesystem::path& out_filePath, size_t& fileBudget)
{
    std::error_code ec;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator(folder, ec))
    {
        if (fileBudget == 0)
            return false;

        if (entry.is_symlink(ec))
            continue;

        if (entry.is_directory(ec))
        {
            if (SearchFileRecursive(entry.path(), lowerName, out_filePath, fileBudget))
                return true;
        }
        else if (entry.is_regular_file(ec))
        {
            fileBudget--;

            std::string name = entry.path().filename().string();
            std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
            if (name == lowerName)
            {
                out_filePath = entry.path();
                return true;
            }
        }
    }
    return false;
}

// Resolves a texture referenced by a path relative to the FBX file. Textures exported by DCC
// tools often reference paths from the machine where the asset was authored (e.g. "/mnt/prod/
// Assets/.../staging/textures/foo.jpg"), so if the referenced path doesn't exist, the file is
// searched recursively inside the FBX folder. The resolved folder is cached, further textures
// referencing the same folder resolve directly.
std::filesystem::path ResolveTexturePath(const std::string& referencedPathStr, FbxTextureCache& cache)
{
    const std::filesystem::path fbxDir = cache.path.parent_path();
    const std::filesystem::path referencedPath = referencedPathStr;

    std::filesystem::path filePath = fbxDir / referencedPath;
    if (alm::fs::File::Exists(filePath))
        return filePath;

    const std::string lowerName = [](std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        return s;
    }(referencedPath.filename().string());

    std::filesystem::path resolvedFolder;
    auto folderIt = cache.resolvedFolders.find(referencedPath.parent_path().generic_string());
    if (folderIt != cache.resolvedFolders.end())
    {
        resolvedFolder = folderIt->second;
    }
    else if (!fbxDir.empty() && fbxDir != fbxDir.root_path())
    {
        std::filesystem::path foundFile;
        size_t fileBudget = kTextureSearchFileBudget;
        if (SearchFileRecursive(fbxDir, lowerName, foundFile, fileBudget))
        {
            resolvedFolder = foundFile.parent_path();
            cache.resolvedFolders.emplace(referencedPath.parent_path().generic_string(), resolvedFolder);
        }
    }

    if (!resolvedFolder.empty())
    {
        std::filesystem::path candidate = resolvedFolder / referencedPath.filename();
        if (alm::fs::File::Exists(candidate))
        {
            return candidate;
        }
    }

    return filePath; // keep the primary candidate for the error message
}

// Duplicates the texture-file selection of LoadTexture (layered textures fall back to their top
// file layer) so callers can inspect the resolved file without loading it.
std::filesystem::path ResolveTextureFile(const ufbx_texture* texture, FbxTextureCache& cache)
{
    if (!texture)
        return {};

    const ufbx_texture* fileTexture = texture;
    if (texture->type == UFBX_TEXTURE_LAYERED)
    {
        if (texture->file_textures.count == 0)
            return {};
        fileTexture = texture->file_textures.data[texture->file_textures.count - 1];
    }
    else if (texture->type != UFBX_TEXTURE_FILE)
    {
        return {};
    }

    if (fileTexture->content.size > 0)
        return {}; // embedded blob, nothing to probe on disk

    if (fileTexture->relative_filename.length > 0 || fileTexture->filename.length > 0)
    {
        const char* referencedPath = fileTexture->relative_filename.length > 0
            ? fileTexture->relative_filename.data
            : fileTexture->filename.data;
        return ResolveTexturePath(referencedPath, cache);
    }
    return {};
}

uint32_t ReadU32LE(const uint8_t* data)
{
    return uint32_t(data[0]) | (uint32_t(data[1]) << 8) | (uint32_t(data[2]) << 16) | (uint32_t(data[3]) << 24);
}

// Decodes the 16 alpha texels of one BC3 (DXT5) block
void DecodeBC3AlphaBlock(const uint8_t* block, uint8_t out_alphas[16])
{
    const uint8_t a0 = block[0];
    const uint8_t a1 = block[1];
    uint64_t indices = 0;
    std::memcpy(&indices, block + 2, 6); // 48 bits, 3-bit index per texel

    uint8_t lut[8] = { a0, a1, 0, 0, 0, 0, 0, 0 };
    if (a0 > a1)
    {
        for (int i = 0; i < 6; ++i)
            lut[2 + i] = uint8_t(((7 - i) * a0 + (1 + i) * a1) / 7);
    }
    else
    {
        for (int i = 0; i < 4; ++i)
            lut[2 + i] = uint8_t(((4 - i) * a0 + (1 + i) * a1) / 5);
        lut[6] = 0;
        lut[7] = 255;
    }

    for (int i = 0; i < 16; ++i)
        out_alphas[i] = lut[(indices >> (3 * i)) & 0x7];
}

// Lightweight alpha-channel probe for texture files. Some assets (e.g. CryEngine-sourced ones
// like the Bistro) carry no transparency info in the FBX material at all: the cutout mask of
// the foliage or the translucency of glass lives in the alpha channel of the base color
// texture. The probe samples the mip 0 alpha (BC2/BC3 are cheap to decode) to classify the
// alpha usage without paying a full texture decode.
enum class AlphaProbe
{
    None,    // no alpha channel or uniformly opaque alpha: keep the material opaque
    Mask,    // binary cutout mask: material can be alpha tested
    Semi,    // mid-range alpha: material is translucent
    Unknown, // unsupported format or read failure: no domain promotion
};

// Shared tail of the alpha probes: classify the sampled mip 0 alpha range.
AlphaProbe ClassifyAlphaValues(uint8_t minAlpha, uint8_t maxAlpha)
{
    if (maxAlpha <= 64)
        return AlphaProbe::None; // fully transparent, render opaque rather than invisible
    if (minAlpha > 192)
        return AlphaProbe::None; // uniformly opaque alpha
    if (minAlpha <= 64 && maxAlpha >= 192)
        return AlphaProbe::Mask; // binary cutout mask
    return AlphaProbe::Semi;     // mid-range alpha, translucent
}

// Alpha probe for non-DDS images (PNG, TGA, ...) via stb. Only the file header is parsed
// first: images that cannot carry an alpha channel (RGB, grayscale) are classified without
// decoding any pixel. Formats stb cannot parse (EXR, KTX2, truncated exotic headers) fall
// back to Unknown.
AlphaProbe ProbeImageAlphaViaStb(const std::filesystem::path& filePath)
{
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
        return AlphaProbe::Unknown;

    uint8_t header[1024] = {};
    file.read(reinterpret_cast<char*>(header), sizeof(header));
    if (file.gcount() <= 0)
        return AlphaProbe::Unknown;

    int width = 0, height = 0, channels = 0;
    std::vector<uint8_t> fileData;
    if (!stbi_info_from_memory(header, int(file.gcount()), &width, &height, &channels))
    {
        // The header-only parse can fail on truncated data when large ancillary chunks
        // (e.g. iTXt XMP metadata) precede the first IDAT: retry with the whole file.
        file.clear();
        file.seekg(0, std::ios::end);
        fileData.resize(size_t(file.tellg()));
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(fileData.data()), std::streamsize(fileData.size())))
            return AlphaProbe::Unknown;
        if (!stbi_info_from_memory(fileData.data(), int(fileData.size()), &width, &height, &channels))
            return AlphaProbe::Unknown;
    }

    if (channels == 1 || channels == 3)
        return AlphaProbe::None; // no alpha channel in the source image

    if (channels != 2 && channels != 4)
        return AlphaProbe::Unknown;

    // The image may carry alpha: full decode, then sample a grid covering the whole mip 0
    if (fileData.empty())
    {
        file.clear();
        file.seekg(0, std::ios::end);
        fileData.resize(size_t(file.tellg()));
        file.seekg(0, std::ios::beg);
        if (!file.read(reinterpret_cast<char*>(fileData.data()), std::streamsize(fileData.size())))
            return AlphaProbe::Unknown;
    }

    int comp = 0;
    uint8_t* bitmap = stbi_load_from_memory(fileData.data(), int(fileData.size()), &width, &height, &comp, 4);
    if (!bitmap)
        return AlphaProbe::Unknown;

    const uint32_t w = uint32_t(width), h = uint32_t(height);
    const uint32_t step = std::max(1u, uint32_t(std::sqrt(double(uint64_t(w) * h) / 1024.0)));

    uint8_t minAlpha = 255, maxAlpha = 0;
    for (uint32_t y = 0; y < h; y += step)
    {
        for (uint32_t x = 0; x < w; x += step)
        {
            const uint8_t a = bitmap[(uint64_t(y) * w + x) * 4 + 3];
            minAlpha = std::min(minAlpha, a);
            maxAlpha = std::max(maxAlpha, a);
        }
    }
    stbi_image_free(bitmap);

    return ClassifyAlphaValues(minAlpha, maxAlpha);
}

AlphaProbe ProbeTextureAlpha(const std::filesystem::path& filePath)
{
    std::ifstream file(filePath, std::ios::binary);
    if (!file)
        return AlphaProbe::Unknown;

    uint8_t header[148] = {};
    file.read(reinterpret_cast<char*>(header), sizeof(header));
    if (file.gcount() < 128 || ReadU32LE(header) != 0x20534444u)
        return ProbeImageAlphaViaStb(filePath);

    const uint32_t width = ReadU32LE(header + 16);
    const uint32_t height = ReadU32LE(header + 12);
    const char* fourCC = reinterpret_cast<const char*>(header + 84);

    size_t dataOffset = 128;
    enum class AlphaLayout { None, Bc2, Bc3, Raw4Bytes, Unsupported };
    AlphaLayout layout = AlphaLayout::Unsupported;

    if (std::memcmp(fourCC, "DX10", 4) == 0)
    {
        dataOffset = 148;
        switch (ReadU32LE(header + 128))
        {
        case 70: case 71:                     layout = AlphaLayout::None; break;      // BC1
        case 74: case 75:                     layout = AlphaLayout::Bc2; break;       // BC2
        case 77: case 78:                     layout = AlphaLayout::Bc3; break;       // BC3
        case 28: case 29:                     layout = AlphaLayout::Raw4Bytes; break; // R8G8B8A8
        case 87: case 91:                     layout = AlphaLayout::Raw4Bytes; break; // B8G8R8A8
        case 80: case 81: case 83: case 84:   layout = AlphaLayout::None; break;      // BC4, BC5
        case 95: case 96:                     layout = AlphaLayout::None; break;      // BC6H
        default:                              layout = AlphaLayout::Unsupported;      // BC7 & friends
        }
    }
    else if (std::memcmp(fourCC, "DXT1", 4) == 0)
    {
        layout = AlphaLayout::None;
    }
    else if (std::memcmp(fourCC, "DXT2", 4) == 0 || std::memcmp(fourCC, "DXT3", 4) == 0)
    {
        layout = AlphaLayout::Bc2;
    }
    else if (std::memcmp(fourCC, "DXT4", 4) == 0 || std::memcmp(fourCC, "DXT5", 4) == 0)
    {
        layout = AlphaLayout::Bc3;
    }

    if (layout == AlphaLayout::Unsupported || width == 0 || height == 0)
        return AlphaProbe::Unknown;
    if (layout == AlphaLayout::None)
        return AlphaProbe::None;

    // Sample a grid covering the whole mip 0, aiming for ~1k samples
    const bool raw = layout == AlphaLayout::Raw4Bytes;
    const uint32_t cols = raw ? width : (width + 3) / 4;
    const uint32_t rows = raw ? height : (height + 3) / 4;
    const size_t elemSize = raw ? 4 : 16;
    const uint32_t step = std::max(1u, uint32_t(std::sqrt(double(uint64_t(cols) * rows) / 1024.0)));

    uint8_t minAlpha = 255, maxAlpha = 0;
    std::vector<uint8_t> elem(elemSize);
    for (uint32_t y = 0; y < rows; y += step)
    {
        for (uint32_t x = 0; x < cols; x += step)
        {
            file.seekg(std::streamoff(dataOffset + (uint64_t(y) * cols + x) * elemSize), std::ios::beg);
            if (!file.read(reinterpret_cast<char*>(elem.data()), std::streamsize(elemSize)))
                return AlphaProbe::Unknown;

            if (raw)
            {
                minAlpha = std::min(minAlpha, elem[3]);
                maxAlpha = std::max(maxAlpha, elem[3]);
            }
            else
            {
                uint8_t alphas[16];
                if (layout == AlphaLayout::Bc3)
                {
                    DecodeBC3AlphaBlock(elem.data(), alphas);
                }
                else // Bc2: 4-bit alphas in the first 8 bytes
                {
                    for (int i = 0; i < 16; ++i)
                        alphas[i] = uint8_t(((elem[i / 2] >> (4 * (i % 2))) & 0xF) * 17);
                }
                for (const uint8_t a : alphas)
                {
                    minAlpha = std::min(minAlpha, a);
                    maxAlpha = std::max(maxAlpha, a);
                }
            }
        }
    }

    return ClassifyAlphaValues(minAlpha, maxAlpha);
}

std::shared_ptr<LoadedTexture> LoadTexture(const ufbx_texture* texture, bool sRGB, bool normalMap,
    FbxTextureCache& cache, std::vector<alm::SignalListener>& out_handlesToWait)
{
    if (!texture)
        return {};

    const auto& texPath = ResolveTextureFile(texture, cache);

    alm::gfx::TextureLoadFlags textureFlags = TextureLoadFlags::GenerateMips;
    if (sRGB)
        textureFlags |= alm::gfx::TextureLoadFlags::ForceSRGB;
	if (normalMap)
		textureFlags |= alm::gfx::TextureLoadFlags::IsNormalMap;

    std::string name = texture->name.length > 0 ? texture->name.data : "<unnamed>";

    // Embedded textures and unresolvable references have no path: key them by name so they
    // do not all share the same dedupe entry (BuildIDFromPath of an empty path).
    const std::string texId = texPath.empty()
        ? "embedded:" + name
        : TextureCache::BuildIDFromPath(texPath.generic_string(), textureFlags);

    auto it = cache.textures.find(texId);
    if (it != cache.textures.end())
        return it->second;

    // Layered textures are not supported, fall back to the topmost file layer.
    const ufbx_texture* fileTexture = texture;
    if (texture->type == UFBX_TEXTURE_LAYERED)
    {
        if (texture->file_textures.count == 0)
        {
            LOG_WARNING("Layered texture '{}' has no file layers, ignoring.", name);
            return {};
        }
        fileTexture = texture->file_textures.data[texture->file_textures.count - 1];
        LOG_WARNING("Layered texture '{}' has {} layers, using the top layer only.", name, texture->file_textures.count);
    }
    else if (texture->type != UFBX_TEXTURE_FILE)
    {
        LOG_WARNING("Texture '{}' has unsupported type ({}), ignoring.", name, int(texture->type));
        return {};
    }

    std::shared_ptr<LoadedTexture> loadedTexture;
    if (fileTexture->content.size > 0)
    {
        // Embedded content: copy the blob, the ufbx scene is freed before the async decode/upload completes.
        alm::Blob blob{ (uint8_t*)malloc(fileTexture->content.size), fileTexture->content.size };
        memcpy(blob.data(), fileTexture->content.data, blob.size());

        std::string ext{ alm::GetExtensionFromPath(fileTexture->filename.length > 0 ? fileTexture->filename.data : name) };
        auto format = TextureCache::GetFileFormatFromExtension(ext);
        auto loadResult = cache.textureCache->Load(alm::WeakBlob{ blob }, format, textureFlags, texId);
        if (loadResult)
        {
            loadedTexture = loadResult->first;
            out_handlesToWait.push_back(loadResult->second);

            cache.textures[texId] = loadedTexture;
        }
        else
        {
            LOG_ERROR("Failed to load embedded texture '{}' from FBX file '{}'", name, cache.path.string());
        }
    }
    else if (fileTexture->relative_filename.length > 0 || fileTexture->filename.length > 0)
    {
        // Texture referenced by a path relative to the FBX file
        const char* referencedPath = fileTexture->relative_filename.length > 0
            ? fileTexture->relative_filename.data
            : fileTexture->filename.data;

        std::filesystem::path filePath = ResolveTexturePath(referencedPath, cache);
        const bool resolvedBySearch = filePath != std::filesystem::path(cache.path.parent_path() / referencedPath);

        auto loadResult = cache.textureCache->Load(filePath.generic_string(), textureFlags);
        if (loadResult)
        {
            if (resolvedBySearch)
            {
                LOG_INFO("Texture '{}' resolved by searching the FBX folder: '{}'", name, filePath.generic_string());
            }
            loadedTexture = loadResult->first;
            out_handlesToWait.push_back(loadResult->second);

            cache.textures[texId] = loadedTexture;
        }
        else
        {
            LOG_WARNING("Failed to load texture '{}' from file '{}', FBX file '{}': {}",
                name, filePath.generic_string(), cache.path.string(), loadResult.error());
        }
    }

    return loadedTexture;
}

// Loads a single image file synchronously (no cache involvement); the caller decides
// how to react to failures.
std::expected<alm::gfx::TextureData, std::string> LoadSyncImage(
    const std::filesystem::path& path, bool forceSRGB)
{
    alm::fs::File file{ path.generic_string() };
    if (!file.IsOpen())
        return std::unexpected(std::format("Failed to open file '{}'", path.generic_string()));

    return alm::gfx::LoadImageTexture(alm::WeakBlob{ std::move(*file.Read()) }, forceSRGB);
}

// Uploads a baked TextureData and registers it in the per-import dedupe map. The cache
// generates the mip chain from the single mip of the baked data. Returns null on failure.
std::shared_ptr<LoadedTexture> CommitBakedTexture(alm::gfx::TextureData&& texData,
    const std::string& texId, FbxTextureCache& cache, std::vector<alm::SignalListener>& out_handlesToWait)
{
    auto loadResult = cache.textureCache->Load(std::move(texData), texId, TextureLoadFlags::GenerateMips);
    if (!loadResult)
        return {};

    out_handlesToWait.push_back(loadResult->second);
    cache.textures[texId] = loadResult->first;
    return loadResult->first;
}

std::shared_ptr<LoadedTexture> LoadBaseColorWithOpacityMask(const ufbx_texture* baseTex, const ufbx_texture* maskTex,
    FbxTextureCache& cache, std::vector<alm::SignalListener>& out_handlesToWait)
{
    ZoneScoped;

    if (!maskTex)
    {
		return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
    }

	const auto& colorPath = ResolveTextureFile(baseTex, cache);
	const auto& maskPath = ResolveTextureFile(maskTex, cache);
	if (colorPath.empty() || maskPath.empty())
	{
		LOG_WARNING("Base color texture or opacity mask texture is missing or embedded, ignoring the mask.");
		return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
	}

    const std::string texId = TextureCache::BuildIDFromPaths({ colorPath.generic_string(), maskPath.generic_string() },
        alm::gfx::TextureLoadFlags::GenerateMips | alm::gfx::TextureLoadFlags::ForceSRGB);

    auto it = cache.textures.find(texId);
    if (it != cache.textures.end())
        return it->second;
    if (auto cachedHandle = cache.textureCache->Get(texId))
    {
        cache.textures[texId] = cachedHandle;
        return cachedHandle;
    }

    auto colorResult = LoadSyncImage(colorPath, true);
    if (!colorResult)
    {
        LOG_WARNING("Failed to load base color '{}': {}", colorPath.generic_string(), colorResult.error());
        return {};
    }
    auto maskResult = LoadSyncImage(maskPath, false);
    if (!maskResult)
    {
        LOG_WARNING("Failed to load opacity mask '{}': {}, ignoring the mask", maskPath.generic_string(), maskResult.error());
        return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
    }
    alm::gfx::TextureData colorTextData = std::move(*colorResult);
    alm::gfx::TextureData maskTextData = std::move(*maskResult);

    // Guards
	if (colorTextData.Width != maskTextData.Width || colorTextData.Height != maskTextData.Height)
	{
		LOG_WARNING("Base color texture '{}' and opacity mask '{}' have different dimensions, ignoring the mask.",
			colorPath.generic_string(), maskPath.generic_string());
		return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
	}

    // Channel layout guards: the bake walks raw 8-bit RGBA mip 0 data.
    if (colorTextData.format != rhi::Format::SRGBA8_UNORM && colorTextData.format != rhi::Format::RGBA8_UNORM)
    {
        LOG_WARNING("Base color texture '{}' is not an 8-bit RGBA image, ignoring the mask.", colorPath.generic_string());
        return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
    }

    const bool maskIsR8 = maskTextData.format == rhi::Format::R8_UNORM;
    const bool maskIsRGBA = maskTextData.format == rhi::Format::RGBA8_UNORM
        || maskTextData.format == rhi::Format::SRGBA8_UNORM;
    if (!maskIsR8 && !maskIsRGBA)
    {
        LOG_WARNING("Opacity mask '{}' is not an 8-bit image, ignoring the mask.", maskPath.generic_string());
        return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
    }

    // Mask channel selection:
    //  - 3-channel sources were expanded by stb (alpha uniform 255): the mask lives in RGB.
    //  - 4-channel sources carry the mask in alpha, unless the alpha is uniformly opaque
    //    (a 32-bit image with the mask in RGB): detect it with an early-out scan.
    //  - 1-channel sources use red.
    enum class MaskChannel { Red, Alpha };
    MaskChannel maskChannel = MaskChannel::Red;
    if (maskIsRGBA)
    {
        switch (maskTextData.OriginalChannelCount)
        {
        case 3:
            break;
        case 4:
        {
            const uint8_t* maskPx = static_cast<const uint8_t*>(maskTextData.Data.data());
            const size_t pixelCount = size_t(maskTextData.Width) * maskTextData.Height;
            for (size_t i = 0; i < pixelCount; ++i)
            {
                if (maskPx[i * 4 + 3] != 255)
                {
                    maskChannel = MaskChannel::Alpha;
                    break;
                }
            }
            break;
        }
        default:
            LOG_WARNING("Opacity mask '{}' has an unsupported channel layout ({}), ignoring the mask.",
                maskPath.generic_string(), int(maskTextData.OriginalChannelCount));
            return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
        }
    }

    // Bake the mask into the base color alpha, in place (LoadImageTexture data has a single mip).
    {
        uint8_t* colorPx = static_cast<uint8_t*>(colorTextData.Data.data());
        const uint8_t* maskPx = static_cast<const uint8_t*>(maskTextData.Data.data());
        const size_t pixelCount = size_t(colorTextData.Width) * colorTextData.Height;
        // A 3-channel base color source has a uniform opaque alpha: out alpha is the mask itself.
        const bool colorUniformAlpha = colorTextData.OriginalChannelCount == 3;
        const auto maskValueAt = [&](size_t i) -> uint8_t
        {
            if (maskIsR8)
                return maskPx[i];
            const uint8_t* maskPixel = maskPx + i * 4;
            return (maskChannel == MaskChannel::Alpha) ? maskPixel[3]
                : uint8_t(std::max({ maskPixel[0], maskPixel[1], maskPixel[2] }));
        };

        for (size_t i = 0; i < pixelCount; ++i)
        {
            const uint8_t maskValue = maskValueAt(i);
            uint8_t& a = colorPx[i * 4 + 3];
            a = colorUniformAlpha ? maskValue : uint8_t((a * maskValue + 127) / 255);
        }
    }
    LOG_INFO("Baked opacity mask '{}' into the base color alpha of '{}'",
        maskPath.generic_string(), colorPath.generic_string());

    // Upload the baked texture; the cache generates the mip chain from the single mip.
    if (auto baked = CommitBakedTexture(std::move(colorTextData), texId, cache, out_handlesToWait))
        return baked;

    LOG_WARNING("Failed to commit baked base color '{}' with opacity mask '{}'",
        colorPath.generic_string(), maskPath.generic_string());
    return LoadTexture(baseTex, true, false, cache, out_handlesToWait);
}

// FBX ships roughness and metalness as separate textures while the engine's MetalRough
// texture follows the glTF convention (g=roughness, b=metalness): pack both into a single
// linear RGBA8 texture. Channels without a usable map stay neutral (255) so the scalar
// factors keep driving them at render time.
struct PackedMetalRoughResult
{
    std::shared_ptr<LoadedTexture> texture;
    bool roughnessFromMap = false;
    bool metalnessFromMap = false;
};

PackedMetalRoughResult LoadMetalRoughTexture(const ufbx_texture* roughTex, const ufbx_texture* metalTex,
    bool invertRoughness, FbxTextureCache& cache, std::vector<alm::SignalListener>& out_handlesToWait)
{
    ZoneScoped;

    PackedMetalRoughResult result;

    if (!roughTex && !metalTex)
        return result;

    const std::filesystem::path roughPath = roughTex ? ResolveTextureFile(roughTex, cache) : std::filesystem::path{};
    const std::filesystem::path metalPath = metalTex ? ResolveTextureFile(metalTex, cache) : std::filesystem::path{};
    bool hasRough = !roughPath.empty();
    bool hasMetal = !metalPath.empty();
    if (!hasRough && !hasMetal)
        return result; // both embedded or unresolvable: keep the scalar factors as-is

    std::vector<std::string> idPaths;
    if (hasRough)
        idPaths.push_back(roughPath.generic_string());
    if (hasMetal)
        idPaths.push_back(metalPath.generic_string());
    std::string texId = TextureCache::BuildIDFromPaths(idPaths, TextureLoadFlags::GenerateMips);
    if (invertRoughness)
        texId.append(";invR");

    auto it = cache.textures.find(texId);
    if (it != cache.textures.end())
    {
        result.texture = it->second;
        return result;
    }
    if (auto cachedHandle = cache.textureCache->Get(texId))
    {
        cache.textures[texId] = cachedHandle;
        result.texture = cachedHandle;
        return result;
    }

    // Load the connected maps (8-bit only); an unusable map degrades to a constant channel.
    const auto is8BitRedReadable = [](const alm::gfx::TextureData& tex)
    {
        return tex.format == rhi::Format::RGBA8_UNORM || tex.format == rhi::Format::SRGBA8_UNORM
            || tex.format == rhi::Format::R8_UNORM;
    };

    alm::gfx::TextureData roughData, metalData;
    if (hasRough)
    {
        auto loadResult = LoadSyncImage(roughPath, false);
        if (!loadResult || !is8BitRedReadable(*loadResult))
        {
            LOG_WARNING("Roughness map '{}' is not a usable 8-bit image, keeping the scalar value.",
                roughPath.generic_string());
            hasRough = false;
        }
        else
            roughData = std::move(*loadResult);
    }
    if (hasMetal)
    {
        auto loadResult = LoadSyncImage(metalPath, false);
        if (!loadResult || !is8BitRedReadable(*loadResult))
        {
            LOG_WARNING("Metalness map '{}' is not a usable 8-bit image, keeping the scalar value.",
                metalPath.generic_string());
            hasMetal = false;
        }
        else
            metalData = std::move(*loadResult);
    }
    if (!hasRough && !hasMetal)
        return result;

    if (hasRough && hasMetal
        && (roughData.Width != metalData.Width || roughData.Height != metalData.Height))
    {
        LOG_WARNING("Roughness map '{}' and metalness map '{}' have different dimensions, keeping the scalar values.",
            roughPath.generic_string(), metalPath.generic_string());
        return result;
    }

    // Pack into a linear RGBA8 texture: r=neutral, g=roughness, b=metalness, a=neutral.
    const uint32_t width = hasRough ? roughData.Width : metalData.Width;
    const uint32_t height = hasRough ? roughData.Height : metalData.Height;
    const size_t pixelCount = size_t(width) * height;

    const auto sampleRed = [](const alm::gfx::TextureData& tex, size_t i) -> uint8_t
    {
        const uint8_t* px = static_cast<const uint8_t*>(tex.Data.data());
        return tex.format == rhi::Format::R8_UNORM ? px[i] : px[i * 4];
    };

    uint8_t* out = static_cast<uint8_t*>(malloc(pixelCount * 4));
    if (!out)
        return result;

    for (size_t i = 0; i < pixelCount; ++i)
    {
        uint8_t* px = out + i * 4;
        px[0] = 255;
        px[3] = 255;
        if (hasRough)
        {
            const uint8_t v = sampleRed(roughData, i);
            px[1] = invertRoughness ? uint8_t(255 - v) : v;
        }
        else
            px[1] = 255;
        px[2] = hasMetal ? sampleRed(metalData, i) : 255;
    }

    alm::gfx::TextureData packedData;
    packedData.format = rhi::Format::RGBA8_UNORM;
    packedData.Width = width;
    packedData.Height = height;
    packedData.MipLevels = 1;
    packedData.Dimension = rhi::TextureDimension::Texture2D;
    packedData.OriginalChannelCount = 4;
    packedData.DataLayout.resize(1);
    packedData.DataLayout[0].resize(1);
    packedData.DataLayout[0][0].DataOffset = 0;
    packedData.DataLayout[0][0].RowPitch = size_t(width) * 4;
    packedData.DataLayout[0][0].DataSize = pixelCount * 4;
    packedData.Data = alm::Blob{ out, pixelCount * 4, out, [](void* ptr) { free(ptr); } };

    LOG_INFO("Packed metal-rough texture ({}x{}) from roughness '{}' and metalness '{}'",
        width, height,
        hasRough ? roughPath.generic_string() : "<scalar>",
        hasMetal ? metalPath.generic_string() : "<scalar>");

    if (auto baked = CommitBakedTexture(std::move(packedData), texId, cache, out_handlesToWait))
    {
        result.texture = baked;
        result.roughnessFromMap = hasRough;
        result.metalnessFromMap = hasMetal;
    }
    else
    {
        LOG_WARNING("Failed to commit packed metal-rough texture from '{}' / '{}'",
            roughPath.generic_string(), metalPath.generic_string());
    }

    return result;
}

std::unordered_map<const ufbx_material*, MaterialRef> GetMaterialsMap(const ufbx_scene* scene, FbxTextureCache& cache,
    MaterialManager* materialManager, const std::string& filename, const alm::gfx::ImportFBXParams& importParams,
    std::vector<alm::SignalListener>& out_handlesToWait)
{
    ZoneScoped;

    std::unordered_map<const ufbx_material*, MaterialRef> matMap;

    for (const ufbx_material* srcMat : scene->materials)
    {
        std::unique_ptr<Material> mat = std::make_unique<Material>(
            srcMat->name.length > 0 ? srcMat->name.data : "<unnamed>", filename);

        // FBX builtin shading models (Lambert/Phong) encode transparency as alpha,
        // PBR shading models have a proper opacity and transmission.
        const bool fbxShader = srcMat->shader_type == UFBX_SHADER_FBX_LAMBERT
            || srcMat->shader_type == UFBX_SHADER_FBX_PHONG;

        const ufbx_material_map& baseColor = srcMat->pbr.base_color;

        // Load Base Color + Opacity Texture
        const ufbx_texture* opacityTex = ufbx_find_prop_texture(srcMat, "3dsMax|Parameters|transparency_map");
        if (!opacityTex)
            opacityTex = ufbx_find_prop_texture(srcMat, "3dsMax|Parameters|cutout_map");
        if (!opacityTex)
            opacityTex = srcMat->pbr.opacity.texture;   // attr OSL/Arnold
        if (opacityTex)
            mat->BaseColorTexture = LoadBaseColorWithOpacityMask(baseColor.texture, opacityTex, cache, out_handlesToWait);
        else
            mat->BaseColorTexture = LoadTexture(baseColor.texture, true, false, cache, out_handlesToWait);

        // FBX multiplies the color by its factor, ufbx does not fold the factor into the color
        // (it only normalizes missing factors based on the color value).
        // For PBR shading models written by 3ds Max (OSL/Arnold) the base color scalar is the
        // material template constant and a connected base color map replaces it (Max/Arnold
        // semantics); honoring the scalar would half-tint the material (0.5 template grays).
        const float baseFactor = (float)srcMat->pbr.base_factor.value_real;
        if (!fbxShader && baseColor.texture)
        {
            mat->BaseColor = float3{ 1.f, 1.f, 1.f } * baseFactor;
        }
        else
        {
            mat->BaseColor = float3{ (float)baseColor.value_vec4.x, (float)baseColor.value_vec4.y, (float)baseColor.value_vec4.z } * baseFactor;
        }

        mat->Opacity = 1.f;
        if (fbxShader)
        {
            // FBX transparency model: TransparentColor is the light transmission filter (black
            // = opaque, Maya writes factor 1.0 even for opaque materials), the factor is the
            // filter strength. Old 3ds Max files encode the amount directly in the factor
            // (white color + amount). ufbx normalizes the values when missing (color (0,0,0),
            // factor 1 if color is non-zero and missing, else 0).
            const ufbx_material_map& transmissionColor = srcMat->fbx.transparency_color;
            const ufbx_material_map& transmissionFactor = srcMat->fbx.transparency_factor;
            const float transmission = std::max({ (float)transmissionColor.value_vec3.x,
                (float)transmissionColor.value_vec3.y, (float)transmissionColor.value_vec3.z })
                * (float)transmissionFactor.value_real;
            mat->Opacity = 1.f - glm::clamp(transmission, 0.f, 1.f);
        }
        else if (srcMat->pbr.opacity.has_value)
        {
            // Arnold/OSL "opacity": 1 = opaque
            mat->Opacity = (float)srcMat->pbr.opacity.value_real;
        }

        // PBR shading models written by 3ds Max encode the transparency amount in two places
        // that disagree: the OSL "transmission" attribute (bound from 3dsMax|Parameters|
        // transparency via the shader binding table, e.g. 0.65 in the Sponza dirt decal —
        // what Intel's own glTF conversion honors) and the legacy TransparencyFactor (0.39
        // there). The OSL value is the authoritative one. The strict band keeps out
        // ufbx-synthesized factors and Maya's blanket factor 1.0 (opaque), which would
        // otherwise flip every material of a Maya-authored file to fully transparent.
        // A mirrored transparency is plain alpha blending (Intel's glTF maps it to
        // alphaMode BLEND), not transmission.
        float maxTransparencyAmount = 0.f;
        {
            const float oslTransparency = (float)srcMat->pbr.transmission_factor.value_real;
            const float fbxTransparency = (float)srcMat->fbx.transparency_factor.value_real;
            if (!fbxShader && oslTransparency > 1e-4f && oslTransparency < 1.0f - 1e-4f)
                maxTransparencyAmount = oslTransparency;
            else if (!fbxShader && fbxTransparency > 1e-4f && fbxTransparency < 1.0f - 1e-4f)
                maxTransparencyAmount = fbxTransparency;
        }
        const bool maxTransparency = maxTransparencyAmount > 0.f;
        if (maxTransparency)
            mat->Opacity = std::min(mat->Opacity, 1.0f - maxTransparencyAmount);

        // Lambert has no specular term, fall back to a fully rough material
        mat->MetallicFactor = srcMat->pbr.metalness.has_value ? (float)srcMat->pbr.metalness.value_real : 0.f;
        mat->RoughnessFactor = srcMat->pbr.roughness.has_value ? (float)srcMat->pbr.roughness.value_real : 1.f;

        // FBX ships roughness and metalness as separate textures: pack them into the
        // engine's MetalRough texture (g=roughness, b=metalness). A usable map replaces
        // the scalar factor (Max/Arnold semantics); missing channels stay neutral (255)
        // so the scalar keeps driving them.
        const ufbx_texture* roughnessTex = ufbx_find_prop_texture(srcMat, "3dsMax|Parameters|roughness_map");
        if (!roughnessTex)
            roughnessTex = srcMat->pbr.roughness.texture;
        const ufbx_texture* metalnessTex = ufbx_find_prop_texture(srcMat, "3dsMax|Parameters|metalness_map");
        if (!metalnessTex)
            metalnessTex = srcMat->pbr.metalness.texture;
        if (roughnessTex || metalnessTex)
        {
            // Max physical material exposes an inversion toggle for its roughness map
            const bool invertRoughness = ufbx_find_int(&srcMat->props, "3dsMax|Parameters|roughness_inv", 0) != 0;
            auto packed = LoadMetalRoughTexture(roughnessTex, metalnessTex, invertRoughness, cache, out_handlesToWait);
            if (packed.texture)
            {
                mat->MetalRoughTexture = packed.texture;
                if (packed.roughnessFromMap)
                    mat->RoughnessFactor = 1.f;
                if (packed.metalnessFromMap)
                    mat->MetallicFactor = 1.f;
            }
        }

        const ufbx_material_map& emission = srcMat->pbr.emission_color;
        mat->EmissiveTexture = LoadTexture(emission.texture, true, false, cache, out_handlesToWait);
        // Same as base color: FBX multiplies EmissiveColor by EmissiveFactor, ufbx does not fold it
        const float emissionFactor = (float)srcMat->pbr.emission_factor.value_real;
        mat->EmissiveColor = float3{ 
            (float)emission.value_vec3.x,
            (float)emission.value_vec3.y,
            (float)emission.value_vec3.z } * emissionFactor;
        // Assign the physical default only when the material actually emits
        if (mat->EmissiveColor.x + mat->EmissiveColor.y + mat->EmissiveColor.z > 0.f || mat->EmissiveTexture)
            mat->EmissiveIntensity = importParams.DefaultEmissiveIntensityNits;

        // Normal map, falling back to the bump map (treated as a normal map approximation)
        const ufbx_material_map* normalMap = &srcMat->pbr.normal_map;
        if (!normalMap->texture && srcMat->fbx.bump.texture)
        {
            normalMap = &srcMat->fbx.bump;
            LOG_WARNING("Material '{}' uses a bump map as normal map approximation.", mat->Name);
        }
        if (normalMap->texture)
            mat->NormalTexture = LoadTexture(normalMap->texture, false, true, cache, out_handlesToWait);

        // Transmission is only meaningful for PBR shading models, FBX builtin transparency
        // is handled as plain opacity above.
        // 3ds Max mirrors its transparency amount into both TransparencyFactor and the OSL
        // "transmission" attribute of standard_surface; that mirrored pair is plain alpha
        // transparency (Intel's own glTF conversion maps it to alphaMode BLEND), not
        // transmission. Only trust pbr transmission when the Max path did not claim it.
        bool useTransmission = false;
        if (!fbxShader && !maxTransparency)
        {
            // standard_surface (OSL/Arnold) allows transmission with a value of 0 by default.
            const float transmissionFactor = (float)srcMat->pbr.transmission_factor.value_real;
            if (transmissionFactor > 1e-4f)
            {
                mat->TransmissionTexture = LoadTexture(srcMat->pbr.transmission_color.texture, false, false, cache, out_handlesToWait);
                mat->TransmissionFactor = transmissionFactor;
                useTransmission = true;
            }
        }

        // FBX carries no culling state for its materials (ufbx never populates the double-sided
        // feature for FBX shading models), and double-sided rendering is the default convention
        // of the FBX/Maya/Max ecosystem
        mat->CullMode = rhi::CullMode::None;

        // UV transforms are not supported, warn about any texture using them
        const ufbx_texture* usedTextures[] = {
            baseColor.texture, emission.texture, normalMap->texture, srcMat->pbr.transmission_color.texture };
        for (const ufbx_texture* tex : usedTextures)
        {
            if (tex && tex->has_uv_transform)
            {
                LOG_WARNING("Material '{}' uses a UV transform on texture '{}', which is not supported.", mat->Name, tex->name.data);
            }
        }

        // Translucency/cutout info may live in the base color's alpha channel instead of the
        // material (common in CryEngine-sourced assets: binary foliage cutout masks, glass
        // translucency), while the FBX material itself carries no usable transparency for them.
        AlphaProbe alphaProbe = AlphaProbe::None;
        if (mat->BaseColorTexture)
            alphaProbe = ProbeTextureAlpha(ResolveTextureFile(baseColor.texture, cache));

        if (useTransmission)
        {
            mat->Domain = mat->Opacity < 1.f ? MaterialDomain::TransmissiveAlphaBlended : MaterialDomain::TransmissiveOpaque;
        }
        else
        {
            switch (alphaProbe)
            {
            case AlphaProbe::Mask:
                mat->AlphaCutoff = 0.5f;
                mat->Domain = MaterialDomain::AlphaTested;
                break;
            case AlphaProbe::Semi:
                mat->Domain = MaterialDomain::AlphaBlended;
                break;
            default:
                mat->Domain = mat->Opacity < 1.f ? MaterialDomain::AlphaBlended : MaterialDomain::Opaque;
                break;
            }
        }

        // Dedupe, FBX files commonly reference the same material many times
        MaterialRef matRef;
        for (const auto& it : matMap)
        {
            if (*it.second.GetMaterial() == *mat)
            {
                matRef = it.second;
            }
        }
        if (!matRef.IsValid())
        {
            matRef = materialManager->CreateNewMaterial(std::move(mat));
        }

        matMap[srcMat] = matRef;
    }

    return matMap;
}

// Bitwise vertex identity for deduplication, components missing from the FBX mesh
// contribute no words (and may be generated later on the indexed mesh).
struct FbxVertexKey
{
    std::array<uint32_t, 12> words = {}; // pos(3) + normal(3) + tangent(4) + uv(2)
    uint32_t wordCount = 0;

    bool operator==(const FbxVertexKey& other) const
    {
        return wordCount == other.wordCount
            && memcmp(words.data(), other.words.data(), wordCount * sizeof(uint32_t)) == 0;
    }
};

struct FbxVertexKeyHash
{
    size_t operator()(const FbxVertexKey& key) const
    {
        size_t hash = 14695981039346656037ull;
        for (uint32_t i = 0; i < key.wordCount; i++)
        {
            hash ^= key.words[i];
            hash *= 1099511628211ull;
        }
        return hash;
    }
};

uint32_t BitPattern(float v)
{
    uint32_t out;
    memcpy(&out, &v, sizeof(out));
    return out;
}

alm::Blob PackIndices(const std::vector<uint32_t>& cpuIndices, bool idx32bits)
{
    const size_t byteSize = cpuIndices.size() * (idx32bits ? sizeof(uint32_t) : sizeof(uint16_t));
    alm::Blob indexData{ (uint8_t*)malloc(byteSize), byteSize };
    if (idx32bits)
    {
        memcpy(indexData.data(), cpuIndices.data(), byteSize);
    }
    else
    {
        uint16_t* dst = (uint16_t*)indexData.data();
        for (uint32_t idx : cpuIndices)
            *dst++ = (uint16_t)idx;
    }
    return indexData;
}

// One mesh per distinct material of a mesh part (FBX nodes may instance a mesh with different materials)
struct FbxMeshVariant
{
    const ufbx_material* material = nullptr; // null means no material specified
    std::shared_ptr<alm::gfx::Mesh> mesh;
};

// Material used by a mesh part, optionally overridden per instancing node.
// `face_material` indexes into either list (ufbx guarantees both are parallel).
const ufbx_material* ResolvePartMaterial(const ufbx_node* instance, const ufbx_mesh* mesh, const ufbx_mesh_part& part)
{
    const ufbx_material_list& list = (instance && instance->materials.count > 0) ? instance->materials : mesh->materials;
    if (list.count == 0 || part.num_faces == 0)
        return nullptr;
    const uint32_t materialIndex = mesh->face_material.data[part.face_indices.data[0]];
    if (materialIndex >= list.count)
        return nullptr;
    return list.data[materialIndex];
}

std::unordered_map<const ufbx_mesh*, std::vector<std::vector<FbxMeshVariant>>> LoadMeshes(const ufbx_scene* scene,
    std::unordered_map<const ufbx_material*, MaterialRef>& matMap, const std::string& filename,
    DataUploader* dataUploader, MaterialManager* materialManager, rhi::Device* device,
    std::vector<alm::SignalListener>& out_handlesToWait)
{
    ZoneScoped;

    std::unordered_map<const ufbx_mesh*, std::vector<std::vector<FbxMeshVariant>>> meshMap;

    for (const ufbx_mesh* srcMesh : scene->meshes)
    {
        std::string debugName = srcMesh->name.length > 0 ? srcMesh->name.data
            : std::filesystem::path(filename).stem().string();
        debugName.append(".Mesh");

        if (!srcMesh->vertex_position.exists)
        {
            LOG_WARNING("Mesh '{}' has no vertex positions, ignoring.", debugName);
            continue;
        }
        if (srcMesh->skin_deformers.count > 0)
        {
            LOG_WARNING("Mesh '{}' is skinned, importing static geometry only (no skinning support yet).", debugName);
        }

        const bool hasNormals = srcMesh->vertex_normal.exists;
        const bool hasUVs = srcMesh->vertex_uv.exists;
        const bool hasTangents = hasNormals && hasUVs
            && srcMesh->vertex_tangent.exists && srcMesh->vertex_bitangent.exists;

        std::vector<uint32_t> triIndices(srcMesh->max_face_triangles * 3);

        std::vector<std::vector<FbxMeshVariant>> partVariants(srcMesh->material_parts.count);

        for (size_t partIdx = 0; partIdx < srcMesh->material_parts.count; partIdx++)
        {
            const ufbx_mesh_part& part = srcMesh->material_parts.data[partIdx];
            if (part.num_triangles == 0)
                continue;

            // Distinct materials used by this part across all instancing nodes
            std::vector<const ufbx_material*> materials;
            if (srcMesh->instances.count == 0)
            {
                // Not instanced, fall back to the mesh materials
                materials.push_back(ResolvePartMaterial(nullptr, srcMesh, part));
            }
            else
            {
                for (const ufbx_node* instance : srcMesh->instances)
                {
                    const ufbx_material* instanceMaterial = ResolvePartMaterial(instance, srcMesh, part);
                    if (std::find(materials.begin(), materials.end(), instanceMaterial) == materials.end())
                        materials.push_back(instanceMaterial);
                }
            }

            // Expand all triangulated corners of this part, deduplicating into unique engine vertices
            std::vector<float3> vertexPosData;
            std::vector<float3> vertexNormalFloatData;
            std::vector<glm::vec2> vertexTexCoordData;
            std::vector<float4> vertexTangentFloatData; // xyz tangent + w sign, as loaded from the file
            std::vector<uint32_t> cpuIndices;
            std::unordered_map<FbxVertexKey, uint32_t, FbxVertexKeyHash> dedupe;
            alm::aabox3f bounds;
            bounds.reset();

            for (uint32_t faceIdx : part.face_indices)
            {
                const ufbx_face face = srcMesh->faces[faceIdx];
                if (face.num_indices < 3)
                    continue; // empty/point/line face

                const uint32_t numTris = ufbx_triangulate_face(triIndices.data(), triIndices.size(), srcMesh, face);

                for (size_t c = 0; c < numTris * 3; c++)
                {
                    const uint32_t index = triIndices[c];

                    const ufbx_vec3 pos = srcMesh->vertex_position[index];
                    bounds.merge(float3{ (float)pos.x, (float)pos.y, (float)pos.z });

                    FbxVertexKey key;
                    key.words[key.wordCount++] = BitPattern((float)pos.x);
                    key.words[key.wordCount++] = BitPattern((float)pos.y);
                    key.words[key.wordCount++] = BitPattern((float)pos.z);

                    float4 tangent{ 0.f, 0.f, 0.f, 0.f };
                    if (hasNormals)
                    {
                        const ufbx_vec3 normal = srcMesh->vertex_normal[index];
                        key.words[key.wordCount++] = BitPattern((float)normal.x);
                        key.words[key.wordCount++] = BitPattern((float)normal.y);
                        key.words[key.wordCount++] = BitPattern((float)normal.z);
                    }
                    if (hasUVs)
                    {
                        const ufbx_vec2 uv = srcMesh->vertex_uv[index];
                        // FBX UVs have a bottom-left origin, the engine uses the glTF convention (top-left)
                        key.words[key.wordCount++] = BitPattern((float)uv.x);
                        key.words[key.wordCount++] = BitPattern(1.f - (float)uv.y);
                    }
                    if (hasTangents)
                    {
                        const ufbx_vec3 tangentVec = srcMesh->vertex_tangent[index];
                        const ufbx_vec3 bitangentVec = srcMesh->vertex_bitangent[index];

                        const ufbx_vec3 normalVec = srcMesh->vertex_normal[index];
                        const float3 t{ (float)tangentVec.x, (float)tangentVec.y, (float)tangentVec.z };
                        const float3 b{ (float)bitangentVec.x, (float)bitangentVec.y, (float)bitangentVec.z };
                        const float3 n{ (float)normalVec.x, (float)normalVec.y, (float)normalVec.z };
                        // Sign convention matches the computed tangents (ComputeTangents). The V flip
                        // negates the bitangent relative to the file's UVs, so the sign is negated.
                        const float sign = (dot(cross(n, t), b) > 0.f) ? -1.f : 1.f;
                        tangent = float4{ t, -sign };
                        for (int comp = 0; comp < 4; comp++)
                            key.words[key.wordCount++] = BitPattern(tangent[comp]);
                    }

                    auto [it, inserted] = dedupe.emplace(key, (uint32_t)vertexPosData.size());
                    if (inserted)
                    {
                        vertexPosData.push_back(float3{ (float)pos.x, (float)pos.y, (float)pos.z });
                        if (hasNormals)
                        {
                            const ufbx_vec3 normal = srcMesh->vertex_normal[index];
                            vertexNormalFloatData.push_back(float3{ (float)normal.x, (float)normal.y, (float)normal.z });
                        }
                        if (hasUVs)
                        {
                            const ufbx_vec2 uv = srcMesh->vertex_uv[index];
                            vertexTexCoordData.push_back(glm::vec2{ (float)uv.x, 1.f - (float)uv.y });
                        }
                        if (hasTangents)
                            vertexTangentFloatData.push_back(tangent);
                    }
                    cpuIndices.push_back(it->second);
                }
            }

            if (vertexPosData.empty())
                continue;

            // Pack normals to snorm8, or generate smooth ones when the file has none
            std::vector<uint32_t> vertexNormalData;
            if (hasNormals)
            {
                vertexNormalData.resize(vertexNormalFloatData.size());
                for (size_t v_idx = 0; v_idx < vertexNormalFloatData.size(); v_idx++)
                    vertexNormalData[v_idx] = alm::math::VectorToSnorm8(vertexNormalFloatData[v_idx]);
            }
            else
            {
                alm::gfx::GenerateSmoothNormals(cpuIndices, vertexPosData, vertexNormalData);
            }

            // Pack tangents to snorm8, or compute them from normals + UVs when the file has none
            std::vector<uint32_t> vertexTangentData;
            if (hasTangents)
            {
                vertexTangentData.resize(vertexTangentFloatData.size());
                for (size_t v_idx = 0; v_idx < vertexTangentFloatData.size(); v_idx++)
                    vertexTangentData[v_idx] = alm::math::VectorToSnorm8(vertexTangentFloatData[v_idx]);
            }
            else if (hasNormals && hasUVs)
            {
                alm::gfx::ComputeTangents(cpuIndices, vertexPosData, vertexNormalFloatData, vertexTexCoordData, vertexTangentData);
            }

            // 16 bit indices when the deduplicated vertex count allows it
            const bool idx32bits = vertexPosData.size() > std::numeric_limits<uint16_t>::max();

            // Upload buffers once, shared by every material variant of this part
            auto indexBufferResult = alm::gfx::CreateIndexBuffer(PackIndices(cpuIndices, idx32bits), idx32bits, debugName.c_str(), dataUploader, device);
            if (indexBufferResult)
            {
                out_handlesToWait.push_back(indexBufferResult->second);
            }

            alm::gfx::Mesh::VertexFormat vertexFormat;
            alm::Blob vertexData = alm::gfx::BuildInterleavedVertexData(vertexPosData, vertexNormalData, vertexTangentData, vertexTexCoordData, vertexFormat);
            auto vertexBufferResult = alm::gfx::CreateVertexBuffer(std::move(vertexData), (int)vertexFormat.VertexStride, debugName.c_str(), dataUploader, device);
            if (vertexBufferResult)
            {
                out_handlesToWait.push_back(vertexBufferResult->second);
            }

            auto sharedCpuPositions = std::make_shared<std::vector<float3>>(std::move(vertexPosData));
            auto sharedCpuIndices = std::make_shared<std::vector<uint32_t>>(std::move(cpuIndices));

            // Create one mesh per distinct material, sharing all buffers
            for (const ufbx_material* partMaterial : materials)
            {
                std::string meshName = debugName;
                if (srcMesh->material_parts.count > 1)
                {
                    std::stringstream ss;
                    ss << debugName << "[" << part.index << "]";
                    meshName = ss.str();
                }
                if (materials.size() > 1)
                {
                    std::stringstream ss;
                    ss << meshName << "(" << (partMaterial && partMaterial->name.length > 0 ? partMaterial->name.data : "<default>") << ")";
                    meshName = ss.str();
                }

                auto mesh = std::make_shared<alm::gfx::Mesh>(meshName.c_str(), filename.c_str());
                mesh->SetBounds(bounds);
                if (indexBufferResult)
                {
                    mesh->SetIndexBuffer(indexBufferResult->first, alm::rhi::PrimitiveTopology::TriangleList, idx32bits ? sizeof(int32_t) : sizeof(int16_t));
                }
                if (vertexBufferResult)
                {
                    mesh->SetVertexBuffer(vertexBufferResult->first, vertexFormat);
                }
                mesh->SetCpuPositions(sharedCpuPositions);
                mesh->SetCpuIndices(sharedCpuIndices);

                auto matIt = matMap.find(partMaterial);
                if (matIt != matMap.end())
                {
                    mesh->SetMaterial(matIt->second);
                }
                else
                {
                    LOG_WARNING("Geometry {} for mesh {} doesn't have a material.", part.index, debugName.c_str());

                    // glTF 2.0 spec: when a primitive defines no material, a default material
                    // MUST be used: baseColor (1,1,1,1), metallic 1, roughness 1
                    // https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#default-material
                    auto defaultMaterial = std::make_unique<alm::gfx::Material>("<default>", filename);
                    defaultMaterial->MetallicFactor = 1.f;
                    defaultMaterial->RoughnessFactor = 1.f;
                    mesh->SetMaterial(materialManager->GetOrCreateMaterial(std::move(defaultMaterial)));
                }

                partVariants[partIdx].push_back(FbxMeshVariant{ partMaterial, std::move(mesh) });
            }
        }

        meshMap[srcMesh] = std::move(partVariants);
    }

    return meshMap;
}

} // namespace

std::expected<alm::unique<alm::gfx::SceneGraphNode>, std::string>
    ImportFBX(const char* path, alm::gfx::DeviceManager* device, const ImportFBXParams& importParams)
{
    ZoneScoped;

    ufbx_load_opts opts = { };

    // Convert the scene to right-handed Y-up meters, matching the engine's conventions (same as glTF)
    opts.target_axes = ufbx_axes_right_handed_y_up;
    opts.target_unit_meters = 1.0f;
    // Cameras and lights face -Z local, matching Camera and SceneLights
    opts.target_camera_axes = ufbx_axes_right_handed_y_up;
    opts.target_light_axes = ufbx_axes_right_handed_y_up;
    // Compensate unit scales in node transforms and spawn helper nodes for geometry transforms,
    // so the resulting hierarchy maps 1:1 to a SceneGraph
    opts.space_conversion = UFBX_SPACE_CONVERSION_ADJUST_TRANSFORMS;
    opts.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_HELPER_NODES;
    opts.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;

    ufbx_error error;
    ufbx_scene* scene = ufbx_load_file(path, &opts, &error);
    if (!scene)
    {
        return std::unexpected(std::format(
            "Failed to load: '{}'\nError: '{}'", path, error.description.data));
    }

    std::string filename = std::filesystem::path(path).filename().string();

    FbxTextureCache texCache;
    texCache.path = path;
    texCache.textureCache = device->GetTextureCache();

    std::vector<alm::SignalListener> handlesToWait;

    // Materials
    auto matMap = GetMaterialsMap(scene, texCache, device->GetMaterialManager(), filename, importParams, handlesToWait);

    // Meshes
    auto meshMap = LoadMeshes(scene, matMap, filename, device->GetDataUploader(), device->GetMaterialManager(), device->GetDevice(), handlesToWait);

    auto rootNode = alm::make_unique_with_weak<alm::gfx::SceneGraphNode>();
    rootNode->SetName(filename.c_str());

    // Node hierarchy. The implicit FBX root node is skipped, its children are attached to the import root.
    // Parents are always created before their children, children are pushed in reverse so they pop in natural order.
    struct FbxNodeFrame
    {
        const ufbx_node* srcNode;
        alm::weak<alm::gfx::SceneGraphNode> parentNode;
        bool hidden;
    };
    std::vector<FbxNodeFrame> stack;
    for (size_t i = scene->root_node->children.count; i-- > 0; )
    {
        stack.push_back({ scene->root_node->children.data[i], rootNode.get_weak(), false });
    }

    while (!stack.empty())
    {
        const FbxNodeFrame frame = stack.back();
        stack.pop_back();

        const ufbx_node* srcNode = frame.srcNode;
        const bool hidden = frame.hidden || !srcNode->visible;

        auto dstNode = alm::make_unique_with_weak<alm::gfx::SceneGraphNode>();

        // ufbx local_transform already has pivots, offsets, pre/post rotations and the
        // space/unit conversion adjustments baked in
        const ufbx_transform& localTransform = srcNode->local_transform;
        alm::gfx::Transform transform;
        transform.SetScale(float3{ (float)localTransform.scale.x, (float)localTransform.scale.y, (float)localTransform.scale.z });
        transform.SetRotation(glm::quat{ (float)localTransform.rotation.w, (float)localTransform.rotation.x, (float)localTransform.rotation.y, (float)localTransform.rotation.z });
        transform.SetTranslation(float3{ (float)localTransform.translation.x, (float)localTransform.translation.y, (float)localTransform.translation.z });
        dstNode->SetLocalTransform(transform);

        if (srcNode->name.length > 0)
            dstNode->SetName(srcNode->name.data);

        // Mesh attachment, one mesh per material variant lookup by the node's resolved material
        if (srcNode->mesh)
        {
            auto found = meshMap.find(srcNode->mesh);
            if (found != meshMap.end())
            {
                auto& partVariants = found->second;
                auto pickVariant = [&](size_t partIdx) -> std::shared_ptr<alm::gfx::Mesh>
                {
                    const ufbx_mesh* srcMesh = srcNode->mesh;
                    const ufbx_material* wanted = ResolvePartMaterial(srcNode, srcMesh, srcMesh->material_parts.data[partIdx]);
                    for (const FbxMeshVariant& variant : partVariants[partIdx])
                    {
                        if (variant.material == wanted)
                            return variant.mesh;
                    }
                    return partVariants[partIdx].empty() ? nullptr : partVariants[partIdx].front().mesh;
                };

                if (partVariants.size() == 1)
                {
                    if (auto mesh = pickVariant(0))
                    {
                        auto leaf = alm::make_unique_with_weak<alm::gfx::MeshInstance>(mesh);
                        leaf->SetVisible(!hidden);
                        dstNode->SetLeaf(std::move(leaf));
                    }
                }
                else
                {
                    for (size_t partIdx = 0; partIdx < partVariants.size(); partIdx++)
                    {
                        auto mesh = pickVariant(partIdx);
                        if (!mesh)
                            continue;

                        auto meshNode = alm::make_unique_with_weak<alm::gfx::SceneGraphNode>();
                        std::stringstream ss;
                        ss << (srcNode->name.length > 0 ? srcNode->name.data : "<noname>") << "[" << partIdx << "]";
                        meshNode->SetName(ss.str().c_str());

                        auto leaf = alm::make_unique_with_weak<alm::gfx::MeshInstance>(mesh);
                        leaf->SetVisible(!hidden);
                        meshNode->SetLeaf(std::move(leaf));

                        dstNode->AddChild(std::move(meshNode));
                    }
                }
            }
            else
            {
                // Internal inconsistency: the mesh map is built from the same scene
                assert(0);
            }
        }

        // Lights, cone angles are in degrees in FBX
        if (srcNode->light)
        {
            const ufbx_light* light = srcNode->light;
            const float3 lightColor{ (float)light->color.x, (float)light->color.y, (float)light->color.z };
            const float lightIntensity = (float)light->intensity;

            switch (light->type)
            {
            case UFBX_LIGHT_DIRECTIONAL:
            {
                auto leaf = alm::make_unique_with_weak<alm::gfx::SceneDirectionalLight>();
                leaf->SetColor(lightColor);
                leaf->SetIlluminance(lightIntensity);
                leaf->SetAngularSizeDeg(0.53f);
                leaf->SetVisible(!hidden);
                dstNode->SetLeaf(std::move(leaf));
            } break;

            case UFBX_LIGHT_POINT:
            {
                auto leaf = alm::make_unique_with_weak<alm::gfx::ScenePointLight>();
                if (light->name.length > 0)
                    leaf->SetName(light->name.data);
                leaf->SetColor(lightColor);
                leaf->SetIntensity(lightIntensity);
                // FBX has no range, use the same cutoff fallback as the glTF importer
                leaf->SetRange(sqrtf(lightIntensity * 256.f));
                leaf->SetVisible(!hidden);
                dstNode->SetLeaf(std::move(leaf));
            } break;

            case UFBX_LIGHT_SPOT:
            {
                auto leaf = alm::make_unique_with_weak<alm::gfx::SceneSpotLight>();
                if (light->name.length > 0)
                    leaf->SetName(light->name.data);
                leaf->SetColor(lightColor);
                leaf->SetIntensity(lightIntensity);
                leaf->SetRange(sqrtf(lightIntensity * 256.f));
                leaf->SetInnerConeAngleRad(glm::radians((float)light->inner_angle));
                leaf->SetOuterConeAngleRad(glm::radians((float)light->outer_angle));
                leaf->SetVisible(!hidden);
                dstNode->SetLeaf(std::move(leaf));
            } break;

            default:
                LOG_WARNING("Light '{}' has unsupported type ({}), ignoring.",
                    light->name.length > 0 ? light->name.data : "<noname>", int(light->type));
                break;
            }
        }

        // Cameras, ufbx already adjusted the camera axes to face -Z
        if (srcNode->camera)
        {
            const ufbx_camera* camera = srcNode->camera;
            if (camera->projection_mode == UFBX_PROJECTION_MODE_PERSPECTIVE)
            {
                auto leaf = alm::make_unique_with_weak<alm::gfx::PerspectiveCamera>();
                leaf->SetNear((float)camera->near_plane);
                leaf->SetVerticalFOV(glm::radians((float)camera->field_of_view_deg.y));
                if (camera->far_plane > 0)
                    leaf->SetFar((float)camera->far_plane);
                if (camera->aspect_ratio > 0)
                    leaf->SetAspect((float)camera->aspect_ratio);
                dstNode->SetLeaf(std::move(leaf));
            }
            else
            {
                auto leaf = alm::make_unique_with_weak<alm::gfx::OrthographicCamera>();
                leaf->SetNear((float)camera->near_plane)
                    .SetFar((float)camera->far_plane)
                    .SetXMag((float)camera->orthographic_size.x * 0.5f)
                    .SetYMag((float)camera->orthographic_size.y * 0.5f);
                dstNode->SetLeaf(std::move(leaf));
            }
        }

        auto attachedNode = dstNode.get_weak();
        frame.parentNode->AddChild(std::move(dstNode));

        for (size_t i = srcNode->children.count; i-- > 0; )
        {
            stack.push_back({ srcNode->children.data[i], attachedNode, hidden });
        }
    }

    // Wait uploads
    for (const auto& signal : handlesToWait)
    {
        signal.Wait();
    }

    ufbx_free_scene(scene);

    return rootNode;
}

} // namespace alm::gfx
