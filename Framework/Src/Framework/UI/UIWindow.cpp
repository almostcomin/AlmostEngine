// UIWindow: base class of the FrameworkUI windows. Shared open/focus and
// Begin/End plumbing (the per-window Build() overrides live in their own files).

#include "Framework/FrameworkPCH.h"
#include "Framework/UI/UIWindow.h"

namespace alm::fw
{

void UIWindow::SetOpen(bool open, bool focus)
{
	// NOTE: m_Open is assigned *before* calling OnOpen(): an OnOpen() override
	// may call SetOpen(true) again (e.g. WorldOutlinerWindow::OpenWithSelectedNodeFocus),
	// and it must observe the new state to avoid infinite recursion.
	const bool wasOpen = m_Open;
	m_Open = open;
	if (open && !wasOpen)
		OnOpen();
	if (focus)
		SetFocus();
}

bool UIWindow::BeginUIWindow(const char* titleOverride, ImGuiWindowFlags flags)
{
	// Begin()s the window by name with the usual early-out pattern: returns false
	// when the content should be skipped. The ImGui-side focus request is consumed
	// on both paths - even when the Begin is skipped (e.g. a non-selected docked
	// tab), focusing the window makes the tab bar select it on the next frame.
	// The OS raise waits until the window is actually visible: raising the OS
	// window of a hidden window would make ImGui's viewport-focus sync re-focus
	// the currently visible tab before the tab bar processes the focus request,
	// and the tab would never switch.
	if (!ImGui::Begin(titleOverride ? titleOverride : GetName(), &m_Open, flags))
	{
		ConsumeFocusRequest(false);
		EndUIWindow();
		return false;
	}
	ConsumeFocusRequest(true);
	return true;
}

void UIWindow::EndUIWindow()
{
	ImGui::End();
}

void UIWindow::ConsumeFocusRequest(bool windowVisible)
{
	// ImGui-side focus (title bar highlight; on docked windows it selects the
	// tab: "Apply NavWindow focus back to the tab bar" in imgui.cpp).
	if (m_WantFocus)
	{
		m_WantFocus = false;
		ImGui::SetWindowFocus();
	}

	// OS-level raise through the platform backend (SDL_RaiseWindow): only once
	// the window is visible, only when it lives in its own OS window
	// (ViewportsEnable), and only when that OS window exists (it is created by
	// UpdatePlatformWindows() after the frame, so a newly floating window is
	// not raisable on its first frame - the OS creates it on top anyway).
	if (windowVisible && m_WantRaise)
	{
		m_WantRaise = false;
		ImGuiViewport* viewport = ImGui::GetWindowViewport();
		if (viewport != ImGui::GetMainViewport() && viewport->PlatformWindowCreated
			&& ImGui::GetPlatformIO().Platform_SetWindowFocus)
		{
			ImGui::GetPlatformIO().Platform_SetWindowFocus(viewport);
		}
	}
}

} // namespace alm::fw
