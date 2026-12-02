#include "uwp_display_window.h"
#include "UI/ConsoleMenu/ConsoleGamepad.h"

#if defined(SURREAL_CONSOLE)
// Engine headers assume Precomp.h, so the D3D11 device is reached through a shim.
extern "C" void SurrealSetUwpCoreWindow(IUnknown* coreWindow);
extern "C" void SurrealStageLog(const char* msg);
#define PADLOG(msg) SurrealStageLog(msg)
#else
#define PADLOG(msg) ((void)0)
#endif

// The engine pumps the display backend, and the backend pumps the dispatcher; nothing
// calls Update() on its own. The window with input to poll is therefore tracked here,
// because without it the game never sees a key or a gamepad button at all.
static UwpDisplayWindow* g_activeWindow = nullptr;

#include <winrt/Windows.System.h>
#include <winrt/Windows.System.Threading.h>

#include <chrono>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>

namespace
{
	// Rumble the engine asked for. The pad object lives in this file, so the engine only
	// passes motor speeds and they are applied while polling; Windows.Gaming.Input keeps
	// the motors at their last value, which is why they are also zeroed explicitly when
	// the pad goes away.
	double PendingVibrationLeft = 0.0;
	double PendingVibrationRight = 0.0;
	// Last value handed to the pad. The getter is not read back: it is a cross-apartment
	// call, and polling it every frame while the engine decays a rumble is pure overhead.
	double AppliedVibrationLeft = -1.0;
	double AppliedVibrationRight = -1.0;

	void ApplyPadVibration(winrt::Windows::Gaming::Input::Gamepad const& pad)
	{
		if (AppliedVibrationLeft == PendingVibrationLeft && AppliedVibrationRight == PendingVibrationRight)
			return;

		try
		{
			winrt::Windows::Gaming::Input::GamepadVibration vibration = {};
			vibration.LeftMotor = PendingVibrationLeft;
			vibration.RightMotor = PendingVibrationRight;
			pad.Vibration(vibration);
			AppliedVibrationLeft = PendingVibrationLeft;
			AppliedVibrationRight = PendingVibrationRight;
		}
		catch (...)
		{
			// A failed write must never take the input poll down with it.
			AppliedVibrationLeft = -1.0;
			AppliedVibrationRight = -1.0;
		}
	}

	void StopPadVibration(winrt::Windows::Gaming::Input::Gamepad const& pad)
	{
		PendingVibrationLeft = 0.0;
		PendingVibrationRight = 0.0;
		try
		{
			winrt::Windows::Gaming::Input::GamepadVibration vibration = {};
			vibration.LeftMotor = 0.0;
			vibration.RightMotor = 0.0;
			pad.Vibration(vibration);
			AppliedVibrationLeft = 0.0;
			AppliedVibrationRight = 0.0;
		}
		catch (...)
		{
			// The pad was pulled; the motors stop on their own when it disconnects.
		}
	}
}

extern "C" void SurrealSetUwpVibration(float left, float right)
{
	PendingVibrationLeft = left < 0.0f ? 0.0 : (left > 1.0f ? 1.0 : (double)left);
	PendingVibrationRight = right < 0.0f ? 0.0 : (right > 1.0f ? 1.0 : (double)right);
}

using namespace winrt::Windows::UI::Core;
using namespace winrt::Windows::Graphics::Display;
using namespace winrt::Windows::System;
using namespace winrt::Windows::System::Threading;

namespace
{
	std::string utf8_from_codepoint(uint32_t cp)
	{
		std::string out;
		if (cp < 0x80)
		{
			out += (char)cp;
		}
		else if (cp < 0x800)
		{
			out += (char)(0xC0 | (cp >> 6));
			out += (char)(0x80 | (cp & 0x3F));
		}
		else if (cp < 0x10000)
		{
			out += (char)(0xE0 | (cp >> 12));
			out += (char)(0x80 | ((cp >> 6) & 0x3F));
			out += (char)(0x80 | (cp & 0x3F));
		}
		else
		{
			out += (char)(0xF0 | (cp >> 18));
			out += (char)(0x80 | ((cp >> 12) & 0x3F));
			out += (char)(0x80 | ((cp >> 6) & 0x3F));
			out += (char)(0x80 | (cp & 0x3F));
		}
		return out;
	}

	// C++/WinRT objects delete operator new, so the opaque timer id owns a
	// small holder rather than a WinRT object directly.
	struct UwpTimerHandle
	{
		ThreadPoolTimer timer{ nullptr };
	};

	// One-shot timers, keyed by the opaque id handed back to the widget layer.
	std::map<void*, ThreadPoolTimer>& timers()
	{
		static std::map<void*, ThreadPoolTimer> t;
		return t;
	}
}

UwpDisplayWindow::UwpDisplayWindow(DisplayWindowHost* windowHost, WidgetType type, RenderAPI renderAPI) : Host(windowHost), Api(renderAPI)
{
	Window = CoreWindow::GetForCurrentThread();
	if (!Window)
		Window = CoreWindow::GetForCurrentThread(); // shell supplies it on the UI thread

	if (!Window)
		throw std::runtime_error("UwpDisplayWindow: no CoreWindow on this thread");

	Handle.coreWindow = winrt::get_abi(Window);
#if defined(SURREAL_CONSOLE)
	// The D3D11 device swaps for the shell-owned CoreWindow instead of an HWND.
	SurrealSetUwpCoreWindow(reinterpret_cast<IUnknown*>(Handle.coreWindow));
#endif

	HookWindowEvents();
	UpdateSizeFromWindow();
	g_activeWindow = this;

	// Unreal needs a real pixel size before the render device is created.
	if (Width <= 0) Width = 1280;
	if (Height <= 0) Height = 720;

	ClientFrame = Rect(0.0, 0.0, (double)Width, (double)Height);
}

UwpDisplayWindow::~UwpDisplayWindow()
{
	// Input is polled, so there are no event tokens to revoke.
	if (g_activeWindow == this)
		g_activeWindow = nullptr;

	// Leave the controller quiet: the motors otherwise keep their last speed.
	if (Pad)
	{
		StopPadVibration(Pad);
		Pad = nullptr;
	}
}

void UwpDisplayWindow::UpdateSizeFromWindow()
{
	auto display = DisplayInformation::GetForCurrentView();
	int w = (int)(Window.Bounds().Width * display.LogicalDpi() / 96.0f);
	int h = (int)(Window.Bounds().Height * display.LogicalDpi() / 96.0f);
	if (w > 0 && h > 0)
	{
		Width = w;
		Height = h;
	}
}

void UwpDisplayWindow::HookWindowEvents()
{
	// C++/WinRT delegate constructors are not linkable in this translation unit, so input
	// is polled from CoreWindow state in Update() instead of pushed by events.
	PrevKeyDown.assign(256, false);
}

void UwpDisplayWindow::SetWindowTitle(const std::string& text)
{
	Title = text;
}

void UwpDisplayWindow::SetWindowIcon(const std::vector<std::shared_ptr<Image>>& images)
{
	(void)images;
}

void UwpDisplayWindow::Show()
{
	Visible = true;
	if (Window) Window.Activate();
}

void UwpDisplayWindow::ShowFullscreen()
{
	Fullscreen = true;
	Show();
}

void UwpDisplayWindow::ShowMaximized()
{
	if (Window) Window.Activate();
}

void UwpDisplayWindow::ShowMinimized()
{
}

void UwpDisplayWindow::ShowNormal()
{
	Fullscreen = false;
}

void UwpDisplayWindow::SetWindowResizable(bool enable)
{
	(void)enable;
}

void UwpDisplayWindow::SetWindowMinSize(int width, int height)
{
	(void)width; (void)height;
}

void UwpDisplayWindow::SetWindowMaxSize(int width, int height)
{
	(void)width; (void)height;
}

bool UwpDisplayWindow::IsWindowFullscreen()
{
	return Fullscreen;
}

void UwpDisplayWindow::Hide()
{
	Visible = false;
}

void UwpDisplayWindow::Activate()
{
	if (Window) Window.Activate();
}

void UwpDisplayWindow::ShowCursor(bool enable)
{
	CursorVisible = enable;
	if (Window) Window.PointerCursor(enable ? CoreCursor(CoreCursorType::Arrow, 0) : nullptr);
}

void UwpDisplayWindow::LockKeyboard()
{
	KeyboardLocked = true;
}

void UwpDisplayWindow::UnlockKeyboard()
{
	KeyboardLocked = false;
}

void UwpDisplayWindow::LockCursor()
{
	CursorLocked = true;
}

void UwpDisplayWindow::UnlockCursor()
{
	CursorLocked = false;
}

void UwpDisplayWindow::CaptureMouse()
{
	if (Window) Window.PointerCaptureLost(nullptr);
}

void UwpDisplayWindow::ReleaseMouseCapture()
{
}

void UwpDisplayWindow::UpdateGamepad()
{
	using namespace winrt::Windows::Gaming::Input;

	if (!Pad)
	{
		auto pads = Gamepad::Gamepads();
		if (pads.Size() == 0)
		{
			static bool loggedNone = false;
			if (!loggedNone)
			{
				loggedNone = true;
				PADLOG("pad: no gamepads visible");
				SurrealSetUwpGamepad(nullptr);
			}
			PendingVibrationLeft = 0.0;
			PendingVibrationRight = 0.0;
			return;
		}
		Pad = pads.GetAt(0);
		PADLOG("pad: attached");
	}

	GamepadReading reading = {};
	try
	{
		reading = Pad.GetCurrentReading();
	}
	catch (...)
	{
		StopPadVibration(Pad);
		Pad = nullptr;
		SurrealSetUwpGamepad(nullptr);
		PADLOG("pad: read failed, detaching");
		return;
	}

	ApplyPadVibration(Pad);

	auto pressed = [&](GamepadButtons button) { return (reading.Buttons & button) == button; };

	// The engine's own gamepad path cannot use XInput inside an AppContainer, so the pad is
	// handed over as one snapshot per frame rather than turned into fake key presses. That
	// keeps movement analog and lets the pause menu read the same state as the game.
	SurrealGamepadSnapshot snapshot;
	snapshot.LeftX = reading.LeftThumbstickX;
	snapshot.LeftY = reading.LeftThumbstickY;
	snapshot.RightX = reading.RightThumbstickX;
	snapshot.RightY = reading.RightThumbstickY;
	snapshot.LeftTrigger = reading.LeftTrigger;
	snapshot.RightTrigger = reading.RightTrigger;

	uint32_t buttons = 0;
	if (pressed(GamepadButtons::A)) buttons |= SurrealPad_A;
	if (pressed(GamepadButtons::B)) buttons |= SurrealPad_B;
	if (pressed(GamepadButtons::X)) buttons |= SurrealPad_X;
	if (pressed(GamepadButtons::Y)) buttons |= SurrealPad_Y;
	if (pressed(GamepadButtons::LeftShoulder)) buttons |= SurrealPad_LeftShoulder;
	if (pressed(GamepadButtons::RightShoulder)) buttons |= SurrealPad_RightShoulder;
	if (pressed(GamepadButtons::Menu)) buttons |= SurrealPad_Start;
	if (pressed(GamepadButtons::View)) buttons |= SurrealPad_Back;
	if (pressed(GamepadButtons::DPadUp)) buttons |= SurrealPad_DPadUp;
	if (pressed(GamepadButtons::DPadDown)) buttons |= SurrealPad_DPadDown;
	if (pressed(GamepadButtons::DPadLeft)) buttons |= SurrealPad_DPadLeft;
	if (pressed(GamepadButtons::DPadRight)) buttons |= SurrealPad_DPadRight;
	snapshot.Buttons = buttons;

	SurrealSetUwpGamepad(&snapshot);

	static uint32_t prevButtons = 0;
	if ((buttons & SurrealPad_Start) && !(prevButtons & SurrealPad_Start))
		PADLOG("pad: Start pressed");
	prevButtons = buttons;
}

void UwpDisplayWindow::PollInput()
{
	if (!Window)
		return;

	UpdateGamepad();

	// Key edges: the engine polls GetKeyState() directly, while the widget layer and the
	// engine's key handlers need down/up notifications, so those are synthesised from the
	// polled state. This has to run every frame - the backend calls it from ProcessEvents,
	// the only loop the engine actually pumps.
	for (int vk = 0; vk < 256; vk++)
	{
		bool down = GetKeyState((InputKey)vk);
		if (down != PrevKeyDown[vk])
		{
			PrevKeyDown[vk] = down;

			// Edge for the log, but on the console the pad path above is the only input
			// source. The shell also synthesises keyboard events for gamepad input (A
			// arrives as Enter, B as Escape), and forwarding those delivered every button
			// twice - an A press both jumped and used the translator sitting in the first
			// inventory slot. Traced, but not delivered.
			char msg[48];
			snprintf(msg, sizeof(msg), "kbd: vk 0x%02X %s (not forwarded)", vk, down ? "down" : "up");
			PADLOG(msg);

#if !defined(SURREAL_CONSOLE)
			if (Host)
			{
				if (down) Host->OnWindowKeyDown((InputKey)vk);
				else Host->OnWindowKeyUp((InputKey)vk);
			}
#endif
		}
	}
}

void UwpDisplayWindow::Update()
{
	if (!Window)
		return;

	PollInput();

	int oldWidth = Width;
	int oldHeight = Height;
	UpdateSizeFromWindow();
	if (Width != oldWidth || Height != oldHeight)
	{
		ClientFrame = Rect(0.0, 0.0, (double)Width, (double)Height);
		if (Host) Host->OnWindowGeometryChanged();
	}

	if (Host) Host->OnWindowPaint();
}

bool UwpDisplayWindow::GetKeyState(InputKey key)
{
	if (!Window) return false;
	auto state = Window.GetKeyState((winrt::Windows::System::VirtualKey)(uint32_t)key);
	return (state & CoreVirtualKeyStates::Down) == CoreVirtualKeyStates::Down;
}

void UwpDisplayWindow::SetClientFrame(const Rect& box)
{
	ClientFrame = box;
}

Rect UwpDisplayWindow::GetClientFrame() const
{
	return ClientFrame;
}

void UwpDisplayWindow::SetCursor(StandardCursor cursor, std::shared_ptr<CustomCursor> custom)
{
	(void)custom;
	if (!Window) return;

	CoreCursorType type = CoreCursorType::Arrow;
	switch (cursor)
	{
	case StandardCursor::cross: type = CoreCursorType::Cross; break;
	case StandardCursor::hand: type = CoreCursorType::Hand; break;
	case StandardCursor::ibeam: type = CoreCursorType::IBeam; break;
	case StandardCursor::wait: type = CoreCursorType::Wait; break;
	case StandardCursor::no: type = CoreCursorType::UniversalNo; break;
	case StandardCursor::size_ns: type = CoreCursorType::SizeNorthSouth; break;
	case StandardCursor::size_we: type = CoreCursorType::SizeWestEast; break;
	default: type = CoreCursorType::Arrow; break;
	}
	Window.PointerCursor(CoreCursor(type, 0));
}

Size UwpDisplayWindow::GetClientSize() const
{
	return Size((double)Width, (double)Height);
}

int UwpDisplayWindow::GetPixelWidth() const
{
	return Width;
}

int UwpDisplayWindow::GetPixelHeight() const
{
	return Height;
}

double UwpDisplayWindow::GetDpiScale() const
{
	auto display = DisplayInformation::GetForCurrentView();
	return display.LogicalDpi() / 96.0;
}

Point UwpDisplayWindow::MapFromGlobal(const Point& pos) const
{
	return pos;
}

Point UwpDisplayWindow::MapToGlobal(const Point& pos) const
{
	return pos;
}

void UwpDisplayWindow::SetBorderColor(uint32_t rgba8)
{
	(void)rgba8;
}

void UwpDisplayWindow::SetCaptionColor(uint32_t rgba8)
{
	(void)rgba8;
}

void UwpDisplayWindow::SetCaptionTextColor(uint32_t rgba8)
{
	(void)rgba8;
}

void UwpDisplayWindow::PresentBitmap(int width, int height, const uint32_t* pixels)
{
	// Bitmap (software) presentation is not used on this backend: the game runs
	// through RenderAPI::D3D11, which presents via the swap chain directly.
	(void)width; (void)height; (void)pixels;
}

std::string UwpDisplayWindow::GetClipboardText()
{
	return {};
}

void UwpDisplayWindow::SetClipboardText(const std::string& text)
{
	(void)text;
}

void* UwpDisplayWindow::GetNativeHandle()
{
	return &Handle;
}

std::vector<std::string> UwpDisplayWindow::GetVulkanInstanceExtensions()
{
	return {};
}

VkSurfaceKHR UwpDisplayWindow::CreateVulkanSurface(VkInstance instance)
{
	(void)instance;
	throw std::runtime_error("Vulkan is not available on UWP; use RenderAPI::D3D11");
}

// ---------------------------------------------------------------- backend ---

std::unique_ptr<DisplayBackend> DisplayBackend::TryCreateUwp()
{
	return UwpDisplayBackend::TryCreate();
}

std::unique_ptr<DisplayBackend> UwpDisplayBackend::TryCreate()
{
	if (!CoreWindow::GetForCurrentThread())
		return nullptr;
	return std::make_unique<UwpDisplayBackend>();
}

std::unique_ptr<DisplayWindow> UwpDisplayBackend::Create(DisplayWindowHost* windowHost, WidgetType type, DisplayWindow* owner, RenderAPI renderAPI)
{
	(void)owner;
	return std::make_unique<UwpDisplayWindow>(windowHost, type, renderAPI);
}

void UwpDisplayBackend::ProcessEvents()
{
	auto window = CoreWindow::GetForCurrentThread();
	if (window)
		window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);

	// Input has no event source of its own here: gamepad state and key edges are only
	// observed when the window is polled, once per frame.
	if (g_activeWindow)
		g_activeWindow->PollInput();
}

void UwpDisplayBackend::RunLoop()
{
	// The UWP framework owns the message pump: the shell calls into the app's
	// IFrameworkView::Run, which drives CoreApplication. The engine's own loop
	// therefore only needs to keep servicing the dispatcher until it exits.
	auto window = CoreWindow::GetForCurrentThread();
	while (!ExitRequested && window)
	{
		window.Dispatcher().ProcessEvents(CoreProcessEventsOption::ProcessAllIfPresent);
		if (g_activeWindow)
			g_activeWindow->PollInput();
	}
}

void UwpDisplayBackend::ExitLoop()
{
	ExitRequested = true;
}

void* UwpDisplayBackend::StartTimer(int timeoutMilliseconds, std::function<void()> onTimer)
{
	// UWP apps have no DispatcherQueue on the UI thread, so one-shot timers come
	// from the thread pool. Handlers therefore fire off the UI thread.
	auto timer = ThreadPoolTimer::CreateTimer(
		TimerElapsedHandler([onTimer](ThreadPoolTimer const&) { onTimer(); }),
		std::chrono::milliseconds(timeoutMilliseconds));

	auto holder = new UwpTimerHandle{ timer };
	timers().emplace(holder, timer);
	return holder;
}

void UwpDisplayBackend::StopTimer(void* timerID)
{
	if (!timerID) return;
	auto it = timers().find(timerID);
	if (it != timers().end())
	{
		it->second.Cancel();
		timers().erase(it);
	}
	delete static_cast<UwpTimerHandle*>(timerID);
}

Size UwpDisplayBackend::GetScreenSize()
{
	auto display = DisplayInformation::GetForCurrentView();
	return Size((double)display.ScreenWidthInRawPixels(), (double)display.ScreenHeightInRawPixels());
}

// DisplayWindow's platform-neutral statics live in window.cpp; this backend
// only supplies the DisplayBackend implementation they dispatch to.

