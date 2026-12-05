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
#include "RHI/Device.h"
#include <filesystem>

static_assert(sizeof(ufbx_real) == 4, "ufbx_real must be single precision, check UFBX_CONFIG_HEADER (ufbxConfig.h) is applied to every TU");

namespace alm::gfx
{

namespace
{

struct FbxTextureCache
{
    std::filesystem::path path; // path of the FBX file being imported
    TextureCache* textureCache = nullptr;
    std::unordered_map<const ufbx_texture*, std::shared_ptr<LoadedTexture>> textures;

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

std::shared_ptr<LoadedTexture> LoadTexture(const ufbx_texture* texture, bool sRGB, bool normalMap,
    FbxTextureCache& cache, std::vector<alm::SignalListener>& out_handlesToWait)
{
    if (!texture)
        return {};

    auto it = cache.textures.find(texture);
    if (it != cache.textures.end())
        return it->second;

    std::string name = texture->name.length > 0 ? texture->name.data : "<unnamed>";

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

    auto flags = TextureLoadFlags::GenerateMips;
    if (sRGB)
        flags |= TextureLoadFlags::ForceSRGB;
    if (normalMap)
        flags |= TextureLoadFlags::IsNormalMap;

    std::shared_ptr<LoadedTexture> loadedTexture;

    if (fileTexture->content.size > 0)
    {
        // Embedded content: copy the blob, the ufbx scene is freed before the async decode/upload completes.
        alm::Blob blob{ (uint8_t*)malloc(fileTexture->content.size), fileTexture->content.size };
        memcpy(blob.data(), fileTexture->content.data, blob.size());

        std::string ext{ alm::GetExtensionFromPath(fileTexture->filename.length > 0 ? fileTexture->filename.data : name) };
        auto format = TextureCache::GetFileFormatFromExtension(ext);
        auto loadResult = cache.textureCache->Load(alm::WeakBlob{ blob }, format, flags, name);
        if (loadResult)
        {
            loadedTexture = loadResult->first;
            out_handlesToWait.push_back(loadResult->second);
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

        auto loadResult = cache.textureCache->Load(filePath.generic_string(), flags);
        if (loadResult)
        {
            if (resolvedBySearch)
            {
                LOG_INFO("Texture '{}' resolved by searching the FBX folder: '{}'", name, filePath.generic_string());
            }
            loadedTexture = loadResult->first;
            out_handlesToWait.push_back(loadResult->second);
        }
        else
        {
            LOG_WARNING("Failed to load texture '{}' from file '{}', FBX file '{}': {}",
                name, filePath.generic_string(), cache.path.string(), loadResult.error());
        }
    }

    cache.textures[texture] = loadedTexture;
    return loadedTexture;
}

std::unordered_map<const ufbx_material*, MaterialRef> GetMaterialsMap(const ufbx_scene* scene, FbxTextureCache& cache,
    MaterialManager* materialManager, const std::string& filename, std::vector<alm::SignalListener>& out_handlesToWait)
{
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
        mat->BaseColorTexture = LoadTexture(baseColor.texture, true, false, cache, out_handlesToWait);
        // FBX multiplies the color by its factor, ufbx does not fold the factor into the color
        // (it only normalizes missing factors based on the color value)
        const float baseFactor = (float)srcMat->pbr.base_factor.value_real;
        mat->BaseColor = float3{ (float)baseColor.value_vec4.x, (float)baseColor.value_vec4.y, (float)baseColor.value_vec4.z } * baseFactor;

        float opacity = 1.f;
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
            opacity = 1.f - glm::clamp(transmission, 0.f, 1.f);
        }
        else if (srcMat->pbr.opacity.has_value)
        {
            opacity = (float)srcMat->pbr.opacity.value_real;
        }
        mat->Opacity = opacity;

        // Lambert has no specular term, fall back to a fully rough material
        mat->MetallicFactor = srcMat->pbr.metalness.has_value ? (float)srcMat->pbr.metalness.value_real : 0.f;
        mat->RoughnessFactor = srcMat->pbr.roughness.has_value ? (float)srcMat->pbr.roughness.value_real : 1.f;

        const ufbx_material_map& emission = srcMat->pbr.emission_color;
        mat->EmissiveTexture = LoadTexture(emission.texture, true, false, cache, out_handlesToWait);
        // Same as base color: FBX multiplies EmissiveColor by EmissiveFactor, ufbx does not fold it
        const float emissionFactor = (float)srcMat->pbr.emission_factor.value_real;
        mat->EmissiveColor = float3{ (float)emission.value_vec3.x, (float)emission.value_vec3.y, (float)emission.value_vec3.z } * emissionFactor;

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
        bool useTransmission = false;
        if (!fbxShader && srcMat->features.transmission.enabled)
        {
            mat->TransmissionTexture = LoadTexture(srcMat->pbr.transmission_color.texture, false, false, cache, out_handlesToWait);
            mat->TransmissionFactor = srcMat->pbr.transmission_factor.has_value ? (float)srcMat->pbr.transmission_factor.value_real : 0.f;
            useTransmission = true;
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

        if (useTransmission)
        {
            mat->Domain = opacity < 1.f ? MaterialDomain::TransmissiveAlphaBlended : MaterialDomain::TransmissiveOpaque;
        }
        else
        {
            mat->Domain = opacity < 1.f ? MaterialDomain::AlphaBlended : MaterialDomain::Opaque;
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

                auto mesh = std::make_shared<alm::gfx::Mesh>(device, meshName.c_str(), filename.c_str());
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
    ImportFBX(const char* path, alm::gfx::DeviceManager* device)
{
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
    auto matMap = GetMaterialsMap(scene, texCache, device->GetMaterialManager(), filename, handlesToWait);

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
