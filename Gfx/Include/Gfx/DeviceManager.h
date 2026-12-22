#pragma once

#include <optional>
#include <memory>
#include "Core/Math/glm_config.h"
#include "Core/Common.h"
#include "RHI/Format.h"
#include "RHI/Framebuffer.h"
#include "Gfx/ViewportSwapChain.h"
#include "Gfx/MouseState.h"
#include "Gfx/DisplaySettings.h"

struct SDL_Window;

namespace alm::gfx
{
    class ShaderFactory;
    class DataUploader;
    class TextureCache;
    class CommonResources;
    class UploadBuffer;
    class GpuSceneBuffers;
    class RenderView;
    class MaterialManager;
    class DisplaySettings;
}

namespace alm::rhi
{
    class Device;
    class ITexture;
}

namespace alm::gfx
{

enum class GraphicsAPI : uint8_t
{
    D3D12
};

struct AdapterInfo
{
    typedef std::array<uint8_t, 16> UUID;
    typedef std::array<uint8_t, 8> LUID;

    std::string name;
    uint32_t vendorID = 0;
    uint32_t deviceID = 0;
    uint64_t dedicatedVideoMemory = 0;
    
    bool softwareAdapter = false;
    bool headless = false;

    std::optional<UUID> uuid;
    std::optional<LUID> luid;
};

class DeviceManager : alm::noncopyable_nonmovable
{
public:

    enum InitResult
    {
        Succeeded,
        BindlessNotSupported,
        GPUDrivenNotSupported,
        RayTracingNotSupported,
        GenericError
    };

    struct DeviceParams
    {
        SDL_Window* WindowHandle = nullptr;

        bool StartMaximized = false;        // ignores backbuffer width/height to be monitor size
        bool StartFullscreen = false;
        bool StartBorderless = false;

        bool DebugRuntime = false;
        bool GPUValidation = false;
        bool WarningsAsErrors = false;
        bool EnableDRED = false;

        bool VSyncEnabled = false;
        int FPSCap = 0;

        bool ShadersDebug = false;
        bool GPUDriven = true;
		bool GlobalIllumination = false;

        bool EnableComputeQueue = true;
        bool EnableCopyQueue = true;

        int SwapChainSampleCount = 1;
        int SwapChainSampleQuality = 0;
        int SwapChainBufferCount = 3;
        // Format can be forced setting it here. If UNKNOWN then will be set
        // automatically to SRGBA8_UNORM (sdr), R10G10B10A2_UNORM (hdr) or RGBA16_FLOAT (hdr scRGB)
        alm::rhi::Format SwapChainFormat = alm::rhi::Format::UNKNOWN;
        bool scRGB = false;     // Prefer FP16 scRGB over HDR10 when HDR is available.
                                // Only works if SwapChainFormat is UNKNOWN.
        bool ForceSDR = false;  // Force SDR. Only works if SwapChainFormat is set to UNKNOWN.

        uint32_t RefreshRate = 0;           // 0 forces the native display's refresh rate

        int AdapterIndex = -1;              // -1 Get default adapter (first in the list)
    };

    struct RenderResult
    {
        float cpuIdleMs;
    };

public:

    static DeviceManager* Create(alm::gfx::GraphicsAPI api);

    virtual ~DeviceManager();

    InitResult Init(const DeviceParams& params);
    void Shutdown();

    void Update();

    virtual bool ResizeSwapChain() = 0;

    virtual bool EnumerateAdapters(std::vector<AdapterInfo>& outAdapters) = 0;

    // Begin frame checks for the completion of the next frame index and waits for it if needed
    // It does not update frameCount. That is done after present.
    // Returns the frame index completed.
    virtual uint64_t BeginFrame(uint32_t* opt_microSec = nullptr) = 0;
    virtual bool Present(uint32_t* opt_microSec = nullptr) = 0;

    virtual void ReportLiveObjects() = 0;

    virtual glm::ivec2 GetWindowDimensions() const = 0;
    
    alm::rhi::FramebufferHandle GetCurrentFramebuffer();
    virtual alm::rhi::FramebufferHandle GetViewportCurrentFramebuffer(ViewportSwapChainId id) = 0;

    virtual uint32_t GetCurrentBackBufferIndex() const = 0;
    virtual uint32_t GetViewportCurrentBackBufferIndex(ViewportSwapChainId id) = 0;

    virtual alm::rhi::TextureHandle GetCurrentBackBuffer() = 0;
    virtual alm::rhi::TextureHandle GetBackBuffer(uint32_t index) = 0;

    virtual ViewportSwapChainId CreateViewportSwapChain(const ViewportSwapChainInitParams& initParams, const std::string& debugName) = 0;
    virtual bool ResizeViewportSwapChain(ViewportSwapChainId id) = 0;
    virtual void DestroyViewportSwapChain(ViewportSwapChainId id) = 0;
    
    bool IsWindowVisible() const { return m_WindowVisible; }

    // Returns <true, oldSize> if window size has changed, else returns <false, currentSize>
    // New window size can be obtained calling GetWindowDimensions
    std::pair<bool, uint2> UpdateWindowSize();

    RenderResult Render(float totalSec, float elapsedSec, gfx::MouseState mouseState);

    void RegisterRenderView(alm::weak<alm::gfx::RenderView> renderView);
    void UnregisterRenderView(alm::weak<alm::gfx::RenderView> renderView);

    alm::gfx::ShaderFactory*        GetShaderFactory()          { return m_ShaderFactory.get(); }
    alm::gfx::DataUploader*         GetDataUploader()           { return m_DataUploader.get(); }
    alm::gfx::TextureCache*         GetTextureCache()           { return m_TextureCache.get(); }
    alm::gfx::MaterialManager*      GetMaterialManager()        { return m_MaterialManager.get(); }
    alm::gfx::CommonResources*      GetCommonResources()        { return m_CommonResources.get(); }
    alm::gfx::UploadBuffer*         GetUploadBuffer()           { return m_UploadBuffer.get(); }
    alm::gfx::GpuSceneBuffers*      GetGpuSceneBuffers()        { return m_GpuSceneBuffers.get(); }
    alm::gfx::DisplaySettings*      GetDisplaySettings()        { return m_DisplaySettings.get(); }

    uint32_t GetFramesInFlightCount() const { return m_SwapChainFramebuffers.size(); }
    uint64_t GetFrameIndex() const { return m_FrameIndex; }
    uint32_t GetFrameModuleIndex() const;

    virtual const std::string& GetBackEndHWName() const = 0;

    float GetGPUFrameTime(); // Millisec

    bool GPUDrivenEnabled() const;
	bool GlobalIlluminationEnabled() const { return m_DeviceParams.GlobalIllumination; }

    alm::rhi::Device* GetDevice() { return m_Device.get(); }

protected:

    DeviceParams m_DeviceParams;

    // Starts with one to avoid potential issues
    // To be updated by backend implementations
    uint64_t m_FrameIndex = 1;

    std::vector<alm::rhi::FramebufferOwner> m_SwapChainFramebuffers;

    uint32_t m_BackBufferWidth = 0;
    uint32_t m_BackBufferHeight = 0;
    bool m_WindowVisible = true;

    std::unique_ptr<alm::rhi::Device> m_Device;

    struct InternalInitResult
    {
        InitResult Result;
        DisplayColorCaps ColorCaps;
        rhi::ColorSpace ColorSpace;
    };

protected:

    DeviceManager();

    virtual InternalInitResult InternalInit(const DeviceParams& params) = 0;
    virtual void InternalShutdown() = 0;

private:

    std::unique_ptr<alm::gfx::ShaderFactory> m_ShaderFactory;
    std::unique_ptr<alm::gfx::DataUploader> m_DataUploader;
    std::unique_ptr<alm::gfx::TextureCache> m_TextureCache;
    std::unique_ptr<alm::gfx::MaterialManager> m_MaterialManager;
    std::unique_ptr<alm::gfx::CommonResources> m_CommonResources;
    std::unique_ptr<alm::gfx::UploadBuffer> m_UploadBuffer;
    std::unique_ptr<alm::gfx::GpuSceneBuffers> m_GpuSceneBuffers;
    std::unique_ptr<alm::gfx::DisplaySettings> m_DisplaySettings;

    alm::unique_vector<alm::weak<RenderView>> m_RenderViews;

    // Begin & End command lists
    std::vector<rhi::CommandListOwner> m_BeginCommandLists;
    std::vector<rhi::CommandListOwner> m_EndCommandLists;
};

} // namespace st::graphics