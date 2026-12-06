#include "Gfx/GfxPCH.h"
#include "Gfx/DisplaySettings.h"

static alm::gfx::DisplayInfo DisplayInfoFromDisplayID(SDL_DisplayID displayID)
{
	const SDL_DisplayID primaryDisplay = SDL_GetPrimaryDisplay();

	alm::gfx::DisplayInfo info;
	info.ID = displayID;
	info.IsPrimary = (displayID == primaryDisplay);

	if (const char* name = SDL_GetDisplayName(displayID))
		info.Name = name;

	SDL_GetDisplayBounds(displayID, &info.Bounds);
	SDL_GetDisplayUsableBounds(displayID, &info.UsableBounds);

	info.ContentScale = SDL_GetDisplayContentScale(displayID);

	if (const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(displayID))
	{
		info.Width = mode->w;
		info.Height = mode->h;
		info.RefreshRate = mode->refresh_rate;
	}

	return info;
}

std::vector<alm::gfx::DisplayInfo> alm::gfx::DisplaySettings::EnumerateDisplays()
{
	std::vector<DisplayInfo> result;

	int count = 0;
	SDL_DisplayID* displays = SDL_GetDisplays(&count);

	if (!displays)
	{
		LOG_ERROR("Failed to enumerate displays: %s", SDL_GetError());
		return result;
	}

	const SDL_DisplayID primaryDisplay = SDL_GetPrimaryDisplay();

	result.reserve(count);
	for (int i = 0; i < count; ++i)
	{
		result.push_back(DisplayInfoFromDisplayID(displays[i]));
	}

	SDL_free(displays);

	return result;
}

alm::gfx::DisplaySettings::DisplaySettings(SDL_Window* windowHandle, const DisplayColorCaps& caps, rhi::ColorSpace colorSpace) :
	m_WindowHandle{ windowHandle }
{
	Refresh(caps, colorSpace);
}

void alm::gfx::DisplaySettings::Refresh(const DisplayColorCaps& caps, rhi::ColorSpace colorSpace)
{
	m_ColorCaps = caps;
	m_ColorSpace = colorSpace;

	SDL_DisplayID currentDisplayID = SDL_GetDisplayForWindow(m_WindowHandle);
	if (m_Info.ID != currentDisplayID)
	{
		m_Info = DisplayInfoFromDisplayID(currentDisplayID);
	}
}