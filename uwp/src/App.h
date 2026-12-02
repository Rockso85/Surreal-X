#pragma once

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.ApplicationModel.Core.h>
#include <winrt/Windows.UI.Core.h>
#include <winrt/Windows.Graphics.Display.h>

#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <wrl/client.h>

#include <string>

namespace SurrealUWP
{
    using Microsoft::WRL::ComPtr;
    namespace WAC = winrt::Windows::ApplicationModel::Core;
    namespace WUC = winrt::Windows::UI::Core;
    namespace WGD = winrt::Windows::Graphics::Display;

    // Phase 1 gate: a CoreWindow + D3D11 flip-model swapchain presenting at the
    // window's real pixel size (1080p on the desktop, 4K on the console).
    // Phase 2 will replace Render() with Surreal Engine's D3D11 render device.
    struct AppView : winrt::implements<AppView, WAC::IFrameworkViewSource, WAC::IFrameworkView>
    {
        // IFrameworkViewSource
        WAC::IFrameworkView CreateView();

        // IFrameworkView
        void Initialize(WAC::CoreApplicationView const& applicationView);
        void SetWindow(WUC::CoreWindow const& window);
        void Load(winrt::hstring const& entryPoint);
        void Run();
        void Uninitialize();

    private:
        bool CreateDeviceResources();
        bool CreateSwapChain();
        void CreateRenderTarget();
        void Render();

        WUC::CoreWindow m_window{ nullptr };

        ComPtr<ID3D11Device>           m_device;
        ComPtr<ID3D11DeviceContext>    m_context;
        ComPtr<IDXGISwapChain1>        m_swapChain;
        ComPtr<ID3D11RenderTargetView> m_rtv;

        bool m_windowClosed = false;
        int  m_width  = 1920;
        int  m_height = 1080;
        long long m_frames = 0;
    };
}
