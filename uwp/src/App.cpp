#include "App.h"

#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <fstream>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.UI.ViewManagement.h>

// UWP has no console and OutputDebugString is invisible without a debugger,
// so diagnostics go to the package's LocalState folder, which we can read from
// the desktop at %LOCALAPPDATA%\Packages\<PFN>\LocalState\surreal-uwp.log
static void Log(std::wstring const& msg)
{
    try
    {
        auto folder = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path();
        std::wstring file = std::wstring(folder.c_str()) + L"\\surreal-uwp.log";
        std::ofstream f(winrt::to_string(file), std::ios::app);
        f << winrt::to_string(msg) << std::endl;
    }
    catch (...)
    {
    }
    OutputDebugStringW(msg.c_str());
    OutputDebugStringW(L"\n");
}

using namespace winrt;
using winrt::Windows::ApplicationModel::Core::CoreApplicationView;
using winrt::Windows::UI::Core::CoreWindow;
using winrt::Windows::UI::Core::CoreProcessEventsOption;
using winrt::Windows::Graphics::Display::DisplayInformation;

extern "C" int SurrealConsoleMain();
extern "C" void SurrealSetStageLogPath(const wchar_t* path);

namespace SurrealUWP
{
    WAC::IFrameworkView AppView::CreateView()
    {
        // AppView implements both IFrameworkViewSource and IFrameworkView.
        return *this;
    }

    void AppView::Initialize(CoreApplicationView const&)
    {
        // Ask for a 1080p window before the shell creates it. TryResizeView is
        // refused after the fact on desktop, but the preferred launch size is
        // honoured. On the console the window is always the HDMI mode.
        try
        {
            auto view = winrt::Windows::UI::ViewManagement::ApplicationView::GetForCurrentView();
            view.PreferredLaunchViewSize(winrt::Windows::Foundation::Size{ 1920.0f, 1080.0f });
            view.PreferredLaunchWindowingMode(
                winrt::Windows::UI::ViewManagement::ApplicationViewWindowingMode::PreferredLaunchViewSize);
            Log(L"[SurrealUWP] preferred launch size 1920x1080");
        }
        catch (...)
        {
            Log(L"[SurrealUWP] preferred launch size unavailable");
        }
    }

    void AppView::SetWindow(CoreWindow const& window)
    {
        m_window = window;

        m_window.Closed([this](auto&&, auto&&)
        {
            m_windowClosed = true;
        });

        // On Xbox an app that ignores the back request is closed by the shell, which is
        // how a stray B press ended a session. Claim the request and let the game's own
        // input mapping handle the button.
        try
        {
            winrt::Windows::UI::Core::SystemNavigationManager::GetForCurrentView().BackRequested(
                [](auto&&, winrt::Windows::UI::Core::BackRequestedEventArgs const& args)
                {
                    args.Handled(true);
                });
        }
        catch (...)
        {
        }

        m_window.SizeChanged([this](auto&&, auto&&)
        {
            auto display = DisplayInformation::GetForCurrentView();
            int w = (int)(m_window.Bounds().Width  * display.LogicalDpi() / 96.0f);
            int h = (int)(m_window.Bounds().Height * display.LogicalDpi() / 96.0f);
            if (w <= 0 || h <= 0 || (w == m_width && h == m_height))
                return;

            m_width  = w;
            m_height = h;

            if (!m_swapChain)
                return;

            m_rtv.Reset();
            m_context->OMSetRenderTargets(0, nullptr, nullptr);
            m_context->Flush();

            if (SUCCEEDED(m_swapChain->ResizeBuffers(0, (UINT)m_width, (UINT)m_height, DXGI_FORMAT_UNKNOWN, 0)))
            {
                wchar_t msg[160];
                swprintf_s(msg, L"[SurrealUWP] swapchain resized to %dx%d", m_width, m_height);
                Log(msg);
                CreateRenderTarget();
            }
        });

        auto display = DisplayInformation::GetForCurrentView();
        m_width  = (int)(window.Bounds().Width  * display.LogicalDpi() / 96.0f);
        m_height = (int)(window.Bounds().Height * display.LogicalDpi() / 96.0f);
        if (m_width  <= 0) m_width  = 1920;
        if (m_height <= 0) m_height = 1080;

        wchar_t msg[200];
        swprintf_s(msg, L"[SurrealUWP] SetWindow bounds=%.0fx%.0f dpi=%.0f -> %dx%d",
            window.Bounds().Width, window.Bounds().Height, display.LogicalDpi(), m_width, m_height);
        Log(msg);


    }

    void AppView::Load(winrt::hstring const&)
    {
        Log(L"[SurrealUWP] Load");
    }

    void AppView::Uninitialize()
    {
    }

    bool AppView::CreateDeviceResources()
    {
        if (m_device)
            return true;

        D3D_FEATURE_LEVEL levels[] =
        {
            D3D_FEATURE_LEVEL_11_1,
            D3D_FEATURE_LEVEL_11_0,
            D3D_FEATURE_LEVEL_10_1,
            D3D_FEATURE_LEVEL_10_0
        };
        D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;

        HRESULT hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            levels,
            _countof(levels),
            D3D11_SDK_VERSION,
            m_device.GetAddressOf(),
            &obtained,
            m_context.GetAddressOf());

        if (FAILED(hr))
        {
            wchar_t msg[160];
            swprintf_s(msg, L"[SurrealUWP] D3D11CreateDevice failed hr=0x%08lX", (unsigned long)hr);
            Log(msg);
            return false;
        }
        Log(L"[SurrealUWP] D3D11 device created");
        return true;
    }

    bool AppView::CreateSwapChain()
    {
        ComPtr<IDXGIDevice1> dxgiDevice;
        if (FAILED(m_device.As(&dxgiDevice)))
            return false;

        ComPtr<IDXGIAdapter> adapter;
        if (FAILED(dxgiDevice->GetAdapter(adapter.GetAddressOf())))
            return false;

        ComPtr<IDXGIFactory2> factory;
        if (FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()))))
            return false;

        DXGI_SWAP_CHAIN_DESC1 desc = {};
        desc.Width            = (UINT)m_width;
        desc.Height           = (UINT)m_height;
        desc.Format           = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.Stereo           = FALSE;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage      = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount      = 2;
        desc.Scaling          = DXGI_SCALING_STRETCH;
        desc.SwapEffect       = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL; // flip model, required on UWP
        desc.AlphaMode        = DXGI_ALPHA_MODE_IGNORE;

        // The one line that differs from the Win32 path in D3D11RenderDevice:
        // CreateSwapChainForCoreWindow instead of CreateSwapChainForHwnd.
        HRESULT hr = factory->CreateSwapChainForCoreWindow(
            m_device.Get(),
            reinterpret_cast<IUnknown*>(winrt::get_abi(m_window)),
            &desc,
            nullptr,
            m_swapChain.GetAddressOf());

        if (FAILED(hr))
        {
            wchar_t msg[200];
            swprintf_s(msg, L"[SurrealUWP] CreateSwapChainForCoreWindow failed hr=0x%08lX", (unsigned long)hr);
            Log(msg);
            return false;
        }

        wchar_t ok[160];
        swprintf_s(ok, L"[SurrealUWP] flip-model swapchain created %dx%d", m_width, m_height);
        Log(ok);
        return true;
    }

    void AppView::CreateRenderTarget()
    {
        ComPtr<ID3D11Texture2D> backBuffer;
        if (FAILED(m_swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf()))))
            return;
        m_device->CreateRenderTargetView(backBuffer.Get(), nullptr, m_rtv.ReleaseAndGetAddressOf());
    }

    void AppView::Render()
    {
        // Probe colour sweeps so a captured frame proves frames advance.
        if (!m_rtv)
            return;

        const float t = (float)((double)(m_frames % 240) / 240.0);
        const float clear[4] = { t * 0.35f, 0.18f + t * 0.25f, 0.55f, 1.0f };

        m_context->OMSetRenderTargets(1, m_rtv.GetAddressOf(), nullptr);
        m_context->ClearRenderTargetView(m_rtv.Get(), clear);

        m_swapChain->Present(1, 0);
    }

    void AppView::Run()
    {
        Log(L"[SurrealUWP] Run enter");
        m_window.Activate();

        try
        {
            auto view = winrt::Windows::UI::ViewManagement::ApplicationView::GetForCurrentView();
            bool ok = view.TryEnterFullScreenMode();
            Log(ok ? L"[SurrealUWP] entered full screen mode" : L"[SurrealUWP] full screen refused");
        }
        catch (...)
        {
            Log(L"[SurrealUWP] full screen mode threw");
        }

        // The engine creates the D3D11 device and its own CoreWindow swap chain,
        // then drives the frame loop through DisplayWindow::RunLoop(), which pumps
        // the CoreWindow dispatcher. The shell's message loop stays parked inside
        // CoreApplication::Run while this runs.
        // An AppContainer only sees the USB drive once the file-system permission is
        // granted, so probe it first: "drive missing" and "not a game folder" are
        // different problems and only one of them is fixable in code.
        {
            DWORD attrs = GetFileAttributesW(L"E:\\");
            DWORD err = GetLastError();
            wchar_t probe[256];
            swprintf_s(probe, L"[SurrealUWP] probe E:\\ attrs=0x%08lX err=%lu", (unsigned long)attrs, (unsigned long)err);
            Log(probe);

            attrs = GetFileAttributesW(L"E:\\Unreal");
            err = GetLastError();
            swprintf_s(probe, L"[SurrealUWP] probe E:\\Unreal attrs=0x%08lX err=%lu", (unsigned long)attrs, (unsigned long)err);
            Log(probe);
        }

        Log(L"[SurrealUWP] starting Surreal Engine");
        try
        {
            // Stage markers go to the package LocalState file the user can read from
            // the PC, not only to the USB drive (whose access needs a privacy toggle).
            auto folder = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path();
            if (!folder.empty())
                SurrealSetStageLogPath((std::wstring(folder.c_str()) + L"\\surreal-uwp.log").c_str());
            int result = SurrealConsoleMain();
            Log(L"[SurrealUWP] engine exited with " + std::to_wstring(result));
        }
        catch (winrt::hresult_error const& e)
        {
            Log(L"[SurrealUWP] engine hresult 0x" + std::to_wstring((uint32_t)e.code()) + L": " + std::wstring(e.message()));
        }
        catch (const std::exception& e)
        {
            Log(L"[SurrealUWP] engine exception: " + std::wstring(e.what(), e.what() + strlen(e.what())));
        }
        catch (...)
        {
            Log(L"[SurrealUWP] engine unknown exception");
        }
    }

}
