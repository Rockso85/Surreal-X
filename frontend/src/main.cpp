// Surreal Console Frontend
//
// Deliberately minimal: the app boots straight into Unreal Gold and exits when the
// game exits. There is no launcher menu and no chapter list - "Exit to Dashboard"
// in the in-game menu is the only way out, which on Xbox is the right behaviour.
//
// Deliberately independent of SurrealWidgets: this is the layer that eventually
// becomes the UWP front end, so it only uses Win32 + D3D11 + Direct2D.

#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1.h>
#include <dwrite.h>

#include <cstdio>
#include <string>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace
{
	const wchar_t* kClassName = L"SurrealConsoleFrontend";

	ID3D11Device* g_device = nullptr;
	ID3D11DeviceContext* g_context = nullptr;
	IDXGISwapChain1* g_swapChain = nullptr;
	ID2D1Factory* g_d2dFactory = nullptr;
	ID2D1RenderTarget* g_renderTarget = nullptr;
	ID2D1SolidColorBrush* g_brush = nullptr;
	IDWriteFactory* g_dwriteFactory = nullptr;
	IDWriteTextFormat* g_fmtTitle = nullptr;
	IDWriteTextFormat* g_fmtHint = nullptr;

	HWND g_hwnd = nullptr;
	int g_width = 1920;
	int g_height = 1080;

	std::wstring g_exeDir;
	std::wstring g_gameDir;

	const D2D1_COLOR_F kBackground = { 0.043f, 0.055f, 0.071f, 1.0f };
	const D2D1_COLOR_F kText = { 0.90f, 0.91f, 0.93f, 1.0f };
	const D2D1_COLOR_F kMuted = { 0.45f, 0.49f, 0.55f, 1.0f };
	const D2D1_COLOR_F kAccent = { 0.91f, 0.72f, 0.29f, 1.0f };

	std::wstring ExeDirectory()
	{
		wchar_t path[MAX_PATH];
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		std::wstring full(path);
		size_t pos = full.find_last_of(L"\\/");
		return pos == std::wstring::npos ? L"." : full.substr(0, pos);
	}

	bool FileExists(const std::wstring& path)
	{
		DWORD attr = GetFileAttributesW(path.c_str());
		return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
	}

	std::wstring ReadGameDir()
	{
		std::wstring iniPath = g_exeDir + L"\\frontend.ini";
		wchar_t buffer[MAX_PATH * 2] = {};
		GetPrivateProfileStringW(L"frontend", L"GameDir", L"C:\\Heroic\\Unreal Gold", buffer,
			(DWORD)(sizeof(buffer) / sizeof(wchar_t)), iniPath.c_str());
		return buffer;
	}

	void LoadConfig()
	{
		g_exeDir = ExeDirectory();
		g_gameDir = ReadGameDir();

		// A game folder passed on the command line wins, so the app can be pointed at
		// any install without editing the ini.
		int argc = 0;
		LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
		if (argv)
		{
			if (argc > 1)
				g_gameDir = argv[1];
			LocalFree(argv);
		}
	}

	bool CreateDeviceAndSwapChain()
	{
		DXGI_SWAP_CHAIN_DESC1 desc = {};
		desc.Width = 0;
		desc.Height = 0;
		desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
		desc.BufferCount = 2;
		desc.Scaling = DXGI_SCALING_STRETCH;
		desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
		desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

		UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
		D3D_FEATURE_LEVEL levels[] = { D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0 };
		D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;

		if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, levels, 3,
			D3D11_SDK_VERSION, &g_device, &level, &g_context)))
			return false;

		IDXGIDevice* dxgiDevice = nullptr;
		IDXGIAdapter* adapter = nullptr;
		IDXGIFactory2* factory = nullptr;
		bool ok = false;
		do
		{
			if (FAILED(g_device->QueryInterface(__uuidof(IDXGIDevice), (void**)&dxgiDevice))) break;
			if (FAILED(dxgiDevice->GetParent(__uuidof(IDXGIAdapter), (void**)&adapter))) break;
			if (FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), (void**)&factory))) break;
			if (FAILED(factory->CreateSwapChainForHwnd(g_device, g_hwnd, &desc, nullptr, nullptr, &g_swapChain))) break;
			ok = true;
		} while (false);

		if (factory) factory->Release();
		if (adapter) adapter->Release();
		if (dxgiDevice) dxgiDevice->Release();
		return ok;
	}

	bool CreateTextFormats()
	{
		if (FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), (IUnknown**)&g_dwriteFactory)))
			return false;

		float h = (float)g_height;
		if (FAILED(g_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_LIGHT,
			DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, h * 0.055f, L"en-us", &g_fmtTitle)))
			return false;
		if (FAILED(g_dwriteFactory->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL,
			DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, h * 0.021f, L"en-us", &g_fmtHint)))
			return false;

		g_fmtTitle->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
		g_fmtHint->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
		return true;
	}

	bool CreateRenderTarget()
	{
		IDXGISurface* surface = nullptr;
		if (FAILED(g_swapChain->GetBuffer(0, __uuidof(IDXGISurface), (void**)&surface)))
			return false;

		D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
			D2D1_RENDER_TARGET_TYPE_DEFAULT,
			D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
			96.0f, 96.0f);

		HRESULT hr = g_d2dFactory->CreateDxgiSurfaceRenderTarget(surface, &props, &g_renderTarget);
		surface->Release();
		if (FAILED(hr))
			return false;

		return SUCCEEDED(g_renderTarget->CreateSolidColorBrush(kText, &g_brush));
	}

	void DrawTextAt(const std::wstring& text, IDWriteTextFormat* format, float left, float top, float width, float height, const D2D1_COLOR_F& color)
	{
		g_brush->SetColor(color);
		D2D1_RECT_F rect = D2D1::RectF(left, top, left + width, top + height);
		g_renderTarget->DrawTextW(text.c_str(), (UINT32)text.size(), format, &rect, g_brush);
	}

	// The only thing this app ever draws: a splash while the engine spins up.
	void DrawSplash()
	{
		if (!g_renderTarget)
			return;

		g_renderTarget->BeginDraw();
		g_renderTarget->Clear(kBackground);
		DrawTextAt(L"UNREAL GOLD", g_fmtTitle, 0.0f, g_height * 0.36f, (float)g_width, g_height * 0.10f, kText);
		g_brush->SetColor(kAccent);
		g_renderTarget->FillRectangle(D2D1::RectF(g_width * 0.42f, g_height * 0.47f, g_width * 0.58f, g_height * 0.47f + 3.0f), g_brush);
		DrawTextAt(L"STARTING", g_fmtHint, 0.0f, g_height * 0.52f, (float)g_width, g_height * 0.05f, kMuted);
		g_renderTarget->EndDraw();
		g_swapChain->Present(1, 0);
	}

	// Boot the game with --gamedir only: that is a normal boot, so the game's own
	// intro/flyover plays. Returns when the game exits.
	void RunGame()
	{
		std::wstring exe = g_exeDir + L"\\SurrealEngine.exe";
		if (!FileExists(exe))
		{
			MessageBoxW(g_hwnd, L"SurrealEngine.exe was not found next to the frontend.", L"Unreal Gold", MB_OK | MB_ICONERROR);
			return;
		}

		DrawSplash();

		std::wstring cmd = L"\"" + exe + L"\" --gamedir=\"" + g_gameDir + L"\" --url=Unreal.unr --noentrymap";
		STARTUPINFOW si = { sizeof(si) };
		PROCESS_INFORMATION pi = {};
		std::wstring buffer = cmd;
		buffer.push_back(0);

		if (!CreateProcessW(nullptr, buffer.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
		{
			MessageBoxW(g_hwnd, L"Could not start SurrealEngine.exe.", L"Unreal Gold", MB_OK | MB_ICONERROR);
			return;
		}

		WaitForSingleObject(pi.hProcess, INFINITE);
		CloseHandle(pi.hThread);
		CloseHandle(pi.hProcess);
	}

	LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
	{
		if (msg == WM_DESTROY)
			PostQuitMessage(0);
		// wParam/lParam must be forwarded: WM_NCCREATE needs its CREATESTRUCT,
		// and returning FALSE there makes CreateWindowEx fail with no error set.
		return DefWindowProcW(hwnd, msg, wParam, lParam);
	}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int)
{
	SetProcessDPIAware();
	LoadConfig();

	WNDCLASSEXW wc = { sizeof(wc) };
	wc.style = CS_HREDRAW | CS_VREDRAW;
	wc.lpfnWndProc = WndProc;
	wc.hInstance = instance;
	wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
	wc.lpszClassName = kClassName;
	if (!RegisterClassExW(&wc))
		return 1;

	g_width = GetSystemMetrics(SM_CXSCREEN);
	g_height = GetSystemMetrics(SM_CYSCREEN);

	g_hwnd = CreateWindowExW(0, kClassName, L"Unreal Gold", WS_POPUP | WS_VISIBLE,
		0, 0, g_width, g_height, nullptr, nullptr, instance, nullptr);
	if (!g_hwnd)
		return 2;

	if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, &g_d2dFactory)))
		return 3;

	if (!CreateDeviceAndSwapChain() || !CreateTextFormats() || !CreateRenderTarget())
	{
		MessageBoxW(nullptr, L"The frontend could not create a D3D11/Direct2D device.", L"Unreal Gold", MB_OK | MB_ICONERROR);
		return 4;
	}

	ShowWindow(g_hwnd, SW_SHOW);

	// Straight into the game. When it exits, the app exits: there is no menu to
	// return to, so "Exit to Dashboard" leaves the game entirely.
	RunGame();
	return 0;
}
