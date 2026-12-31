#include "Gfx/GfxPCH.h"
#include "Gfx/GpuSceneBuffers.h"
#include "Gfx/Mesh.h"
#include "Gfx/Material.h"
#include "Gfx/TerrainMaterial.h"
#include "Gfx/MeshInstance.h"
#include "Gfx/VisibleSetContext.h"
#include "Gfx/DeviceManager.h"
#include "Gfx/SceneGraphNode.h"
#include "RHI/Buffer.h"
#include "RHI/Device.h"

// The interop bucket counts must match the C++ enums (used for BucketIdx computation)
static_assert((int)alm::gfx::MaterialDomain::_Size == (int)interop::MaterialDomainCount);
static_assert((int)alm::rhi::CullMode::_Size == (int)interop::CullModeCount);

static_assert((uint32_t)alm::gfx::BackToFrontSortedDomainMask == interop::BackToFrontDomainMask,
	"interop::BackToFrontDomainMask does not match BackToFrontSortedDomainMask");

static_assert(interop::SORTED_TRANSMISSIVE_CAPACITY <= alm::gfx::GpuSceneBuffers::kMaxStagedInstanceCount,
	"interop::SORTED_TRANSMISSIVE_CAPACITY does not match kMaxStagedInstanceCount");

static_assert(interop::BACK_TO_FRONT_BASE == alm::gfx::GpuSceneBuffers::kBackToFrontBase,
	"interop::BACK_TO_FRONT_BASE does not match the kBackToFrontBase instance capacity");

static void SerializeMaterial(const alm::gfx::Material* mat, interop::MaterialData* dest)
{
	*dest = {};

	if (mat->BaseColorTexture)
	{
		dest->baseColorTextureDI = mat->BaseColorTexture->Texture->GetSampledView();
	}
	if (mat->EmissiveTexture)
	{
		dest->emissiveTextureDI = mat->EmissiveTexture->Texture->GetSampledView();
	}
	if (mat->MetalRoughTexture)
	{
		dest->metalRoughTextureDI = mat->MetalRoughTexture->Texture->GetSampledView();
	}
	if (mat->NormalTexture)
	{
		dest->normalTextureDI = mat->NormalTexture->Texture->GetSampledView();
	}
	if (mat->OcclusionTexture)
	{
		dest->occlusionTextureDI = mat->OcclusionTexture->Texture->GetSampledView();
	}
	if (mat->TransmissionTexture)
	{
		dest->transmissionTextureDI = mat->TransmissionTexture->Texture->GetSampledView();
	}

	dest->normalScale = mat->NormalTextureScale;
	dest->baseColor = { mat->BaseColor.x, mat->BaseColor.y, mat->BaseColor.z, mat->Opacity };
	dest->emissiveColor = mat->EmissiveColor * mat->EmissiveIntensity;
	dest->occlusion = mat->OcclusionStrengh;
	dest->metalness = mat->MetallicFactor;
	dest->roughness = mat->RoughnessFactor;
	dest->alphaCutoff = mat->AlphaCutoff;
	dest->transmission = mat->TransmissionFactor;

	switch (mat->Domain)
	{
	case alm::gfx::MaterialDomain::Opaque:
	case alm::gfx::MaterialDomain::TransmissiveOpaque:
	case alm::gfx::MaterialDomain::Terrain:
		dest->alphaMode = interop::ALPHAMODE_OPAQUE;
		break;
	case alm::gfx::MaterialDomain::AlphaTested:
	case alm::gfx::MaterialDomain::TransmissiveAlphaTested:
		dest->alphaMode = interop::ALPHAMODE_MASK;
		break;
	case alm::gfx::MaterialDomain::AlphaBlended:
	case alm::gfx::MaterialDomain::TransmissiveAlphaBlended:
		dest->alphaMode = interop::ALPHAMODE_BLEND;
		break;
	default:
		LOG_ERROR("Unknown domain");
		dest->alphaMode = UINT32_MAX;
	}	

	switch (mat->CullMode)
	{
	case alm::rhi::CullMode::Back:
		dest->cullMode = interop::CULLMODE_BACK;
		break;
	case alm::rhi::CullMode::Front:
		dest->cullMode = interop::CULLMODE_FRONT;
		break;
	case alm::rhi::CullMode::None:
		dest->cullMode = interop::CULLMODE_NONE;
		break;
	default:
		LOG_ERROR("Unknown Cull mode");
		dest->cullMode = interop::CULLMODE_BACK;
	}
}

static void SerializeTerrainMaterialLayer(const alm::gfx::TerrainMaterialLayer* layer, interop::TerrainMaterialLayer* dest)
{
	*dest = {};

	if (layer->BaseColorTexture && layer->BaseColorTexture->IsValid())
	{
		dest->BaseColorTextureDI = layer->BaseColorTexture->Texture->GetSampledView();
	}
	if (layer->NormalTexture && layer->NormalTexture->IsValid())
	{
		dest->NormalTextureDI = layer->NormalTexture->Texture->GetSampledView();
	}
	if (layer->MetalRoughTexture && layer->MetalRoughTexture->IsValid())
	{
		dest->MetalRoughTextureDI = layer->MetalRoughTexture->Texture->GetSampledView();
	}
	dest->BaseColorTint = layer->BaseColorTint;
	dest->Roughness = layer->Roughness;
	dest->Metalness = layer->Metallic;
	dest->UVScale = layer->UVScale;
}

static void SerializeTerrainMaterial(const alm::gfx::TerrainMaterial* mat, interop::TerrainMaterialData* dest)
{
	SerializeTerrainMaterialLayer(&mat->Ground, &dest->GroundLayer);
	SerializeTerrainMaterialLayer(&mat->Slope, &dest->SlopeLayer);
	SerializeTerrainMaterialLayer(&mat->Peak, &dest->PeakLayer);
	dest->SlopeAngleStartCos = glm::cos(glm::radians(mat->SlopeAngleStartDeg));
	dest->SlopeAngleEndCos = glm::cos(glm::radians(mat->SlopeAngleEndDeg));
	dest->HeightTransitionStart = mat->HeightTransitionStart;
	dest->HeightTransitionEnd = mat->HeightTransitionEnd;
	dest->SlopeBlendSharpness = mat->SlopeBlendSharpness;
}

static void SerializeMesh(const alm::gfx::Mesh* mesh, uint32_t materialIdx, interop::MeshData* dest)
{
	const auto& vertexFormat = mesh->GetVertexFormat();

	dest->indexBufferDI = mesh->GetIndexBuffer()->GetReadOnlyView();
	dest->indexSize = mesh->GetIndexSize();
	dest->indexOffsetBytes = 0;
	dest->vertexBufferDI = mesh->GetVertexBuffer()->GetReadOnlyView();
	dest->vertexBufferOffsetBytes = 0;
	dest->vertexStride = vertexFormat.VertexStride;
	dest->vertexPositionOffset = vertexFormat.PositionOffset;
	dest->vertexNormalOffset = vertexFormat.NormalOffset;
	dest->vertexTangetOffset = vertexFormat.TangentOffset;
	dest->vertexTexCoord0Offset = vertexFormat.TexCoord0Offset;
	dest->vertexTexCoord1Offset = vertexFormat.TexCoord1Offset;
	dest->vertexColorOffset = vertexFormat.ColorOffset;
	dest->materialIdx = materialIdx;
}

static void SerializeMeshInstance(const alm::gfx::MeshInstance* mi, interop::InstanceData* dest,
	alm::gfx::GpuSceneBuffers::MeshMaterialIndicesContainer& meshMaterialMap)
{
	const auto worldMtx = mi->GetWorldTransform();

	dest->ModelMatrix = worldMtx;
	dest->InverseModelMatrix = glm::inverse(worldMtx);
	dest->MeshIndex = mi->GetMeshSceneIndex();
	dest->MaterialIndex = dest->MeshIndex == UINT32_MAX ? UINT32_MAX : meshMaterialMap[dest->MeshIndex].Index;
}

static void SerializeMeshInstanceCullData(const alm::gfx::MeshInstance* mi, interop::InstanceCullData* dest)
{
	const alm::aabox3f& boxBounds = mi->GetWorldBounds();
	float3 center = boxBounds.center();
	float radius = glm::length(boxBounds.extents());

	dest->BoundsSphere = float4{ center.x, center.y, center.z, radius };
	dest->BatchIndex = mi->GetBatchIndex();
	dest->Flags = (uint32_t)mi->GetRenderFlags();
}

alm::gfx::GpuSceneBuffers::GpuSceneBuffers(gfx::DeviceManager* deviceManager) : m_DeviceManager{ deviceManager }
{
	m_MaterialsBuffer = CreateBuffer<interop::MaterialData>(kMaxMaterialCount, rhi::ResourceState::SHADER_RESOURCE, "Materials GPU Buffer");

	m_TerrainMaterialsBuffer = CreateBuffer<interop::TerrainMaterialData>(kMaxTerrainMaterialCount, rhi::ResourceState::SHADER_RESOURCE,
		"TerrainMaterials GPU Buffer");

	m_MeshesBuffer = CreateBuffer<interop::MeshData>(kMaxMeshRefCount, rhi::ResourceState::SHADER_RESOURCE, "Meshes GPU Buffer");

	m_MeshMaterialIndices.fill({ UINT32_MAX, MaterialType::Undef });
}

alm::gfx::GpuSceneBuffers::~GpuSceneBuffers()
{
	assert(m_SceneStates.empty());
	assert(m_Materials.empty());
	assert(m_Meshes.empty());
	assert(m_TerrainMaterials.empty());
}

alm::gfx::GpuSceneBuffersHandle alm::gfx::GpuSceneBuffers::RequestSceneHandle(const std::string& debugName)
{
	auto* device = m_DeviceManager->GetDevice();

	GpuSceneBuffersHandle handle;
	handle.idx = m_SceneStates.insert({});
	SceneState& ss = m_SceneStates[handle.idx];

	ss.DebugName = debugName;

	ss.MeshInstancesTransformDataBuffer = CreateBuffer<interop::InstanceData>(
		kMaxStaticInstanceCount + kMaxTransientInstanceCount,
		rhi::ResourceState::SHADER_RESOURCE, std::format("{}: Instances Buffer", debugName));

	ss.MeshInstanceCullDataBuffer = CreateBuffer<interop::InstanceCullData>(
		kMaxStaticInstanceCount + kMaxTransientInstanceCount,
		rhi::ResourceState::SHADER_RESOURCE, std::format("{}: CullInstance Buffer", debugName));

	ss.BatchTableBuffer = CreateBuffer<interop::BatchTableEntry>(
		kMaxStaticInstanceCount + kMaxTransientInstanceCount,
		rhi::ResourceState::SHADER_RESOURCE, std::format("{}: BatchTable Buffer", debugName));

	if (m_DeviceManager->GlobalIlluminationEnabled())
	{
		// Staging
		{
			rhi::BufferDesc bufferDesc{
				.memoryAccess = rhi::MemoryAccess::Upload,
				.sizeBytes = kMaxStaticInstanceCount * device->GetRaytracingInstanceDescSize()
			};
			ss.TLASInstanceDescStagingBuffer.resize(m_DeviceManager->GetFramesInFlightCount());
			for (size_t i = 0; i < ss.TLASInstanceDescStagingBuffer.size(); ++i)
			{
				ss.TLASInstanceDescStagingBuffer[i] = device->CreateBuffer(
					bufferDesc, rhi::ResourceState::COPY_SRC, std::format("{}_TLASInstanceDescStagging[{}]", ss.DebugName, i));
			}
		}
		// InstanceDesc
		{
			rhi::BufferDesc bufferDesc{
				.memoryAccess = rhi::MemoryAccess::Default,
				.sizeBytes = kMaxStaticInstanceCount * device->GetRaytracingInstanceDescSize()
			};
			ss.TLASInstanceDescBuffer = device->CreateBuffer(
				bufferDesc, rhi::ResourceState::SHADER_RESOURCE, std::format("{}_TLASInstanceDesc", ss.DebugName));
		}
	}

	ss.BatchLayoutDirty = true;
	ss.DataInitialized = false;
	ss.TLASNeedsFullUpdate = true;

	return handle;
}

void alm::gfx::GpuSceneBuffers::ReleaseSceneHandle(GpuSceneBuffersHandle handle)
{
	if (m_SceneStates.valid_index(handle.idx))
	{
		// Remove all instances
		for (MeshInstance* mi : m_SceneStates[handle.idx].MeshInstances)
		{
			// Remove material ref
			if (mi->GetMeshSceneIndex() != UINT32_MAX)
			{
				UnregisterMesh(mi->GetMeshSceneIndex());
				mi->SetMeshSceneIndex(UINT32_MAX);
			}
			mi->SetLeafSceneIndex(UINT32_MAX);
		}

		if(m_SceneStates[handle.idx].TLASBufferView)
			m_DeviceManager->GetDevice()->ReleaseBufferASView(m_SceneStates[handle.idx].TLASBufferView);

		m_SceneStates.erase(handle.idx);
	}
}

uint32_t alm::gfx::GpuSceneBuffers::RegisterMaterial(const gfx::Material* mat)
{
	if (mat == nullptr)
	{
		LOG_ERROR("Trying to register a null material");
		return UINT32_MAX;
	}

	auto materialIdx = m_Materials.find(mat);
	if (materialIdx == m_Materials.capacity())
	{
		materialIdx = m_Materials.insert({ mat, 1 }).first;
		m_MaterialsState.NewIndices.insert(materialIdx);
		m_MaterialsState.RemovedIndices.fast_erase(materialIdx);  // <-- in case slot was reused
	}
	else
	{
		++m_Materials[materialIdx].refCount;
	}

	return materialIdx;
}

uint32_t alm::gfx::GpuSceneBuffers::RegisterTerrainMaterial(const gfx::TerrainMaterial* mat)
{
	if (mat == nullptr)
	{
		LOG_ERROR("Trying to register a null TerrainMaterial");
		return UINT32_MAX;
	}

	auto materialIdx = m_TerrainMaterials.find(mat);
	if (materialIdx == m_TerrainMaterials.capacity())
	{
		materialIdx = m_TerrainMaterials.insert({ mat, 1 }).first;
		m_TerrainMaterialsState.NewIndices.insert(materialIdx);
		m_TerrainMaterialsState.RemovedIndices.fast_erase(materialIdx);  // <-- in case slot was reused
	}
	else
	{
		++m_TerrainMaterials[materialIdx].refCount;
	}

	return materialIdx;
}

uint32_t alm::gfx::GpuSceneBuffers::RegisterMesh(const gfx::Mesh* mesh, MaterialType materialType)
{
	if (mesh == nullptr)
	{
		LOG_ERROR("Trying to register a null mesh");
		return UINT32_MAX;
	}

	auto meshRefIdx = m_Meshes.find(mesh);
	if (meshRefIdx == m_Meshes.capacity())
	{
		meshRefIdx = m_Meshes.insert({ mesh, 1 }).first;
		m_MeshesState.NewIndices.insert(meshRefIdx);
		m_MeshesState.RemovedIndices.fast_erase(meshRefIdx);  // <-- in case slot was reused

		if (materialType != MaterialType::Undef)
		{
			switch (materialType)
			{
			case MaterialType::Standard:
				m_MeshMaterialIndices[meshRefIdx].Index = RegisterMaterial(mesh->GetMaterial());
				break;
			case MaterialType::Heightmap:
				m_MeshMaterialIndices[meshRefIdx].Index = RegisterTerrainMaterial(mesh->GetTerrainMaterial().get());
				break;
			default:
				assert(0);
			}
			m_MeshMaterialIndices[meshRefIdx].Type = materialType;
		}
		else
		{
			LOG_ERROR("Invalid materialType");
		}
	}
	else
	{
		++m_Meshes[meshRefIdx].refCount;
	}

	return meshRefIdx;
}

uint32_t alm::gfx::GpuSceneBuffers::RegisterMeshInstance(GpuSceneBuffersHandle handle, gfx::MeshInstance* mi)
{
	assert(mi);
	assert(mi->GetMesh());
	assert(m_SceneStates.valid_index(handle.idx));

	uint32_t idx = m_SceneStates[handle.idx].MeshInstances.insert(mi);
	m_SceneStates[handle.idx].MeshInstancesState.NewIndices.insert(idx);
	m_SceneStates[handle.idx].MeshInstancesState.RemovedIndices.fast_erase(idx);
	mi->SetLeafSceneIndex(idx);

	// Add mesh
	mi->SetMeshSceneIndex(RegisterMesh(mi->GetMesh().get(), MaterialType::Standard));

	// Invalidate Batch table
	m_SceneStates[handle.idx].BatchLayoutDirty = true;

	return idx;
}

void alm::gfx::GpuSceneBuffers::UnregisterMaterial(const gfx::Material* mat)
{
	UnregisterMaterial(m_Materials.find(mat));
}

void alm::gfx::GpuSceneBuffers::UnregisterTerrainMaterial(const gfx::TerrainMaterial* mat)
{
	UnregisterTerrainMaterial(m_TerrainMaterials.find(mat));
}

void alm::gfx::GpuSceneBuffers::UnregisterMesh(const gfx::Mesh* mesh)
{
	UnregisterMesh(m_Meshes.find(mesh));
}

void alm::gfx::GpuSceneBuffers::UnregisterMaterial(uint32_t idx)
{
	if (m_Materials.valid_index(idx))
	{
		--m_Materials[idx].refCount;
		if (m_Materials[idx].refCount == 0)
		{
			m_Materials.erase(idx);
			m_MaterialsState.RemovedIndices.insert(idx);
			
			m_MaterialsState.DirtyIndices.fast_erase(idx);
			m_MaterialsState.NewIndices.fast_erase(idx);
		}
	}
	else
	{
		LOG_WARNING("Trying to unregister a never registered material with index [{}]", idx);
	}
}

void alm::gfx::GpuSceneBuffers::UnregisterTerrainMaterial(uint32_t idx)
{
	if (m_TerrainMaterials.valid_index(idx))
	{
		--m_TerrainMaterials[idx].refCount;
		if (m_TerrainMaterials[idx].refCount == 0)
		{
			m_TerrainMaterials.erase(idx);
			m_TerrainMaterialsState.RemovedIndices.insert(idx);

			m_TerrainMaterialsState.DirtyIndices.fast_erase(idx);
			m_TerrainMaterialsState.NewIndices.fast_erase(idx);
		}
	}
	else
	{
		LOG_WARNING("Trying to unregister a never registered TerrainMaterial with index [{}]", idx);
	}
}

void alm::gfx::GpuSceneBuffers::UnregisterMesh(uint32_t idx)
{
	if (m_Meshes.valid_index(idx))
	{
		--m_Meshes[idx].refCount;
		if (m_Meshes[idx].refCount == 0)
		{
			// Remove material ref
			if (m_MeshMaterialIndices[idx].Index != UINT32_MAX)
			{
				switch (m_MeshMaterialIndices[idx].Type)
				{
				case MaterialType::Standard:
					UnregisterMaterial(m_MeshMaterialIndices[idx].Index);
					break;
				case MaterialType::Heightmap:
					UnregisterTerrainMaterial(m_MeshMaterialIndices[idx].Index);
					break;
				default:
					assert(0);
				}
				
				// Remove material binding
				m_MeshMaterialIndices[idx].Index = UINT32_MAX;
				m_MeshMaterialIndices[idx].Type = MaterialType::Undef;
			}

			m_Meshes.erase(idx);
			m_MeshesState.RemovedIndices.insert(idx);

			m_MeshesState.DirtyIndices.fast_erase(idx);
			m_MeshesState.NewIndices.fast_erase(idx);
		}
	}
	else
	{
		LOG_WARNING("Trying to unregister a never registered mesh with index [{}]", idx);
	}
}

void alm::gfx::GpuSceneBuffers::UnregisterMeshInstance(GpuSceneBuffersHandle handle, gfx::MeshInstance* mi)
{
	assert(mi);
	assert(m_SceneStates.valid_index(handle.idx));
	assert(m_SceneStates[handle.idx].MeshInstances.valid_index(mi->GetLeafSceneIndex()));

	// Remove material ref
	if (mi->GetMeshSceneIndex() != UINT32_MAX)
	{
		UnregisterMesh(mi->GetMeshSceneIndex());
		mi->SetMeshSceneIndex(UINT32_MAX);
	}

	uint32_t idx = mi->GetLeafSceneIndex();
	m_SceneStates[handle.idx].MeshInstances.erase(idx);
	m_SceneStates[handle.idx].MeshInstancesState.RemovedIndices.insert(idx);
	m_SceneStates[handle.idx].MeshInstancesState.DirtyIndices.fast_erase(idx);
	m_SceneStates[handle.idx].MeshInstancesState.NewIndices.fast_erase(idx);

	mi->SetLeafSceneIndex(UINT32_MAX);

	// Invalidate Batch table
	mi->SetBatchIndex(UINT32_MAX);
	m_SceneStates[handle.idx].BatchLayoutDirty = true;
}

void alm::gfx::GpuSceneBuffers::SetDirtyMaterial(const gfx::Material* mat)
{
	SetDirtyMaterial(m_Materials.find(mat));
}

void alm::gfx::GpuSceneBuffers::SetDirtyTerrainMaterial(const gfx::TerrainMaterial* mat)
{
	SetDirtyTerrainMaterial(m_TerrainMaterials.find(mat));
}

void alm::gfx::GpuSceneBuffers::SetDirtyTerrainMaterial(uint32_t idx)
{
	if (m_TerrainMaterials.valid_index(idx))
	{
		m_TerrainMaterialsState.DirtyIndices.insert(idx);

		// Invalidate Batch table. Actually we have to invalidate all scene states
		for (auto& sceneState : m_SceneStates)
		{
			sceneState.BatchLayoutDirty = true;
		}
	}
}

void alm::gfx::GpuSceneBuffers::SetDirtyMesh(const gfx::Mesh* mesh)
{
	SetDirtyMesh(m_Meshes.find(mesh));
}

void alm::gfx::GpuSceneBuffers::SetDirtyMaterial(uint32_t idx)
{
	if (m_Materials.valid_index(idx))
	{
		m_MaterialsState.DirtyIndices.insert(idx);

		// Invalidate Batch table. Actually we have to invalidate all scene states
		for (auto& sceneState : m_SceneStates)
		{
			sceneState.BatchLayoutDirty = true;
		}
	}
}

void alm::gfx::GpuSceneBuffers::SetDirtyMesh(uint32_t idx)
{
	if (m_Meshes.valid_index(idx))
	{
		m_MeshesState.DirtyIndices.insert(idx);
	}
}

void alm::gfx::GpuSceneBuffers::SetDirtyMeshInstance(GpuSceneBuffersHandle handle, const gfx::MeshInstance* mi)
{
	assert(mi);
	assert(m_SceneStates.valid_index(handle.idx));
	assert(m_SceneStates[handle.idx].MeshInstances.valid_index(mi->GetLeafSceneIndex()));

	SetDirtyMeshInstance(m_SceneStates[handle.idx], mi->GetLeafSceneIndex());
}

void alm::gfx::GpuSceneBuffers::InvalidateBatchLayout(GpuSceneBuffersHandle handle)
{
	assert(m_SceneStates.valid_index(handle.idx));
	m_SceneStates[handle.idx].BatchLayoutDirty = true;
}

void alm::gfx::GpuSceneBuffers::RebindMeshMaterial(const Mesh* mesh, MaterialType materialType)
{
	auto meshIdx = m_Meshes.find(mesh);
	if (!m_Meshes.valid_index(meshIdx))
		return;

	if (m_MeshMaterialIndices[meshIdx].Index != UINT32_MAX)
	{
		UnregisterMaterial(m_MeshMaterialIndices[meshIdx].Index);
	}
	
	switch (materialType)
	{
	case MaterialType::Standard:
	{
		const auto* newMat = mesh->GetMaterial();
		if (newMat)
		{
			m_MeshMaterialIndices[meshIdx].Index = RegisterMaterial(newMat);
		}
	} break;
	case MaterialType::Heightmap:
	{
		const auto& newMat = mesh->GetTerrainMaterial();
		if (newMat)
		{
			m_MeshMaterialIndices[meshIdx].Index = RegisterTerrainMaterial(newMat.get());
		}
	} break;
	default:
		assert(0);
	}
	m_MeshMaterialIndices[meshIdx].Type = materialType;

	SetDirtyMesh(meshIdx);

	// Invalidate instances that reference the mesh
	for (auto& sceneState : m_SceneStates)
	{
		for (MeshInstance* mi : sceneState.MeshInstances)
		{
			if (mi->GetMeshSceneIndex() == meshIdx)
				SetDirtyMeshInstance(sceneState, mi->GetLeafSceneIndex());
		}
	}

	// Invalidate Batch table. Actually we have to invalidate all scene states
	for (auto& sceneState : m_SceneStates)
	{
		sceneState.BatchLayoutDirty = true;
	}
}

alm::gfx::GpuSceneBuffers::HeightmapPatchesAllocation alm::gfx::GpuSceneBuffers::AllocateTransientHeightmapPatches(
	GpuSceneBuffersHandle handle, uint32_t count)
{
	assert(count > 0);
	assert(m_SceneStates.valid_index(handle.idx));

	auto& ss = m_SceneStates[handle.idx];

	const TransientInstanceAllocation& transientAlloc =
		AllocateTransientInstances(handle, count, MaterialDomain::Terrain, rhi::CullMode::Back, "Terrain");
	if (!transientAlloc.InstancesDataPtr || !transientAlloc.CullDataBufferPtr || !transientAlloc.BatchTableBufferPtr)
	{
		LOG_ERROR("Failed allocating '{}' transient instances", count);
		return {};
	}

	// Actually if AllocateTransientInstances succeeded, this should also always succeed.
	// But lets do check anyway, in case we decouple the buffers capacity in the future.
	if (ss.HeighmapPatchesAllocated + count > kMaxTransientInstanceCount)
	{
		LOG_ERROR("Not enough space in the HeightmapPatches buffer.");
		return {};
	}

	// Lazy initialization
	if (!ss.HeightmapPatchDataBuffer)
	{
		ss.HeightmapPatchDataBuffer = CreateBuffer<interop::HeightmapPatchData>(
			kMaxTransientInstanceCount, rhi::ResourceState::SHADER_RESOURCE, "HeightmapData");
	}

	if (ss.HeightmapPatchDataStagingBuffer.empty())
	{
		rhi::Device* device = m_DeviceManager->GetDevice();

		rhi::BufferDesc desc{
			.memoryAccess = rhi::MemoryAccess::Upload,
			.sizeBytes = kMaxTransientInstanceCount * sizeof(interop::HeightmapPatchData) };

		ss.HeightmapPatchDataStagingBuffer.resize(m_DeviceManager->GetFramesInFlightCount());
		for (rhi::BufferOwner& buffer : ss.HeightmapPatchDataStagingBuffer)
		{
			buffer = device->CreateBuffer(desc, rhi::ResourceState::COPY_SRC,
				std::format("{}|HeightmapPatchData staging", ss.DebugName));
		}
	}

	if (!ss.HeightmapPatchDataPtr)
	{
		ss.HeightmapPatchDataPtr = (interop::HeightmapPatchData*)
			ss.HeightmapPatchDataStagingBuffer[m_DeviceManager->GetFrameModuleIndex()]->Map();
	}

	uint32_t patchSlotBase = ss.HeighmapPatchesAllocated;
	ss.HeighmapPatchesAllocated += count;

	return HeightmapPatchesAllocation{
		.InstancesBaseIndex = transientAlloc.BaseInstanceIndex,
		.PatchesBaseIndex = patchSlotBase,
		.Count = count,
		.InstancesDataPtr = transientAlloc.InstancesDataPtr,
		.CullDataBufferPtr = transientAlloc.CullDataBufferPtr,
		.BatchTableEntriesPtr = transientAlloc.BatchTableBufferPtr,
		.HeightmapPatchesPtr = ss.HeightmapPatchDataPtr + patchSlotBase,
		.FirstBatchIndex = transientAlloc.FirstBatchIndex,
		.FirstPayloadRegion = transientAlloc.FirstPayloadRegion,
		.BucketIdx = transientAlloc.BucketIdx };
}

alm::gfx::GpuSceneBuffers::MaterialIndexEntry alm::gfx::GpuSceneBuffers::GetMaterialIndexFromMesh(const alm::gfx::Mesh* mesh) const
{
	return GetMaterialIndexFromMeshIndex(m_Meshes.find(mesh));
}

alm::gfx::GpuSceneBuffers::MaterialIndexEntry alm::gfx::GpuSceneBuffers::GetMaterialIndexFromMeshIndex(uint32_t meshIdx) const
{
	if (m_Meshes.valid_index(meshIdx))
	{
		return m_MeshMaterialIndices[meshIdx];
	}
	return { UINT32_MAX, MaterialType::Undef };
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetMeshesBufferView() const
{
	return m_MeshesBuffer ? m_MeshesBuffer->GetReadOnlyView() : alm::rhi::BufferReadOnlyView{};
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetMaterialsBufferView() const
{
	return m_MaterialsBuffer ? m_MaterialsBuffer->GetReadOnlyView() : alm::rhi::BufferReadOnlyView{};
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetTerrainMaterialsBufferView() const
{
	return m_TerrainMaterialsBuffer ? m_TerrainMaterialsBuffer->GetReadOnlyView() : alm::rhi::BufferReadOnlyView{};
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetInstancesBufferView(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].MeshInstancesTransformDataBuffer ?
		m_SceneStates[handle.idx].MeshInstancesTransformDataBuffer->GetReadOnlyView() : rhi::BufferReadOnlyView{};
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetInstancesCullDataBufferView(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].MeshInstanceCullDataBuffer ?
		m_SceneStates[handle.idx].MeshInstanceCullDataBuffer->GetReadOnlyView() : rhi::BufferReadOnlyView{};
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetHeightmapPatchDataBufferView(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].HeightmapPatchDataBuffer ?
		m_SceneStates[handle.idx].HeightmapPatchDataBuffer->GetReadOnlyView() : rhi::BufferReadOnlyView{};
}

alm::rhi::BufferReadOnlyView alm::gfx::GpuSceneBuffers::GetBatchTableBufferView(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].BatchTableBuffer ?
		m_SceneStates[handle.idx].BatchTableBuffer->GetReadOnlyView() : rhi::BufferReadOnlyView{};
}

size_t alm::gfx::GpuSceneBuffers::GetStaticInstanceScanCount(GpuSceneBuffersHandle handle) const
{	
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].MeshInstances.storage_size();
}

size_t alm::gfx::GpuSceneBuffers::GetTransientInstancesCount(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].TransientsAllocated;
}

size_t alm::gfx::GpuSceneBuffers::GetBatchTableSize(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	auto& ss = m_SceneStates[handle.idx];

	return ss.StaticBatchCount + ss.TransientsAllocated;
}

const alm::gfx::GpuSceneBuffers::BucketInfoArray* alm::gfx::GpuSceneBuffers::GetBucketInfo(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return &(m_SceneStates[handle.idx].Buckets);
}

std::span<const alm::gfx::GpuSceneBuffers::TransientRecord> alm::gfx::GpuSceneBuffers::GetTransientRecords(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].TransientRecords;
}

alm::rhi::BufferASView alm::gfx::GpuSceneBuffers::GetTLASBufferView(GpuSceneBuffersHandle handle) const
{
	assert(m_SceneStates.valid_index(handle.idx));
	return m_SceneStates[handle.idx].TLASBufferView;
}

void alm::gfx::GpuSceneBuffers::UpdateGpuBuffers(rhi::ICommandList* commandList)
{
	// Materials
	UpdateGpuBufferGeneric<interop::MaterialData>(commandList, m_MaterialsBuffer, m_MaterialsState, "Materials GPU Buffer",
		[this](uint32_t matIdx, interop::MaterialData* dst)
		{
			SerializeMaterial(m_Materials[matIdx].get(), dst);
		});
	m_MaterialsState = {};

	// Terrain materials
	UpdateGpuBufferGeneric<interop::TerrainMaterialData>(commandList, m_TerrainMaterialsBuffer, m_TerrainMaterialsState, "TerrainMaterials GPU Buffer",
		[this](uint32_t matIdx, interop::TerrainMaterialData* dst)
		{
			SerializeTerrainMaterial(m_TerrainMaterials[matIdx].get(), dst);
		});
	m_TerrainMaterialsState = {};

	// Meshes
	UpdateGpuBufferGeneric<interop::MeshData>(commandList, m_MeshesBuffer, m_MeshesState, "Meshes GPU Buffer",
		[this](uint32_t meshIdx, interop::MeshData* dst)
		{
			SerializeMesh(m_Meshes[meshIdx].get(), m_MeshMaterialIndices[meshIdx].Index, dst);
		});

	// Update BLAS
	if (m_DeviceManager->GlobalIlluminationEnabled())
	{
		UpdateBLAS(commandList);
	}
	m_MeshesState = {};

	// Scene
	for (auto& sceneState : m_SceneStates)
	{
		// First time data initialization
		if (!sceneState.DataInitialized)
		{
			InitializeMeshInstanceCullData(sceneState, commandList);
			sceneState.DataInitialized = true;
		}

		// Batch table
		if (sceneState.BatchLayoutDirty)
		{
			RebuildBatchTable(sceneState);
			UploadBatchTable(sceneState, commandList);
			sceneState.BatchLayoutDirty = false;
		}

		// Instances
		UpdateGpuBufferGeneric<interop::InstanceData>(commandList, sceneState.MeshInstancesTransformDataBuffer, sceneState.MeshInstancesState,
			std::format("{}|Instances Buffer", sceneState.DebugName),
			[&](uint32_t miIdx, interop::InstanceData* dst)
			{
				SerializeMeshInstance(sceneState.MeshInstances[miIdx], dst, m_MeshMaterialIndices);
			});

		// Instance cull data
		UpdateGpuBufferGeneric<interop::InstanceCullData>(commandList, sceneState.MeshInstanceCullDataBuffer, sceneState.MeshInstancesState,
			std::format("{}|InstanceCullData Buffer", sceneState.DebugName),
			[&](uint32_t miIdx, interop::InstanceCullData* dst)
			{
				SerializeMeshInstanceCullData(sceneState.MeshInstances[miIdx], dst);
			},
			[&](uint32_t /*miIdx*/, interop::InstanceCullData* dst)
			{
				dst->BoundsSphere = float4{ 0.f, 0.f, 0.f, 0.f };
				dst->BatchIndex = 0xffffffff;
				dst->Flags = 0u;
			});

		if (m_DeviceManager->GlobalIlluminationEnabled())
		{
			UpdateTLAS(sceneState, commandList);
		}

		sceneState.MeshInstancesState = {};
	}
}

void alm::gfx::GpuSceneBuffers::ResetTransients(GpuSceneBuffersHandle handle)
{
	assert(m_SceneStates.valid_index(handle.idx));
	auto& ss = m_SceneStates[handle.idx];

	ss.TransientsAllocated = 0;
	ss.TransientRecords.clear();
}

void alm::gfx::GpuSceneBuffers::FlushTransients(GpuSceneBuffersHandle handle, rhi::ICommandList* commandList)
{
	assert(m_SceneStates.valid_index(handle.idx));
	auto& ss = m_SceneStates[handle.idx];

	if (ss.TransientsAllocated > 0)
	{
		const uint32_t frameIdx = m_DeviceManager->GetFrameModuleIndex();

		rhi::IBuffer* instancesStagingBuffer = ss.TransientInstancesStagingBuffer[frameIdx].get();
		rhi::IBuffer* cullDataStagingBuffer = ss.TransientInstanceCullDataStagingBuffer[frameIdx].get();
		rhi::IBuffer* batchTableStagingBuffer = ss.TransientBatchTableStagingBuffer[frameIdx].get();
		assert(instancesStagingBuffer && cullDataStagingBuffer && batchTableStagingBuffer);

		instancesStagingBuffer->Unmap();
		cullDataStagingBuffer->Unmap();
		batchTableStagingBuffer->Unmap();

		commandList->BeginMarker("Flush Transient Instances");

		commandList->PushBarriers({
			rhi::Barrier::Buffer(ss.MeshInstancesTransformDataBuffer.get(),			rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST),
			rhi::Barrier::Buffer(ss.MeshInstanceCullDataBuffer.get(),	rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST),
			rhi::Barrier::Buffer(ss.BatchTableBuffer.get(),				rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST) });

		commandList->CopyBufferToBuffer(
			ss.MeshInstancesTransformDataBuffer.get(), kMaxStaticInstanceCount * sizeof(interop::InstanceData),
			instancesStagingBuffer, 0,
			ss.TransientsAllocated * sizeof(interop::InstanceData));

		commandList->CopyBufferToBuffer(
			ss.MeshInstanceCullDataBuffer.get(), kMaxStaticInstanceCount * sizeof(interop::InstanceCullData),
			cullDataStagingBuffer, 0,
			ss.TransientsAllocated * sizeof(interop::InstanceCullData));

		commandList->CopyBufferToBuffer(
			ss.BatchTableBuffer.get(), ss.StaticBatchCount * sizeof(interop::BatchTableEntry),
			batchTableStagingBuffer, 0,
			ss.TransientsAllocated * sizeof(interop::BatchTableEntry));

		commandList->PushBarriers({
			rhi::Barrier::Buffer(ss.MeshInstancesTransformDataBuffer.get(),			rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE),
			rhi::Barrier::Buffer(ss.MeshInstanceCullDataBuffer.get(),	rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE),
			rhi::Barrier::Buffer(ss.BatchTableBuffer.get(),				rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE) });

		commandList->EndMarker();

		ss.TransientInstancesDataPtr = nullptr;
		ss.TransientInstanceCullDataPtr = nullptr;
		ss.TransientBatchTablePtr = nullptr;
	}

	if (ss.HeighmapPatchesAllocated > 0)
	{
		rhi::IBuffer* stagingBuffer = ss.HeightmapPatchDataStagingBuffer[m_DeviceManager->GetFrameModuleIndex()].get();
		assert(stagingBuffer);
		stagingBuffer->Unmap();

		commandList->BeginMarker("Flush Heightmap Patches");

		commandList->PushBarrier(rhi::Barrier::Buffer(ss.HeightmapPatchDataBuffer.get(),
			rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));

		commandList->CopyBufferToBuffer(
			ss.HeightmapPatchDataBuffer.get(), 0,
			stagingBuffer, 0,
			ss.HeighmapPatchesAllocated * sizeof(interop::HeightmapPatchData));

		commandList->PushBarrier(rhi::Barrier::Buffer(ss.HeightmapPatchDataBuffer.get(),
			rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));

		commandList->EndMarker();

		ss.HeighmapPatchesAllocated = 0;
		ss.HeightmapPatchDataPtr = nullptr;
	}
}

template<typename ElemT>
alm::rhi::BufferOwner alm::gfx::GpuSceneBuffers::CreateBuffer(uint32_t requiredElementCount, rhi::ResourceState initialState, const std::string& debugName)
{
	rhi::Device* device = m_DeviceManager->GetDevice();

	rhi::BufferDesc desc{
		.memoryAccess = rhi::MemoryAccess::Default,
		.shaderUsage = rhi::BufferShaderUsage::ReadOnly,
		.sizeBytes = requiredElementCount * sizeof(ElemT),
		.format = rhi::Format::UNKNOWN,
		.stride = sizeof(ElemT) };

	return device->CreateBuffer(desc, initialState, debugName);
}

template<typename ElemT>
alm::rhi::ResourceState alm::gfx::GpuSceneBuffers::GrowBufferIfNeeded(
	alm::rhi::ICommandList* commandList,
	alm::rhi::BufferOwner& buffer,
	uint32_t requiredSize,
	const std::string& debugName)
{
	const uint32_t prevSize = buffer ? buffer->GetDesc().sizeBytes / sizeof(ElemT) : 0u;

	if (requiredSize <= prevSize)
		return rhi::ResourceState::SHADER_RESOURCE;  // no grow

	// No buffer grown is supported for the moment.
	// Buffers needs to be initialized at its default/max size
	// Kepping below code here because can be used as reference if we allow buffer grown again
	LOG_FATAL("Buffer '{}' overflow. Required: {}, capacity: {}. Resize statics in code.", debugName, requiredSize, prevSize);
	return {};

#if 0
	rhi::BufferOwner oldBuffer = std::move(buffer);
	buffer = CreateBuffer<ElemT>(requiredSize * 2, rhi::ResourceState::COPY_DST, debugName);

	if (oldBuffer)
		commandList->CopyBufferToBuffer(buffer.get(), 0, oldBuffer.get(), 0, prevSize * sizeof(ElemT));

	return rhi::ResourceState::COPY_DST;
#endif
}

template<typename ElemT, typename Indices, typename SerializeFn>
void alm::gfx::GpuSceneBuffers::UploadIndices(rhi::ICommandList* commandList, rhi::IBuffer* dstBuffer, rhi::IBuffer* uploadBuffer, ElemT* uploadDataPtr,
	const Indices& indices, size_t& srcIdx, SerializeFn serializeFn)
{
	for (uint32_t elemIdx : indices)
	{
		serializeFn(elemIdx, uploadDataPtr + srcIdx);

		// TODO: Consider grouping consecutive indices in a single CopyBufferToBuffer call
		commandList->CopyBufferToBuffer(
			dstBuffer, elemIdx * sizeof(ElemT),
			uploadBuffer, srcIdx * sizeof(ElemT),
			sizeof(ElemT));

		++srcIdx;
	}
}

template<typename ElemT, typename SerializeFn, typename InvalidateFn>
void alm::gfx::GpuSceneBuffers::UpdateGpuBufferGeneric(rhi::ICommandList* commandList, rhi::BufferOwner& buffer, const RefreshState& state,
	const std::string& debugName, SerializeFn&& serializeFn, InvalidateFn&& invalidateFn)
{
	rhi::Device* device = m_DeviceManager->GetDevice();

	// 1. Grow Gpu buffer if needed
	rhi::ResourceState bufferState = rhi::ResourceState::SHADER_RESOURCE;
	if (!state.NewIndices.empty())
	{
		uint32_t max_idx = *std::ranges::max_element(state.NewIndices);
		bufferState = GrowBufferIfNeeded<ElemT>(commandList, buffer, max_idx + 1, debugName);
	}

	// 2. Upload pending changes (adds + dirty + removes)
	const size_t numItems = state.NewIndices.size() + state.DirtyIndices.size() +
		(std::is_null_pointer_v<InvalidateFn> ? 0 : state.RemovedIndices.size());
	if (numItems > 0)
	{
		assert(buffer);

		// First create upload staging buffer.
		// TODO: Since this is gonna be quite common (animations), consider having a single pre-allocated triple-buffered staging buffer
		rhi::BufferDesc desc{
			.memoryAccess = rhi::MemoryAccess::Upload,
			.sizeBytes = numItems * sizeof(ElemT) };
		rhi::BufferOwner uploadBuffer = device->CreateBuffer(desc, rhi::ResourceState::COPY_SRC, std::format("{} - Staging", debugName));

		if (bufferState == rhi::ResourceState::SHADER_RESOURCE)
		{
			commandList->PushBarrier(
				rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));
		}

		// Copy data to the staging buffer and request copy at the same time
		// TODO: Consider grouping consecutive indices in a single CopyBufferToBuffer call
		auto* uploadData = (ElemT*)uploadBuffer->Map();
		size_t stagingDataIdx = 0; // running counter

		UploadIndices<ElemT>(commandList, buffer.get(), uploadBuffer.get(), uploadData, state.NewIndices, stagingDataIdx, serializeFn);
		UploadIndices<ElemT>(commandList, buffer.get(), uploadBuffer.get(), uploadData, state.DirtyIndices, stagingDataIdx, serializeFn);
		if constexpr (!std::is_null_pointer_v<InvalidateFn>)
		{
			UploadIndices<ElemT>(commandList, buffer.get(), uploadBuffer.get(), uploadData, state.RemovedIndices, stagingDataIdx, invalidateFn);
		}

		uploadBuffer->Unmap();
		commandList->PushBarrier(
			rhi::Barrier::Buffer(buffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));
	}
}

alm::gfx::GpuSceneBuffers::TransientInstanceAllocation alm::gfx::GpuSceneBuffers::AllocateTransientInstances(
	GpuSceneBuffersHandle handle, uint32_t count, MaterialDomain::Type domain, rhi::CullMode cullMode, const std::string& optDebugName)
{
	rhi::Device* device = m_DeviceManager->GetDevice();
	assert(count > 0);
	assert(m_SceneStates.valid_index(handle.idx));

	auto& ss = m_SceneStates[handle.idx];

	if (ss.TransientsAllocated + count > kMaxTransientInstanceCount)
	{
		LOG_ERROR("Not enough space in the transient buffer.");
		return { UINT32_MAX, nullptr, nullptr, nullptr, UINT32_MAX, UINT32_MAX };
	}

	if (ss.TransientInstancesStagingBuffer.empty())
	{
		rhi::BufferDesc desc{
			.memoryAccess = rhi::MemoryAccess::Upload,
			.sizeBytes = kMaxTransientInstanceCount * sizeof(interop::InstanceData) };

		ss.TransientInstancesStagingBuffer.resize(m_DeviceManager->GetFramesInFlightCount());
		for (rhi::BufferOwner& buffer : ss.TransientInstancesStagingBuffer)
		{
			buffer = device->CreateBuffer(
				desc, rhi::ResourceState::COPY_SRC, std::format("{}|Transient instance staging", ss.DebugName));
		}
	}

	if (ss.TransientInstancesDataPtr == nullptr)
	{
		ss.TransientInstancesDataPtr = (interop::InstanceData*)
			ss.TransientInstancesStagingBuffer[m_DeviceManager->GetFrameModuleIndex()]->Map();
	}

	if (ss.TransientInstanceCullDataStagingBuffer.empty())
	{
		rhi::BufferDesc desc{
			.memoryAccess = rhi::MemoryAccess::Upload,
			.sizeBytes = kMaxTransientInstanceCount * sizeof(interop::InstanceCullData) };

		ss.TransientInstanceCullDataStagingBuffer.resize(m_DeviceManager->GetFramesInFlightCount());
		for (rhi::BufferOwner& buffer : ss.TransientInstanceCullDataStagingBuffer)
		{
			buffer = device->CreateBuffer(
				desc, rhi::ResourceState::COPY_SRC, std::format("{}|Transient instance culldata staging", ss.DebugName));
		}
	}

	if (ss.TransientInstanceCullDataPtr == nullptr)
	{
		ss.TransientInstanceCullDataPtr = (interop::InstanceCullData*)
			ss.TransientInstanceCullDataStagingBuffer[m_DeviceManager->GetFrameModuleIndex()]->Map();
	}

	if (ss.TransientBatchTableStagingBuffer.empty())
	{
		rhi::BufferDesc desc{
			.memoryAccess = rhi::MemoryAccess::Upload,
			.sizeBytes = kMaxTransientInstanceCount * sizeof(interop::BatchTableEntry) };

		ss.TransientBatchTableStagingBuffer.resize(m_DeviceManager->GetFramesInFlightCount());
		for (rhi::BufferOwner& buffer : ss.TransientBatchTableStagingBuffer)
		{
			buffer = device->CreateBuffer(
				desc, rhi::ResourceState::COPY_SRC, std::format("{}|Transient Batch Table Staging", ss.DebugName));
		}
	}

	if (ss.TransientBatchTablePtr == nullptr)
	{
		ss.TransientBatchTablePtr = (interop::BatchTableEntry*)
			ss.TransientBatchTableStagingBuffer[m_DeviceManager->GetFrameModuleIndex()]->Map();
	}

	uint32_t transientSlotBase = ss.TransientsAllocated;
	ss.TransientsAllocated += count;

	ss.TransientRecords.push_back(TransientRecord{
		.Domain = domain,
		.Cull = cullMode,
		.FirstBatchIndex = ss.StaticBatchCount + transientSlotBase,
		.BatchCount = count,
		.DebugName = optDebugName });

	return TransientInstanceAllocation{
		.BaseInstanceIndex		= kMaxStaticInstanceCount + transientSlotBase,
		.InstancesDataPtr		= ss.TransientInstancesDataPtr + transientSlotBase,
		.CullDataBufferPtr		= ss.TransientInstanceCullDataPtr + transientSlotBase,
		.BatchTableBufferPtr	= ss.TransientBatchTablePtr + transientSlotBase,
		.FirstBatchIndex		= ss.StaticBatchCount + transientSlotBase,
		.FirstPayloadRegion		= ss.StaticPayloadTotal + transientSlotBase,
		.BucketIdx				= (uint32_t)((int)domain * interop::CullModeCount + (int)cullMode) };
}

void alm::gfx::GpuSceneBuffers::RebuildBatchTable(SceneState& ss)
{
	static constexpr int kNumBuckets = (int)MaterialDomain::_Size * (int)rhi::CullMode::_Size;

	ss.BatchTable.clear();
	std::fill(&ss.Buckets[0][0], &ss.Buckets[0][0] + kNumBuckets, BucketInfo{ 0, 0 });

	if (ss.MeshInstances.empty())
		return;

	// 1. Gather rows: All potentially visible MeshInstances
	std::vector<RenderableDrawInfo> rows;
	rows.reserve(ss.MeshInstances.size());
	for (MeshInstance* mi : ss.MeshInstances)
	{
		if (mi->GetMeshSceneIndex() == UINT32_MAX)
		{
			LOG_ERROR("Static mesh instance not registered");
			continue;
		}

		if (!mi->IsVisible())
		{
			// Excluded from the table: sanitize the stale batch index, otherwise a later
			// re-serialization (e.g. SetVisible) would scatter it into a shifted batch
			if (mi->GetBatchIndex() != UINT32_MAX)
			{
				mi->SetBatchIndex(UINT32_MAX);
				ss.MeshInstancesState.DirtyIndices.insert(mi->GetLeafSceneIndex());
			}
			continue;
		}

		mi->CollectDrawInfos(VisibleSetContext{}, this, rows);
		if (rows.back().MaterialIndex == UINT32_MAX)
		{
			LOG_WARNING("MeshInstance without material -> Excluded from BatchTable");
			rows.pop_back();

			if (mi->GetBatchIndex() != UINT32_MAX)
			{
				mi->SetBatchIndex(UINT32_MAX);
				ss.MeshInstancesState.DirtyIndices.insert(mi->GetLeafSceneIndex());
			}
		}
	}

	// 2. Stable sort: (domain, cull, BatchKey)
	std::stable_sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) 
	{
		if (a.MaterialDomain != b.MaterialDomain) 
			return a.MaterialDomain < b.MaterialDomain;
		if (a.CullMode != b.CullMode)
			return a.CullMode < b.CullMode;
		return a.BatchKey < b.BatchKey;
	});

	// 3. Runs = Buckets + BatchTable + BatchsIds
	uint32_t regionOffset = 0, batchIndex = 0, runStart = 0;
	for (size_t i = 0; i <= rows.size(); ++i)
	{
		bool boundary = (i == rows.size())
			|| rows[i].MaterialDomain != rows[runStart].MaterialDomain
			|| rows[i].CullMode != rows[runStart].CullMode
			|| rows[i].BatchKey != rows[runStart].BatchKey;
		if (!boundary)
			continue;

		const auto& first = rows[runStart];
		const uint32_t count = uint32_t(i - runStart);

		auto& bucket = ss.Buckets[(int)first.MaterialDomain][(int)first.CullMode];
		if (bucket.BatchCount == 0)
			bucket.FirstBatchIndex = batchIndex;   // first batch in bucket
		++bucket.BatchCount;

		ss.BatchTable.push_back(interop::BatchTableEntry{
			.MeshIndex = first.MeshIndex,
			.MaterialIndex = first.MaterialIndex,
			.ExtraDataBaseIdx = first.TransientBaseIndex,
			.PayloadRegionOffset = regionOffset,
			.IndexCount = (uint32_t)first.IndexCount,
			.BucketFirstBatchIndex = bucket.FirstBatchIndex,
			.BucketIdx = (uint32_t)((int)first.MaterialDomain * interop::CullModeCount + (int)first.CullMode) });

		for (uint32_t r = runStart; r < i; ++r)
		{
			MeshInstance* mi = ss.MeshInstances[rows[r].InstanceIdx];
			if (mi->GetBatchIndex() != batchIndex)
			{
				mi->SetBatchIndex(batchIndex);
				if (!ss.MeshInstancesState.NewIndices.has(rows[r].InstanceIdx))
				{
					// Needs to set DirtyIndices to update InstanceCullData
					ss.MeshInstancesState.DirtyIndices.insert(rows[r].InstanceIdx);
				}
			}
		}

		regionOffset += count;
		++batchIndex;
		runStart = uint32_t(i);
	}

	ss.StaticBatchCount = ss.BatchTable.size();
	ss.StaticPayloadTotal = regionOffset;
}

void alm::gfx::GpuSceneBuffers::UploadBatchTable(SceneState& ss, rhi::ICommandList* commandList)
{
	rhi::Device* device = m_DeviceManager->GetDevice();

	const size_t bytes = ss.BatchTable.size() * sizeof(interop::BatchTableEntry);
	if (bytes == 0)
		return;

	assert(bytes <= ss.BatchTableBuffer->GetDesc().sizeBytes);

	rhi::BufferDesc stagingDesc{ .memoryAccess = rhi::MemoryAccess::Upload, .sizeBytes = bytes };
	auto staging = device->CreateBuffer(stagingDesc, rhi::ResourceState::COPY_SRC, "BatchTable staging");
	memcpy(staging->Map(), ss.BatchTable.data(), bytes); staging->Unmap();

	commandList->PushBarrier(rhi::Barrier::Buffer(ss.BatchTableBuffer.get(),
		rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));
	commandList->CopyBufferToBuffer(ss.BatchTableBuffer.get(), 0, staging.get(), 0, bytes);
	commandList->PushBarrier(rhi::Barrier::Buffer(ss.BatchTableBuffer.get(),
		rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));
}

void alm::gfx::GpuSceneBuffers::InitializeMeshInstanceCullData(SceneState& ss, rhi::ICommandList* commandList)
{
	rhi::Device* device = m_DeviceManager->GetDevice();

	rhi::BufferDesc desc{
		.memoryAccess = rhi::MemoryAccess::Upload,
		.sizeBytes = (kMaxStaticInstanceCount + kMaxTransientInstanceCount) * sizeof(interop::InstanceCullData) };
	assert(desc.sizeBytes == ss.MeshInstanceCullDataBuffer->GetDesc().sizeBytes);

	rhi::BufferOwner uploadBuffer = device->CreateBuffer(desc, rhi::ResourceState::COPY_SRC,
		std::format("{} - CullInstance Staging", ss.DebugName));

	auto* dstData = (interop::InstanceCullData*)uploadBuffer->Map();
	for (int i = 0; i < kMaxStaticInstanceCount + kMaxTransientInstanceCount; ++i)
	{
		dstData[i].BoundsSphere = float4{ 0.f, 0.f, 0.f, 0.f };
		dstData[i].BatchIndex = 0xffffffff;
		dstData[i].Flags = 0;
	}

	commandList->PushBarrier(rhi::Barrier::Buffer(
		ss.MeshInstanceCullDataBuffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));

	commandList->CopyBufferToBuffer(
		ss.MeshInstanceCullDataBuffer.get(), 0,
		uploadBuffer.get(), 0,
		desc.sizeBytes);

	commandList->PushBarrier(rhi::Barrier::Buffer(
		ss.MeshInstanceCullDataBuffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));
}

void alm::gfx::GpuSceneBuffers::UpdateBLAS(rhi::ICommandList* commandList)
{
	rhi::Device* device = m_DeviceManager->GetDevice();
	const size_t alignment = device->GetRaytracingASByteAlignment();

	if (m_MeshesState.NewIndices.empty() && m_MeshesState.DirtyIndices.empty() && m_MeshesState.RemovedIndices.empty())
		return;

	commandList->BeginMarker("Update BLAS");

	auto buildASDesc = [&](uint32_t meshIdx, rhi::RaytracingASTriangleGeometryDesc& geometryDesc) -> rhi::RaytracingASBuildDesc
	{
		assert(m_Meshes.valid_index(meshIdx));
		const Mesh* mesh = m_Meshes[meshIdx].get();
		assert(mesh->GetPrimitiveTopology() == rhi::PrimitiveTopology::TriangleList);
		assert(mesh->GetVertexFormat().PositionOffset == 0);

		geometryDesc.VertexBufferVA = mesh->GetVertexBuffer()->GetGpuVirtualAddress();
		geometryDesc.VertexStride = mesh->GetVertexFormat().VertexStride;
		geometryDesc.VertexFormat = rhi::Format::RGB32_FLOAT;
		geometryDesc.VertexCount = mesh->GetVertexCount();
		geometryDesc.IndexBufferVA = mesh->GetIndexBuffer()->GetGpuVirtualAddress();
		geometryDesc.IndexFormat = mesh->GetIndexSize() == 2 ? rhi::Format::R16_UINT : rhi::Format::R32_UINT;
		geometryDesc.IndexCount = mesh->GetIndexCount();
		const Material* meshMaterial = mesh->GetMaterial();
		geometryDesc.Opaque = meshMaterial ? MaterialDomain::IsOpaque(meshMaterial->Domain) : true;

		rhi::RaytracingASBuildDesc desc = {};
		desc.Type = rhi::RaytracingASBuildDesc::ASType::BottomLevel;
		desc.Flags = rhi::RaytracingASBuildDesc::ASFlags::PreferFastTrace;
		desc.BLAS.GeometryDescs = &geometryDesc;
		desc.BLAS.GeometryDescCount = 1;

		return desc;
	};

	// --- Update BLASRecords

	uint64_t cursor = 0, scratchCursor = 0, maxSingleScratch = 0;
	auto updateRecord = [&](uint32_t meshIdx)
	{
		rhi::RaytracingASTriangleGeometryDesc geometryDesc = {};
		rhi::RaytracingASBuildDesc desc = buildASDesc(meshIdx, geometryDesc);

		rhi::RaytracingASPrebuildInfo info = device->GetRaytracingASPrebuildInfo(desc);

		cursor = AlignUp(cursor, alignment);
		scratchCursor = AlignUp(scratchCursor, alignment);
		m_BLASRecords[meshIdx] = {
			.Offset = cursor,
			.Size = info.ResultDataMaxSizeInBytes,
			.ScratchSize = info.ScratchDataSizeInBytes,
			.NeedsBuild = true
		};
		cursor += info.ResultDataMaxSizeInBytes;
		scratchCursor += info.ScratchDataSizeInBytes;
		maxSingleScratch = std::max(maxSingleScratch, info.ScratchDataSizeInBytes);
	};

	for (uint32_t meshIdx = 0; meshIdx < m_Meshes.storage_size(); ++meshIdx)
	{
		if (!m_Meshes.valid_index(meshIdx))
			continue;

		bool newIndex = m_MeshesState.NewIndices.has(meshIdx);
		bool dirtyIndex = m_MeshesState.DirtyIndices.has(meshIdx);

		if (newIndex || dirtyIndex)
		{
			updateRecord(meshIdx);
		}
		else
		{
			uint64_t newOffset = AlignUp(cursor, alignment);
			if (m_BLASRecords[meshIdx].Offset != newOffset)
			{
				m_BLASRecords[meshIdx].Offset = newOffset;
				m_BLASRecords[meshIdx].NeedsBuild = true;
			}
			cursor = newOffset + m_BLASRecords[meshIdx].Size;
		}
	}

	// --- Update BLAS & Scratch buffer size if needed

	const bool needsFullRebuild = EnsureASBufferSize(m_BLASBuffer, cursor * 2,
		rhi::ResourceState::RAYTRACING_ACCELERATION_STRUCTURE, "BLASBuffer");
	if (needsFullRebuild)
	{
		scratchCursor = 0;
		// We need to invalidate all the records to rebuild them in the new place
		for (uint32_t meshIdx = 0; meshIdx < m_Meshes.storage_size(); ++meshIdx)
		{
			if (!m_Meshes.valid_index(meshIdx))
				continue;

			m_BLASRecords[meshIdx].NeedsBuild = true;
			scratchCursor = AlignUp(scratchCursor, alignment) + m_BLASRecords[meshIdx].ScratchSize;
			maxSingleScratch = std::max(maxSingleScratch, m_BLASRecords[meshIdx].ScratchSize);
		}
	}
	const size_t scratchSize = std::min(scratchCursor, std::max(kMaxBLASScratchBytes, maxSingleScratch));
	EnsureASBufferSize(m_BLASScratchBuffer, scratchSize,
		rhi::ResourceState::UNORDERED_ACCESS, "BLASScratch");

	// --- Build BLAS

	uint64_t scratchOffset = 0;
	for (uint32_t meshIdx = 0; meshIdx < m_Meshes.storage_size(); ++meshIdx)
	{
		if (!m_Meshes.valid_index(meshIdx))
			continue;

		BLASRecord& record = m_BLASRecords[meshIdx];
		if (record.NeedsBuild)
		{
			rhi::RaytracingASTriangleGeometryDesc geometryDesc = {};
			rhi::RaytracingASBuildDesc desc = buildASDesc(meshIdx, geometryDesc);
			scratchOffset = AlignUp(scratchOffset, alignment);

			if (scratchOffset + record.ScratchSize > scratchSize)
			{
				commandList->PushBarrier(rhi::Barrier::Memory());
				scratchOffset = 0;
			}

			commandList->BuildRaytracingAccelerationStructure(
				desc, m_BLASBuffer.get(), record.Offset, m_BLASScratchBuffer.get(), scratchOffset);

			commandList->PushBarrier(rhi::Barrier::Memory());

			scratchOffset += m_BLASRecords[meshIdx].ScratchSize;
			record.NeedsBuild = false;
		}
	}
	commandList->PushBarrier(rhi::Barrier::Memory());
	device->ReleaseQueued(std::move(m_BLASScratchBuffer));

	// Invalidate all scene's TLAS.
	// TODO: Not every BLAS build invalidates the TLAS. The TLAS only holds the VA of
	// each referenced BLAS, so only a *layout* change (a record moving to another
	// offset, or the arena buffer being recreated) requires a full update.
	// In-place content rebuilds keep the same VA and the TLAS picks up the new content
	// automatically at trace time. Track layoutChanged here instead of always
	// requesting full updates on all scenes.
	for (auto& sceneState : m_SceneStates)
	{
		sceneState.TLASNeedsFullUpdate = true;
	}

	commandList->EndMarker();
}

void alm::gfx::GpuSceneBuffers::UpdateTLAS(SceneState& ss, rhi::ICommandList* commandList)
{
	rhi::Device* device = m_DeviceManager->GetDevice();
	const uint32_t frameIdx = m_DeviceManager->GetFrameModuleIndex();
	const size_t instanceDescSize = device->GetRaytracingInstanceDescSize();

	if (!ss.TLASNeedsFullUpdate &&
		ss.MeshInstancesState.NewIndices.empty() &&
		ss.MeshInstancesState.DirtyIndices.empty() &&
		ss.MeshInstancesState.RemovedIndices.empty())
	{
		return;
	}
	if (ss.MeshInstances.empty())
	{
		ss.TLASNeedsFullUpdate = false;
		return;
	}

	auto writeInstanceDesc = [&](uint32_t instanceIdx, void* dst)
	{
		const MeshInstance* mi = ss.MeshInstances.valid_index(instanceIdx) ?
			ss.MeshInstances[instanceIdx] : nullptr;

		rhi::RaytracingInstanceDesc desc = {};
		if (mi && mi->GetMeshSceneIndex() != UINT32_MAX)
		{
			desc.WorldTransform = mi->GetWorldTransform();
			desc.InstanceID = instanceIdx;
			desc.InstanceMask = mi->IsVisible() ? 0xff : 0;
			desc.HitGroupIndex = 0;
			desc.Flags = 0;
			desc.BLASAddress = m_BLASBuffer->GetGpuVirtualAddress() + m_BLASRecords[mi->GetMeshSceneIndex()].Offset;
		}
		else
		{
			desc.InstanceMask = 0;
		}

		device->SerializeRaytracingInstanceDesc(dst, desc);
	};

	// Prepare stagging buffer
	char* instanceBufferData = (char*)ss.TLASInstanceDescStagingBuffer[frameIdx]->Map();
	std::vector<std::pair<uint64_t, uint64_t>> regions; // vector of { start, size } regions
	if (ss.TLASNeedsFullUpdate)
	{
		if (ss.MeshInstances.storage_size() > 0)
		{
			for (uint32_t index = 0; index < ss.MeshInstances.storage_size(); ++index)
			{
				writeInstanceDesc(index, instanceBufferData);
				instanceBufferData += instanceDescSize;
			}
			regions.emplace_back(0ull, ss.MeshInstances.storage_size() * instanceDescSize);
		}
	}
	else
	{
		std::vector<uint32_t> updateIndices;
		updateIndices.reserve(
			ss.MeshInstancesState.NewIndices.size() +
			ss.MeshInstancesState.DirtyIndices.size() +
			ss.MeshInstancesState.RemovedIndices.size());
		for (uint32_t idx : ss.MeshInstancesState.NewIndices)
			updateIndices.push_back(idx);
		for (uint32_t idx : ss.MeshInstancesState.DirtyIndices)
			updateIndices.push_back(idx);
		for (uint32_t idx : ss.MeshInstancesState.RemovedIndices)
			updateIndices.push_back(idx);
		std::ranges::sort(updateIndices);
		// No dedup needed: SetDirtyMeshInstance already skips instances that are still
		// in NewIndices (and unique_vector dedups within each list by itself).

		int64_t run = -1;
		uint32_t region_start = -1;
		for (uint32_t index : updateIndices)
		{
			writeInstanceDesc(index, instanceBufferData + index * instanceDescSize);
			if (run < 0)
				region_start = index;
			else if(index != run + 1)
			{
				regions.emplace_back(region_start * instanceDescSize, (run + 1 - region_start) * instanceDescSize);
				region_start = index;
			}
			run = index;
		}
		if (run >= 0)
			regions.emplace_back(region_start * instanceDescSize, (run + 1 - region_start) * instanceDescSize);
	}
	ss.TLASInstanceDescStagingBuffer[frameIdx]->Unmap();

	// Update InstaceDesc buffer
	commandList->PushBarrier(rhi::Barrier::Buffer(
		ss.TLASInstanceDescBuffer.get(), rhi::ResourceState::SHADER_RESOURCE, rhi::ResourceState::COPY_DST));
	for (const auto& region : regions)
	{
		commandList->CopyBufferToBuffer(
			ss.TLASInstanceDescBuffer.get(), region.first,
			ss.TLASInstanceDescStagingBuffer[frameIdx].get(), region.first,
			region.second);
	}
	commandList->PushBarrier(rhi::Barrier::Buffer(
		ss.TLASInstanceDescBuffer.get(), rhi::ResourceState::COPY_DST, rhi::ResourceState::SHADER_RESOURCE));

	// Resize TLAS buffer if needed
	rhi::RaytracingASBuildDesc ASDesc = {};
	ASDesc.Type = rhi::RaytracingASBuildDesc::ASType::TopLevel;
		ASDesc.Flags = rhi::RaytracingASBuildDesc::ASFlags::PreferFastBuild;
	ASDesc.TLAS.InstanceDescsVA = ss.TLASInstanceDescBuffer->GetGpuVirtualAddress();
	ASDesc.TLAS.InstanceDescCount = ss.MeshInstances.storage_size();
	rhi::RaytracingASPrebuildInfo info = device->GetRaytracingASPrebuildInfo(ASDesc);

	if(EnsureASBufferSize(ss.TLASBuffer, info.ResultDataMaxSizeInBytes * 2,
		rhi::ResourceState::RAYTRACING_ACCELERATION_STRUCTURE, std::format("{}_TLAS", ss.DebugName)))
	{
		if (ss.TLASBufferView)
			device->ReleaseBufferASView(ss.TLASBufferView);
		ss.TLASBufferView = device->CreateBufferRaytracingASView(ss.TLASBuffer.get());
	}
	EnsureASBufferSize(ss.TLASScratchBuffer, info.ScratchDataSizeInBytes * 2,
		rhi::ResourceState::UNORDERED_ACCESS, std::format("{}_TLASScratch", ss.DebugName));

	commandList->BuildRaytracingAccelerationStructure(ASDesc, ss.TLASBuffer.get(), 0ull, ss.TLASScratchBuffer.get(), 0ull);
	commandList->PushBarrier(rhi::Barrier::Memory());

	ss.TLASNeedsFullUpdate = false;
}

bool alm::gfx::GpuSceneBuffers::EnsureASBufferSize(rhi::BufferOwner& buffer, size_t size, rhi::ResourceState state, const std::string& debugName)
{
	auto* device = m_DeviceManager->GetDevice();

	if (size == 0)
		return false;

	if (!buffer || buffer->GetDesc().sizeBytes < size)
	{
		rhi::BufferDesc bufferDesc{
			.shaderUsage = rhi::BufferShaderUsage::RaytracingAS,
			.sizeBytes = size
		};
		buffer = device->CreateBuffer(
			bufferDesc, state, debugName);
		
		return true;
	}
	return false;
}

void alm::gfx::GpuSceneBuffers::SetDirtyMeshInstance(SceneState& sceneState, uint32_t instanceIndex)
{
	// A brand new instance will be serialized from live state when NewIndices is
	// processed - dirtying it in the same frame is redundant.
	if (sceneState.MeshInstancesState.NewIndices.has(instanceIndex))
		return;

	sceneState.MeshInstancesState.DirtyIndices.insert(instanceIndex);
}
