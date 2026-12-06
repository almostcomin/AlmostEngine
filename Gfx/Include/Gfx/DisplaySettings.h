#pragma once

#include <SDL3/SDL.h>
#include "RHI/Format.h"

namespace alm::gfx
{
    struct DisplayInfo
    {
        SDL_DisplayID ID = 0;
        std::string Name;

        SDL_Rect Bounds = {};
        SDL_Rect UsableBounds = {};

        int Width = 0;
        int Height = 0;
        float RefreshRate = 0.0f;
        float ContentScale = 1.0f;

        bool IsPrimary = false;
    };

    struct DisplayColorCaps
    {
        bool HDR = false;
        float MinLuminanceNits = 0.f;
        float MaxLuminanceNits = 100.f;
        float MaxFullFrameLuminanceNits = 100.f;
        float2 WhitePoint = { 0.3127f, 0.3290f };  // D65
    };

    class DisplaySettings
    {
    public:

        DisplaySettings(SDL_Window* windowHandle, const DisplayColorCaps& caps, rhi::ColorSpace colorSpace);
        ~DisplaySettings() = default;

        static std::vector<DisplayInfo> EnumerateDisplays();

        const DisplayInfo& GetInfo() const              { return m_Info; }
        const DisplayColorCaps& GetColorCaps() const    { return m_ColorCaps; }
        rhi::ColorSpace GetColorSpace() const           { return m_ColorSpace; }

        float GetPaperWhiteNits() const                 { return m_PaperWhiteNits; }
        void SetPaperWhiteNits(float nits)              { m_PaperWhiteNits = nits; }

        // To be called by DeviceManager
        void Refresh(const DisplayColorCaps& caps, rhi::ColorSpace colorSpace);

    private:

        SDL_Window* m_WindowHandle = nullptr;

        DisplayInfo m_Info;
        DisplayColorCaps m_ColorCaps;
        rhi::ColorSpace m_ColorSpace;
        float m_PaperWhiteNits = 203.f;
    };

} // namespace alm::gfx