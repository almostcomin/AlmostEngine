#pragma once

#include "Core/Blob.h"
#include "RHI/Buffer.h"
#include "RHI/Texture.h"
#include "RHI/Framebuffer.h"
#include "RHI/CommandList.h"
#include "RHI/Fence.h"
#include "RHI/Barriers.h"
#include "RHI/Shader.h"
#include "RHI/PipelineState.h"
#include "RHI/Common.h"
#include "RHI/ShaderModel.h"

namespace alm::rhi
{
    using GPUBindingHandle = uint64_t;

    struct Stats
    {
        uint32_t DrawCalls;
        uint32_t PrimitiveCount;
        float ElapsedGpuMs;
    };

    class IResource;
    struct CommandSignatureDesc;

	class Device
	{
        friend class IResource;

    public:

        virtual ~Device() = default;

        virtual ShaderOwner CreateShader(const ShaderDesc& desc, const WeakBlob& bytecode, const std::string& debugName) = 0;
        virtual BufferOwner CreateBuffer(const BufferDesc& desc, ResourceState initialState, const std::string& debugName) = 0;
        virtual TextureOwner CreateTexture(const TextureDesc& desc, ResourceState initialState, const std::string& debugName) = 0;
        virtual TextureOwner CreateHandleForNativeTexture(void* obj, const TextureDesc& desc, const std::string& debugName) = 0;
        virtual FramebufferOwner CreateFramebuffer(const FramebufferDesc& desc, const std::string& debugName) = 0;
        virtual CommandListOwner CreateCommandList(const CommandListParams& params, const std::string& debugName) = 0;

        virtual GraphicsPipelineStateOwner CreateGraphicsPipelineState(const GraphicsPipelineStateDesc& desc, const FramebufferInfo& fbInfo, const std::string& debugName) = 0;
        virtual ComputePipelineStateOwner CreateComputePipelineState(const ComputePipelineStateDesc& desc, const std::string& debugName) = 0;
        virtual RaytracingPipelineStateOwner CreateRaytracingPipelineState(const RaytracingPipelineStateDesc& desc, const std::string& debugName) = 0;

        virtual FenceOwner CreateFence(uint64_t initialVale, const std::string& debugName) = 0;
        virtual CommandSignatureOwner CreateCommandSignature(const CommandSignatureDesc& desc, const std::string& debugName) = 0;
        virtual TimerQueryOwner CreateTimerQuery(const std::string& debugName) = 0;

        virtual RaytracingSBT CreateShaderBindingTable(const RaytracingSBTDesc& desc, const std::string& debugName) = 0;

        virtual StorageRequirements GetStorageRequirements(const BufferDesc& desc) = 0;
        virtual StorageRequirements GetStorageRequirements(const TextureDesc& desc) = 0;
        virtual StorageRequirements GetCopyableRequirements(const BufferDesc& desc) = 0;
        virtual StorageRequirements GetCopyableRequirements(const TextureDesc& desc, const rhi::TextureSubresourceSet& subresources) = 0;
        virtual SubresourceCopyableRequirements GetSubresourceCopyableRequirements(const TextureDesc& desc, uint32_t mipLevel, uint32_t arraySlice) = 0;

        virtual size_t GetCopyDataAlignment(CopyMethod method) = 0;

        virtual RaytracingASPrebuildInfo GetRaytracingASPrebuildInfo(const RaytracingASBuildDesc& desc) = 0;
        virtual size_t GetRaytracingASByteAlignment() = 0;
        virtual size_t GetRaytracingInstanceDescSize() = 0;
        virtual void SerializeRaytracingInstanceDesc(void* dst, const RaytracingInstanceDesc& desc) = 0;

        virtual TextureSampledView CreateTextureSampledView(ITexture* texture, const TextureSubresourceSet& subresources = AllSubresources,
            Format format = Format::UNKNOWN, TextureDimension dimension = TextureDimension::Unknown) = 0;
        virtual TextureStorageView CreateTextureStorageView(ITexture* texture, const TextureSubresourceSet& subresources = AllSubresources,
            Format format = Format::UNKNOWN, TextureDimension dimension = TextureDimension::Unknown) = 0;
        virtual TextureColorTargetView CreateTextureColorTargetView(ITexture* texture, Format format, TextureSubresourceSet subresources = AllSubresources) = 0;
        virtual TextureDepthTargetView CreateTextureDepthTargetView(ITexture* texture, TextureSubresourceSet subresources = AllSubresources, bool isReadOnly = false) = 0;

        virtual void ReleaseTextureSampledView(TextureSampledView& v, bool immediate = false) = 0;
        virtual void ReleaseTextureStorageView(TextureStorageView& v, bool immediate = false) = 0;
        virtual void ReleaseTextureColorTargetView(TextureColorTargetView& v, bool immediate = false) = 0;
        virtual void ReleaseTextureDepthTargetView(TextureDepthTargetView& v, bool immediate = false) = 0;

        virtual BufferUniformView CreateBufferUniformView(IBuffer* buffer, uint32_t start = 0, int size = -1) = 0;
        virtual BufferReadOnlyView CreateBufferReadOnlyView(IBuffer* buffer, uint32_t start = 0, int size = -1) = 0;
        virtual BufferReadWriteView CreateBufferReadWriteView(IBuffer* buffer, uint32_t start = 0, int size = -1) = 0;
		virtual BufferASView CreateBufferRaytracingASView(IBuffer* buffer, uint32_t start = 0) = 0;

        virtual void ReleaseBufferUniformView(BufferUniformView& v, bool immediate = false) = 0;
        virtual void ReleaseBufferReadOnlyView(BufferReadOnlyView& v, bool immediate = false) = 0;
        virtual void ReleaseBufferReadWriteView(BufferReadWriteView& v, bool immediate = false) = 0;
		virtual void ReleaseBufferASView(BufferASView& v, bool immediate = false) = 0;

        template<class T>
        void ReleaseImmediately(unique<T>&& handle) {
            if (handle)
                ReleaseImmediatelyInternal(handle.release());
        }
        template<class T>
        void ReleaseQueued(unique<T>&& handle) {
            if (handle)
                ReleaseQueuedInternal(handle.release());
        }

        virtual void ExecuteCommandLists(std::span<ICommandList* const> commandLists, QueueType type, IFence* signal = nullptr, uint64_t value = 0) = 0;
        void ExecuteCommandLists(std::initializer_list<ICommandList* const> commandLists, QueueType type, IFence* signal = nullptr, uint64_t value = 0)
        {
            ExecuteCommandLists(std::span<ICommandList* const>(commandLists.begin(), commandLists.size()), type, signal, value);
        }
        virtual void ExecuteCommandList(ICommandList* commandList, QueueType type, IFence* signal = nullptr, uint64_t value = 0) = 0;

        virtual void WaitForIdle() = 0;

        virtual void NextFrame() = 0;

        virtual const Stats& GetStats() const = 0;
        virtual void EnumerateLivingResources(const std::function<void(IResource*)>& fn) const = 0;

        virtual bool SupportBindless() const = 0;
        virtual bool SupportGPUDriven() const = 0;
        virtual bool IsRayTracingSupported() const = 0;

        virtual std::pair<int, int> GetMaxShaderModelSupported() const = 0;
        virtual bool IsShaderModelSupported(rhi::ShaderModel sm) const = 0;

        virtual bool SupportsTextureFormat(rhi::Format fmt) const = 0;

        virtual void Shutdown() = 0;

        virtual void SetDebugCaptureWindow(void* windowHandle) = 0;
        virtual NativeResource GetNativeDevice() = 0;

    protected:

        virtual void ReleaseImmediatelyInternal(IResource* resource) = 0;
        virtual void ReleaseQueuedInternal(IResource* resource) = 0;

        inline static alm::unique<IResource> MakeIResourceUnique(IResource* r) {
            return alm::unique<IResource>{ r, [](void* p) { static_cast<IResource*>(p)->m_Device->ReleaseQueuedInternal(static_cast<IResource*>(p)); }};
        }

        inline static void ResourceDeleter(IResource* p) {
            delete p;
        }

        inline void ReleaseResource(IResource* p) {
            p->Release(this);
        }
	};

} // namespace st::rhi

