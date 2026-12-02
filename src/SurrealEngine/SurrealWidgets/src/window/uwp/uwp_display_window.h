#pragma once

#include "surrealwidgets/window/window.h"

#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.Graphics.Display.h>
#include <winrt/Windows.Gaming.Input.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/base.h>

#include <memory>
#include <vector>

// Native handle handed to the render device. Carries the CoreWindow as an ABI
// pointer so D3D11RenderDevice can create a swap chain with
// CreateSwapChainForCoreWindow (see D3D11RenderDevice::SetUwpCoreWindow).
class UwpNativeHandle
{
public:
	void* coreWindow = nullptr;
};

class UwpDisplayWindow : public DisplayWindow
{
public:
	UwpDisplayWindow(DisplayWindowHost* windowHost, WidgetType type, RenderAPI renderAPI);
	~UwpDisplayWindow() override;

	void SetWindowTitle(const std::string& text) override;
	void SetWindowIcon(const std::vector<std::shared_ptr<Image>>& images) override;
	void Show() override;
	void ShowFullscreen() override;
	void ShowMaximized() override;
	void ShowMinimized() override;
	void ShowNormal() override;
	void SetWindowResizable(bool enable) override;
	void SetWindowMinSize(int width, int height) override;
	void SetWindowMaxSize(int width, int height) override;
	bool IsWindowFullscreen() override;
	void Hide() override;
	void Activate() override;
	void ShowCursor(bool enable) override;
	void LockKeyboard() override;
	void UnlockKeyboard() override;
	void LockCursor() override;
	void UnlockCursor() override;
	void CaptureMouse() override;
	void ReleaseMouseCapture() override;
	void Update() override;
	// Polled by the backend every frame: gamepad, key edges and mouse deltas.
	void PollInput();
	bool GetKeyState(InputKey key) override;

	void SetClientFrame(const Rect& box) override;
	Rect GetClientFrame() const override;

	void SetCursor(StandardCursor cursor, std::shared_ptr<CustomCursor> custom) override;

	Size GetClientSize() const override;
	int GetPixelWidth() const override;
	int GetPixelHeight() const override;
	double GetDpiScale() const override;

	Point MapFromGlobal(const Point& pos) const override;
	Point MapToGlobal(const Point& pos) const override;

	void SetBorderColor(uint32_t rgba8) override;
	void SetCaptionColor(uint32_t rgba8) override;
	void SetCaptionTextColor(uint32_t rgba8) override;

	void PresentBitmap(int width, int height, const uint32_t* pixels) override;

	std::string GetClipboardText() override;
	void SetClipboardText(const std::string& text) override;

	void* GetNativeHandle() override;

	std::vector<std::string> GetVulkanInstanceExtensions() override;
	VkSurfaceKHR CreateVulkanSurface(VkInstance instance) override;

private:
	void UpdateSizeFromWindow();
	void HookWindowEvents();
	void UpdateGamepad();

	DisplayWindowHost* Host = nullptr;
	RenderAPI Api = RenderAPI::Unspecified;

	winrt::Windows::UI::Core::CoreWindow Window{ nullptr };
	UwpNativeHandle Handle;

	winrt::event_token ActivatedToken;
	winrt::event_token ClosedToken;
	winrt::event_token SizeChangedToken;
	winrt::event_token KeyDownToken;
	winrt::event_token KeyUpToken;
	winrt::event_token CharToken;
	winrt::event_token PointerMovedToken;
	winrt::event_token PointerPressedToken;
	winrt::event_token PointerReleasedToken;
	winrt::event_token PointerWheelToken;
	winrt::event_token PointerExitedToken;

	std::vector<bool> PrevKeyDown;

	// Xbox controllers are not part of CoreWindow's key state, so the pad is polled here
	// and handed to the engine as a snapshot (see ConsoleGamepad::Poll).
	winrt::Windows::Gaming::Input::Gamepad Pad{ nullptr };

	bool Visible = false;
	bool Fullscreen = false;
	bool CursorVisible = true;
	bool KeyboardLocked = false;
	bool CursorLocked = false;

	int Width = 0;
	int Height = 0;
	Rect ClientFrame = { 0.0f, 0.0f, 0.0f, 0.0f };
	std::string Title;
};

class UwpDisplayBackend : public DisplayBackend
{
public:
	static std::unique_ptr<DisplayBackend> TryCreate();

	bool IsUwp() { return true; }

	std::unique_ptr<DisplayWindow> Create(DisplayWindowHost* windowHost, WidgetType type, DisplayWindow* owner, RenderAPI renderAPI) override;
	void ProcessEvents() override;
	void RunLoop() override;
	void ExitLoop() override;

	void* StartTimer(int timeoutMilliseconds, std::function<void()> onTimer) override;
	void StopTimer(void* timerID) override;

	Size GetScreenSize() override;

private:
	bool ExitRequested = false;
};
