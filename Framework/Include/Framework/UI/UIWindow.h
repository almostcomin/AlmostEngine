#pragma once

#include <imgui/imgui.h>

namespace alm::fw
{

class FrameworkUI;

// Base class of the FrameworkUI windows (Settings, World Outliner, Statistics, ...).
// Each window class owns its local UI state (filters, selections, view caches) as
// member variables, instead of everything living in the FrameworkUI class. Windows
// are owned and built every frame by FrameworkUI; those shown in the "View" menu
// are auto-registered there, along with their open hotkey.
class UIWindow
{
public:

	virtual ~UIWindow() = default;

	// Window title: ImGui::Begin() name and "View" menu entry label.
	virtual const char* GetName() const = 0;

	// Hotkey that opens (not toggles) the window, or ImGuiKey_None.
	virtual ImGuiKeyChord GetOpenHotkey() const { return ImGuiKey_None; }

	// Whether the window is listed in the "View" menu. Secondary windows (the
	// stats graphs, the luminance histogram) are opened from other windows instead.
	virtual bool ShowInViewMenu() const { return true; }

	// Draws the window. Implementations keep the usual early-return pattern:
	// if (!m_Open) return; ... if (!BeginUIWindow()) return; ... EndUIWindow();
	virtual void Build() = 0;

	bool IsOpen() const { return m_Open; }

	// Opens or closes the window. Requests focus too (SetFocus) unless focus is
	// false: opening brings the window to the front, and on an already open
	// window it re-raises it.
	void SetOpen(bool open, bool focus = true);

	// Requests focus for the next frame the window is drawn. It is applied inside
	// BeginUIWindow() (not here) because the OS raise requires the viewport,
	// which is only known once the window is being built.
	void SetFocus() { m_WantFocus = true; m_WantRaise = true; }

	void Toggle() { SetOpen(!m_Open); }

protected:

	explicit UIWindow(FrameworkUI& ui) : m_UI(ui) {}

	// Begin()s the window by name with the usual early-out pattern: returns false
	// when the content should be skipped (EndUIWindow() is already handled
	// internally). Consumes pending focus requests on both paths.
	bool BeginUIWindow(const char* titleOverride = nullptr, ImGuiWindowFlags flags = ImGuiWindowFlags_None);

	// Pairs with BeginUIWindow(): must be called once for every successful
	// BeginUIWindow(), after the window content has been submitted.
	void EndUIWindow();

	// Called when the window transitions from closed to open (the World Outliner,
	// for example, expands and scrolls to the selected node).
	virtual void OnOpen() {}

	// Applies pending focus requests: the ImGui-side focus as soon as the window
	// is begun (visible or not), the OS raise once it is visible. See UIWindow.cpp.
	void ConsumeFocusRequest(bool windowVisible);

	FrameworkUI& m_UI;

	bool m_Open = false;
	bool m_WantFocus = false; // ImGui-side focus: title bar highlight + selects the window's docked tab.
	bool m_WantRaise = false; // OS-level raise (SDL_RaiseWindow), applied once the window is visible.
};

} // namespace alm::fw
