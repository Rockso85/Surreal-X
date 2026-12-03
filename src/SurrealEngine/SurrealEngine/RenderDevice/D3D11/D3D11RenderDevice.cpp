
#include "Precomp.h"
#include "D3D11RenderDevice.h"
#include "D3D11CachedTexture.h"
#include "D3D11FileResource.h"
#include "Utils/UTF16.h"
#include "Utils/Logger.h"
#include "Math/halffloat.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include <surrealwidgets/core/widget.h>
#include <surrealwidgets/window/win32nativehandle.h>
#include <surrealwidgets/window/sdlnativehandle.h>
#include <comdef.h>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")

#include <initguid.h>
DEFINE_GUID(WKPDID_D3DDebugObjectName, 0x429b8c22, 0x9188, 0x4b0c, 0x87, 0x42, 0xac, 0xb0, 0xbf, 0x85, 0xc2, 0x00);

// Set by the UWP host before the render device is created. When non-null the
// swap chain is created for the CoreWindow the shell owns instead of for an HWND.
static IUnknown* g_uwpCoreWindow = nullptr;

void D3D11RenderDevice::SetUwpCoreWindow(IUnknown* coreWindow)
{
	g_uwpCoreWindow = coreWindow;
}
// C entry point for the widget layer, which cannot include engine headers.
extern "C" void SurrealSetUwpCoreWindow(IUnknown* coreWindow)
{
	D3D11RenderDevice::SetUwpCoreWindow(coreWindow);
}

// A CoreWindow swap chain is created with no flags, and ResizeBuffers rejects a call
// whose flags differ from the ones it was created with (E_INVALIDARG). The desktop flags
// below - mode switch, tearing - therefore have to be dropped in a packaged app.
static UINT GetSwapChainFlags(bool allowTearing)
{
#if defined(WINAPI_FAMILY_APP) && defined(WINAPI_FAMILY) && (WINAPI_FAMILY == WINAPI_FAMILY_APP)
	(void)allowTearing;
	return 0;
#else
	UINT flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
	if (allowTearing)
		flags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
	return flags;
#endif
}


D3D11RenderDevice::D3D11RenderDevice(Widget* InViewport)
{
	Viewport = InViewport;
	if (!Init(Viewport->GetNativePixelWidth(), Viewport->GetNativePixelHeight(), false))
		Exception::Throw("Could not init D3D11RenderDevice");
}

D3D11RenderDevice::~D3D11RenderDevice()
{
	Exit();
}

int D3D11RenderDevice::GetSettingsMultisample()
{
	switch (AntialiasMode)
	{
	default:
	case 0: return 0;
	case 1: return 2;
	case 2: return 4;
	}
}

HWND D3D11RenderDevice::GetWindowHandle()
{
	// To do: this is different for SDL2 backend on Windows
	// return SDL_GetTheWin32Handle(static_cast<Win32NativeHandle*>(Viewport->GetNativeHandle())->window);
#if defined(WINAPI_FAMILY_APP) && defined(WINAPI_FAMILY) && (WINAPI_FAMILY == WINAPI_FAMILY_APP)
	// A packaged app has no HWND: the shell owns the window. The swap chain is
	// created for the CoreWindow instead (see SetUwpCoreWindow).
	return nullptr;
#else
	return static_cast<Win32NativeHandle*>(Viewport->GetNativeHandle())->hwnd;
#endif
}

bool D3D11RenderDevice::Init(int NewX, int NewY, bool Fullscreen)
{
	ActiveHdr = Hdr;
	BufferCount = UseVSync ? 2 : 3;

#if defined(WINAPI_FAMILY_APP) && defined(WINAPI_FAMILY) && (WINAPI_FAMILY == WINAPI_FAMILY_APP)
	// GDI screen queries do not exist in an AppContainer; the window itself is
	// the display on the console.
	DesktopResolution.Width = NewX;
	DesktopResolution.Height = NewY;
#else
	HDC screenDC = GetDC(0);
	DesktopResolution.Width = GetDeviceCaps(screenDC, HORZRES);
	DesktopResolution.Height = GetDeviceCaps(screenDC, VERTRES);
	ReleaseDC(0, screenDC);
#endif

	try
	{
		std::vector<D3D_FEATURE_LEVEL> featurelevels =
		{
			D3D_FEATURE_LEVEL_11_1,
			D3D_FEATURE_LEVEL_11_0,
			D3D_FEATURE_LEVEL_10_1,
			D3D_FEATURE_LEVEL_10_0
		};

		UINT deviceFlags = D3D11_CREATE_DEVICE_SINGLETHREADED | D3D11_CREATE_DEVICE_BGRA_SUPPORT;
		if (UseDebugLayer)
			deviceFlags |= D3D11_CREATE_DEVICE_DEBUG;

		// First try use a more recent way of creating the device and swap chain
		HRESULT result = D3D11CreateDevice(
			nullptr,
			D3D_DRIVER_TYPE_HARDWARE,
			0,
			deviceFlags,
			featurelevels.data(), (UINT)featurelevels.size(),
			D3D11_SDK_VERSION,
			Device.TypedInitPtr(),
			&FeatureLevel,
			Context.TypedInitPtr());
		if (FAILED(result))
			LogMessage("D3D11Drv: Could not create a modern D3D11 device");

		// Wonderful API you got here, Microsoft. Good job.
		ComPtr<IDXGIDevice2> dxgiDevice;
		ComPtr<IDXGIAdapter> dxgiAdapter;
		ComPtr<IDXGIFactory2> dxgiFactory;

		if (SUCCEEDED(result))
			result = Device->QueryInterface(dxgiDevice.GetIID(), dxgiDevice.InitPtr());
		else
			LogMessage("D3D11Drv: Could not get IDXGIDevice2 interface for the D3D11 device");

		if (SUCCEEDED(result))
			result = dxgiDevice->GetParent(dxgiAdapter.GetIID(), dxgiAdapter.InitPtr());
		else
			LogMessage("D3D11Drv: Could not get IDXGIAdapter interface for the D3D11 device");

		if (SUCCEEDED(result))
			result = dxgiAdapter->GetParent(dxgiFactory.GetIID(), dxgiFactory.InitPtr());
		else
			LogMessage("D3D11Drv: Could not get IDXGIFactory2 interface for the D3D11 device");

		if (SUCCEEDED(result))
		{
			ComPtr<IDXGIFactory5> dxgiFactory5;
			result = dxgiFactory->QueryInterface(dxgiFactory5.GetIID(), dxgiFactory5.InitPtr());
			if (SUCCEEDED(result))
			{
				int support = 0;
				result = dxgiFactory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &support, sizeof(int));
				if (SUCCEEDED(result))
				{
					DxgiSwapChainAllowTearing = support != 0;
				}
				else
				{
					LogMessage("D3D11Drv: Device does not support DXGI_FEATURE_PRESENT_ALLOW_TEARING");
				}
			}
			else
			{
				LogMessage("D3D11Drv: Could not get IDXGIFactory5 interface for the D3D11 device");
			}

			UINT swapChainFlags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
			if (DxgiSwapChainAllowTearing)
				swapChainFlags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;

			DXGI_SWAP_CHAIN_DESC1 swapDesc = {};
			swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			swapDesc.Width = NewX;
			swapDesc.Height = NewY;
			swapDesc.Format = ActiveHdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
			swapDesc.BufferCount = BufferCount;
			swapDesc.SampleDesc.Count = 1;
			swapDesc.Scaling = DXGI_SCALING_STRETCH;
			swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
			swapDesc.Flags = swapChainFlags;
			swapDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
			if (g_uwpCoreWindow)
			{
				// UWP: the shell owns the window, so there is no HWND. A CoreWindow swap
				// chain only accepts flip-sequential without mode-switch/tearing flags,
				// and MakeWindowAssociation is an HWND-only API.
				swapDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
				swapDesc.Flags = 0;
				result = dxgiFactory->CreateSwapChainForCoreWindow(Device, g_uwpCoreWindow, &swapDesc, nullptr, SwapChain1.TypedInitPtr());
				if (FAILED(result))
				{
					LogMessage("D3D11Drv: CreateSwapChainForCoreWindow failed");
					DxgiSwapChainAllowTearing = false;
				}
			}
			else
			{
				result = dxgiFactory->CreateSwapChainForHwnd(Device, GetWindowHandle(), &swapDesc, nullptr, nullptr, SwapChain1.TypedInitPtr());
				if (SUCCEEDED(result))
				{
					dxgiFactory->MakeWindowAssociation(GetWindowHandle(), DXGI_MWA_NO_ALT_ENTER);
				}
				else
				{
					LogMessage("D3D11Drv: CreateSwapChainForHwnd failed");
					DxgiSwapChainAllowTearing = false;
				}
			}
		}
		if (SUCCEEDED(result))
		{
			result = SwapChain1->QueryInterface(SwapChain.GetIID(), SwapChain.InitPtr());
			if (FAILED(result))
				SwapChain1.reset();
		}
		else
		{
			Context.reset();
			Device.reset();
		}
		dxgiFactory.reset();
		dxgiAdapter.reset();
		dxgiDevice.reset();

		// We still don't have a swap chain. Let's try the older Windows 7 API
		if (!SwapChain)
		{
			LogMessage("D3D11Drv: Modern D3D11 device creation failed. Falling back to Windows 7");

			DXGI_SWAP_CHAIN_DESC swapDesc = {};
			swapDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
			swapDesc.BufferDesc.Width = NewX;
			swapDesc.BufferDesc.Height = NewY;
			swapDesc.BufferDesc.Format = ActiveHdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
			swapDesc.BufferCount = BufferCount;
			swapDesc.SampleDesc.Count = 1;
			swapDesc.OutputWindow = GetWindowHandle();
			swapDesc.Windowed = TRUE;
			swapDesc.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
			if (RefreshRate != 0)
			{
				swapDesc.BufferDesc.RefreshRate.Numerator = RefreshRate;
				swapDesc.BufferDesc.RefreshRate.Denominator = 1;
			}
			else
			{
#if defined(WINAPI_FAMILY_APP) && defined(WINAPI_FAMILY) && (WINAPI_FAMILY == WINAPI_FAMILY_APP)
				// No DEVMODE/EnumDisplaySettings on UWP; the CoreWindow swap chain
				// follows the display's own mode.
				swapDesc.BufferDesc.RefreshRate.Numerator = 60;
				swapDesc.BufferDesc.RefreshRate.Denominator = 1;
#else
				DEVMODE devmode = {};
				devmode.dmSize = sizeof(DEVMODE);
				if (EnumDisplaySettings(nullptr, ENUM_CURRENT_SETTINGS, &devmode) && devmode.dmDisplayFrequency > 1)
				{
					swapDesc.BufferDesc.RefreshRate.Numerator = devmode.dmDisplayFrequency;
					swapDesc.BufferDesc.RefreshRate.Denominator = 1;
				}
#endif
			}

			// First try create a swap chain for Windows 8 and newer. If that fails, try the old for Windows 7
			HRESULT result = E_FAIL;
			for (DXGI_SWAP_EFFECT swapeffect : { DXGI_SWAP_EFFECT_FLIP_DISCARD, DXGI_SWAP_EFFECT_DISCARD })
			{
				swapDesc.SwapEffect = swapeffect;

#if defined(WINAPI_FAMILY_APP) && defined(WINAPI_FAMILY) && (WINAPI_FAMILY == WINAPI_FAMILY_APP)
				// D3D11CreateDeviceAndSwapChain is a desktop-only API: it takes an HWND
				// swap chain description. Packaged apps use D3D11CreateDevice plus
				// CreateSwapChainForCoreWindow.
				result = E_FAIL;
#else
				result = D3D11CreateDeviceAndSwapChain(
					nullptr,
					D3D_DRIVER_TYPE_HARDWARE,
					0,
					deviceFlags,
					featurelevels.data(), (UINT)featurelevels.size(),
					D3D11_SDK_VERSION,
					&swapDesc,
					SwapChain.TypedInitPtr(),
					Device.TypedInitPtr(),
					&FeatureLevel,
					Context.TypedInitPtr());
#endif
				if (SUCCEEDED(result))
					break;

				LogMessage("D3D11Drv: Could not use DXGI_SWAP_EFFECT_FLIP_DISCARD. Falling back to DXGI_SWAP_EFFECT_DISCARD");
			}
			ThrowIfFailed(result, "D3D11CreateDeviceAndSwapChain failed");
		}

		if (UseDebugLayer)
		{
			result = Device->QueryInterface(DebugLayer.GetIID(), DebugLayer.InitPtr());
			if (SUCCEEDED(result))
			{
				result = DebugLayer->QueryInterface(InfoQueue.GetIID(), InfoQueue.InitPtr());
				if (SUCCEEDED(result))
				{
					std::initializer_list<D3D11_MESSAGE_ID> denyList =
					{
						D3D11_MESSAGE_ID_SETPRIVATEDATA_CHANGINGPARAMS
					};
					D3D11_INFO_QUEUE_FILTER filter = {};
					filter.DenyList.NumIDs = (UINT)denyList.size();
					filter.DenyList.pIDList = const_cast<D3D11_MESSAGE_ID*>(denyList.begin());
					result = InfoQueue->AddStorageFilterEntries(&filter);

					// result = InfoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_CORRUPTION, TRUE);
					// result = InfoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_ERROR, TRUE);
				}
			}
			else
			{
				LogMessage("D3D11Drv: Could not get ID3D11Debug interface");
			}
		}

		SetDebugName(Device, "D3D11Drv.Device");
		SetDebugName(Context, "D3D11Drv.Context");

		SetColorSpace();

		CreateScenePass();
		CreatePresentPass();
		CreateBloomPass();
		CreateGIPass();

		Textures.reset(new D3D11TextureManager(this));
		Uploads.reset(new D3D11UploadManager(this));
	}
	catch (_com_error error)
	{
		LogMessage("Could not create d3d11 renderer: [_com_error] " + from_utf16(error.ErrorMessage()));
		Exit();
		return false;
	}
	catch (const std::exception& e)
	{
		LogMessage(std::string("Could not create d3d11 renderer: ") + e.what());
		Exit();
		return false;
	}

	if (!SetRes(NewX, NewY, Fullscreen))
	{
		Exit();
		return false;
	}

	return true;
}

void D3D11RenderDevice::PrintDebugLayerMessages()
{
	if (InfoQueue)
	{
		UINT64 count = InfoQueue->GetNumStoredMessages();
		for (UINT64 i = 0; i < count; i++)
		{
			SIZE_T msgLength = 0;
			HRESULT result = InfoQueue->GetMessage(i, nullptr, &msgLength);
			if (msgLength >= sizeof(D3D11_MESSAGE))
			{
				std::vector<uint8_t> buffer(msgLength);
				D3D11_MESSAGE* msg = (D3D11_MESSAGE*)buffer.data();
				result = InfoQueue->GetMessage(i, msg, &msgLength);
				if (SUCCEEDED(result))
				{
					std::string description = msg->pDescription;
					bool found = SeenDebugMessages.find(description) != SeenDebugMessages.end();
					if (!found)
					{
						if (TotalSeenDebugMessages < 20)
						{
							TotalSeenDebugMessages++;
							SeenDebugMessages.insert(description);

							const char* severitystr = "unknown";
							switch (msg->Severity)
							{
							case D3D11_MESSAGE_SEVERITY_CORRUPTION: severitystr = "corruption"; break;
							case D3D11_MESSAGE_SEVERITY_ERROR: severitystr = "error"; break;
							case D3D11_MESSAGE_SEVERITY_WARNING: severitystr = "warning"; break;
							case D3D11_MESSAGE_SEVERITY_INFO: severitystr = "info"; break;
							case D3D11_MESSAGE_SEVERITY_MESSAGE: severitystr = "message"; break;
							}
							LogMessage(std::string("D3D11Drv: [") + severitystr +"] " + msg->pDescription);
						}
					}
				}
			}
		}
		InfoQueue->ClearStoredMessages();
	}
}

void D3D11RenderDevice::SetColorSpace()
{
	if (ActiveHdr)
	{
		ComPtr<IDXGISwapChain3> swapChain3;
		HRESULT result = SwapChain->QueryInterface(swapChain3.GetIID(), swapChain3.InitPtr());
		if (SUCCEEDED(result))
		{
			UINT support = 0;
			result = swapChain3->CheckColorSpaceSupport(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020, &support);
			if (SUCCEEDED(result) && (support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) == DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT)
			{
				result = swapChain3->SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020);
				if (FAILED(result))
				{
					LogMessage("D3D11Drv: IDXGISwapChain3.SetColorSpace1(DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020) failed");
				}
			}
			else
			{
				LogMessage("D3D11Drv: Swap chain does not support DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020");
			}
		}
	}
}

bool D3D11RenderDevice::SetRes(int NewX, int NewY, bool Fullscreen)
{
	ReleaseSwapChainResources();

	// Resize the swap chain buffers before doing the mode switch. Shouldn't really make any difference but you never know!
	if (Fullscreen)
	{
		UINT flags = GetSwapChainFlags(DxgiSwapChainAllowTearing);
		SwapChain->ResizeBuffers(UseVSync ? 2 : 3, NewX, NewY, ActiveHdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM, flags);
	}

	HRESULT result;

	DXGI_MODE_DESC modeDesc = {};
	modeDesc.Width = NewX;
	modeDesc.Height = NewY;
	modeDesc.Format = ActiveHdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
	if (RefreshRate != 0)
	{
		modeDesc.RefreshRate.Numerator = RefreshRate;
		modeDesc.RefreshRate.Denominator = 1;
	}
#if defined(WINAPI_FAMILY_APP) && defined(WINAPI_FAMILY) && (WINAPI_FAMILY == WINAPI_FAMILY_APP)
	// No DEVMODE enumeration on UWP; the CoreWindow swap chain follows the display.
	modeDesc.RefreshRate.Numerator = 60;
	modeDesc.RefreshRate.Denominator = 1;
#else
	else
	{
		DEVMODE devmode = {};
		devmode.dmSize = sizeof(DEVMODE);
		if (EnumDisplaySettings(nullptr, ENUM_CURRENT_SETTINGS, &devmode) && devmode.dmDisplayFrequency > 1)
		{
			modeDesc.RefreshRate.Numerator = devmode.dmDisplayFrequency;
			modeDesc.RefreshRate.Denominator = 1;
		}
	}
#endif

	if (Fullscreen)
	{
		IDXGIOutput* output = nullptr;
		result = SwapChain->GetContainingOutput(&output);
		if (SUCCEEDED(result))
		{
			DXGI_MODE_DESC modeToMatch = modeDesc;
			DXGI_MODE_DESC modeFound = {};
			result = output->FindClosestMatchingMode(&modeToMatch, &modeFound, Device);
			if (SUCCEEDED(result))
			{
				if (modeToMatch.Width == modeFound.Width && modeToMatch.Height == modeFound.Height)
				{
					modeDesc = modeFound;
				}
				else
				{
					LogMessage("FindClosestMatchingMode could not find a mode with the specified resolution");
				}
			}
			else
			{
				LogMessage("FindClosestMatchingMode failed");
			}
			NewX = modeDesc.Width;
			NewY = modeDesc.Height;
			output->Release();
		}
		else
		{
			LogMessage("GetContainingOutput failed");
		}

		result = SwapChain->SetFullscreenState(TRUE, nullptr);
		if (FAILED(result))
		{
			LogMessage("SwapChain.SetFullscreenState failed");
			// Don't fail this as it can happen if the application isn't the foreground process
		}

		result = SwapChain->ResizeTarget(&modeDesc);
		if (FAILED(result))
		{
			LogMessage("SwapChain.ResizeTarget failed");
		}
	}
	else
	{
		if (CurrentFullscreen)
		{
			result = SwapChain->SetFullscreenState(FALSE, nullptr);
			if (FAILED(result))
			{
				LogMessage("SwapChain.SetFullscreenState failed");
				// Don't fail this as it can happen if the application isn't the foreground process
			}

			result = SwapChain->ResizeTarget(&modeDesc);
			if (FAILED(result))
			{
				LogMessage("SwapChain.ResizeTarget failed");
			}
		}
	}

	CurrentSizeX = NewX;
	CurrentSizeY = NewY;
	CurrentFullscreen = Fullscreen;

	BufferCount = UseVSync ? 2 : 3;
	if (!UpdateSwapChain())
		return false;

	Flush(1);

	return true;
}

void D3D11RenderDevice::ReleaseSwapChainResources()
{
	BackBuffer.reset();
	BackBufferView.reset();
}

bool D3D11RenderDevice::UpdateSwapChain()
{
	UINT flags = GetSwapChainFlags(DxgiSwapChainAllowTearing);

	LogMessage("D3D11Drv: Updating SwapChain size to " + std::to_string(CurrentSizeX) + " x " + std::to_string(CurrentSizeY));

	HRESULT result = SwapChain->ResizeBuffers(BufferCount, CurrentSizeX, CurrentSizeY, ActiveHdr ? DXGI_FORMAT_R16G16B16A16_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM, flags);
	if (FAILED(result))
	{
		char hrtext[48];
		sprintf_s(hrtext, "0x%08lX", (unsigned long)result);
		LogMessage(std::string("D3D11Drv: ResizeBuffers failed, hr=") + hrtext);
		return false;
	}

	SetColorSpace();

	if (CurrentSizeX && CurrentSizeY)
	{
		try
		{
			LogMessage("D3D11Drv: Resizing scene buffers to " + std::to_string(CurrentSizeX) + " x " + std::to_string(CurrentSizeY));

			ResizeSceneBuffers(CurrentSizeX, CurrentSizeY, GetSettingsMultisample());
		}
		catch (const std::exception& e)
		{
			LogMessage(std::string("Could not resize scene buffers: ") + e.what());
			return false;
		}
	}

	result = SwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), (void**)&BackBuffer);
	if (FAILED(result))
		return false;
	SetDebugName(BackBuffer, "BackBuffer");

	result = Device->CreateRenderTargetView(BackBuffer, nullptr, BackBufferView.TypedInitPtr());
	if (FAILED(result))
		return false;
	SetDebugName(BackBufferView, "BackBufferView");

	return true;
}

void D3D11RenderDevice::Exit()
{
	LogMessage("D3D11Drv: exit called");

	UnmapVertices();

	ReleaseSwapChainResources();
	if (CurrentFullscreen && SwapChain)
		SwapChain->SetFullscreenState(FALSE, nullptr);

	PrintDebugLayerMessages();

	if (Context)
		Context->ClearState();

	Uploads.reset();
	Textures.reset();
	ReleasePresentPass();
	ReleaseBloomPass();
	ReleaseScenePass();
	ReleaseSceneBuffers();
	BackBufferView.reset();
	BackBuffer.reset();
	SwapChain.reset();
	SwapChain1.reset();
	Context.reset();

	if (DebugLayer)
	{
		DebugLayer->ReportLiveDeviceObjects(/*D3D11_RLDO_SUMMARY |*/ ((D3D11_RLDO_FLAGS)0x2)/*D3D11_RLDO_DETAIL*/ | ((D3D11_RLDO_FLAGS)0x4)/*D3D11_RLDO_IGNORE_INTERNAL*/);
		PrintDebugLayerMessages();
	}

	InfoQueue.reset();
	DebugLayer.reset();

	if (Device)
	{
		Device->AddRef();
		int count = Device->Release();
		Device.reset();
		LogMessage("D3D11Drv: D3D11Drv.Device refcount is now " + std::to_string(count - 1));
	}
}

void D3D11RenderDevice::ResizeSceneBuffers(int width, int height, int multisample)
{
	multisample = std::max(multisample, 1);

	if (SceneBuffers.Width == width && SceneBuffers.Height == height && multisample == SceneBuffers.Multisample && SceneBuffers.ColorBuffer && SceneBuffers.HitBuffer && SceneBuffers.PPHitBuffer && SceneBuffers.StagingHitBuffer && SceneBuffers.DepthBuffer && SceneBuffers.PPImage[0] && SceneBuffers.PPImage[1])
		return;

	SceneBuffers.ColorBufferView.reset();
	SceneBuffers.HitBufferView.reset();
	SceneBuffers.HitBufferShaderView.reset();
	SceneBuffers.PPHitBufferView.reset();
	SceneBuffers.DepthBufferView.reset();
	SceneBuffers.DepthShaderView.reset();
	SceneBuffers.NormalShaderView.reset();
	SceneBuffers.NormalBufferView.reset();
	SceneBuffers.NormalBuffer.reset();
	for (int i = 0; i < 2; i++)
	{
		SceneBuffers.GIBufferShaderView[i].reset();
		SceneBuffers.GIBufferView[i].reset();
		SceneBuffers.GIBuffer[i].reset();
	}
	SceneBuffers.GIBufferIndex = 0;
	for (int i = 0; i < 2; i++)
	{
		SceneBuffers.PPImageShaderView[i].reset();
		SceneBuffers.PPImageView[i].reset();
		SceneBuffers.PPImage[i].reset();
	}
	SceneBuffers.ColorBuffer.reset();
	SceneBuffers.StagingHitBuffer.reset();
	SceneBuffers.PPHitBuffer.reset();
	SceneBuffers.HitBuffer.reset();
	SceneBuffers.DepthBuffer.reset();

	for (PPBlurLevel& level : SceneBuffers.BlurLevels)
	{
		level.VTexture.reset();
		level.VTextureRTV.reset();
		level.VTextureSRV.reset();
		level.HTexture.reset();
		level.HTextureRTV.reset();
		level.HTextureSRV.reset();
	}

	SceneBuffers.Width = width;
	SceneBuffers.Height = height;
	SceneBuffers.Multisample = multisample;

	D3D11_TEXTURE2D_DESC texDesc = {};
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
	texDesc.Width = SceneBuffers.Width;
	texDesc.Height = SceneBuffers.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	texDesc.SampleDesc.Count = SceneBuffers.Multisample;
	texDesc.SampleDesc.Quality = SceneBuffers.Multisample > 1 ? D3D11_STANDARD_MULTISAMPLE_PATTERN : 0;
	HRESULT result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.ColorBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(ColorBuffer) failed");
	SetDebugName(SceneBuffers.ColorBuffer, "SceneBuffers.ColorBuffer");

	texDesc = {};
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	texDesc.Width = SceneBuffers.Width;
	texDesc.Height = SceneBuffers.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R32_UINT;
	texDesc.SampleDesc.Count = SceneBuffers.Multisample;
	texDesc.SampleDesc.Quality = SceneBuffers.Multisample > 1 ? D3D11_STANDARD_MULTISAMPLE_PATTERN : 0;
	result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.HitBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(HitBuffer) failed");
	SetDebugName(SceneBuffers.HitBuffer, "SceneBuffers.HitBuffer");

	texDesc = {};
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
	texDesc.Width = SceneBuffers.Width;
	texDesc.Height = SceneBuffers.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R32_UINT;
	texDesc.SampleDesc.Count = 1;
	texDesc.SampleDesc.Quality = 0;
	result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.PPHitBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(PPHitBuffer) failed");
	SetDebugName(SceneBuffers.PPHitBuffer, "SceneBuffers.PPHitBuffer");

	texDesc = {};
	texDesc.Usage = D3D11_USAGE_STAGING;
	texDesc.BindFlags = 0;
	texDesc.Width = SceneBuffers.Width;
	texDesc.Height = SceneBuffers.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R32_UINT;
	texDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	texDesc.SampleDesc.Count = 1;
	texDesc.SampleDesc.Quality = 0;
	result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.StagingHitBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(StagingHitBuffer) failed");
	SetDebugName(SceneBuffers.StagingHitBuffer, "SceneBuffers.StagingHitBuffer");

	texDesc = {};
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	const bool readableDepth = SceneBuffers.Multisample <= 1;
	texDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
	if (readableDepth)
		texDesc.BindFlags |= D3D11_BIND_SHADER_RESOURCE;
	texDesc.Width = SceneBuffers.Width;
	texDesc.Height = SceneBuffers.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = readableDepth ? DXGI_FORMAT_R32G8X24_TYPELESS : DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
	texDesc.SampleDesc.Count = SceneBuffers.Multisample;
	texDesc.SampleDesc.Quality = SceneBuffers.Multisample > 1 ? D3D11_STANDARD_MULTISAMPLE_PATTERN : 0;
	result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.DepthBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(DepthBuffer) failed");
	SetDebugName(SceneBuffers.DepthBuffer, "SceneBuffers.DepthBuffer");

	for (int i = 0; i < 2; i++)
	{
		texDesc = {};
		texDesc.Usage = D3D11_USAGE_DEFAULT;
		texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		texDesc.Width = SceneBuffers.Width;
		texDesc.Height = SceneBuffers.Height;
		texDesc.MipLevels = 1;
		texDesc.ArraySize = 1;
		texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		texDesc.SampleDesc.Count = 1;
		texDesc.SampleDesc.Quality = 0;
		result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.PPImage[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(PPImage) failed");
		SetDebugName(SceneBuffers.PPImage[i], "SceneBuffers.PPImage");
	}

	result = Device->CreateRenderTargetView(SceneBuffers.ColorBuffer, nullptr, SceneBuffers.ColorBufferView.TypedInitPtr());
	ThrowIfFailed(result, "CreateRenderTargetView(ColorBuffer) failed");
	SetDebugName(SceneBuffers.ColorBufferView, "SceneBuffers.ColorBufferView");

	result = Device->CreateRenderTargetView(SceneBuffers.HitBuffer, nullptr, SceneBuffers.HitBufferView.TypedInitPtr());
	ThrowIfFailed(result, "CreateRenderTargetView(HitBuffer) failed");
	SetDebugName(SceneBuffers.HitBufferView, "SceneBuffers.HitBufferView");

	result = Device->CreateShaderResourceView(SceneBuffers.HitBuffer, nullptr, SceneBuffers.HitBufferShaderView.TypedInitPtr());
	ThrowIfFailed(result, "CreateShaderResourceView(HitBuffer) failed");
	SetDebugName(SceneBuffers.HitBufferShaderView, "SceneBuffers.HitBufferShaderView");

	result = Device->CreateRenderTargetView(SceneBuffers.PPHitBuffer, nullptr, SceneBuffers.PPHitBufferView.TypedInitPtr());
	ThrowIfFailed(result, "CreateRenderTargetView(PPHitBuffer) failed");
	SetDebugName(SceneBuffers.PPHitBufferView, "SceneBuffers.PPHitBufferView");

	D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
	dsvDesc.Format = DXGI_FORMAT_D32_FLOAT_S8X24_UINT;
	dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
	result = Device->CreateDepthStencilView(SceneBuffers.DepthBuffer, readableDepth ? &dsvDesc : nullptr, SceneBuffers.DepthBufferView.TypedInitPtr());
	ThrowIfFailed(result, "CreateDepthStencilView(DepthBuffer) failed");
	SetDebugName(SceneBuffers.DepthBufferView, "SceneBuffers.DepthBufferView");

	// The depth buffer is readable for the global illumination pass' screen-space rays, but only
	// when the scene buffer is single sampled: D32_FLOAT_S8X24_UINT cannot carry a shader resource
	// view while multisampled, and the stencil is in use so the format cannot be dropped.
	SceneBuffers.DepthShaderView.reset();
	if (SceneBuffers.Multisample <= 1)
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC depthSrvDesc = {};
		depthSrvDesc.Format = DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
		depthSrvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		depthSrvDesc.Texture2D.MipLevels = 1;
		result = Device->CreateShaderResourceView(SceneBuffers.DepthBuffer, &depthSrvDesc, SceneBuffers.DepthShaderView.TypedInitPtr());
		if (SUCCEEDED(result))
			SetDebugName(SceneBuffers.DepthShaderView, "SceneBuffers.DepthShaderView");
		else
			SceneBuffers.DepthShaderView.reset();
	}

	// Normal target: same size and sample count as the colour buffer, because it is drawn alongside
	// it and targets bound together must match.
	{
		texDesc = {};
		texDesc.Usage = D3D11_USAGE_DEFAULT;
		texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		texDesc.Width = width;
		texDesc.Height = height;
		texDesc.MipLevels = 1;
		texDesc.ArraySize = 1;
		texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		texDesc.SampleDesc.Count = SceneBuffers.Multisample;
		texDesc.SampleDesc.Quality = SceneBuffers.Multisample > 1 ? D3D11_STANDARD_MULTISAMPLE_PATTERN : 0;
		result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.NormalBuffer.TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(NormalBuffer) failed");
		SetDebugName(SceneBuffers.NormalBuffer, "SceneBuffers.NormalBuffer");

		result = Device->CreateRenderTargetView(SceneBuffers.NormalBuffer, nullptr, SceneBuffers.NormalBufferView.TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(NormalBuffer) failed");
		SetDebugName(SceneBuffers.NormalBufferView, "SceneBuffers.NormalBufferView");

		result = Device->CreateShaderResourceView(SceneBuffers.NormalBuffer, nullptr, SceneBuffers.NormalShaderView.TypedInitPtr());
		ThrowIfFailed(result, "CreateShaderResourceView(NormalBuffer) failed");
		SetDebugName(SceneBuffers.NormalShaderView, "SceneBuffers.NormalShaderView");
	}

	for (int i = 0; i < 2; i++)
	{
		result = Device->CreateRenderTargetView(SceneBuffers.PPImage[i], nullptr, SceneBuffers.PPImageView[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(PPImage) failed");
		SetDebugName(SceneBuffers.PPImageView[i], "SceneBuffers.PPImageView");

		result = Device->CreateShaderResourceView(SceneBuffers.PPImage[i], nullptr, SceneBuffers.PPImageShaderView[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateShaderResourceView(PPImage) failed");
		SetDebugName(SceneBuffers.PPImageShaderView[i], "SceneBuffers.PPImageShaderView");
	}

	// Half resolution: a screen-space ray march at full 1080p is far more work per pixel than this
	// hardware can spare, and the result is a soft indirect term that upscales cleanly.
	texDesc = {};
	texDesc.Usage = D3D11_USAGE_DEFAULT;
	texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	texDesc.Width = (width + 1) / 2;
	texDesc.Height = (height + 1) / 2;
	SceneBuffers.GIBufferSizeX = (int)texDesc.Width;
	SceneBuffers.GIBufferSizeY = (int)texDesc.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	texDesc.SampleDesc.Count = 1;
	texDesc.SampleDesc.Quality = 0;
	const float zeroColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	for (int i = 0; i < 2; i++)
	{
		result = Device->CreateTexture2D(&texDesc, nullptr, SceneBuffers.GIBuffer[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(GIBuffer) failed");
		SetDebugName(SceneBuffers.GIBuffer[i], "SceneBuffers.GIBuffer");

		result = Device->CreateRenderTargetView(SceneBuffers.GIBuffer[i], nullptr, SceneBuffers.GIBufferView[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(GIBuffer) failed");
		SetDebugName(SceneBuffers.GIBufferView[i], "SceneBuffers.GIBufferView");

		result = Device->CreateShaderResourceView(SceneBuffers.GIBuffer[i], nullptr, SceneBuffers.GIBufferShaderView[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateShaderResourceView(GIBuffer) failed");
		SetDebugName(SceneBuffers.GIBufferShaderView[i], "SceneBuffers.GIBufferShaderView");

		// A cleared depth of zero tells the history test there is nothing to reuse.
		Context->ClearRenderTargetView(SceneBuffers.GIBufferView[i], zeroColor);
	}
	SceneBuffers.GIBufferIndex = 0;
	GIPrevValid = false;

	int bloomWidth = width;
	int bloomHeight = height;
	for (PPBlurLevel& level : SceneBuffers.BlurLevels)
	{
		bloomWidth = (bloomWidth + 1) / 2;
		bloomHeight = (bloomHeight + 1) / 2;

		texDesc = {};
		texDesc.Usage = D3D11_USAGE_DEFAULT;
		texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		texDesc.Width = bloomWidth;
		texDesc.Height = bloomHeight;
		texDesc.MipLevels = 1;
		texDesc.ArraySize = 1;
		texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		texDesc.SampleDesc.Count = 1;
		texDesc.SampleDesc.Quality = 0;

		result = Device->CreateTexture2D(&texDesc, nullptr, level.VTexture.TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(SceneBuffers.BlurLevels.VTexture) failed");
		SetDebugName(level.VTexture, "SceneBuffers.BlurLevels.VTexture");

		result = Device->CreateTexture2D(&texDesc, nullptr, level.HTexture.TypedInitPtr());
		ThrowIfFailed(result, "CreateTexture2D(SceneBuffers.BlurLevels.HTexture) failed");
		SetDebugName(level.HTexture, "SceneBuffers.BlurLevels.HTexture");

		result = Device->CreateRenderTargetView(level.VTexture, nullptr, level.VTextureRTV.TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(SceneBuffers.BlurLevels.VTextureRTV) failed");
		SetDebugName(level.VTextureRTV, "SceneBuffers.BlurLevels.VTextureRTV");

		result = Device->CreateRenderTargetView(level.HTexture, nullptr, level.HTextureRTV.TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(SceneBuffers.BlurLevels.HTextureRTV) failed");
		SetDebugName(level.HTextureRTV, "SceneBuffers.BlurLevels.HTextureRTV");

		result = Device->CreateShaderResourceView(level.VTexture, nullptr, level.VTextureSRV.TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(SceneBuffers.BlurLevels.VTextureSRV) failed");
		SetDebugName(level.VTextureSRV, "SceneBuffers.BlurLevels.VTextureSRV");

		result = Device->CreateShaderResourceView(level.HTexture, nullptr, level.HTextureSRV.TypedInitPtr());
		ThrowIfFailed(result, "CreateRenderTargetView(SceneBuffers.BlurLevels.HTextureSRV) failed");
		SetDebugName(level.HTextureSRV, "SceneBuffers.BlurLevels.HTextureSRV");

		level.Width = bloomWidth;
		level.Height = bloomHeight;
	}
}

void D3D11RenderDevice::CreateTessellationShaders()
{
	// Hull and domain shaders need feature level 11_0. Anything lower keeps the flat path and
	// the console row simply has no effect.
	if (FeatureLevel < D3D_FEATURE_LEVEL_11_0)
	{
		LogMessage("D3D11Drv: tessellation unavailable (feature level below 11_0)");
		return;
	}

	std::vector<uint8_t> hullBytecode;
	std::vector<uint8_t> domainBytecode;
	try
	{
		hullBytecode = CompileHlsl("shaders/Scene.tesc", "hs");
		domainBytecode = CompileHlsl("shaders/Scene.tese", "ds");
	}
	catch (const std::exception& e)
	{
		// A shader error must not stop the game from starting; the pack just stays flat.
		LogMessage(std::string("D3D11Drv: tessellation shaders failed to build: ") + e.what());
		return;
	}

	HRESULT result = Device->CreateHullShader(hullBytecode.data(), hullBytecode.size(), nullptr, ScenePass.HullShader.TypedInitPtr());
	ThrowIfFailed(result, "CreateHullShader(ScenePass.HullShader) failed");
	SetDebugName(ScenePass.HullShader, "ScenePass.HullShader");

	result = Device->CreateDomainShader(domainBytecode.data(), domainBytecode.size(), nullptr, ScenePass.DomainShader.TypedInitPtr());
	ThrowIfFailed(result, "CreateDomainShader(ScenePass.DomainShader) failed");
	SetDebugName(ScenePass.DomainShader, "ScenePass.DomainShader");
}

void D3D11RenderDevice::ClearTessellationStages()
{
	Context->HSSetShader(nullptr, nullptr, 0);
	Context->DSSetShader(nullptr, nullptr, 0);
}

void D3D11RenderDevice::CreateScenePass()
{
	std::vector<D3D11_INPUT_ELEMENT_DESC> elements =
	{
		{ "AttrFlags", 0, DXGI_FORMAT_R32_UINT, 0, offsetof(D3D11SceneVertex, Flags), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrPos", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(D3D11SceneVertex, Position), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrTexCoordOne", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(D3D11SceneVertex, TexCoord), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrTexCoordTwo", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(D3D11SceneVertex, TexCoord2), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrTexCoordThree", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(D3D11SceneVertex, TexCoord3), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrTexCoordFour", 0, DXGI_FORMAT_R32G32_FLOAT, 0, offsetof(D3D11SceneVertex, TexCoord4), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrColor", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, offsetof(D3D11SceneVertex, Color), D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "AttrNormal", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, offsetof(D3D11SceneVertex, Normal), D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};

	CreateVertexShader(ScenePass.VertexShader, "ScenePass.VertexShader", ScenePass.InputLayout, "ScenePass.InputLayout", elements, "shaders/Scene.vert");
	CreatePixelShader(ScenePass.PixelShader, "ScenePass.PixelShader", "shaders/Scene.frag");
	CreatePixelShader(ScenePass.PixelShaderAlphaTest, "ScenePass.PixelShaderAlphaTest", "shaders/Scene.frag", { "ALPHATEST" });
	CreatePixelShader(ScenePass.PixelShaderDepthClear, "ScenePass.PixelShaderDepthClear", "shaders/Scene.frag", { "DEPTHCLEAR" });

	CreateTessellationShaders();

	CreateSceneSamplers();

	for (int i = 0; i < 4; i++)
	{
		D3D11_RASTERIZER_DESC rasterizerDesc = {};
		rasterizerDesc.FillMode = D3D11_FILL_SOLID;
		rasterizerDesc.CullMode = D3D11_CULL_NONE;
		rasterizerDesc.FrontCounterClockwise = FALSE;
		rasterizerDesc.DepthClipEnable = FALSE; // Avoid clipping the weapon. The UE1 engine clips the geometry anyway.
		rasterizerDesc.MultisampleEnable = (i % 2) == 1 ? TRUE : FALSE;
		rasterizerDesc.DepthBias = i > 1 ? -128 : 0;
		rasterizerDesc.SlopeScaledDepthBias = i > 1 ? -1.0f : 0;
		HRESULT result = Device->CreateRasterizerState(&rasterizerDesc, ScenePass.RasterizerState[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateRasterizerState(ScenePass.Pipelines.RasterizerState) failed");
		SetDebugName(ScenePass.RasterizerState[i], "ScenePass.RasterizerState");
	}

	for (int i = 0; i < 33; i++)
	{
		D3D11_BLEND_DESC blendDesc = {};
		blendDesc.IndependentBlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendEnable = TRUE;
		if (i < 32)
		{
			switch (i & 3)
			{
			case 0: // PF_Translucent
				blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
				blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
				blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_COLOR;
				blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
				break;
			case 1: // PF_Modulated
				blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_DEST_COLOR;
				blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_DEST_ALPHA;
				blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_SRC_COLOR;
				blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_SRC_ALPHA;
				break;
			case 2: // PF_Highlighted
				blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
				blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
				blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
				blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
				break;
			case 3: // Hmm, is it faster to keep the blend mode enabled or to toggle it?
				blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
				blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
				blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
				blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
				blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
				break;
			}
			if (i & 4) // PF_Invisible
				blendDesc.RenderTarget[0].RenderTargetWriteMask = 0;
			else
				blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		}
		else // PF_SubpixelFont
		{
			blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_BLEND_FACTOR;
			blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_BLEND_FACTOR;
			blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_COLOR;
			blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
			blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		}
		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		// With independent blending on, the third target only gets a write mask if one is set here.
		blendDesc.RenderTarget[2].BlendEnable = FALSE;
		blendDesc.RenderTarget[2].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		HRESULT result = Device->CreateBlendState(&blendDesc, ScenePass.Pipelines[i].BlendState.TypedInitPtr());
		ThrowIfFailed(result, "CreateBlendState(ScenePass.Pipelines.BlendState) failed");
		SetDebugName(ScenePass.Pipelines[i].BlendState, "ScenePass.Pipelines.BlendState");

		D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
		depthStencilDesc.DepthEnable = TRUE;
		depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
		if (i & 8) // PF_Occlude
			depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		else
			depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;

		depthStencilDesc.StencilEnable = TRUE;
		depthStencilDesc.StencilReadMask = 0xff;
		depthStencilDesc.StencilWriteMask = 0xff;
		depthStencilDesc.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL;
		depthStencilDesc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
		depthStencilDesc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
		depthStencilDesc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
		depthStencilDesc.BackFace = depthStencilDesc.FrontFace;

		result = Device->CreateDepthStencilState(&depthStencilDesc, ScenePass.Pipelines[i].DepthStencilState.TypedInitPtr());
		ThrowIfFailed(result, "CreateDepthStencilState(ScenePass.Pipelines.DepthStencilState) failed");
		SetDebugName(ScenePass.Pipelines[i].DepthStencilState, "ScenePass.Pipelines.DepthStencilState");

		if ((i & 16) || i == 32) // PF_Masked or PF_SubpixelFont
			ScenePass.Pipelines[i].PixelShader = ScenePass.PixelShaderAlphaTest;
		else
			ScenePass.Pipelines[i].PixelShader = ScenePass.PixelShader;

		ScenePass.Pipelines[i].PrimitiveTopology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;

		if ((i & 3) == 3 || i == 32)
		{
			ScenePass.Pipelines[i].RasterizerState[0] = ScenePass.RasterizerState[0];
			ScenePass.Pipelines[i].RasterizerState[1] = ScenePass.RasterizerState[1];
		}
		else
		{
			ScenePass.Pipelines[i].RasterizerState[0] = ScenePass.RasterizerState[2];
			ScenePass.Pipelines[i].RasterizerState[1] = ScenePass.RasterizerState[3];
		}

		ScenePass.TilePipelines[i] = ScenePass.Pipelines[i];
		ScenePass.TilePipelines[i].RasterizerState[0] = ScenePass.RasterizerState[0];
		ScenePass.TilePipelines[i].RasterizerState[1] = ScenePass.RasterizerState[1];
	}

	// Stencil pipelines
	for (int i = 0; i < 3; i++)
	{
		D3D11_BLEND_DESC blendDesc = {};
		blendDesc.IndependentBlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendEnable = FALSE;
		blendDesc.RenderTarget[0].RenderTargetWriteMask = 0;
		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = 0;
		blendDesc.RenderTarget[2].BlendEnable = FALSE;
		blendDesc.RenderTarget[2].RenderTargetWriteMask = 0;
		HRESULT result = Device->CreateBlendState(&blendDesc, ScenePass.StencilPipelines[i].BlendState.TypedInitPtr());
		ThrowIfFailed(result, "CreateBlendState(ScenePass.StencilPipelines.BlendState) failed");
		SetDebugName(ScenePass.StencilPipelines[i].BlendState, "ScenePass.StencilPipelines.BlendState");

		D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
		depthStencilDesc.DepthEnable = TRUE;
		depthStencilDesc.DepthFunc = (i == 0) ? D3D11_COMPARISON_LESS_EQUAL : D3D11_COMPARISON_ALWAYS;
		depthStencilDesc.DepthWriteMask = (i == 0) ? D3D11_DEPTH_WRITE_MASK_ZERO : D3D11_DEPTH_WRITE_MASK_ALL;

		static const D3D11_STENCIL_OP stencilOps[] = { D3D11_STENCIL_OP_INCR_SAT, D3D11_STENCIL_OP_DECR_SAT, D3D11_STENCIL_OP_KEEP };
		depthStencilDesc.StencilEnable = TRUE;
		depthStencilDesc.StencilReadMask = 0xff;
		depthStencilDesc.StencilWriteMask = 0xff;
		depthStencilDesc.FrontFace.StencilFunc = D3D11_COMPARISON_EQUAL;
		depthStencilDesc.FrontFace.StencilPassOp = stencilOps[i];
		depthStencilDesc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
		depthStencilDesc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
		depthStencilDesc.BackFace = depthStencilDesc.FrontFace;

		result = Device->CreateDepthStencilState(&depthStencilDesc, ScenePass.StencilPipelines[i].DepthStencilState.TypedInitPtr());
		ThrowIfFailed(result, "CreateDepthStencilState(ScenePass.StencilPipelines.DepthStencilState) failed");
		SetDebugName(ScenePass.StencilPipelines[i].DepthStencilState, "ScenePass.StencilPipelines.DepthStencilState");

		ScenePass.StencilPipelines[i].PixelShader = i < 2 ? ScenePass.PixelShader : ScenePass.PixelShaderDepthClear;
		ScenePass.StencilPipelines[i].PrimitiveTopology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		ScenePass.StencilPipelines[i].RasterizerState[0] = ScenePass.RasterizerState[0];
		ScenePass.StencilPipelines[i].RasterizerState[1] = ScenePass.RasterizerState[1];
	}

	// Line pipeline
	for (int i = 0; i < 2; i++)
	{
		D3D11_BLEND_DESC blendDesc = {};
		blendDesc.IndependentBlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
		blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
		blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		// With independent blending on, the third target only gets a write mask if one is set here.
		blendDesc.RenderTarget[2].BlendEnable = FALSE;
		blendDesc.RenderTarget[2].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		HRESULT result = Device->CreateBlendState(&blendDesc, ScenePass.LinePipeline[i].BlendState.TypedInitPtr());
		ThrowIfFailed(result, "CreateBlendState(ScenePass.LinePipeline.BlendState) failed");
		SetDebugName(ScenePass.LinePipeline[i].BlendState, "ScenePass.LinePipeline.BlendState");

		D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
		depthStencilDesc.DepthEnable = TRUE;
		depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
		depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		result = Device->CreateDepthStencilState(&depthStencilDesc, ScenePass.LinePipeline[i].DepthStencilState.TypedInitPtr());
		ThrowIfFailed(result, "CreateDepthStencilState(ScenePass.LinePipeline.DepthStencilState) failed");
		SetDebugName(ScenePass.LinePipeline[i].DepthStencilState, "ScenePass.LinePipeline.DepthStencilState");

		ScenePass.LinePipeline[i].PixelShader = ScenePass.PixelShader;
		ScenePass.LinePipeline[i].PrimitiveTopology = D3D11_PRIMITIVE_TOPOLOGY_LINELIST;
		ScenePass.LinePipeline[i].RasterizerState[0] = ScenePass.RasterizerState[0];
		ScenePass.LinePipeline[i].RasterizerState[1] = ScenePass.RasterizerState[1];

		if (i == 0)
		{
			ScenePass.LinePipeline[i].MinDepth = 0.0f;
			ScenePass.LinePipeline[i].MaxDepth = 0.1f;
		}
	}

	// Point pipeline
	for (int i = 0; i < 2; i++)
	{
		D3D11_BLEND_DESC blendDesc = {};
		blendDesc.IndependentBlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendEnable = TRUE;
		blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
		blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
		blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
		blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
		blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		blendDesc.RenderTarget[1].BlendEnable = FALSE;
		blendDesc.RenderTarget[1].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		// With independent blending on, the third target only gets a write mask if one is set here.
		blendDesc.RenderTarget[2].BlendEnable = FALSE;
		blendDesc.RenderTarget[2].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		HRESULT result = Device->CreateBlendState(&blendDesc, ScenePass.PointPipeline[i].BlendState.TypedInitPtr());
		ThrowIfFailed(result, "CreateBlendState(ScenePass.LinePipeline.BlendState) failed");
		SetDebugName(ScenePass.PointPipeline[i].BlendState, "ScenePass.PointPipeline.BlendState");

		D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
		depthStencilDesc.DepthEnable = TRUE;
		depthStencilDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
		depthStencilDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		result = Device->CreateDepthStencilState(&depthStencilDesc, ScenePass.PointPipeline[i].DepthStencilState.TypedInitPtr());
		ThrowIfFailed(result, "CreateDepthStencilState(ScenePass.PointPipeline.DepthStencilState) failed");
		SetDebugName(ScenePass.PointPipeline[i].DepthStencilState, "ScenePass.PointPipeline.DepthStencilState");

		ScenePass.PointPipeline[i].PixelShader = ScenePass.PixelShader;
		ScenePass.PointPipeline[i].PrimitiveTopology = D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST;
		ScenePass.PointPipeline[i].RasterizerState[0] = ScenePass.RasterizerState[0];
		ScenePass.PointPipeline[i].RasterizerState[1] = ScenePass.RasterizerState[1];

		if (i == 0)
		{
			ScenePass.PointPipeline[i].MinDepth = 0.0f;
			ScenePass.PointPipeline[i].MaxDepth = 0.1f;
		}
	}

	D3D11_BUFFER_DESC bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DYNAMIC;
	bufDesc.ByteWidth = D3D11SceneVertexBufferSize * sizeof(D3D11SceneVertex);
	bufDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
	bufDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	HRESULT result = Device->CreateBuffer(&bufDesc, nullptr, ScenePass.VertexBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(ScenePass.VertexBuffer) failed");
	SetDebugName(ScenePass.VertexBuffer, "ScenePass.VertexBuffer");

	bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DYNAMIC;
	bufDesc.ByteWidth = SceneIndexBufferSize * sizeof(uint32_t);
	bufDesc.BindFlags = D3D11_BIND_INDEX_BUFFER;
	bufDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
	result = Device->CreateBuffer(&bufDesc, nullptr, ScenePass.IndexBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(ScenePass.IndexBuffer) failed");
	SetDebugName(ScenePass.IndexBuffer, "ScenePass.IndexBuffer");

	bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DEFAULT;
	bufDesc.ByteWidth = sizeof(D3D11ScenePushConstants);
	bufDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	result = Device->CreateBuffer(&bufDesc, nullptr, ScenePass.ConstantBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(ScenePass.ConstantBuffer) failed");
	SetDebugName(ScenePass.ConstantBuffer, "ScenePass.ConstantBuffer");

	bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DEFAULT;
	bufDesc.ByteWidth = sizeof(D3D11PackLightBlock);
	bufDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	result = Device->CreateBuffer(&bufDesc, nullptr, ScenePass.PackLightBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(ScenePass.PackLightBuffer) failed");
	SetDebugName(ScenePass.PackLightBuffer, "ScenePass.PackLightBuffer");
}

void D3D11RenderDevice::CreateSceneSamplers()
{
	for (int i = 0; i < 16; i++)
	{
		int dummyMipmapCount = (i >> 2) & 3;
		D3D11_FILTER filter = (i & 1) ? D3D11_FILTER_MIN_MAG_MIP_POINT : D3D11_FILTER_ANISOTROPIC;
		D3D11_TEXTURE_ADDRESS_MODE addressmode = (i & 2) ? D3D11_TEXTURE_ADDRESS_MIRROR_ONCE : D3D11_TEXTURE_ADDRESS_WRAP;
		D3D11_SAMPLER_DESC samplerDesc = {};
		samplerDesc.MinLOD = (float)dummyMipmapCount;
		samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
		samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
		samplerDesc.BorderColor[0] = 1.0f;
		samplerDesc.BorderColor[1] = 1.0f;
		samplerDesc.BorderColor[2] = 1.0f;
		samplerDesc.BorderColor[3] = 1.0f;
		samplerDesc.MaxAnisotropy = 8;
		samplerDesc.MipLODBias = (float)dummyMipmapCount + LODBias;
		samplerDesc.Filter = filter;
		samplerDesc.AddressU = addressmode;
		samplerDesc.AddressV = addressmode;
		samplerDesc.AddressW = addressmode;
		HRESULT result = Device->CreateSamplerState(&samplerDesc, ScenePass.Samplers[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateSamplerState(ScenePass.Samplers) failed");
		SetDebugName(ScenePass.Samplers[i], "ScenePass.Samplers");
	}

	ScenePass.LODBias = LODBias;
}

void D3D11RenderDevice::ReleaseSceneSamplers()
{
	for (auto& sampler : ScenePass.Samplers)
	{
		sampler.reset();
	}
	ScenePass.LODBias = 0.0f;
}

void D3D11RenderDevice::UpdateLODBias()
{
	if (ScenePass.LODBias != LODBias)
	{
		ReleaseSceneSamplers();
		CreateSceneSamplers();
	}
}

void D3D11RenderDevice::ReleaseScenePass()
{
	ScenePass.VertexShader.reset();
	ScenePass.InputLayout.reset();
	ScenePass.VertexBuffer.reset();
	ScenePass.IndexBuffer.reset();
	ScenePass.ConstantBuffer.reset();
	ScenePass.RasterizerState[0].reset();
	ScenePass.RasterizerState[1].reset();
	ScenePass.RasterizerState[2].reset();
	ScenePass.RasterizerState[3].reset();
	ScenePass.PixelShader.reset();
	ScenePass.PixelShaderAlphaTest.reset();
	ScenePass.PixelShaderDepthClear.reset();
	ReleaseSceneSamplers();
	for (auto& pipeline : ScenePass.Pipelines)
	{
		pipeline.BlendState.reset();
		pipeline.DepthStencilState.reset();
	}
	for (auto& pipeline : ScenePass.TilePipelines)
	{
		pipeline.BlendState.reset();
		pipeline.DepthStencilState.reset();
	}
	for (int i = 0; i < 2; i++)
	{
		ScenePass.LinePipeline[i].BlendState.reset();
		ScenePass.LinePipeline[i].DepthStencilState.reset();
		ScenePass.PointPipeline[i].BlendState.reset();
		ScenePass.PointPipeline[i].DepthStencilState.reset();
	}
}

void D3D11RenderDevice::ReleaseBloomPass()
{
	BloomPass.Extract.reset();
	BloomPass.Combine.reset();
	BloomPass.BlurVertical.reset();
	BloomPass.BlurHorizontal.reset();
	BloomPass.ConstantBuffer.reset();
	BloomPass.AdditiveBlendState.reset();
}

void D3D11RenderDevice::ReleasePresentPass()
{
	PresentPass.PPStepLayout.reset();
	PresentPass.PPStep.reset();
	PresentPass.PPStepVertexBuffer.reset();
	PresentPass.HitResolve.reset();
	for (auto& shader : PresentPass.Present) shader.reset();
	PresentPass.PresentConstantBuffer.reset();
	PresentPass.DitherTextureView.reset();
	PresentPass.DitherTexture.reset();
	PresentPass.BlendState.reset();
	PresentPass.DepthStencilState.reset();
	PresentPass.RasterizerState.reset();
}

void D3D11RenderDevice::ReleaseSceneBuffers()
{
	SceneBuffers.ColorBufferView.reset();
	SceneBuffers.HitBufferView.reset();
	SceneBuffers.HitBufferShaderView.reset();
	SceneBuffers.PPHitBufferView.reset();
	SceneBuffers.DepthBufferView.reset();
	SceneBuffers.DepthShaderView.reset();
	SceneBuffers.NormalShaderView.reset();
	SceneBuffers.NormalBufferView.reset();
	SceneBuffers.NormalBuffer.reset();
	for (int i = 0; i < 2; i++)
	{
		SceneBuffers.GIBufferShaderView[i].reset();
		SceneBuffers.GIBufferView[i].reset();
		SceneBuffers.GIBuffer[i].reset();
	}
	SceneBuffers.GIBufferIndex = 0;
	for (int i = 0; i < 2; i++)
	{
		SceneBuffers.PPImageShaderView[i].reset();
		SceneBuffers.PPImageView[i].reset();
		SceneBuffers.PPImage[i].reset();
	}
	SceneBuffers.ColorBuffer.reset();
	SceneBuffers.StagingHitBuffer.reset();
	SceneBuffers.PPHitBuffer.reset();
	SceneBuffers.HitBuffer.reset();
	SceneBuffers.DepthBuffer.reset();
	for (PPBlurLevel& level : SceneBuffers.BlurLevels)
	{
		level.VTexture.reset();
		level.VTextureRTV.reset();
		level.VTextureSRV.reset();
		level.HTexture.reset();
		level.HTextureRTV.reset();
		level.HTextureSRV.reset();
	}
}

D3D11RenderDevice::ScenePipelineState* D3D11RenderDevice::GetPipeline(uint32_t PolyFlags, bool tile)
{
	int index;
	if (PolyFlags & PF_Translucent)
	{
		index = 0;
	}
	else if (PolyFlags & PF_Modulated)
	{
		index = 1;
	}
	else if (PolyFlags & PF_Highlighted)
	{
		index = 2;
	}
	else
	{
		index = 3;
	}

	if (PolyFlags & PF_Invisible)
	{
		index |= 4;
	}
	if (PolyFlags & PF_Occlude)
	{
		index |= 8;
	}
	if (PolyFlags & PF_Masked)
	{
		index |= 16;
	}

	if (PolyFlags == PF_SubpixelFont)
	{
		index = 32;
	}

	return tile ? &ScenePass.TilePipelines[index] : &ScenePass.Pipelines[index];
}

void D3D11RenderDevice::RunBloomPass()
{
	ID3D11RenderTargetView* rtvs[1] = {};
	ID3D11ShaderResourceView* srvs[1] = {};

	float blurAmount = 0.6f + BloomAmount * (1.9f / 255.0f);
	D3D11BloomPushConstants pushconstants;
	ComputeBlurSamples(7, blurAmount, pushconstants.SampleWeights);

	ID3D11Buffer* vertexBuffers[1] = { PresentPass.PPStepVertexBuffer.get() };
	ID3D11Buffer* cbs[1] = { BloomPass.ConstantBuffer.get() };
	UINT stride = sizeof(vec2);
	UINT offset = 0;
	Context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
	Context->IASetInputLayout(PresentPass.PPStepLayout);
	Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	Context->VSSetShader(PresentPass.PPStep, nullptr, 0);
	Context->RSSetState(PresentPass.RasterizerState);
	Context->PSSetConstantBuffers(0, 1, cbs);
	Context->OMSetDepthStencilState(PresentPass.DepthStencilState, 0);
	Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
	Context->UpdateSubresource(BloomPass.ConstantBuffer, 0, nullptr, &pushconstants, 0, 0);

	D3D11_VIEWPORT viewport = {};
	viewport.MaxDepth = 1.0f;

	// Extract overbright pixels that we want to bloom:
	viewport.Width = (float)SceneBuffers.BlurLevels[0].Width;
	viewport.Height = (float)SceneBuffers.BlurLevels[0].Height;
	rtvs[0] = SceneBuffers.BlurLevels[0].VTextureRTV.get();
	srvs[0] = SceneBuffers.PPImageShaderView[0].get();
	Context->OMSetRenderTargets(1, rtvs, nullptr);
	Context->RSSetViewports(1, &viewport);
	Context->PSSetShader(BloomPass.Extract, nullptr, 0);
	Context->PSSetShaderResources(0, 1, srvs);
	Context->Draw(6, 0);

	// Blur and downscale:
	for (int i = 0; i < SceneBuffers.NumBloomLevels - 1; i++)
	{
		auto& blevel = SceneBuffers.BlurLevels[i];
		auto& next = SceneBuffers.BlurLevels[i + 1];

		viewport.Width = (float)blevel.Width;
		viewport.Height = (float)blevel.Height;
		Context->RSSetViewports(1, &viewport);
		BlurStep(blevel.VTextureSRV, blevel.HTextureRTV, false);
		BlurStep(blevel.HTextureSRV, blevel.VTextureRTV, true);

		// Linear downscale:
		viewport.Width = (float)next.Width;
		viewport.Height = (float)next.Height;
		rtvs[0] = next.VTextureRTV.get();
		srvs[0] = blevel.VTextureSRV.get();
		Context->OMSetRenderTargets(1, rtvs, nullptr);
		Context->RSSetViewports(1, &viewport);
		Context->PSSetShader(BloomPass.Combine, nullptr, 0);
		Context->PSSetShaderResources(0, 1, srvs);
		Context->Draw(6, 0);
	}

	// Blur and upscale:
	for (int i = SceneBuffers.NumBloomLevels - 1; i > 0; i--)
	{
		auto& blevel = SceneBuffers.BlurLevels[i];
		auto& next = SceneBuffers.BlurLevels[i - 1];

		viewport.Width = (float)blevel.Width;
		viewport.Height = (float)blevel.Height;
		Context->RSSetViewports(1, &viewport);
		BlurStep(blevel.VTextureSRV, blevel.HTextureRTV, false);
		BlurStep(blevel.HTextureSRV, blevel.VTextureRTV, true);

		// Linear upscale:
		viewport.Width = (float)next.Width;
		viewport.Height = (float)next.Height;
		rtvs[0] = next.VTextureRTV.get();
		srvs[0] = blevel.VTextureSRV.get();
		Context->OMSetRenderTargets(1, rtvs, nullptr);
		Context->RSSetViewports(1, &viewport);
		Context->PSSetShader(BloomPass.Combine, nullptr, 0);
		Context->PSSetShaderResources(0, 1, srvs);
		Context->Draw(6, 0);
	}

	viewport.Width = (float)SceneBuffers.BlurLevels[0].Width;
	viewport.Height = (float)SceneBuffers.BlurLevels[0].Height;
	Context->RSSetViewports(1, &viewport);
	BlurStep(SceneBuffers.BlurLevels[0].VTextureSRV, SceneBuffers.BlurLevels[0].HTextureRTV, false);
	BlurStep(SceneBuffers.BlurLevels[0].HTextureSRV, SceneBuffers.BlurLevels[0].VTextureRTV, true);

	// Add bloom back to scene post process texture:
	viewport.Width = (float)SceneBuffers.Width;
	viewport.Height = (float)SceneBuffers.Height;
	rtvs[0] = SceneBuffers.PPImageView[0].get();
	srvs[0] = SceneBuffers.BlurLevels[0].VTextureSRV.get();
	Context->OMSetRenderTargets(1, rtvs, nullptr);
	Context->OMSetBlendState(BloomPass.AdditiveBlendState, nullptr, 0xffffffff);
	Context->RSSetViewports(1, &viewport);
	Context->PSSetShader(BloomPass.Combine, nullptr, 0);
	Context->PSSetShaderResources(0, 1, srvs);
	Context->Draw(6, 0);
}

void D3D11RenderDevice::BlurStep(ID3D11ShaderResourceView* input, ID3D11RenderTargetView* output, bool vertical)
{
	Context->OMSetRenderTargets(1, &output, nullptr);
	Context->PSSetShader(vertical ? BloomPass.BlurVertical : BloomPass.BlurHorizontal, nullptr, 0);
	Context->PSSetShaderResources(0, 1, &input);
	Context->Draw(6, 0);
}

float D3D11RenderDevice::ComputeBlurGaussian(float n, float theta) // theta = Blur Amount
{
	return (float)((1.0f / std::sqrtf(2 * 3.14159265359f * theta)) * std::expf(-(n * n) / (2.0f * theta * theta)));
}

void D3D11RenderDevice::ComputeBlurSamples(int sampleCount, float blurAmount, float* sampleWeights)
{
	sampleWeights[0] = ComputeBlurGaussian(0, blurAmount);

	float totalWeights = sampleWeights[0];

	for (int i = 0; i < sampleCount / 2; i++)
	{
		float weight = ComputeBlurGaussian(i + 1.0f, blurAmount);

		sampleWeights[i * 2 + 1] = weight;
		sampleWeights[i * 2 + 2] = weight;

		totalWeights += weight * 2;
	}

	for (int i = 0; i < sampleCount; i++)
	{
		sampleWeights[i] /= totalWeights;
	}
}

// 4x4 inverse by cofactor expansion. The math library provides an inverse for mat3 only, and
// reprojection needs the camera to world direction.
static mat4 InvertMatrix(const mat4& m)
{
	float a[16];
	for (int i = 0; i < 16; i++)
		a[i] = m[i];

	float inv[16];
	inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
	inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
	inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
	inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
	inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
	inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
	inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
	inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
	inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
	inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
	inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
	inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
	inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
	inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
	inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
	inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];

	float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
	if (det > -1e-12f && det < 1e-12f)
		return mat4::identity();

	det = 1.0f / det;
	for (int i = 0; i < 16; i++)
		inv[i] *= det;
	return mat4::from_values(inv);
}

// IEEE half to float. The GI buffer is R16G16B16A16_FLOAT and the readback has to interpret it.
static float HalfToFloat(uint16_t h)
{
	uint32_t sign = (uint32_t)(h & 0x8000u) << 16;
	uint32_t exponent = (h >> 10) & 0x1F;
	uint32_t mantissa = h & 0x3FFu;
	uint32_t bits = 0;
	if (exponent == 0)
	{
		if (mantissa == 0)
		{
			bits = sign;
		}
		else
		{
			int shift = 0;
			while ((mantissa & 0x400u) == 0)
			{
				mantissa <<= 1;
				shift++;
			}
			bits = sign | ((uint32_t)(127 - 15 - shift) << 23) | ((mantissa & 0x3FFu) << 13);
		}
	}
	else if (exponent == 31)
	{
		bits = sign | 0x7F800000u | (mantissa << 13);
	}
	else
	{
		bits = sign | ((exponent - 15 + 127) << 23) | (mantissa << 13);
	}
	union { uint32_t u; float f; } convert;
	convert.u = bits;
	return convert.f;
}

void D3D11RenderDevice::CreateGIPass()
{
	CreatePixelShader(GIPass.GIMarch, "GIPass.GIMarch", "shaders/GI.frag");
	CreatePixelShader(GIPass.GIMarchMS, "GIPass.GIMarchMS", "shaders/GI.frag", { "GI_MSAA" });
	CreatePixelShader(GIPass.GIComposite, "GIPass.GIComposite", "shaders/GIComposite.frag");
	CreatePixelShader(GIPass.GIDenoiseH, "GIPass.GIDenoiseH", "shaders/GIDenoise.frag", { "DENOISE_HORIZONTAL" });
	CreatePixelShader(GIPass.GIDenoiseV, "GIPass.GIDenoiseV", "shaders/GIDenoise.frag", { "DENOISE_VERTICAL" });

	D3D11_BUFFER_DESC bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DEFAULT;
	bufDesc.ByteWidth = sizeof(D3D11GIPushConstants);
	bufDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	HRESULT result = Device->CreateBuffer(&bufDesc, nullptr, GIPass.GIConstantBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(GIPass.GIConstantBuffer) failed");
	SetDebugName(GIPass.GIConstantBuffer, "GIPass.GIConstantBuffer");
}

void D3D11RenderDevice::SetGlobalIlluminationEnabled(bool enabled)
{
	// Screen-space rays need a readable depth buffer, and a readable depth buffer is single
	// sampled, so turning this on turns 4x MSAA off. That trade is the only one D3D11 offers here:
	// there is no depth resolve, and the stencil rules out the depth-only formats. Switching back
	// off restores the previous antialiasing.
	if (enabled)
	{
		if (AntialiasMode != 0)
			SavedAntialiasMode = AntialiasMode;
		AntialiasMode = 0;
	}
	else
	{
		AntialiasMode = SavedAntialiasMode;
	}
	if (SceneBuffers.Width > 0 && SceneBuffers.Height > 0)
	{
		try
		{
			ResizeSceneBuffers(SceneBuffers.Width, SceneBuffers.Height, GetSettingsMultisample());
		}
		catch (const std::exception& e)
		{
			// Rebuilding the scene buffers is allowed to fail on this device; rendering is not.
			LogMessage(std::string("GI: scene buffer rebuild failed: ") + e.what());
			PackGI = false;
			AntialiasMode = SavedAntialiasMode;
			try
			{
				ResizeSceneBuffers(SceneBuffers.Width, SceneBuffers.Height, GetSettingsMultisample());
			}
			catch (const std::exception& e2)
			{
				LogMessage(std::string("GI: could not restore scene buffers: ") + e2.what());
			}
			return;
		}
	}
	if (enabled && !SceneBuffers.DepthShaderView)
		PackGI = false;
	GIDebugPending = enabled;
	GIPrevValid = false;
	LogMessage(std::string("GI: scene buffers ") + (enabled ? "single sampled for depth" : "back to multisampled") +
		", depth " + (SceneBuffers.DepthShaderView ? "readable" : "unreadable"));
}

void D3D11RenderDevice::RunGIPass()
{
	if (!SceneBuffers.GIBuffer[0] || !SceneBuffers.DepthShaderView)
	{
		if (!GILogged)
		{
			GILogged = true;
			LogMessage(std::string("GI: skipped, buffers ") + (SceneBuffers.GIBuffer[0] ? "ready" : "missing") +
				", depth " + (SceneBuffers.DepthShaderView ? "ready" : "unreadable"));
		}
		return;
	}
	if (!GIPass.GIMarch || !GIPass.GIComposite || !GIPass.GIConstantBuffer)
		return;

	if (SceneBuffers.Multisample > 1)
	{
		if (!GILogged)
		{
			GILogged = true;
			LogMessage("GI: skipped, scene buffers are multisampled");
		}
		return;
	}
	ID3D11PixelShader* marchShader = GIPass.GIMarch;
	if (!marchShader)
		return;

	if (!GILogged)
	{
		GILogged = true;
		LogMessage("GI: marching at " + std::to_string(SceneBuffers.GIBufferSizeX) + "x" + std::to_string(SceneBuffers.GIBufferSizeY) +
			" strength " + std::to_string(GIStrength) + ", depth " + (SceneBuffers.DepthShaderView ? "readable" : "unavailable"));
	}

	D3D11GIPushConstants pushconstants = {};
	pushconstants.ViewToClip = CurrentFrame->Projection;
	pushconstants.ProjParams = vec4(1.0f, 32768.0f, RProjZ, Aspect);
	// y = ray length in view units, z = steps per ray. Twelve rays of six steps is the budget:
	// short enough to survive this GPU, long enough to reach the wall opposite a corner.
	pushconstants.GIParams = vec4(GIStrength, 256.0f, 6.0f, (float)GIFrameCounter);
	pushconstants.Screen = vec4((float)SceneBuffers.GIBufferSizeX, (float)SceneBuffers.GIBufferSizeY,
		(float)SceneBuffers.Width, (float)SceneBuffers.Height);
	pushconstants.CameraToWorld = InvertMatrix(CurrentFrame->WorldToView);
	pushconstants.WorldToViewPrev = GIPrevWorldToView;
	pushconstants.ProjectionPrev = GIPrevProjection;
	// History stays off. Blending the previous frame in was meant to hold the term steady, and in
	// practice it left the previous image of the light on screen: the ghosting was worse than the
	// movement it was trying to cure. The shader keeps the branch for when there is a velocity
	// buffer to reproject with properly.
	pushconstants.HistoryParams = vec4(0.0f, 0.0f, 0.0f, 0.0f);
	GIFrameCounter++;

	D3D11_VIEWPORT viewport = {};
	viewport.MaxDepth = 1.0f;
	viewport.Width = (float)SceneBuffers.GIBufferSizeX;
	viewport.Height = (float)SceneBuffers.GIBufferSizeY;

	UINT stride = sizeof(vec2);
	UINT offset = 0;
	ID3D11Buffer* vertexBuffers[1] = { PresentPass.PPStepVertexBuffer.get() };
	ID3D11Buffer* cbs[1] = { GIPass.GIConstantBuffer.get() };
	Context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
	Context->IASetInputLayout(PresentPass.PPStepLayout);
	Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	Context->VSSetShader(PresentPass.PPStep, nullptr, 0);
	Context->RSSetState(PresentPass.RasterizerState);
	Context->OMSetDepthStencilState(PresentPass.DepthStencilState, 0);
	Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
	Context->PSSetConstantBuffers(0, 1, cbs);
	Context->UpdateSubresource(GIPass.GIConstantBuffer, 0, nullptr, &pushconstants, 0, 0);

	const int currentIndex = SceneBuffers.GIBufferIndex;
	const int historyIndex = 1 - currentIndex;

	// The march: scene colour and depth in, indirect light out, last frame's result as history.
	{
		ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.GIBufferView[currentIndex].get() };
		ID3D11ShaderResourceView* srvs[4] = { SceneBuffers.PPImageShaderView[0].get(), SceneBuffers.DepthShaderView.get(),
			SceneBuffers.GIBufferShaderView[historyIndex].get(), SceneBuffers.NormalShaderView.get() };
		Context->OMSetRenderTargets(1, rtvs, nullptr);
		Context->RSSetViewports(1, &viewport);
		Context->PSSetShader(marchShader, nullptr, 0);
		Context->PSSetShaderResources(0, 4, srvs);
		Context->Draw(6, 0);
		ID3D11ShaderResourceView* nullsrvs[4] = { nullptr, nullptr, nullptr, nullptr };
		Context->PSSetShaderResources(0, 4, nullsrvs);
	}

	// Two separable passes over the gather. The march can only afford a handful of rays per pixel,
	// and a spread that respects surface boundaries is what turns a coarse term into a smooth one.
	// The first pass writes into the buffer that was read as history a moment ago, the second back
	// into the current result, so no extra target is needed.
	if (false && GIPass.GIDenoiseH && GIPass.GIDenoiseV)
	{
		viewport.Width = (float)SceneBuffers.GIBufferSizeX;
		viewport.Height = (float)SceneBuffers.GIBufferSizeY;
		Context->RSSetViewports(1, &viewport);
		Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
		for (int pass = 0; pass < 2; pass++)
		{
			const int source = pass == 0 ? currentIndex : historyIndex;
			const int target = pass == 0 ? historyIndex : currentIndex;
			ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.GIBufferView[target].get() };
			ID3D11ShaderResourceView* srvs[2] = { SceneBuffers.GIBufferShaderView[source].get(), SceneBuffers.DepthShaderView.get() };
			Context->OMSetRenderTargets(1, rtvs, nullptr);
			Context->PSSetShader(pass == 0 ? GIPass.GIDenoiseH : GIPass.GIDenoiseV, nullptr, 0);
			Context->PSSetShaderResources(0, 2, srvs);
			Context->Draw(6, 0);
			ID3D11ShaderResourceView* nullsrvs[2] = { nullptr, nullptr };
			Context->PSSetShaderResources(0, 2, nullsrvs);
		}
	}

	// One shot readback of the half resolution result: "the image did not change" has to be
	// distinguishable from "the term is zero" without guessing.
	if (GIDebugPending)
	{
		GIDebugPending = false;
		GIDebugRemaining = 8;
	}

	if (GIDebugRemaining > 0 && SceneBuffers.GIBuffer[currentIndex])
	{
		GIDebugRemaining--;
		D3D11_TEXTURE2D_DESC desc = {};
		SceneBuffers.GIBuffer[currentIndex]->GetDesc(&desc);
		if (!GIDebugStaging)
		{
			D3D11_TEXTURE2D_DESC staging = desc;
			staging.BindFlags = 0;
			staging.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
			staging.Usage = D3D11_USAGE_STAGING;
			staging.MiscFlags = 0;
			HRESULT stagingResult = Device->CreateTexture2D(&staging, nullptr, GIDebugStaging.TypedInitPtr());
			if (FAILED(stagingResult))
				GIDebugStaging.reset();
		}
		if (GIDebugStaging)
		{
			Context->CopyResource(GIDebugStaging, SceneBuffers.GIBuffer[currentIndex]);
			D3D11_MAPPED_SUBRESOURCE mapped = {};
			if (SUCCEEDED(Context->Map(GIDebugStaging, 0, D3D11_MAP_READ, 0, &mapped)))
			{
				// The buffer is half float. Reading it as float was how the first readback reported
				// a peak equal to its mean: it was resampling the same bytes over and over.
				const bool halfFloat = desc.Format == DXGI_FORMAT_R16G16B16A16_FLOAT;
				float peak = 0.0f;
				double total = 0.0;
				int counted = 0;
				int lit = 0;
				for (UINT y = 0; y < desc.Height; y += 4)
				{
					const char* row = (const char*)mapped.pData + y * mapped.RowPitch;
					for (UINT x = 0; x < desc.Width; x += 4)
					{
						float rgb[3];
						for (int c = 0; c < 3; c++)
						{
							if (halfFloat)
								rgb[c] = HalfToFloat(((const uint16_t*)row)[x * 4 + c]);
							else
								rgb[c] = ((const float*)row)[x * 4 + c];
						}
						float m = (std::max)(rgb[0], (std::max)(rgb[1], rgb[2]));
						if (m > peak)
							peak = m;
						if (m > 0.002f)
							lit++;
						total += m;
						counted++;
					}
				}
				Context->Unmap(GIDebugStaging, 0);
				char stats[200];
				snprintf(stats, sizeof(stats), "GI: frame %d peak %.4f mean %.4f, %d of %d samples lit",
					8 - GIDebugRemaining, peak, counted > 0 ? (float)(total / counted) : 0.0f, lit, counted);
				LogMessage(stats);
			}
		}

		// What the gather is being given: if the surface pass is not writing normals, every ray
		// points into the wall and the term collapses to nothing, which looks like "it does nothing".
		if (SceneBuffers.NormalBuffer)
		{
			D3D11_TEXTURE2D_DESC normalDesc = {};
			SceneBuffers.NormalBuffer->GetDesc(&normalDesc);
			if (!GIDebugNormalStaging)
			{
				D3D11_TEXTURE2D_DESC stagingDesc = normalDesc;
				stagingDesc.BindFlags = 0;
				stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
				stagingDesc.Usage = D3D11_USAGE_STAGING;
				stagingDesc.MiscFlags = 0;
				if (FAILED(Device->CreateTexture2D(&stagingDesc, nullptr, GIDebugNormalStaging.TypedInitPtr())))
					GIDebugNormalStaging.reset();
			}
			if (GIDebugNormalStaging && normalDesc.SampleDesc.Count == 1)
			{
				Context->CopyResource(GIDebugNormalStaging, SceneBuffers.NormalBuffer);
				D3D11_MAPPED_SUBRESOURCE mapped = {};
				if (SUCCEEDED(Context->Map(GIDebugNormalStaging, 0, D3D11_MAP_READ, 0, &mapped)))
				{
					int valid = 0;
					int normalCounted = 0;
					float lengthSum = 0.0f;
					for (UINT y = 0; y < normalDesc.Height; y += 16)
					{
						const uint8_t* row = (const uint8_t*)mapped.pData + y * mapped.RowPitch;
						for (UINT x = 0; x < normalDesc.Width; x += 16)
						{
							float nx = row[x * 4 + 0] / 255.0f * 2.0f - 1.0f;
							float ny = row[x * 4 + 1] / 255.0f * 2.0f - 1.0f;
							float nz = row[x * 4 + 2] / 255.0f * 2.0f - 1.0f;
							float len = sqrtf(nx * nx + ny * ny + nz * nz);
							lengthSum += len;
							if (len > 0.5f)
								valid++;
							normalCounted++;
						}
					}
					Context->Unmap(GIDebugNormalStaging, 0);
					char normalStats[200];
					snprintf(normalStats, sizeof(normalStats), "GI: normal buffer %d of %d valid, mean length %.3f",
						valid, normalCounted, normalCounted > 0 ? lengthSum / normalCounted : 0.0f);
					LogMessage(normalStats);
				}
			}
		}
	}

	// Composite: add the indirect term over the scene, the same way bloom adds its glow.
	{
		ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.PPImageView[0].get() };
		ID3D11ShaderResourceView* srvs[2] = { SceneBuffers.GIBufferShaderView[currentIndex].get(), SceneBuffers.DepthShaderView.get() };
		viewport.Width = (float)SceneBuffers.Width;
		viewport.Height = (float)SceneBuffers.Height;
		Context->OMSetRenderTargets(1, rtvs, nullptr);
		Context->RSSetViewports(1, &viewport);
		Context->OMSetBlendState(BloomPass.AdditiveBlendState, nullptr, 0xffffffff);
		Context->PSSetShader(GIPass.GIComposite, nullptr, 0);
		Context->PSSetShaderResources(0, 2, srvs);
		Context->Draw(6, 0);
		ID3D11ShaderResourceView* nullsrvs[2] = { nullptr, nullptr };
		Context->PSSetShaderResources(0, 2, nullsrvs);
		Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
	}

	// What was just written becomes next frame's history, and this frame's camera becomes the one
	// history is reprojected through.
	SceneBuffers.GIBufferIndex = historyIndex;
	GIPrevWorldToView = CurrentFrame->WorldToView;
	GIPrevProjection = CurrentFrame->Projection;
	GIPrevValid = true;
}

void D3D11RenderDevice::CreateBloomPass()
{
	CreatePixelShader(BloomPass.Extract, "BloomPass.Extract", "shaders/BloomExtract.frag");
	CreatePixelShader(BloomPass.Combine, "BloomPass.Combine", "shaders/BloomCombine.frag");
	CreatePixelShader(BloomPass.BlurVertical, "BloomPass.BlurVertical", "shaders/Blur.frag", { "BLUR_VERTICAL" });
	CreatePixelShader(BloomPass.BlurHorizontal, "BloomPass.BlurHorizontal", "shaders/Blur.frag", { "BLUR_HORIZONTAL" });

	D3D11_BUFFER_DESC bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DEFAULT;
	bufDesc.ByteWidth = sizeof(D3D11BloomPushConstants);
	bufDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	HRESULT result = Device->CreateBuffer(&bufDesc, nullptr, BloomPass.ConstantBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(BloomPass.ConstantBuffer) failed");
	SetDebugName(BloomPass.ConstantBuffer, "BloomPass.ConstantBuffer");

	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	blendDesc.RenderTarget[0].BlendEnable = TRUE;
	blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
	result = Device->CreateBlendState(&blendDesc, BloomPass.AdditiveBlendState.TypedInitPtr());
	ThrowIfFailed(result, "CreateBlendState(BloomPass.AdditiveBlendState) failed");
	SetDebugName(BloomPass.AdditiveBlendState, "BloomPass.AdditiveBlendState");
}

void D3D11RenderDevice::CreatePresentPass()
{
	std::vector<vec2> positions =
	{
		vec2(-1.0, -1.0),
		vec2( 1.0, -1.0),
		vec2(-1.0,  1.0),
		vec2(-1.0,  1.0),
		vec2( 1.0, -1.0),
		vec2( 1.0,  1.0)
	};

	D3D11_BUFFER_DESC bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_IMMUTABLE;
	bufDesc.ByteWidth = (UINT)(positions.size() * sizeof(vec2));
	bufDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;

	D3D11_SUBRESOURCE_DATA initData = {};
	initData.pSysMem = positions.data();

	HRESULT result = Device->CreateBuffer(&bufDesc, &initData, PresentPass.PPStepVertexBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(PresentPass.PPStepVertexBuffer) failed");
	SetDebugName(PresentPass.PPStepVertexBuffer, "PresentPass.PPStepVertexBuffer");

	bufDesc = {};
	bufDesc.Usage = D3D11_USAGE_DEFAULT;
	bufDesc.ByteWidth = sizeof(D3D11PresentPushConstants);
	bufDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	result = Device->CreateBuffer(&bufDesc, nullptr, PresentPass.PresentConstantBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(PresentPass.PresentConstantBuffer) failed");
	SetDebugName(PresentPass.PresentConstantBuffer, "PresentPass.PresentConstantBuffer");

	std::vector<D3D11_INPUT_ELEMENT_DESC> elements =
	{
		{ "AttrPos", 0, DXGI_FORMAT_R32G32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};

	CreateVertexShader(PresentPass.PPStep, "PresentPass.PPStep", PresentPass.PPStepLayout, "PresentPass.PPStepLayout", elements, "shaders/PPStep.vert");

	static const char* transferFunctions[2] = { nullptr, "HDR_MODE" };
	static const char* gammaModes[2] = { "GAMMA_MODE_D3D9", "GAMMA_MODE_XOPENGL" };
	static const char* colorModes[4] = { nullptr, "COLOR_CORRECT_MODE0", "COLOR_CORRECT_MODE1", "COLOR_CORRECT_MODE2" };
	for (int i = 0; i < 16; i++)
	{
		std::vector<std::string> defines;
		if (transferFunctions[i & 1]) defines.push_back(transferFunctions[i & 1]);
		if (gammaModes[(i >> 1) & 1]) defines.push_back(gammaModes[(i >> 1) & 1]);
		if (colorModes[(i >> 2) & 3]) defines.push_back(colorModes[(i >> 2) & 3]);

		CreatePixelShader(PresentPass.Present[i], "PresentPass.Present", "shaders/Present.frag", defines);
	}

	CreatePixelShader(PresentPass.HitResolve, "PresentPass.HitResolve", "shaders/HitResolve.frag");

	static const float ditherdata[64] =
	{
		.0078125, .2578125, .1328125, .3828125, .0234375, .2734375, .1484375, .3984375,
		.7578125, .5078125, .8828125, .6328125, .7734375, .5234375, .8984375, .6484375,
		.0703125, .3203125, .1953125, .4453125, .0859375, .3359375, .2109375, .4609375,
		.8203125, .5703125, .9453125, .6953125, .8359375, .5859375, .9609375, .7109375,
		.0390625, .2890625, .1640625, .4140625, .0546875, .3046875, .1796875, .4296875,
		.7890625, .5390625, .9140625, .6640625, .8046875, .5546875, .9296875, .6796875,
		.1015625, .3515625, .2265625, .4765625, .1171875, .3671875, .2421875, .4921875,
		.8515625, .6015625, .9765625, .7265625, .8671875, .6171875, .9921875, .7421875
	};

	initData = {};
	initData.pSysMem = ditherdata;
	initData.SysMemPitch = sizeof(float) * 8;

	D3D11_TEXTURE2D_DESC texDesc = {};
	texDesc.Usage = D3D11_USAGE_IMMUTABLE;
	texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	texDesc.Format = DXGI_FORMAT_R32_FLOAT;
	texDesc.Width = 8;
	texDesc.Height = 8;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.SampleDesc.Count = 1;
	result = Device->CreateTexture2D(&texDesc, &initData, PresentPass.DitherTexture.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(DitherTexture) failed");
	SetDebugName(PresentPass.DitherTexture, "PresentPass.DitherTexture");

	result = Device->CreateShaderResourceView(PresentPass.DitherTexture, nullptr, PresentPass.DitherTextureView.TypedInitPtr());
	ThrowIfFailed(result, "CreateShaderResourceView(DitherTexture) failed");
	SetDebugName(PresentPass.DitherTextureView, "PresentPass.DitherTextureView");

	D3D11_BLEND_DESC blendDesc = {};
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	result = Device->CreateBlendState(&blendDesc, PresentPass.BlendState.TypedInitPtr());
	ThrowIfFailed(result, "CreateBlendState(PresentPass.BlendState) failed");
	SetDebugName(PresentPass.BlendState, "PresentPass.BlendState");

	D3D11_DEPTH_STENCIL_DESC depthStencilDesc = {};
	depthStencilDesc.DepthFunc = D3D11_COMPARISON_ALWAYS;
	result = Device->CreateDepthStencilState(&depthStencilDesc, PresentPass.DepthStencilState.TypedInitPtr());
	ThrowIfFailed(result, "CreateDepthStencilState(PresentPass.DepthStencilState) failed");
	SetDebugName(PresentPass.DepthStencilState, "PresentPass.DepthStencilState");

	D3D11_RASTERIZER_DESC rasterizerDesc = {};
	rasterizerDesc.FillMode = D3D11_FILL_SOLID;
	rasterizerDesc.CullMode = D3D11_CULL_NONE;
	result = Device->CreateRasterizerState(&rasterizerDesc, PresentPass.RasterizerState.TypedInitPtr());
	ThrowIfFailed(result, "CreateRasterizerState(PresentPass.RasterizerState) failed");
	SetDebugName(PresentPass.RasterizerState, "PresentPass.RasterizerState");
}

void D3D11RenderDevice::Flush(bool AllowPrecache)
{
	DrawBatches();
	SurfaceLogs = 0;	// a new map logs its own surfaces
	CentreLogs = 0;
	CentreLastName.clear();

	ClearTextureCache();

	if (AllowPrecache && UsePrecache)
		PrecacheOnFlip = 1;
}

void D3D11RenderDevice::MapVertices(bool nextBuffer)
{
	if (!SceneVertices)
	{
		D3D11_MAPPED_SUBRESOURCE mappedVertexBuffer = {};
		HRESULT result = Context->Map(ScenePass.VertexBuffer, 0, nextBuffer ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mappedVertexBuffer);
		if (SUCCEEDED(result))
		{
			SceneVertices = (D3D11SceneVertex*)mappedVertexBuffer.pData;
		}
	}

	if (!SceneIndexes)
	{
		D3D11_MAPPED_SUBRESOURCE mappedIndexBuffer = {};
		HRESULT result = Context->Map(ScenePass.IndexBuffer, 0, nextBuffer ? D3D11_MAP_WRITE_DISCARD : D3D11_MAP_WRITE_NO_OVERWRITE, 0, &mappedIndexBuffer);
		if (SUCCEEDED(result))
		{
			SceneIndexes = (uint32_t*)mappedIndexBuffer.pData;
		}
	}
}

void D3D11RenderDevice::UnmapVertices()
{
	if (SceneVertices)
	{
		Context->Unmap(ScenePass.VertexBuffer, 0);
		SceneVertices = nullptr;
	}

	if (SceneIndexes)
	{
		Context->Unmap(ScenePass.IndexBuffer, 0);
		SceneIndexes = nullptr;
	}
}

void D3D11RenderDevice::Lock(vec4 InFlashScale, vec4 InFlashFog, vec4 ScreenClear, uint8_t* InHitData, int* InHitSize)
{
	if (Viewport->GetNativePixelWidth() != CurrentSizeX || Viewport->GetNativePixelHeight() != CurrentSizeY)
	{
		if (!SetRes(Viewport->GetNativePixelWidth(), Viewport->GetNativePixelHeight(), CurrentFullscreen))
		{
			Exception::Throw("Could not resize D3D11RenderDevice");
		}
	}

	nulltex = Textures->GetNullTexture();

	int wantedBufferCount = UseVSync ? 2 : 3;
	if (BufferCount != wantedBufferCount)
	{
		BufferCount = wantedBufferCount;
		ReleaseSwapChainResources();
		UpdateSwapChain();
	}

	if (CurrentSizeX && CurrentSizeY)
	{
		try
		{
			ResizeSceneBuffers(CurrentSizeX, CurrentSizeY, GetSettingsMultisample());
		}
		catch (const std::exception& e)
		{
			LogMessage(std::string("Could not resize scene buffers: ") + e.what());
			return;
		}
	}

	HitData = InHitData;
	HitSize = InHitSize;

	FlashScale = InFlashScale;
	FlashFog = InFlashFog;

	// Geometry relief spends a bounded number of vertices per frame; every frame starts clean.
	SubdivisionVertices = 0;
	SubdivisionSurfaces = 0;
	SubdivisionSkipped = 0;

	FLOAT color[4] = { ScreenClear.x, ScreenClear.y, ScreenClear.z, ScreenClear.w };
	FLOAT zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	ID3D11RenderTargetView* views[3] = { SceneBuffers.ColorBufferView, SceneBuffers.HitBufferView, SceneBuffers.NormalBufferView };
	Context->ClearRenderTargetView(SceneBuffers.ColorBufferView, color);
	Context->ClearRenderTargetView(SceneBuffers.HitBufferView, zero);
	int targetCount = 2;
	// Bound only when the gather will read it: the shader writes SV_Target2 either way, and an
	// unbound target costs nothing.
	if (PackGI && SceneBuffers.NormalBufferView)
	{
		FLOAT flat[4] = { 0.5f, 0.5f, 0.5f, 1.0f };
		Context->ClearRenderTargetView(SceneBuffers.NormalBufferView, flat);
		targetCount = 3;
	}
	Context->ClearDepthStencilView(SceneBuffers.DepthBufferView, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
	Context->OMSetRenderTargets(targetCount, views, SceneBuffers.DepthBufferView);

	UINT stride = sizeof(D3D11SceneVertex);
	UINT offset = 0;
	ID3D11Buffer* vertexBuffers[1] = { ScenePass.VertexBuffer.get() };
	ID3D11Buffer* cbs[1] = { ScenePass.ConstantBuffer.get() };
	Context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
	Context->IASetIndexBuffer(ScenePass.IndexBuffer, DXGI_FORMAT_R32_UINT, 0);
	Context->IASetInputLayout(ScenePass.InputLayout);
	ClearTessellationStages();
	Context->VSSetShader(ScenePass.VertexShader, nullptr, 0);
	Context->VSSetConstantBuffers(0, 1, cbs);

	D3D11_RECT box = {};
	box.right = CurrentSizeX;
	box.bottom = CurrentSizeY;
	Context->RSSetScissorRects(1, &box);

	MapVertices(true);

	SceneConstants.HitIndex = 0;
	ForceHitIndex = -1;

	IsLocked = true;
}

D3D11PresentPushConstants D3D11RenderDevice::GetD3D11PresentPushConstants()
{
	D3D11PresentPushConstants pushconstants;
	pushconstants.PostParams = vec4(PostProcess ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f);
	pushconstants.HdrScale = 0.8f + HdrScale * (3.0f / 255.0f);
	if (IsOrtho)
	{
		pushconstants.GammaCorrection = { 1.0f };
		pushconstants.Contrast = 1.0f;
		pushconstants.Saturation = 1.0f;
		pushconstants.Brightness = 0.0f;
	}
	else
	{
		float brightness = clamp(Brightness * 2.0f, 0.05f, 2.99f);

		if (GammaMode == 0)
		{
			float invGammaRed = 1.0f / std::max(brightness + GammaOffset + GammaOffsetRed, 0.001f);
			float invGammaGreen = 1.0f / std::max(brightness + GammaOffset + GammaOffsetGreen, 0.001f);
			float invGammaBlue = 1.0f / std::max(brightness + GammaOffset + GammaOffsetBlue, 0.001f);
			pushconstants.GammaCorrection = vec4(invGammaRed, invGammaGreen, invGammaBlue, 0.0f);
		}
		else
		{
			float invGammaRed = (GammaOffset + GammaOffsetRed + 2.0f) > 0.0f ? 1.0f / (GammaOffset + GammaOffsetRed + 1.0f) : 1.0f;
			float invGammaGreen = (GammaOffset + GammaOffsetGreen + 2.0f) > 0.0f ? 1.0f / (GammaOffset + GammaOffsetGreen + 1.0f) : 1.0f;
			float invGammaBlue = (GammaOffset + GammaOffsetBlue + 2.0f) > 0.0f ? 1.0f / (GammaOffset + GammaOffsetBlue + 1.0f) : 1.0f;
			pushconstants.GammaCorrection = vec4(invGammaRed, invGammaGreen, invGammaBlue, brightness);
		}

		// pushconstants.Contrast = clamp(Contrast, 0.1f, 3.f);
		if (Contrast >= 128)
		{
			pushconstants.Contrast = 1.0f + (Contrast - 128) / 127.0f * 3.0f;
		}
		else
		{
			pushconstants.Contrast = std::max(Contrast / 128.0f, 0.1f);
		}

		// pushconstants.Saturation = clamp(Saturation, -1.0f, 1.0f);
		pushconstants.Saturation = 1.0f - 2.0f * (255 - Saturation) / 255.0f;

		// pushconstants.Brightness = clamp(LinearBrightness, -1.8f, 1.8f);
		if (LinearBrightness >= 128)
		{
			pushconstants.Brightness = (LinearBrightness - 128) / 127.0f * 1.8f;
		}
		else
		{
			pushconstants.Brightness = (128 - LinearBrightness) / 128.0f * -1.8f;
		}
	}
	return pushconstants;
}

void D3D11RenderDevice::Unlock(bool Blit)
{
	if (!IsLocked) // Don't trust the engine.
		return;

	DrawBatches();
	UnmapVertices();

	Batch.SceneIndexStart = 0;
	D3D11SceneVertexPos = 0;
	SceneIndexPos = 0;

	if (Blit)
	{
		if (SceneBuffers.Multisample > 1)
		{
			Context->ResolveSubresource(SceneBuffers.PPImage[0], 0, SceneBuffers.ColorBuffer, 0, DXGI_FORMAT_R16G16B16A16_FLOAT);
		}
		else
		{
			Context->CopyResource(SceneBuffers.PPImage[0], SceneBuffers.ColorBuffer);
		}

		if (Bloom)
		{
			RunBloomPass();
		}

		// After bloom, so the indirect term sees the same image the present pass will read.
		if (PackGI)
		{
			RunGIPass();
		}

		ID3D11RenderTargetView* rtvs[1] = { BackBufferView.get() };
		Context->OMSetRenderTargets(1, rtvs, nullptr);

		D3D11_VIEWPORT viewport = {};
		viewport.Width = (float)CurrentSizeX;
		viewport.Height = (float)CurrentSizeY;
		viewport.MaxDepth = 1.0f;
		Context->RSSetViewports(1, &viewport);

		D3D11PresentPushConstants pushconstants = GetD3D11PresentPushConstants();

		// Select present shader based on what the user is actually using
		int presentShader = 0;
		if (ActiveHdr) presentShader |= 1;
		if (GammaMode == 1) presentShader |= 2;
		if (pushconstants.Brightness != 0.0f || pushconstants.Contrast != 1.0f || pushconstants.Saturation != 1.0f) presentShader |= (clamp(GrayFormula, 0, 2) + 1) << 2;

		UINT stride = sizeof(vec2);
		UINT offset = 0;
		ID3D11Buffer* vertexBuffers[1] = { PresentPass.PPStepVertexBuffer.get()};
		ID3D11ShaderResourceView* psResources[] = { SceneBuffers.PPImageShaderView[0], PresentPass.DitherTextureView};
		ID3D11Buffer* cbs[1] = { PresentPass.PresentConstantBuffer.get() };
		Context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
		Context->IASetInputLayout(PresentPass.PPStepLayout);
		Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		ClearTessellationStages();
		Context->VSSetShader(PresentPass.PPStep, nullptr, 0);
		Context->RSSetState(PresentPass.RasterizerState);
		Context->PSSetShader(PresentPass.Present[presentShader], nullptr, 0);
		Context->PSSetConstantBuffers(0, 1, cbs);
		Context->PSSetShaderResources(0, 2, psResources);
		Context->OMSetDepthStencilState(PresentPass.DepthStencilState, 0);
		Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
		Context->UpdateSubresource(PresentPass.PresentConstantBuffer, 0, nullptr, &pushconstants, 0, 0);
		Context->Draw(6, 0);

		if (SwapChain1)
		{
			UINT flags = 0;
			if (!UseVSync && !CurrentFullscreen && DxgiSwapChainAllowTearing)
				flags |= DXGI_PRESENT_ALLOW_TEARING;

			DXGI_PRESENT_PARAMETERS presentParams = {};
			SwapChain1->Present1(UseVSync ? 1 : 0, flags, &presentParams);
		}
		else
		{
			SwapChain->Present(UseVSync ? 1 : 0, 0);
		}

		Batch.Pipeline = nullptr;
		Batch.Tex = nullptr;
		Batch.Lightmap = nullptr;
		Batch.Detailtex = nullptr;
		Batch.Macrotex = nullptr;
		Batch.Bumpmap = nullptr;
		Batch.Heightmap = nullptr;
		Batch.SceneIndexStart = 0;

		UpdateLODBias();
	}

	if (HitData)
	{
		D3D11_BOX box = {};
		box.left = HitX;
		box.right = HitX + HitWidth;
		box.top = SceneBuffers.Height - HitY - HitHeight;
		box.bottom = SceneBuffers.Height - HitY;
		box.front = 0;
		box.back = 1;

		// Resolve multisampling
		if (SceneBuffers.Multisample > 1)
		{
			ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.PPHitBufferView.get() };
			Context->OMSetRenderTargets(1, rtvs, nullptr);

			D3D11_VIEWPORT viewport = {};
			viewport.TopLeftX = (float)box.left;
			viewport.TopLeftY = (float)box.top;
			viewport.Width = (float)(box.right - box.left);
			viewport.Height = (float)(box.bottom - box.top);
			viewport.MaxDepth = 1.0f;
			Context->RSSetViewports(1, &viewport);

			UINT stride = sizeof(vec2);
			UINT offset = 0;
			ID3D11Buffer* vertexBuffers[1] = { PresentPass.PPStepVertexBuffer.get() };
			ID3D11ShaderResourceView* srvs[1] = { SceneBuffers.HitBufferShaderView.get() };
			Context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
			Context->IASetInputLayout(PresentPass.PPStepLayout);
			Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
			ClearTessellationStages();
		Context->VSSetShader(PresentPass.PPStep, nullptr, 0);
			Context->RSSetState(PresentPass.RasterizerState);
			Context->PSSetShader(PresentPass.HitResolve, nullptr, 0);
			Context->PSSetShaderResources(0, 1, srvs);
			Context->OMSetDepthStencilState(PresentPass.DepthStencilState, 0);
			Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);

			Context->Draw(6, 0);
		}
		else
		{
			Context->CopySubresourceRegion(SceneBuffers.PPHitBuffer, 0, box.left, box.top, 0, SceneBuffers.HitBuffer, 0, &box);
		}

		// Copy the hit buffer to a mappable texture, but only the part we want to examine
		Context->CopySubresourceRegion(SceneBuffers.StagingHitBuffer, 0, 0, 0, 0, SceneBuffers.PPHitBuffer, 0, &box);

		// Lock the buffer and look for the last hit
		int hit = 0;
		D3D11_MAPPED_SUBRESOURCE mapping = {};
		HRESULT result = Context->Map(SceneBuffers.StagingHitBuffer, 0, D3D11_MAP_READ, 0, &mapping);
		if (SUCCEEDED(result))
		{
			int width = HitWidth;
			int height = HitHeight;
			for (int y = 0; y < height; y++)
			{
				const int* line = (const int*)(((const char*)mapping.pData) + y * mapping.RowPitch);
				for (int x = 0; x < width; x++)
				{
					hit = std::max(hit, line[x]);
				}
			}
			Context->Unmap(SceneBuffers.StagingHitBuffer, 0);
		}
		hit--;

		hit = std::max(hit, ForceHitIndex);

		if (hit >= 0 && hit < (int)HitQueries.size())
		{
			const HitQuery& query = HitQueries[hit];
			memcpy(HitData, HitBuffer.data() + query.Start, query.Count);
			*HitSize = query.Count;
		}
		else
		{
			*HitSize = 0;
		}
	}

	Context->OMSetRenderTargets(0, nullptr, nullptr);

	HitQueryStack.clear();
	HitQueries.clear();
	HitBuffer.clear();
	HitData = nullptr;
	HitSize = nullptr;

	IsLocked = false;

	PrintDebugLayerMessages();
}

void D3D11RenderDevice::PushHit(const uint8_t* Data, int Count)
{
	if (Count <= 0) return;
	HitQueryStack.insert(HitQueryStack.end(), Data, Data + Count);

	SetHitLocation();
}

void D3D11RenderDevice::PopHit(int Count, bool bForce)
{
	if (bForce) // Force hit what we are popping
		ForceHitIndex = (int)(HitQueries.size() - 1);

	HitQueryStack.resize(HitQueryStack.size() - Count);

	SetHitLocation();
}

void D3D11RenderDevice::SetHitLocation()
{
	DrawBatches();

	if (!HitQueryStack.empty())
	{
		int index = (int)HitQueries.size();

		HitQuery query;
		query.Start = (int)HitBuffer.size();
		query.Count = (int)HitQueryStack.size();
		HitQueries.push_back(query);

		HitBuffer.insert(HitBuffer.end(), HitQueryStack.begin(), HitQueryStack.end());

		SceneConstants.HitIndex = index + 1;
	}
	else
	{
		SceneConstants.HitIndex = 0;
	}

	Context->UpdateSubresource(ScenePass.ConstantBuffer, 0, nullptr, &SceneConstants, 0, 0);
}


D3D11CachedTexture* D3D11RenderDevice::GetPackTexture(TextureInfo* base, bool bump)
{
	// Normal and height maps off: they were what painted the pale floor, not the placeholder
	// surfaces. With this returning the dummy texture the shader gets no bump and no height map,
	// so no relief, parallax or pack shading runs at all.
	constexpr bool PackMapsEnabled = false;
	if (!PackMapsEnabled)
		return nulltex;

	if (bump ? !PackNormalMaps : !PackHeightMaps)
		return nulltex;

	UTexture* tex = base ? base->Texture : nullptr;
	if (!tex)
		return nulltex;

	Array<UnrealMipmap>& mipmaps = bump ? tex->BumpMipmaps : tex->HeightMipmaps;
	if (mipmaps.empty())
		return nulltex;

	// Reuse the normal upload path by describing the pack image with a TextureInfo of
	// its own. The high bit keeps these ids apart from real engine texture cache ids.
	TextureInfo info;
	info.CacheID = (((uint64_t)(uintptr_t)tex) << 1 | (bump ? 1 : 0)) | 0x8000000000000000ull;
	info.Texture = nullptr;
	info.UScale = base->UScale;
	info.VScale = base->VScale;
	info.Pan = base->Pan;
	info.Format = bump ? tex->BumpFormat : tex->HeightFormat;
	info.USize = bump ? tex->BumpSizeU : tex->HeightSizeU;
	info.VSize = bump ? tex->BumpSizeV : tex->HeightSizeV;
	info.NumMips = (int)mipmaps.size();
	info.Mips = mipmaps.data();
	return Textures->GetTexture(&info, false);
}

// ---------------------------------------------------------------------------
// CPU geometry relief
//
// A BSP surface arrives as a convex polygon with a handful of vertices, so the
// pack's height map only shows through the pixel shader's offset mapping. To
// give the relief real geometry the polygon is subdivided here, before its
// vertices go into the ring buffer, and every new vertex is pushed along the
// surface normal by the height sampled from the pack's own mip.
//
// This is deliberately not the hull/domain path of 1.1.7-1.1.12: that drew
// nothing at all on the console. Nothing here adds a pipeline stage, so the
// scene pass submits the same triangles it always did, just more of them.
// ---------------------------------------------------------------------------

namespace
{
	// One channel of a 4x4 block: two 8-bit endpoints and sixteen 3-bit indices. This is the
	// layout BC4 uses for its single channel and BC3 for its alpha.
	float DecodeAlphaTexel(const uint8_t* block, int px, int py)
	{
		int a0 = block[0];
		int a1 = block[1];
		uint64_t bits = 0;
		for (int i = 0; i < 6; i++)
			bits |= (uint64_t)block[2 + i] << (8 * i);

		int code = (int)((bits >> (3 * (py * 4 + px))) & 7);
		float v0 = a0 / 255.0f;
		float v1 = a1 / 255.0f;
		if (code == 0) return v0;
		if (code == 1) return v1;
		if (a0 > a1)
			return ((7 - code) * v0 + (code - 1) * v1) / 7.0f;
		if (code == 6) return 0.0f;
		if (code == 7) return 1.0f;
		return ((5 - code) * v0 + (code - 1) * v1) / 5.0f;
	}

	// The red channel of a 4x4 BC1 block: two RGB565 endpoints and sixteen 2-bit indices. The
	// packs the console actually uses store their heights as DXT1, and the shader reads .r of
	// it, so red is the channel that has to come back.
	float DecodeBC1RedTexel(const uint8_t* block, int px, int py)
	{
		uint32_t c0 = (uint32_t)block[0] | ((uint32_t)block[1] << 8);
		uint32_t c1 = (uint32_t)block[2] | ((uint32_t)block[3] << 8);
		uint32_t bits = (uint32_t)block[4] | ((uint32_t)block[5] << 8) | ((uint32_t)block[6] << 16) | ((uint32_t)block[7] << 24);

		int code = (int)((bits >> (2 * (py * 4 + px))) & 3);
		float r0 = (float)((c0 >> 11) & 0x1F) / 31.0f;
		float r1 = (float)((c1 >> 11) & 0x1F) / 31.0f;
		if (code == 0) return r0;
		if (code == 1) return r1;
		if (c0 > c1)
			return code == 2 ? (2.0f * r0 + r1) / 3.0f : (r0 + 2.0f * r1) / 3.0f;
		return code == 2 ? (r0 + r1) * 0.5f : 0.0f;
	}

	// Bilinear lookups into a pack height map, in the same 0..1 range the pixel shader gets
	// from texHeight. Only the formats these packs ship heights in are decoded; anything else
	// leaves the surface flat instead of guessing at the data.
	struct PackHeightSampler
	{
		const uint8_t* Data = nullptr;
		size_t Size = 0;
		int Width = 0;
		int Height = 0;
		int BlockBytes = 0;		// 0 = four bytes per texel (BGRA8)
		int ChannelOffset = 0;
		bool ColourBlocks = false;	// BC1/BC2: red comes out of an RGB565 block

		bool Valid() const { return Data && Width > 0 && Height > 0; }

		float Texel(int x, int y) const
		{
			if (x < 0) x = 0; else if (x >= Width) x = Width - 1;
			if (y < 0) y = 0; else if (y >= Height) y = Height - 1;
			if (BlockBytes == 0)
				return Data[((size_t)y * Width + x) * 4 + 2] / 255.0f;

			size_t blocksWide = (size_t)((Width + 3) / 4);
			size_t offset = ((size_t)(y / 4) * blocksWide + (size_t)(x / 4)) * (size_t)BlockBytes + (size_t)ChannelOffset;
			if (offset + 8 > Size)
				return 0.0f;
			if (ColourBlocks)
				return DecodeBC1RedTexel(Data + offset, x & 3, y & 3);
			return DecodeAlphaTexel(Data + offset, x & 3, y & 3);
		}

		float Sample(float u, float v) const
		{
			// Wrapped the way the sampler wraps, so a wall that tiles its texture tiles its
			// height as well instead of smearing one column of the map across the surface.
			float x = (u - std::floor(u)) * Width - 0.5f;
			float y = (v - std::floor(v)) * Height - 0.5f;
			int x0 = (int)std::floor(x);
			int y0 = (int)std::floor(y);
			float fx = x - x0;
			float fy = y - y0;
			float h00 = Texel(x0, y0);
			float h10 = Texel(x0 + 1, y0);
			float h01 = Texel(x0, y0 + 1);
			float h11 = Texel(x0 + 1, y0 + 1);
			return (h00 * (1.0f - fx) + h10 * fx) * (1.0f - fy) + (h01 * (1.0f - fx) + h11 * fx) * fy;
		}
	};

	bool GetPackHeightSampler(const UTexture* tex, PackHeightSampler& sampler)
	{
		if (!tex || tex->HeightMipmaps.empty())
			return false;

		const UnrealMipmap& mip = tex->HeightMipmaps[0];
		if (mip.Data.empty())
			return false;

		sampler.Data = mip.Data.data();
		sampler.Size = (size_t)mip.Data.size();
		sampler.Width = mip.Width;
		sampler.Height = mip.Height;
		switch (tex->HeightFormat)
		{
		case TextureFormat::BC1: sampler.BlockBytes = 8; sampler.ChannelOffset = 0; sampler.ColourBlocks = true; break;
		case TextureFormat::BC2: sampler.BlockBytes = 16; sampler.ChannelOffset = 8; sampler.ColourBlocks = true; break;
		case TextureFormat::BC3: sampler.BlockBytes = 16; sampler.ChannelOffset = 8; break;
		case TextureFormat::BC4: sampler.BlockBytes = 8; sampler.ChannelOffset = 0; break;
		case TextureFormat::BC5: sampler.BlockBytes = 16; sampler.ChannelOffset = 0; break;
		case TextureFormat::BGRA8: sampler.BlockBytes = 0; sampler.ChannelOffset = 0; break;
		default: return false;
		}
		return sampler.Valid();
	}

	const char* PackFormatName(TextureFormat format)
	{
		switch (format)
		{
		case TextureFormat::BC1: return "BC1";
		case TextureFormat::BC2: return "BC2";
		case TextureFormat::BC3: return "BC3";
		case TextureFormat::BC4: return "BC4";
		case TextureFormat::BC5: return "BC5";
		case TextureFormat::BC7: return "BC7";
		case TextureFormat::BGRA8: return "BGRA8";
		default: return "an unknown format";
		}
	}

	void WriteSurfaceVertex(D3D11SceneVertex* vptr, const vec3& point, const SurfaceVertexMapping& mapping, uint32_t flags, const vec4& color)
	{
		float u = dot(mapping.XAxis, point);
		float v = dot(mapping.YAxis, point);

		vptr->Flags = flags;
		vptr->Position.x = point.x;
		vptr->Position.y = point.y;
		vptr->Position.z = point.z;
		vptr->TexCoord.s = (u - mapping.UPan) * mapping.UMult;
		vptr->TexCoord.t = (v - mapping.VPan) * mapping.VMult;
		vptr->TexCoord2.s = (u - mapping.LMUPan) * mapping.LMUMult;
		vptr->TexCoord2.t = (v - mapping.LMVPan) * mapping.LMVMult;
		vptr->TexCoord3.s = (u - mapping.MacroUPan) * mapping.MacroUMult;
		vptr->TexCoord3.t = (v - mapping.MacroVPan) * mapping.MacroVMult;
		vptr->TexCoord4.s = (u - mapping.DetailUPan) * mapping.DetailUMult;
		vptr->TexCoord4.t = (v - mapping.DetailVPan) * mapping.DetailVMult;
		vptr->Color = color;
	}
}

// True when the crosshair ray passes through this polygon. Used only to name the surface the player
// is looking at, so an exact geometry test is preferable to guessing from draw order.
bool D3D11RenderDevice::RayHitsViewCentre(const vec3* verts, uint32_t count, float& outDistance)
{
	if (count < 3)
		return false;

	const mat4& worldToView = CurrentFrame ? CurrentFrame->WorldToView : SceneConstants.ObjectToView;
	auto toView = [&](const vec3& p)
	{
		vec4 v = worldToView * vec4(p, 1.0f);
		return vec3(v.x, v.y, v.z);
	};

	vec3 n(0.0f, 0.0f, 0.0f);
	for (uint32_t i = 0; i < count; i++)
	{
		vec3 a = toView(verts[i]);
		vec3 b = toView(verts[(i + 1) % count]);
		n.x += (a.y - b.y) * (a.z + b.z);
		n.y += (a.z - b.z) * (a.x + b.x);
		n.z += (a.x - b.x) * (a.y + b.y);
	}
	if (length(n) < 1e-6f)
		return false;

	// The centre ray leaves the camera along z in view space; the sign convention is not worth
	// guessing at, so take the plane's distance on either side and let the caller keep the nearest.
	float denom = dot(n, vec3(0.0f, 0.0f, 1.0f));
	if (std::abs(denom) < 1e-6f)
		return false;
	vec3 hit = vec3(0.0f, 0.0f, dot(n, toView(verts[0])) / denom);

	vec3 an(std::abs(n.x), std::abs(n.y), std::abs(n.z));
	int drop = an.x > an.y ? (an.x > an.z ? 0 : 2) : (an.y > an.z ? 1 : 2);
	auto flat = [drop](const vec3& p) { return drop == 0 ? vec2(p.y, p.z) : (drop == 1 ? vec2(p.x, p.z) : vec2(p.x, p.y)); };
	vec2 h = flat(hit);
	bool pos = false, neg = false;
	for (uint32_t i = 0; i < count; i++)
	{
		vec2 a = flat(toView(verts[i]));
		vec2 b = flat(toView(verts[(i + 1) % count]));
		float c = (b.x - a.x) * (h.y - a.y) - (b.y - a.y) * (h.x - a.x);
		if (c > 1e-4f) pos = true;
		else if (c < -1e-4f) neg = true;
		if (pos && neg)
			return false;
	}

	outDistance = std::abs(hit.z);
	return true;
}

void D3D11RenderDevice::DrawComplexSurface(SurfaceInfo& Surface, SurfaceFacet& Facet)
{
	uint32_t PolyFlags = ApplyPrecedenceRules(Surface.PolyFlags);

	ComplexSurfaceInfo info;
	info.facet = &Facet;
	info.tex = Textures->GetTexture(Surface.Texture, !!(PolyFlags & PF_Masked));
	info.lightmap = Textures->GetTexture(Surface.LightMap, false);
	info.macrotex = Textures->GetTexture(Surface.MacroTexture, false);
	info.detailtex = Textures->GetTexture(Surface.DetailTexture, false);
	info.fogmap = (Surface.FogMap && Surface.FogMap->NumMips > 0 && !Surface.FogMap->Mips[0].Data.empty()) ?
		Textures->GetTexture(Surface.FogMap, false) : nulltex;
	info.bumpmap = GetPackTexture(Surface.Texture, true);
	info.heightmap = GetPackTexture(Surface.Texture, false);
	// The CPU subdivision samples the same map from its decoded mip.
	info.heighttex = Surface.Texture ? Surface.Texture->Texture : nullptr;

	// What each surface is actually drawn with. A pale surface is either a texture, the lightmap,
	// the fog map or a macro texture, and these fields say which of them a given texture uses.
	if (SurfaceLogs < 120 && Surface.Texture && Surface.Texture->Texture)
	{
		// Newell normal and area of the polygon in world space, so the floor can be picked out.
		vec3 n(0.0f, 0.0f, 0.0f);
		for (uint32_t i = 0; i < Facet.VertexCount; i++)
		{
			const vec3& a = Facet.Vertices[i];
			const vec3& b = Facet.Vertices[(i + 1) % Facet.VertexCount];
			n.x += (a.y - b.y) * (a.z + b.z);
			n.y += (a.z - b.z) * (a.x + b.x);
			n.z += (a.x - b.x) * (a.y + b.y);
		}
		float nlength = length(n);
		if (nlength > 1e-6f)
		{
			SurfaceLogs++;
			LogMessage("surface: " + Surface.Texture->Texture->Name.ToString() +
				" area " + std::to_string((int)(nlength * 0.5f)) +
				" up " + ((n.z / nlength) > 0.6f ? "yes" : "no") +
				" fog " + (info.fogmap != nulltex ? "yes" : "no") +
				" lmap " + (info.lightmap != nulltex ? "yes" : "no") +
				" macro " + (info.macrotex != nulltex ? "yes" : "no") +
				" detail " + (info.detailtex != nulltex ? "yes" : "no") +
				" bump " + (info.bumpmap != nulltex ? "yes" : "no") +
				" height " + (info.heightmap != nulltex ? "yes" : "no"));
		}
	}

	// Lights arrive in world space and are shaded in view space, where the shader already
	// builds its normal frame from screen space derivatives.
	info.packlights = {};
	int lightCount = Surface.NumLights < SurfaceInfo::MaxSurfaceLights ? Surface.NumLights : SurfaceInfo::MaxSurfaceLights;
	// z carries the relief slider (0..1 mapped to a UV range), w the per-pixel switch.
	// y scales how strongly the relief is shaded (and therefore how far vanilla the walls are),
	// z how deep the parallax goes, w whether the level's lights are used at all.
	info.packlights.Params = vec4((float)lightCount, PackRelief, 0.001f + 0.011f * PackRelief * PackRelief, PackPerPixel ? 1.0f : 0.0f);
	// Live level lighting starts from the zone's ambient, exactly as the lightmap bake does.
	info.packlights.Ambient = vec4(Surface.Ambient, 1.0f);
	for (int i = 0; i < SurfaceInfo::MaxSurfaceLights; i++)
		info.packlights.Shadow[i] = vec4(-1.0f);
	for (int i = 0; i < lightCount; i++)
	{
		// Light positions are world space. SceneConstants.ObjectToView is WorldToView times the
		// node's ObjectToWorld, so using it here applied the node's transform to the *light* too:
		// the level was correct only because its node is the identity, and every mover and mesh
		// was lit from a phantom light that swung around as the object turned.
		// WorldToView alone: the node's transform belongs to the geometry, not to the light.
		const mat4& worldToView = CurrentFrame ? CurrentFrame->WorldToView : SceneConstants.ObjectToView;
		vec4 viewPos = worldToView * vec4(Surface.LightLocations[i], 1.0f);
		info.packlights.Position[i] = vec4(viewPos.x, viewPos.y, viewPos.z, Surface.LightInvRadiusSquared[i]);
		info.packlights.Color[i] = vec4(Surface.LightColors[i], 1.0f);
		// The shadow lookup runs in world space, where the cubes were baked: the fragment shader
		// has the world position and needs the light's world position and radius to compare.
		float invRadiusSqr = Surface.LightInvRadiusSquared[i];
		float worldRadius = invRadiusSqr > 0.0f ? 1.0f / std::sqrt(invRadiusSqr) : 1000.0f;
		info.packlights.ShadowWorld[i] = vec4(Surface.LightLocations[i], worldRadius);
		// Live lighting reads that light's depth cube from the atlas, when it has one.
		int shadowIndex = PackShadows ? FindShadowLight(Surface.LightLocations[i]) : -1;
		if (shadowIndex >= 0)
		{
			info.packlights.Shadow[i] = vec4((float)(shadowIndex * 6), 0.0f, 0.0f, 0.0f);
			ShadowSlicesAssigned++;
		}
	}
	// Tessellation needs the surface's own UV rectangle: the displacement fades to zero at
	// its edges, otherwise neighbouring surfaces would open cracks along every seam.
	info.packlights.UvBounds = vec4(0.0f, 0.0f, 1.0f, 1.0f);
	info.packlights.Tess = vec4(0.0f);
	if (PackTessellation && info.heightmap != nulltex && Facet.VertexCount >= 3)
	{
		vec3 xaxis = Facet.MapCoords.XAxis;
		vec3 yaxis = Facet.MapCoords.YAxis;
		float UPan = dot(xaxis, Facet.MapCoords.Origin) + info.tex->PanX;
		float VPan = dot(yaxis, Facet.MapCoords.Origin) + info.tex->PanY;
		float umin = 1e30f, umax = -1e30f, vmin = 1e30f, vmax = -1e30f;
		for (uint32_t i = 0; i < Facet.VertexCount; i++)
		{
			float u = (dot(xaxis, Facet.Vertices[i]) - UPan) * info.tex->UMult;
			float v = (dot(yaxis, Facet.Vertices[i]) - VPan) * info.tex->VMult;
			if (u < umin) umin = u;
			if (u > umax) umax = u;
			if (v < vmin) vmin = v;
			if (v > vmax) vmax = v;
		}
		info.packlights.UvBounds = vec4(umin, vmin, umax, vmax);
		info.packlights.Tess = vec4(1.0f, 8.0f, 1.0f + 3.0f * PackRelief, 1600.0f);
	}

	info.editorcolor = nullptr;
	if (Surface.DetailTexture && Surface.FogMap) info.detailtex = nulltex;

	if (info.fogmap != nulltex)
		info.detailtex = info.fogmap;


	// What the crosshair is pointing at, named. This is the surface in the screenshots.
	if (CentreLogs < 40 && Surface.Texture && Surface.Texture->Texture)
	{
		float centreDistance = 0.0f;
		if (RayHitsViewCentre(Facet.Vertices, Facet.VertexCount, centreDistance))
		{
			std::string centreName = Surface.Texture->Texture->Name.ToString();
			if (centreName != CentreLastName)
			{
				CentreLogs++;
				CentreLastName = centreName;
				LogMessage("centre: " + centreName +
					" dist " + std::to_string((int)centreDistance) +
					" fog " + (info.fogmap != nulltex ? "yes" : "no") +
					" lmap " + (info.lightmap != nulltex ? "yes" : "no") +
					" macro " + (info.macrotex != nulltex ? "yes" : "no") +
					" detail " + (info.detailtex != nulltex ? "yes" : "no") +
					" bump " + (info.bumpmap != nulltex ? "yes" : "no") +
					" flags " + std::to_string(PolyFlags));
			}
		}
	}

	SetPipeline(PolyFlags, false);
	SetDescriptorSet(PolyFlags, info);

	DrawComplexSurfaceFaces(info);

	Stats.ComplexSurfaces++;
}

void D3D11RenderDevice::DrawComplexSurfaceFaces(const ComplexSurfaceInfo& info)
{
	if (info.facet->VertexCount < 3)
		return;

	uint32_t flags = 0;
	if (info.lightmap != nulltex) flags |= 1;
	if (info.macrotex != nulltex) flags |= 2;
	if (info.detailtex != nulltex && info.fogmap == nulltex) flags |= 4;
	if (info.fogmap != nulltex) flags |= 8;
	if (LightMode == 1) flags |= 64;
	if (info.bumpmap != nulltex) flags |= 128;
	if (info.heightmap != nulltex) flags |= 256;
	// Live level lighting replaces the lightmap rather than adding to it: the shader evaluates
	// the same lights and ambient the bake used, so applying both would count them twice.
	if (PackDynamicLighting && info.lightmap != nulltex)
	{
		flags &= ~1u;
		flags |= 2048;
	}

	SurfaceVertexMapping mapping;
	mapping.XAxis = info.facet->MapCoords.XAxis;
	mapping.YAxis = info.facet->MapCoords.YAxis;

	float UDot = dot(mapping.XAxis, info.facet->MapCoords.Origin);
	float VDot = dot(mapping.YAxis, info.facet->MapCoords.Origin);

	mapping.UPan = UDot + info.tex->PanX;
	mapping.VPan = VDot + info.tex->PanY;
	mapping.LMUPan = UDot + info.lightmap->PanX - 0.5f * info.lightmap->UScale;
	mapping.LMVPan = VDot + info.lightmap->PanY - 0.5f * info.lightmap->VScale;
	mapping.MacroUPan = UDot + info.macrotex->PanX;
	mapping.MacroVPan = VDot + info.macrotex->PanY;
	mapping.DetailUPan = UDot + (info.fogmap == nulltex ? info.detailtex->PanX : info.fogmap->PanX - 0.5f * info.fogmap->UScale);
	mapping.DetailVPan = VDot + (info.fogmap == nulltex ? info.detailtex->PanY : info.fogmap->PanY - 0.5f * info.fogmap->VScale);

	mapping.UMult = info.tex->UMult;
	mapping.VMult = info.tex->VMult;
	mapping.LMUMult = info.lightmap->UMult;
	mapping.LMVMult = info.lightmap->VMult;
	mapping.MacroUMult = info.macrotex->UMult;
	mapping.MacroVMult = info.macrotex->VMult;
	mapping.DetailUMult = info.fogmap == nulltex ? info.detailtex->UMult : info.fogmap->UMult;
	mapping.DetailVMult = info.fogmap == nulltex ? info.detailtex->VMult : info.fogmap->VMult;

	vec4 color = info.editorcolor ? *info.editorcolor : vec4(1.0f);
	color = vec4(color.r * WorldDim, color.g * WorldDim, color.b * WorldDim, color.a);

	// Geometry relief first: when it takes the surface it writes every vertex itself, the
	// displaced ones included. A refusal - no usable height map, out of budget, too far away -
	// falls through to the plain polygon below, so the worst case is flat geometry and never a
	// missing surface.
	if (PackSubdivision && DrawSubdividedSurfaceFaces(info, mapping, flags, color))
		return;

	auto pts = info.facet->Vertices;
	uint32_t vcount = info.facet->VertexCount;

	uint32_t icount = (vcount - 2) * 3;
	auto alloc = ReserveVertices(vcount, icount);
	if (alloc.vptr)
	{
		D3D11SceneVertex* vptr = alloc.vptr;
		uint32_t* iptr = alloc.iptr;
		uint32_t vpos = alloc.vpos;

		for (uint32_t i = 0; i < vcount; i++)
			WriteSurfaceVertex(vptr + i, pts[i], mapping, flags, color);

		for (uint32_t i = vpos + 2; i < vpos + vcount; i++)
		{
			*(iptr++) = vpos;
			*(iptr++) = i - 1;
			*(iptr++) = i;
		}

		UseVertices(vcount, icount);
	}
}

bool D3D11RenderDevice::DrawSubdividedSurfaceFaces(const ComplexSurfaceInfo& info, const SurfaceVertexMapping& mapping, uint32_t flags, const vec4& color)
{
	if (!PackHeightMaps || PackRelief <= 0.001f || info.heightmap == nulltex)
		return false;

	const uint32_t vcount = info.facet->VertexCount;
	if (vcount < 3)
		return false;

	// A surface that needs more vertices than one ring buffer holds would be dropped by
	// ReserveVertices, and a dropped surface is a hole in the level. Cap it instead.
	const int MaxSurfaceVertices = 3072;
	const uint32_t MaxBorderEdges = 32;
	if (vcount > MaxBorderEdges)
		return false;

	PackHeightSampler sampler;
	if (!GetPackHeightSampler(info.heighttex, sampler))
	{
		if (!SubdivisionUnsupportedLogged && info.heighttex && !info.heighttex->HeightMipmaps.empty())
		{
			SubdivisionUnsupportedLogged = true;
			LogMessage(std::string("D3D11Drv: geometry relief cannot read this height map, this pack uses ") +
				PackFormatName(info.heighttex->HeightFormat) + " - those surfaces stay flat");
		}
		SubdivisionSkipped++;
		return false;
	}

	const vec3* pts = info.facet->Vertices;

	// Distance gate. The relief is about a unit deep, so past a few hundred units it is below
	// what a pixel can show and the surface keeps its plain polygon.
	vec3 centroid(0.0f, 0.0f, 0.0f);
	for (uint32_t i = 0; i < vcount; i++)
	{
		centroid.x += pts[i].x;
		centroid.y += pts[i].y;
		centroid.z += pts[i].z;
	}
	centroid = centroid * (1.0f / (float)vcount);

	vec4 centroidView = SceneConstants.ObjectToView * vec4(centroid, 1.0f);
	float centreDistance = length(vec3(centroidView.x, centroidView.y, centroidView.z));
	if (centreDistance > PackSubdivisionDistance)
		return false;

	// The polygon's plane. The displacement follows its normal, oriented towards the camera so
	// bricks stand out of a wall instead of sinking into it.
	vec3 edge1 = pts[1] - pts[0];
	vec3 edge2 = pts[2] - pts[0];
	vec3 planeNormal = cross(edge1, edge2);
	float planeLength = length(planeNormal);
	if (planeLength < 1e-4f)
		return false;
	planeNormal = planeNormal * (1.0f / planeLength);

	vec4 normalView = SceneConstants.ObjectToView * vec4(planeNormal, 0.0f);
	if (normalView.x * centroidView.x + normalView.y * centroidView.y + normalView.z * centroidView.z > 0.0f)
		planeNormal = planeNormal * -1.0f;

	// A 2D frame in the polygon's plane, and the polygon's border as half planes. A displaced
	// edge would tear away from the neighbouring surface, which only shares the corner
	// vertices, so the displacement fades to zero over the last few units before the border.
	vec3 axisU = normalize(edge1);
	vec3 axisV = cross(planeNormal, axisU);

	vec2 borderNormal[MaxBorderEdges];
	float borderOffset[MaxBorderEdges];
	vec2 centroid2(dot(centroid - pts[0], axisU), dot(centroid - pts[0], axisV));
	for (uint32_t i = 0; i < vcount; i++)
	{
		vec2 a2(dot(pts[i] - pts[0], axisU), dot(pts[i] - pts[0], axisV));
		vec2 b2(dot(pts[(i + 1) % vcount] - pts[0], axisU), dot(pts[(i + 1) % vcount] - pts[0], axisV));
		vec2 dir = b2 - a2;
		vec2 n = normalize(vec2(dir.y, -dir.x));
		if (n.x * (centroid2.x - a2.x) + n.y * (centroid2.y - a2.y) < 0.0f)
			n = n * -1.0f;
		borderNormal[i] = n;
		borderOffset[i] = n.x * a2.x + n.y * a2.y;
	}

	// One level for the whole surface: a level per triangle would put T-junctions along the
	// fan's inner edges. The spacing is set by the texture, not by distance: an Unreal texture
	// scale is its size in world units, so a vertex every few texels is what it takes for the
	// map's bricks to survive the interpolation between vertices. Distance-based spacing (48
	// to 128 units) averaged them into a hill, which is what 1.1.16 looked like on the console.
	float texelWorld = info.tex->UScale > 0.01f ? info.tex->UScale : 1.0f;
	float targetEdge = clamp(texelWorld * 2.5f, 1.5f, 64.0f);

	float longestEdge = 0.0f;
	for (uint32_t i = 0; i < vcount; i++)
	{
		float edgeLength = length(pts[(i + 1) % vcount] - pts[i]);
		if (edgeLength > longestEdge)
			longestEdge = edgeLength;
	}

	int levels = (int)(longestEdge / targetEdge + 0.999f);
	levels = clamp(levels, 1, 24);

	int triangles = (int)vcount - 2;
	while (levels > 1 && triangles * ((levels + 1) * (levels + 2) / 2) > MaxSurfaceVertices)
		levels--;

	int verticesPerTriangle = (levels + 1) * (levels + 2) / 2;
	int vertexCount = triangles * verticesPerTriangle;
	int indexCount = triangles * levels * levels * 3;

	// Per-frame budget. When it runs out the rest of the level keeps its plain polygons for
	// this frame, which costs some relief rather than a frame.
	if (SubdivisionVertices + vertexCount > PackSubdivisionBudget)
	{
		SubdivisionSkipped++;
		return false;
	}

	auto alloc = ReserveVertices((size_t)vertexCount, (size_t)indexCount);
	if (!alloc.vptr)
	{
		SubdivisionSkipped++;
		return false;
	}

	// In world units. Deep enough to see through silhouettes and the facet tilt the shader's
	// derivative frame picks up, shallow enough that a surface cannot read as a hill.
	float depth = clamp(0.5f + 2.5f * PackRelief, 0.0f, 3.0f);
	const float borderFade = 16.0f;

	// The height map's own large-scale variation would bow the whole surface, and a BSP wall is
	// thin enough that a bowed wall reads as warping rather than relief. The surface's average
	// height is subtracted, so only its local detail displaces vertices.
	float heightMean = 0.0f;
	for (uint32_t i = 0; i < vcount; i++)
	{
		float u = (dot(mapping.XAxis, pts[i]) - mapping.UPan) * mapping.UMult;
		float v = (dot(mapping.YAxis, pts[i]) - mapping.VPan) * mapping.VMult;
		heightMean += clamp((sampler.Sample(u, v) - 0.2f) * 1.7f, 0.0f, 1.0f);
	}
	heightMean /= (float)vcount;

	D3D11SceneVertex* vptr = alloc.vptr;
	uint32_t* iptr = alloc.iptr;
	uint32_t vpos = alloc.vpos;

	for (int t = 0; t < triangles; t++)
	{
		const vec3& a = pts[0];
		const vec3& b = pts[t + 1];
		const vec3& c = pts[t + 2];
		uint32_t base = vpos + (uint32_t)(t * verticesPerTriangle);

		for (int j = 0; j <= levels; j++)
		{
			int rowStart = j * (levels + 1) - j * (j - 1) / 2;
			for (int i = 0; i + j <= levels; i++)
			{
				float w1 = (float)i / (float)levels;
				float w2 = (float)j / (float)levels;
				float w0 = 1.0f - w1 - w2;
				vec3 point(
					a.x * w0 + b.x * w1 + c.x * w2,
					a.y * w0 + b.y * w1 + c.y * w2,
					a.z * w0 + b.z * w1 + c.z * w2);

				// The same u,v the pixel shader samples the height map with, and the same
				// curve: the pack's heights only cover about 0.2 to 0.75, and 0.52 is its mean.
				float u = (dot(mapping.XAxis, point) - mapping.UPan) * mapping.UMult;
				float v = (dot(mapping.YAxis, point) - mapping.VPan) * mapping.VMult;
				float height = clamp((sampler.Sample(u, v) - 0.2f) * 1.7f, 0.0f, 1.0f) - heightMean;

				vec2 p2(dot(point - pts[0], axisU), dot(point - pts[0], axisV));
				float border = 1e30f;
				for (uint32_t e = 0; e < vcount; e++)
				{
					float d = borderNormal[e].x * p2.x + borderNormal[e].y * p2.y - borderOffset[e];
					if (d < border)
						border = d;
				}
				float fade = clamp(border / borderFade, 0.0f, 1.0f);
				fade = fade * fade * (3.0f - 2.0f * fade);

				float displacement = height * depth * fade;
				point.x += planeNormal.x * displacement;
				point.y += planeNormal.y * displacement;
				point.z += planeNormal.z * displacement;

				// vptr already points at this surface's reserved slot and base counts vpos, so a
				// vertex must be addressed relative to vptr. base is for the absolute index
				// values below only - adding it here wrote every vertex vpos entries past its
				// own indices, which is what tore the level apart in 1.1.15.
				D3D11SceneVertex* vertex = vptr + (uint32_t)(t * verticesPerTriangle + rowStart + i);
				WriteSurfaceVertex(vertex, point, mapping, flags, color);
				vertex->Normal = planeNormal;
			}
		}

		for (int j = 0; j < levels; j++)
		{
			int rowStart = j * (levels + 1) - j * (j - 1) / 2;
			int nextRowStart = (j + 1) * (levels + 1) - (j + 1) * j / 2;
			for (int i = 0; i + j < levels; i++)
			{
				uint32_t p00 = base + (uint32_t)(rowStart + i);
				uint32_t p10 = p00 + 1;
				uint32_t p01 = base + (uint32_t)(nextRowStart + i);

				*(iptr++) = p00;
				*(iptr++) = p10;
				*(iptr++) = p01;

				if (i + j + 2 < levels + 1)
				{
					uint32_t p11 = p01 + 1;
					*(iptr++) = p10;
					*(iptr++) = p11;
					*(iptr++) = p01;
				}
			}
		}
	}

	UseVertices((size_t)vertexCount, (size_t)indexCount);

	SubdivisionVertices += vertexCount;
	SubdivisionSurfaces++;
	if (!SubdivisionLogged)
	{
		SubdivisionLogged = true;
		LogMessage("D3D11Drv: geometry relief active, " + std::to_string(levels) + " levels, " +
			std::to_string(targetEdge) + " units per vertex, depth " + std::to_string(depth) + ", budget " +
			std::to_string(PackSubdivisionBudget) + " vertices, gate " + std::to_string(PackSubdivisionDistance) + " units");
	}
	return true;
}

void D3D11RenderDevice::DrawStencilPolygon(StencilPolygonType type, const vec3* Pts, int NumPts)
{
	if (NumPts < 3) return;

	SetPipeline(&ScenePass.StencilPipelines[(int)type]);
	SetDescriptorSet(0);

	auto alloc = ReserveVertices(NumPts, (NumPts - 2) * 3);
	if (alloc.vptr)
	{
		D3D11SceneVertex* vptr = alloc.vptr;
		uint32_t* iptr = alloc.iptr;
		uint32_t vpos = alloc.vpos;

		D3D11SceneVertex* vertex = vptr;
		for (int i = 0; i < NumPts; i++)
		{
			const vec3* P = Pts + i;
			vertex->Flags = 0;
			vertex->Position.x = P->x;
			vertex->Position.y = P->y;
			vertex->Position.z = P->z;
			vertex->TexCoord.s = 0.0f;
			vertex->TexCoord.t = 0.0f;
			vertex->TexCoord2.s = 0.0f;
			vertex->TexCoord2.t = 0.0f;
			vertex->TexCoord3.s = 0.0f;
			vertex->TexCoord3.t = 0.0f;
			vertex->TexCoord4.s = 0.0f;
			vertex->TexCoord4.t = 0.0f;
			vertex->Color.r = WorldDim;
			vertex->Color.g = WorldDim;
			vertex->Color.b = WorldDim;
			vertex->Color.a = 1.0f;
			vertex++;
		}

		uint32_t vstart = vpos;
		uint32_t vcount = NumPts;
		for (uint32_t i = vstart + 2; i < vstart + vcount; i++)
		{
			*(iptr++) = vstart;
			*(iptr++) = i - 1;
			*(iptr++) = i;
		}

		UseVertices(NumPts, (NumPts - 2) * 3);
	}

	Stats.StencilPolygons++;
}


void D3D11RenderDevice::SetPackLighting(const vec3& ambient, float scaleGlow, const vec3* locations, const vec3* colors, const float* invRadiusSquared, int count)
{
	if (count > 8)
		count = 8;

	ActorPackLights = {};
	ActorPackLights.Params = vec4((float)count, PackRelief, 0.001f + 0.011f * PackRelief * PackRelief, PackPerPixel ? 1.0f : 0.0f);
	ActorPackLights.Ambient = vec4(ambient, scaleGlow);
	for (int i = 0; i < count; i++)
	{
		// Same space bug as the level surface path: these are world space light positions.
		const mat4& worldToView = CurrentFrame ? CurrentFrame->WorldToView : SceneConstants.ObjectToView;
		vec4 viewPos = worldToView * vec4(locations[i], 1.0f);
		ActorPackLights.Position[i] = vec4(viewPos.x, viewPos.y, viewPos.z, invRadiusSquared[i]);
		ActorPackLights.Color[i] = vec4(colors[i], 1.0f);
	}
	ActorLightsValid = true;
}

void D3D11RenderDevice::ClearPackLighting()
{
	ActorLightsValid = false;
}

void D3D11RenderDevice::DrawGouraudPolygon(TextureInfo& Info, const GouraudVertex* Pts, int NumPts, uint32_t PolyFlags)
{
	if (NumPts < 3) return;

	PolyFlags = ApplyPrecedenceRules(PolyFlags);


	// Same for polygon surfaces: a large outdoor floor can be built from these instead of BSP.
	if (CentreLogs < 40 && Info.Texture && NumPts <= 64)
	{
		vec3 corners[64];
		for (int i = 0; i < NumPts; i++)
			corners[i] = Pts[i].Point;
		float centreDistance = 0.0f;
		if (RayHitsViewCentre(corners, (uint32_t)NumPts, centreDistance))
		{
			std::string centreName = Info.Texture->Name.ToString();
			if (centreName != CentreLastName)
			{
				CentreLogs++;
				CentreLastName = centreName;
				LogMessage("centre gouraud: " + centreName +
					" dist " + std::to_string((int)centreDistance) +
					" flags " + std::to_string(PolyFlags));
			}
		}
	}

	D3D11CachedTexture* tex = Textures->GetTexture(&Info, !!(PolyFlags & PF_Masked));

	SetPipeline(PolyFlags, false);
	SetDescriptorSet(PolyFlags, tex);

	// Per-pixel lighting reproduces VertexLight::GetVertexLight at pixel rate. Modulated and
	// unlit polygons keep the existing path, where the vertex colour is not lighting.
	bool actorLighting = ActorLightsValid && PackPerPixel && (PolyFlags & (PF_Modulated | PF_Unlit)) == 0;
	D3D11PackLightBlock actorLights = actorLighting ? ActorPackLights : D3D11PackLightBlock();
	if (memcmp(&Batch.PackLights, &actorLights, sizeof(D3D11PackLightBlock)) != 0)
	{
		AddDrawBatch();
		Batch.PackLights = actorLights;
	}

	float UMult = tex->UMult;
	float VMult = tex->VMult;

	int flags = (PolyFlags & (PF_RenderFog | PF_Translucent | PF_Modulated)) == PF_RenderFog ? 16 : 0;
	if ((PolyFlags & (PF_Translucent | PF_Modulated)) == 0 && LightMode == 2) flags |= 32;
	if (actorLighting) flags |= 512;
	if (actorLighting && (PolyFlags & PF_TwoSided)) flags |= 1024;

	auto alloc = ReserveVertices(NumPts, (NumPts - 2) * 3);
	if (alloc.vptr)
	{
		D3D11SceneVertex* vptr = alloc.vptr;
		uint32_t* iptr = alloc.iptr;
		uint32_t vpos = alloc.vpos;

		if (PolyFlags & PF_Modulated)
		{
			D3D11SceneVertex* vertex = vptr;

			for (int i = 0; i < NumPts; i++)
			{
				const GouraudVertex* P = Pts + i;
				vertex->Flags = flags;
				vertex->Position.x = P->Point.x;
				vertex->Position.y = P->Point.y;
				vertex->Position.z = P->Point.z;
				vertex->TexCoord.s = P->UV.x * UMult;
				vertex->TexCoord.t = P->UV.y * VMult;
				vertex->TexCoord2.s = P->Fog.x;
				vertex->TexCoord2.t = P->Fog.y;
				vertex->TexCoord3.s = P->Fog.z;
				vertex->TexCoord3.t = P->Fog.w;
				vertex->TexCoord4.s = 0.0f;
				vertex->TexCoord4.t = 0.0f;
				vertex->Normal.x = P->Normal.x;
				vertex->Normal.y = P->Normal.y;
				vertex->Normal.z = P->Normal.z;
				vertex->Color.r = 1.0f;
				vertex->Color.g = 1.0f;
				vertex->Color.b = 1.0f;
				vertex->Color.a = 1.0f;
				vertex++;
			}
		}
		else
		{
			D3D11SceneVertex* vertex = vptr;
			for (int i = 0; i < NumPts; i++)
			{
				const GouraudVertex* P = Pts + i;
				vertex->Flags = flags;
				vertex->Position.x = P->Point.x;
				vertex->Position.y = P->Point.y;
				vertex->Position.z = P->Point.z;
				vertex->TexCoord.s = P->UV.x * UMult;
				vertex->TexCoord.t = P->UV.y * VMult;
				vertex->TexCoord2.s = P->Fog.x;
				vertex->TexCoord2.t = P->Fog.y;
				vertex->TexCoord3.s = P->Fog.z;
				vertex->TexCoord3.t = P->Fog.w;
				vertex->TexCoord4.s = 0.0f;
				vertex->TexCoord4.t = 0.0f;
				vertex->Normal.x = P->Normal.x;
				vertex->Normal.y = P->Normal.y;
				vertex->Normal.z = P->Normal.z;
				// With per-pixel lighting the vertex colour carries no light; otherwise it is
				// the vertex light exactly as before.
				vertex->Color.r = (actorLighting ? 1.0f : P->Light.x) * WorldDim;
				vertex->Color.g = (actorLighting ? 1.0f : P->Light.y) * WorldDim;
				vertex->Color.b = (actorLighting ? 1.0f : P->Light.z) * WorldDim;
				vertex->Color.a = 1.0f;
				vertex++;
			}
		}

		uint32_t vstart = vpos;
		uint32_t vcount = NumPts;
		for (uint32_t i = vstart + 2; i < vstart + vcount; i++)
		{
			*(iptr++) = vstart;
			*(iptr++) = i - 1;
			*(iptr++) = i;
		}

		UseVertices(NumPts, (NumPts - 2) * 3);
	}

	// The lights apply to the draw that set them; the next caller has to ask again.
	ActorLightsValid = false;

	Stats.GouraudPolygons++;
}

void D3D11RenderDevice::DrawTile(TextureInfo& Info, float X, float Y, float XL, float YL, float U, float V, float UL, float VL, float Z, vec4 Color, vec4 Fog, uint32_t PolyFlags)
{
	PolyFlags = ApplyPrecedenceRules(PolyFlags);

	if (PolyFlags == PF_SubpixelFont)
	{
		AddDrawBatch();
		Batch.BlendConstants[0] = Color.x;
		Batch.BlendConstants[1] = Color.y;
		Batch.BlendConstants[2] = Color.z;
		Batch.BlendConstants[3] = Color.w;
		Color = vec4(1.0f);
	}

	D3D11CachedTexture* tex = Textures->GetTexture(&Info, !!(PolyFlags & PF_Masked));
	float UMult = tex->UMult;
	float VMult = tex->VMult;
	float u0 = U * UMult;
	float v0 = V * VMult;
	float u1 = (U + UL) * UMult;
	float v1 = (V + VL) * VMult;
	bool clamp = (u0 >= 0.0f && u1 <= 1.00001f && v0 >= 0.0f && v1 <= 1.00001f);

	SetPipeline(PolyFlags, true);
	SetDescriptorSet(PolyFlags, tex, clamp);

	if (SceneBuffers.Multisample > 1)
	{
		XL = std::floor(X + XL + 0.5f);
		YL = std::floor(Y + YL + 0.5f);
		X = std::floor(X + 0.5f);
		Y = std::floor(Y + 0.5f);
		XL = XL - X;
		YL = YL - Y;
	}

	auto alloc = ReserveVertices(4, 6);
	if (alloc.vptr)
	{
		D3D11SceneVertex* vptr = alloc.vptr;
		uint32_t* iptr = alloc.iptr;
		uint32_t vpos = alloc.vpos;

		float r, g, b, a;
		if (PolyFlags & PF_Modulated)
		{
			r = 1.0f;
			g = 1.0f;
			b = 1.0f;
		}
		else
		{
			// The console menu dims the 2D layer with the world, then resets this to draw itself.
			r = Color.x * CanvasDim;
			g = Color.y * CanvasDim;
			b = Color.z * CanvasDim;
		}
		a = 1.0f;

		float rfx2z = RFX2 * Z;
		float rfy2z = RFY2 * Z;
		X -= CurrentFrame->FX2;
		Y -= CurrentFrame->FY2;
		XL += X;
		YL += Y;
		U *= UMult;
		UL = U + UL * UMult;
		V *= VMult;
		VL = V + VL * VMult;

		vptr[0].Flags = 0;
		vptr[0].Position.x = rfx2z * X;
		vptr[0].Position.y = rfy2z * Y;
		vptr[0].Position.z = Z;
		vptr[0].TexCoord.s = U;
		vptr[0].TexCoord.t = V;
		vptr[0].TexCoord2.s = 0.0f;
		vptr[0].TexCoord2.t = 0.0f;
		vptr[0].TexCoord3.s = 0.0f;
		vptr[0].TexCoord3.t = 0.0f;
		vptr[0].TexCoord4.s = 0.0f;
		vptr[0].TexCoord4.t = 0.0f;
		vptr[0].Color.r = r;
		vptr[0].Color.g = g;
		vptr[0].Color.b = b;
		vptr[0].Color.a = a;

		vptr[1].Flags = 0;
		vptr[1].Position.x = rfx2z * XL;
		vptr[1].Position.y = rfy2z * Y;
		vptr[1].Position.z = Z;
		vptr[1].TexCoord.s = UL;
		vptr[1].TexCoord.t = V;
		vptr[1].TexCoord2.s = 0.0f;
		vptr[1].TexCoord2.t = 0.0f;
		vptr[1].TexCoord3.s = 0.0f;
		vptr[1].TexCoord3.t = 0.0f;
		vptr[1].TexCoord4.s = 0.0f;
		vptr[1].TexCoord4.t = 0.0f;
		vptr[1].Color.r = r;
		vptr[1].Color.g = g;
		vptr[1].Color.b = b;
		vptr[1].Color.a = a;

		vptr[2].Flags = 0;
		vptr[2].Position.x = rfx2z * XL;
		vptr[2].Position.y = rfy2z * YL;
		vptr[2].Position.z = Z;
		vptr[2].TexCoord.s = UL;
		vptr[2].TexCoord.t = VL;
		vptr[2].TexCoord2.s = 0.0f;
		vptr[2].TexCoord2.t = 0.0f;
		vptr[2].TexCoord3.s = 0.0f;
		vptr[2].TexCoord3.t = 0.0f;
		vptr[2].TexCoord4.s = 0.0f;
		vptr[2].TexCoord4.t = 0.0f;
		vptr[2].Color.r = r;
		vptr[2].Color.g = g;
		vptr[2].Color.b = b;
		vptr[2].Color.a = a;

		vptr[3].Flags = 0;
		vptr[3].Position.x = rfx2z * X;
		vptr[3].Position.y = rfy2z * YL;
		vptr[3].Position.z = Z;
		vptr[3].TexCoord.s = U;
		vptr[3].TexCoord.t = VL;
		vptr[3].TexCoord2.s = 0.0f;
		vptr[3].TexCoord2.t = 0.0f;
		vptr[3].TexCoord3.s = 0.0f;
		vptr[3].TexCoord3.t = 0.0f;
		vptr[3].TexCoord4.s = 0.0f;
		vptr[3].TexCoord4.t = 0.0f;
		vptr[3].Color.r = r;
		vptr[3].Color.g = g;
		vptr[3].Color.b = b;
		vptr[3].Color.a = a;

		iptr[0] = vpos;
		iptr[1] = vpos + 1;
		iptr[2] = vpos + 2;
		iptr[3] = vpos;
		iptr[4] = vpos + 2;
		iptr[5] = vpos + 3;

		UseVertices(4, 6);
	}

	Stats.Tiles++;
}

vec4 D3D11RenderDevice::ApplyInverseGamma(vec4 color)
{
	if (IsOrtho)
		return color;
	float brightness = clamp(Brightness * 2.0f, 0.05f, 2.99f);
	float gammaRed = std::max(brightness + GammaOffset + GammaOffsetRed, 0.001f);
	float gammaGreen = std::max(brightness + GammaOffset + GammaOffsetGreen, 0.001f);
	float gammaBlue = std::max(brightness + GammaOffset + GammaOffsetBlue, 0.001f);
	return vec4(pow(color.r, gammaRed), pow(color.g, gammaGreen), pow(color.b, gammaBlue), color.a);
}

void D3D11RenderDevice::Draw3DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2)
{
	if (IsOrtho)
	{
		auto Frame = CurrentFrame;
		P1.x = (P1.x) / Frame->Zoom + Frame->FX2;
		P1.y = (P1.y) / Frame->Zoom + Frame->FY2;
		P1.z = 1;
		P2.x = (P2.x) / Frame->Zoom + Frame->FX2;
		P2.y = (P2.y) / Frame->Zoom + Frame->FY2;
		P2.z = 1;

		if (std::abs(P2.x - P1.x) + std::abs(P2.y - P1.y) >= 0.2)
		{
			Draw2DLine(Color, LineFlags, P1, P2);
		}
		else if (IsOrthoLowDetail)
		{
			Draw2DPoint(Color, LINE_None, P1.x - 1, P1.y - 1, P1.x + 1, P1.y + 1, P1.z);
		}
	}
	else
	{
		bool occlude = !!(LineFlags & LINE_DepthCued);
		SetPipeline(&ScenePass.LinePipeline[occlude]);
		SetDescriptorSet(PF_Highlighted);
		vec4 color = ApplyInverseGamma(vec4(Color.x, Color.y, Color.z, 1.0f));

		auto alloc = ReserveVertices(2, 2);
		if (alloc.vptr)
		{
			D3D11SceneVertex* vptr = alloc.vptr;
			uint32_t* iptr = alloc.iptr;
			uint32_t vpos = alloc.vpos;

			vptr[0] = { 0, vec3(P1.x, P1.y, P1.z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };
			vptr[1] = { 0, vec3(P2.x, P2.y, P2.z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };

			iptr[0] = vpos;
			iptr[1] = vpos + 1;

			UseVertices(2, 2);
		}
	}
}

void D3D11RenderDevice::Draw2DLine(vec4 Color, uint32_t LineFlags, vec3 P1, vec3 P2)
{
	bool occlude = !!(LineFlags & LINE_DepthCued);
	SetPipeline(&ScenePass.LinePipeline[occlude]);
	SetDescriptorSet(PF_Highlighted);
	vec4 color = ApplyInverseGamma(vec4(Color.x, Color.y, Color.z, 1.0f));

	auto alloc = ReserveVertices(2, 2);
	if (alloc.vptr)
	{
		D3D11SceneVertex* vptr = alloc.vptr;
		uint32_t* iptr = alloc.iptr;
		uint32_t vpos = alloc.vpos;

		auto Frame = CurrentFrame;
		vptr[0] = { 0, vec3(RFX2 * P1.z * (P1.x - Frame->FX2), RFY2 * P1.z * (P1.y - Frame->FY2), P1.z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };
		vptr[1] = { 0, vec3(RFX2 * P2.z * (P2.x - Frame->FX2), RFY2 * P2.z * (P2.y - Frame->FY2), P2.z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };

		iptr[0] = vpos;
		iptr[1] = vpos + 1;

		UseVertices(2, 2);
	}
}

void D3D11RenderDevice::Draw2DPoint(vec4 Color, uint32_t LineFlags, float X1, float Y1, float X2, float Y2, float Z)
{
	bool occlude = !!(LineFlags & LINE_DepthCued);
	SetPipeline(&ScenePass.PointPipeline[occlude]);
	SetDescriptorSet(PF_Highlighted);
	vec4 color = ApplyInverseGamma(vec4(Color.x, Color.y, Color.z, 1.0f));

	auto alloc = ReserveVertices(4, 6);
	if (alloc.vptr)
	{
		D3D11SceneVertex* vptr = alloc.vptr;
		uint32_t* iptr = alloc.iptr;
		uint32_t vpos = alloc.vpos;

		auto Frame = CurrentFrame;
		vptr[0] = { 0, vec3(RFX2 * Z * (X1 - Frame->FX2 - 0.5f), RFY2 * Z * (Y1 - Frame->FY2 - 0.5f), Z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };
		vptr[1] = { 0, vec3(RFX2 * Z * (X2 - Frame->FX2 + 0.5f), RFY2 * Z * (Y1 - Frame->FY2 - 0.5f), Z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };
		vptr[2] = { 0, vec3(RFX2 * Z * (X2 - Frame->FX2 + 0.5f), RFY2 * Z * (Y2 - Frame->FY2 + 0.5f), Z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };
		vptr[3] = { 0, vec3(RFX2 * Z * (X1 - Frame->FX2 - 0.5f), RFY2 * Z * (Y2 - Frame->FY2 + 0.5f), Z), vec2(0.0f), vec2(0.0f), vec2(0.0f), vec2(0.0f), color };

		iptr[0] = vpos;
		iptr[1] = vpos + 1;
		iptr[2] = vpos + 2;
		iptr[3] = vpos;
		iptr[4] = vpos + 2;
		iptr[5] = vpos + 3;

		UseVertices(4, 6);
	}
}

void D3D11RenderDevice::SetStencilRef(int reference)
{
	if (StencilRef != reference)
	{
		DrawBatches();
		StencilRef = reference;
	}
}

void D3D11RenderDevice::ClearZ()
{
	DrawBatches();

	Context->ClearDepthStencilView(SceneBuffers.DepthBufferView, D3D11_CLEAR_DEPTH, 1.0f, 0);
}

void D3D11RenderDevice::ReadPixels(TextureColor* Pixels)
{
	UnmapVertices();

	ID3D11Texture2D* stagingTexture = nullptr;

	D3D11_TEXTURE2D_DESC texDesc = {};
	texDesc.Usage = D3D11_USAGE_STAGING;
	texDesc.BindFlags = 0;
	texDesc.Width = SceneBuffers.Width;
	texDesc.Height = SceneBuffers.Height;
	texDesc.MipLevels = 1;
	texDesc.ArraySize = 1;
	texDesc.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	texDesc.SampleDesc.Count = 1;
	texDesc.SampleDesc.Quality = 0;
	texDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	HRESULT result = Device->CreateTexture2D(&texDesc, nullptr, &stagingTexture);
	if (FAILED(result))
		return;
	SetDebugName(stagingTexture, "ReadPixels.StagingTexture");

	if (GammaCorrectScreenshots)
	{
		ID3D11RenderTargetView* rtvs[1] = { SceneBuffers.PPImageView[1].get() };
		Context->OMSetRenderTargets(1, rtvs, nullptr);

		D3D11_VIEWPORT viewport = {};
		viewport.Width = (float)CurrentSizeX;
		viewport.Height = (float)CurrentSizeY;
		viewport.MaxDepth = 1.0f;
		Context->RSSetViewports(1, &viewport);

		D3D11PresentPushConstants pushconstants = GetD3D11PresentPushConstants();

		// Select present shader based on what the user is actually using
		int presentShader = 0;
		if (ActiveHdr) presentShader |= 1;
		if (GammaMode == 1) presentShader |= 2;
		if (pushconstants.Brightness != 0.0f || pushconstants.Contrast != 1.0f || pushconstants.Saturation != 1.0f) presentShader |= (clamp(GrayFormula, 0, 2) + 1) << 2;

		UINT stride = sizeof(vec2);
		UINT offset = 0;
		ID3D11Buffer* vertexBuffers[1] = { PresentPass.PPStepVertexBuffer.get() };
		ID3D11Buffer* cbs[1] = { PresentPass.PresentConstantBuffer.get() };
		ID3D11ShaderResourceView* psResources[] = { SceneBuffers.PPImageShaderView[0], PresentPass.DitherTextureView };
		Context->IASetVertexBuffers(0, 1, vertexBuffers, &stride, &offset);
		Context->IASetInputLayout(PresentPass.PPStepLayout);
		Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		ClearTessellationStages();
		Context->VSSetShader(PresentPass.PPStep, nullptr, 0);
		Context->RSSetState(PresentPass.RasterizerState);
		Context->PSSetShader(PresentPass.Present[presentShader], nullptr, 0);
		Context->PSSetConstantBuffers(0, 1, cbs);
		Context->PSSetShaderResources(0, 2, psResources);
		Context->OMSetDepthStencilState(PresentPass.DepthStencilState, 0);
		Context->OMSetBlendState(PresentPass.BlendState, nullptr, 0xffffffff);
		Context->UpdateSubresource(PresentPass.PresentConstantBuffer, 0, nullptr, &pushconstants, 0, 0);
		Context->Draw(6, 0);

		Context->CopyResource(stagingTexture, SceneBuffers.PPImage[1]);
	}
	else
	{
		Context->CopyResource(stagingTexture, SceneBuffers.PPImage[0]);
	}

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	result = Context->Map(stagingTexture, 0, D3D11_MAP_READ, 0, &mapped);
	if (SUCCEEDED(result))
	{
		uint8_t* srcpixels = (uint8_t*)mapped.pData;
		int w = CurrentSizeX;
		int h = CurrentSizeY;
		void* data = Pixels;

		for (int y = 0; y < h; y++)
		{
			int desty = GammaCorrectScreenshots ? y : (h - y - 1);
			uint8_t* dest = (uint8_t*)data + desty * w * 4;
			uint16_t* src = (uint16_t*)(srcpixels + y * mapped.RowPitch);
			for (int x = 0; x < w; x++)
			{
				float red = halfToFloatSimple(*(src++));
				float green = halfToFloatSimple(*(src++));
				float blue = halfToFloatSimple(*(src++));
				float alpha = halfToFloatSimple(*(src++));

				dest[0] = (int)clamp(std::round(blue * 255.0f), 0.0f, 255.0f);
				dest[1] = (int)clamp(std::round(green * 255.0f), 0.0f, 255.0f);
				dest[2] = (int)clamp(std::round(red * 255.0f), 0.0f, 255.0f);
				dest[3] = (int)clamp(std::round(alpha * 255.0f), 0.0f, 255.0f);
				dest += 4;
			}
		}

		Context->Unmap(stagingTexture, 0);
	}

	stagingTexture->Release();

	if (IsLocked)
		MapVertices(false);
}

void D3D11RenderDevice::EndFlash()
{
	if (FlashScale != vec4(0.5f, 0.5f, 0.5f, 0.0f) || FlashFog != vec4(0.0f, 0.0f, 0.0f, 0.0f))
	{
		DrawBatches();

		vec4 color(FlashFog.x, FlashFog.y, FlashFog.z, 1.0f - std::min(FlashScale.x * 2.0f, 1.0f));
		vec2 zero2(0.0f);

		SceneConstants.ObjectToProjection = mat4::identity();
		SceneConstants.ObjectToView = mat4::identity();
		SceneConstants.NearClip = vec4(0.0f, 0.0f, 0.0f, 0.0f);
		Context->UpdateSubresource(ScenePass.ConstantBuffer, 0, nullptr, &SceneConstants, 0, 0);

		SetPipeline(PF_Highlighted, true);
		SetDescriptorSet(0);

		auto alloc = ReserveVertices(4, 6);
		if (alloc.vptr)
		{
			D3D11SceneVertex* vptr = alloc.vptr;
			uint32_t* iptr = alloc.iptr;
			uint32_t vpos = alloc.vpos;

			vptr[0] = { 0, vec3(-1.0f, -1.0f, 0.0f), zero2, zero2, zero2, zero2, color };
			vptr[1] = { 0, vec3(1.0f, -1.0f, 0.0f), zero2, zero2, zero2, zero2, color };
			vptr[2] = { 0, vec3(1.0f,  1.0f, 0.0f), zero2, zero2, zero2, zero2, color };
			vptr[3] = { 0, vec3(-1.0f,  1.0f, 0.0f), zero2, zero2, zero2, zero2, color };

			iptr[0] = vpos;
			iptr[1] = vpos + 1;
			iptr[2] = vpos + 2;
			iptr[3] = vpos;
			iptr[4] = vpos + 2;
			iptr[5] = vpos + 3;

			UseVertices(4, 6);
		}

		DrawBatches();
		if (CurrentFrame)
			SetSceneNode(CurrentFrame);
	}
}

void D3D11RenderDevice::SetSceneNode(SceneNode* Frame)
{
	DrawBatches();

	CurrentFrame = Frame;
	Aspect = Frame->FY / Frame->FX;
	RProjZ = (float)std::tan(radians(Frame->FovAngle) * 0.5);
	RFX2 = 2.0f * RProjZ / Frame->FX;
	RFY2 = 2.0f * RProjZ * Aspect / Frame->FY;

	SceneViewport = {};
	SceneViewport.TopLeftX = (float)Frame->XB;
	SceneViewport.TopLeftY = (float)(SceneBuffers.Height - Frame->YB - Frame->Y);
	SceneViewport.Width = (float)Frame->X;
	SceneViewport.Height = (float)Frame->Y;
	SceneViewport.MinDepth = 0.1f;
	SceneViewport.MaxDepth = 1.0f;
	Context->RSSetViewports(1, &SceneViewport);

	SceneConstants.ObjectToProjection = mat4::frustum(-RProjZ, RProjZ, -Aspect * RProjZ, Aspect * RProjZ, 1.0f, 32768.0f, handedness::left, clipzrange::zero_positive_w);

	// TBD; do this or do like UE1 does and do the transform on the CPU?
	// maybe optionally do one or the other? transform on CPU can be super slow --Xaleros
	SceneConstants.ObjectToProjection = SceneConstants.ObjectToProjection * Frame->WorldToView * Frame->ObjectToWorld;

	SceneConstants.ObjectToView = Frame->WorldToView * Frame->ObjectToWorld;
	SceneConstants.NearClip = Frame->NearClip;

	Context->UpdateSubresource(ScenePass.ConstantBuffer, 0, nullptr, &SceneConstants, 0, 0);
}

void D3D11RenderDevice::PrecacheTexture(TextureInfo& Info, uint32_t PolyFlags)
{
	PolyFlags = ApplyPrecedenceRules(PolyFlags);
	Textures->GetTexture(&Info, !!(PolyFlags & PF_Masked));
}

void D3D11RenderDevice::ClearTextureCache()
{
	Textures->ClearCache();
}

bool D3D11RenderDevice::SupportsTextureFormat(TextureFormat Format)
{
	return Uploads->SupportsTextureFormat(Format);
}

void D3D11RenderDevice::UpdateTextureRect(TextureInfo& Info, int U, int V, int UL, int VL)
{
	Textures->UpdateTextureRect(&Info, U, V, UL, VL);
}

void D3D11RenderDevice::AddDrawBatch()
{
	if (Batch.SceneIndexStart != SceneIndexPos)
	{
		Batch.SceneIndexEnd = SceneIndexPos;
		QueuedBatches.push_back(Batch);
		Batch.SceneIndexStart = SceneIndexPos;
		Batch.PackLights = D3D11PackLightBlock();
	}
}

void D3D11RenderDevice::DrawBatches(bool nextBuffer)
{
	AddDrawBatch();

	UnmapVertices();

	for (const DrawBatchEntry& entry : QueuedBatches)
		DrawEntry(entry);
	QueuedBatches.clear();

	MapVertices(nextBuffer);

	if (nextBuffer)
	{
		D3D11SceneVertexPos = 0;
		SceneIndexPos = 0;
		Stats.BuffersUsed++;
	}

	Batch.SceneIndexStart = SceneIndexPos;

	// Periodic draw statistics: a frame that draws nothing looks the same from the sofa as a
	// frame that draws black, and the log is the only channel back from the console.
	static int statsFrame = 0;
	if ((++statsFrame % 240) == 0)
	{
		LogMessage("D3D11Drv: shadow slices on " + std::to_string(ShadowSlicesAssigned) + " surfaces");
		ShadowSlicesAssigned = 0;
		LogMessage("D3D11Drv: draws " + std::to_string(Stats.ComplexSurfaces) + " surfaces, " +
			std::to_string(Stats.GouraudPolygons) + " gouraud, " + std::to_string(Stats.StencilPolygons) + " stencil, " +
			std::to_string(QueuedBatches.size()) + " queued batches");
	}
}

void D3D11RenderDevice::DrawEntry(const DrawBatchEntry& entry)
{
	size_t icount = entry.SceneIndexEnd - entry.SceneIndexStart;

	ID3D11ShaderResourceView* views[6] =
	{
		entry.Tex->View,
		entry.Lightmap->View,
		entry.Macrotex->View,
		entry.Detailtex->View,
		(entry.Bumpmap ? entry.Bumpmap : nulltex)->View,
		(entry.Heightmap ? entry.Heightmap : nulltex)->View
	};

	ID3D11SamplerState* samplers[6] =
	{
		ScenePass.Samplers[entry.TexSamplerMode],
		ScenePass.Samplers[0],
		ScenePass.Samplers[entry.MacrotexSamplerMode],
		ScenePass.Samplers[entry.DetailtexSamplerMode],
		ScenePass.Samplers[0],
		ScenePass.Samplers[0]
	};

	if (SceneViewport.MinDepth != entry.Pipeline->MinDepth || SceneViewport.MaxDepth != entry.Pipeline->MaxDepth)
	{
		SceneViewport.MinDepth = entry.Pipeline->MinDepth;
		SceneViewport.MaxDepth = entry.Pipeline->MaxDepth;
		Context->RSSetViewports(1, &SceneViewport);
	}

	Context->PSSetSamplers(0, 6, samplers);
	Context->PSSetShaderResources(0, 6, views);
	Context->UpdateSubresource(ScenePass.PackLightBuffer, 0, nullptr, &entry.PackLights, 0, 0);
	ID3D11Buffer* packLightBuffers[1] = { ScenePass.PackLightBuffer.get() };
	Context->PSSetConstantBuffers(1, 1, packLightBuffers);
	// The shadow atlas is bound once for the frame, at the slots the scene shader reads.
	if (PackDynamicLighting && ShadowAtlasView)
	{
		ID3D11ShaderResourceView* shadowView = ShadowAtlasView;
		ID3D11SamplerState* shadowSampler = ShadowSampler;
		Context->PSSetShaderResources(6, 1, &shadowView);
		Context->PSSetSamplers(6, 1, &shadowSampler);
	}
	Context->PSSetShader(entry.Pipeline->PixelShader, nullptr, 0);

	bool tessellating = entry.PackLights.Tess.x > 0.5f && entry.Heightmap && entry.Heightmap != nulltex &&
		ScenePass.HullShader && ScenePass.DomainShader;
	if (tessellating)
	{
		Context->HSSetShader(ScenePass.HullShader, nullptr, 0);
		Context->DSSetShader(ScenePass.DomainShader, nullptr, 0);
		Context->DSSetShaderResources(0, 6, views);
		Context->DSSetSamplers(0, 6, samplers);
		ID3D11Buffer* sceneConstants[1] = { ScenePass.ConstantBuffer.get() };
		Context->DSSetConstantBuffers(0, 1, sceneConstants);
		Context->DSSetConstantBuffers(1, 1, packLightBuffers);
		ID3D11Buffer* hullConstants[2] = { ScenePass.ConstantBuffer.get(), ScenePass.PackLightBuffer.get() };
		Context->HSSetConstantBuffers(0, 2, hullConstants);
	}
	else
	{
		Context->HSSetShader(nullptr, nullptr, 0);
		Context->DSSetShader(nullptr, nullptr, 0);
	}
	Context->OMSetBlendState(entry.Pipeline->BlendState, entry.BlendConstants, 0xffffffff);
	Context->OMSetDepthStencilState(entry.Pipeline->DepthStencilState, StencilRef);

	Context->IASetPrimitiveTopology(tessellating ? D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST : entry.Pipeline->PrimitiveTopology);

	Context->RSSetState(entry.Pipeline->RasterizerState[SceneBuffers.Multisample > 1]);

	Context->DrawIndexed((UINT)icount, (UINT)entry.SceneIndexStart, 0);
	Stats.DrawCalls++;

	if (tessellating)
	{
		// Unbind immediately. Every later pass (2D, present, bloom) binds its own vertex
		// shader and would render nothing while a hull stage expecting patches is set.
		ClearTessellationStages();
		Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	}

	if (tessellating && !TessellationLogged)
	{
		TessellationLogged = true;
		LogMessage("D3D11Drv: tessellation active, height " + std::to_string(entry.PackLights.Tess.z) +
			" fade " + std::to_string(entry.PackLights.Tess.w) +
			" uv " + std::to_string(entry.PackLights.UvBounds.x) + "," + std::to_string(entry.PackLights.UvBounds.y) +
			" to " + std::to_string(entry.PackLights.UvBounds.z) + "," + std::to_string(entry.PackLights.UvBounds.w));
	}
}

// Face basis shared with the shadow lookup in Scene.frag. Both sides pick a face by the dominant
// axis of the direction to the light and then use that face's basis, so a direction always lands in
// the same tile with the same orientation. Signs of the right/up axes do not matter for correctness
// as long as this table and the shader's table agree.
static const vec3 ShadowFaceDirection[6] = { vec3(1.0f, 0.0f, 0.0f), vec3(-1.0f, 0.0f, 0.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, -1.0f, 0.0f), vec3(0.0f, 0.0f, 1.0f), vec3(0.0f, 0.0f, -1.0f) };
static const vec3 ShadowFaceRightAxis[6] = { vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, -1.0f, 0.0f), vec3(-1.0f, 0.0f, 0.0f), vec3(1.0f, 0.0f, 0.0f), vec3(1.0f, 0.0f, 0.0f), vec3(1.0f, 0.0f, 0.0f) };
static const vec3 ShadowFaceUpAxis[6] = { vec3(0.0f, 0.0f, 1.0f), vec3(0.0f, 0.0f, 1.0f), vec3(0.0f, 0.0f, 1.0f), vec3(0.0f, 0.0f, 1.0f), vec3(0.0f, 1.0f, 0.0f), vec3(0.0f, -1.0f, 0.0f) };

void D3D11RenderDevice::CreateShadowResources()
{
	if (ShadowAtlas)
		return;

	D3D11_TEXTURE2D_DESC desc = {};
	desc.Width = ShadowFaceSize;
	desc.Height = ShadowFaceSize;
	desc.MipLevels = 1;
	desc.ArraySize = MaxShadowLights * 6;
	desc.Format = DXGI_FORMAT_R32_TYPELESS;
	desc.SampleDesc.Count = 1;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	HRESULT result = Device->CreateTexture2D(&desc, nullptr, ShadowAtlas.TypedInitPtr());
	ThrowIfFailed(result, "CreateTexture2D(ShadowAtlas) failed");

	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
	srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
	srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DARRAY;
	srvDesc.Texture2DArray.MipLevels = 1;
	srvDesc.Texture2DArray.ArraySize = MaxShadowLights * 6;
	result = Device->CreateShaderResourceView(ShadowAtlas, &srvDesc, ShadowAtlasView.TypedInitPtr());
	ThrowIfFailed(result, "CreateShaderResourceView(ShadowAtlas) failed");

	for (int i = 0; i < MaxShadowLights * 6; i++)
	{
		D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
		dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
		dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2DARRAY;
		dsvDesc.Texture2DArray.FirstArraySlice = i;
		dsvDesc.Texture2DArray.ArraySize = 1;
		result = Device->CreateDepthStencilView(ShadowAtlas, &dsvDesc, ShadowFaceViews[i].TypedInitPtr());
		ThrowIfFailed(result, "CreateDepthStencilView(ShadowFace) failed");
	}

	// Nothing has been rendered into the atlas yet, and a fresh texture's contents are undefined.
	// Clear every face to the far plane so an unrendered slice means "no occluder", not garbage.
	for (int i = 0; i < MaxShadowLights * 6; i++)
		Context->ClearDepthStencilView(ShadowFaceViews[i], D3D11_CLEAR_DEPTH, 1.0f, 0);

	D3D11_SAMPLER_DESC samplerDesc = {};
	samplerDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
	samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	samplerDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
	samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
	result = Device->CreateSamplerState(&samplerDesc, ShadowSampler.TypedInitPtr());
	ThrowIfFailed(result, "CreateSamplerState(Shadow) failed");

	D3D11_INPUT_ELEMENT_DESC elements[1] =
	{
		{ "POSITION", 0, DXGI_FORMAT_R32G32B32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 }
	};
	CreateVertexShader(ShadowVertexShader, "Shadow.vert", ShadowInputLayout, "Shadow.vert", std::vector<D3D11_INPUT_ELEMENT_DESC>(elements, elements + 1), "shaders/Shadow.vert", {});

	D3D11_BUFFER_DESC bufferDesc = {};
	bufferDesc.ByteWidth = sizeof(D3D11ShadowConstants);
	bufferDesc.Usage = D3D11_USAGE_DEFAULT;
	bufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	result = Device->CreateBuffer(&bufferDesc, nullptr, ShadowConstantBuffer.TypedInitPtr());
	ThrowIfFailed(result, "CreateBuffer(ShadowConstants) failed");

	D3D11_DEPTH_STENCIL_DESC depthDesc = {};
	depthDesc.DepthEnable = TRUE;
	depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
	depthDesc.DepthFunc = D3D11_COMPARISON_LESS;
	depthDesc.StencilEnable = FALSE;
	result = Device->CreateDepthStencilState(&depthDesc, ShadowDepthState.TypedInitPtr());
	ThrowIfFailed(result, "CreateDepthStencilState(Shadow) failed");

	D3D11_RASTERIZER_DESC rasterDesc = {};
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.CullMode = D3D11_CULL_NONE;
	rasterDesc.DepthClipEnable = TRUE;
	result = Device->CreateRasterizerState(&rasterDesc, ShadowRasterState.TypedInitPtr());
	ThrowIfFailed(result, "CreateRasterizerState(Shadow) failed");
}

int D3D11RenderDevice::BeginShadowLight(const vec3& location, float radius, int index)
{
	if (radius < 8.0f)
		radius = 8.0f;
	CreateShadowResources();

	if (index < 0)
	{
		if (ShadowLightCount >= MaxShadowLights)
			return -1;
		index = ShadowLightCount;
	}

	ShadowLightLocations[index] = location;
	ShadowLightRadii[index] = radius;
	ShadowLightValid[index] = true;
	ShadowCasterPoints.clear();
	ShadowLightBeingBaked = index;
	return index;
}

void D3D11RenderDevice::AddShadowCaster(const vec3* points, int count)
{
	if (ShadowLightBeingBaked < 0 || count < 3)
		return;

	// Fan triangulation is all a depth pass needs: the polygon is convex and its winding is
	// irrelevant because the shadow pass does not cull.
	for (int i = 2; i < count; i++)
	{
		ShadowCasterPoints.push_back(points[0]);
		ShadowCasterPoints.push_back(points[i - 1]);
		ShadowCasterPoints.push_back(points[i]);
	}
}

void D3D11RenderDevice::EndShadowLight()
{
	int index = ShadowLightBeingBaked;
	ShadowLightBeingBaked = -1;
	if (index < 0)
		return;

	RenderShadowFaces(index, ShadowLightLocations[index], ShadowLightRadii[index]);
	ShadowCasterPoints.clear();

	// A re-bake of an existing light does not add a slot.
	if (index == ShadowLightCount)
		ShadowLightCount++;
}

void D3D11RenderDevice::ClearShadowLights()
{
	ShadowLightCount = 0;
	ShadowLightBeingBaked = -1;
	ShadowCasterPoints.clear();
	for (int i = 0; i < MaxShadowLights; i++)
		ShadowLightValid[i] = false;
}

int D3D11RenderDevice::FindShadowLight(const vec3& location) const
{
	for (int i = 0; i < ShadowLightCount; i++)
	{
		if (!ShadowLightValid[i])
			continue;
		vec3 offset = ShadowLightLocations[i] - location;
		if (dot(offset, offset) < 1.0f)
			return i;
	}
	return -1;
}

void D3D11RenderDevice::RenderShadowFaces(int index, const vec3& location, float radius)
{
	size_t vertexCount = ShadowCasterPoints.size();
	if (vertexCount == 0)
		return;

	UINT bytes = (UINT)(vertexCount * sizeof(vec3));
	if (!ShadowVertexBuffer || ShadowVertexBufferSize < bytes)
	{
		ShadowVertexBuffer.reset();
		D3D11_BUFFER_DESC bufferDesc = {};
		bufferDesc.ByteWidth = bytes;
		bufferDesc.Usage = D3D11_USAGE_DYNAMIC;
		bufferDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		bufferDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		HRESULT result = Device->CreateBuffer(&bufferDesc, nullptr, ShadowVertexBuffer.TypedInitPtr());
		ThrowIfFailed(result, "CreateBuffer(ShadowVertexBuffer) failed");
		ShadowVertexBufferSize = bytes;
	}

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	HRESULT result = Context->Map(ShadowVertexBuffer, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
	ThrowIfFailed(result, "Map(ShadowVertexBuffer) failed");
	std::memcpy(mapped.pData, ShadowCasterPoints.data(), vertexCount * sizeof(vec3));
	Context->Unmap(ShadowVertexBuffer, 0);

	D3D11_VIEWPORT viewport = { 0.0f, 0.0f, (float)ShadowFaceSize, (float)ShadowFaceSize, 0.0f, 1.0f };
	Context->RSSetViewports(1, &viewport);
	Context->IASetInputLayout(ShadowInputLayout);
	Context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	UINT stride = sizeof(vec3);
	UINT offset = 0;
	ID3D11Buffer* vertexBuffer = ShadowVertexBuffer;
	Context->IASetVertexBuffers(0, 1, &vertexBuffer, &stride, &offset);
	Context->VSSetShader(ShadowVertexShader, nullptr, 0);
	ID3D11Buffer* shadowBuffer = ShadowConstantBuffer;
	Context->VSSetConstantBuffers(0, 1, &shadowBuffer);
	Context->PSSetShader(nullptr, nullptr, 0);
	Context->OMSetDepthStencilState(ShadowDepthState, 0);
	Context->RSSetState(ShadowRasterState);
	Context->OMSetBlendState(nullptr, nullptr, 0xffffffff);

	for (int face = 0; face < 6; face++)
	{
		ID3D11DepthStencilView* dsv = ShadowFaceViews[index * 6 + face];
		Context->OMSetRenderTargets(0, nullptr, dsv);
		Context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH, 1.0f, 0);

		D3D11ShadowConstants constants;
		constants.Face = vec4(ShadowFaceDirection[face], 1.0f);
		constants.Right = vec4(ShadowFaceRightAxis[face], radius);
		constants.Up = vec4(ShadowFaceUpAxis[face], 0.0f);
		constants.Origin = vec4(location, 1.0f);
		Context->UpdateSubresource(ShadowConstantBuffer, 0, nullptr, &constants, 0, 0);

		Context->Draw((UINT)vertexCount, 0);
	}

	// Diagnostic: report what actually landed in the atlas. A face of all 1.0 means the depth pass
	// drew nothing, which is a very different problem from a lookup that reads the wrong tile.
	if (index == 0 && !ShadowDiagnosticDone)
	{
		ShadowDiagnosticDone = true;
		D3D11_TEXTURE2D_DESC stageDesc = {};
		stageDesc.Width = ShadowFaceSize;
		stageDesc.Height = ShadowFaceSize;
		stageDesc.MipLevels = 1;
		stageDesc.ArraySize = 1;
		stageDesc.Format = DXGI_FORMAT_R32_TYPELESS;
		stageDesc.SampleDesc.Count = 1;
		stageDesc.Usage = D3D11_USAGE_STAGING;
		stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
		ID3D11Texture2D* staging = nullptr;
		if (SUCCEEDED(Device->CreateTexture2D(&stageDesc, nullptr, &staging)))
		{
			Context->CopySubresourceRegion(staging, 0, 0, 0, 0, ShadowAtlas, 0, nullptr);
			D3D11_MAPPED_SUBRESOURCE mapped = {};
			if (SUCCEEDED(Context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped)))
			{
				float lowest = 1.0f;
				float highest = 0.0f;
				double total = 0.0;
				int shadowed = 0;
				for (int y = 0; y < ShadowFaceSize; y++)
				{
					const float* row = (const float*)((const uint8_t*)mapped.pData + y * mapped.RowPitch);
					for (int x = 0; x < ShadowFaceSize; x++)
					{
						float value = row[x];
						if (value < lowest) lowest = value;
						if (value > highest) highest = value;
						total += value;
						if (value < 0.999f) shadowed++;
					}
				}
				Context->Unmap(staging, 0);
				LogMessage("Shadows: face 0 depth range " + std::to_string(lowest) + " .. " + std::to_string(highest) +
					" mean " + std::to_string((float)(total / (ShadowFaceSize * ShadowFaceSize))) +
					", " + std::to_string(shadowed) + " of " + std::to_string(ShadowFaceSize * ShadowFaceSize) + " texels written");
			}
			staging->Release();
		}
	}

	// Put the pipeline back the way the frame expects to find it.
	Context->OMSetRenderTargets(0, nullptr, nullptr);
	Context->RSSetState(nullptr);
	Context->OMSetDepthStencilState(nullptr, 0);
	Context->OMSetBlendState(nullptr, nullptr, 0xffffffff);
	Context->IASetInputLayout(ScenePass.InputLayout);
	Context->VSSetShader(ScenePass.VertexShader, nullptr, 0);
	Context->PSSetShader(ScenePass.PixelShader, nullptr, 0);
}

void D3D11RenderDevice::CreateVertexShader(ComPtr<ID3D11VertexShader>& outShader, const std::string& shaderName, ComPtr<ID3D11InputLayout>& outInputLayout, const std::string& inputLayoutName, const std::vector<D3D11_INPUT_ELEMENT_DESC>& elements, const std::string& filename, const std::vector<std::string> defines)
{
	std::vector<uint8_t> bytecode = CompileHlsl(filename, "vs", defines);
	HRESULT result = Device->CreateVertexShader(bytecode.data(), bytecode.size(), nullptr, outShader.TypedInitPtr());
	ThrowIfFailed(result, ("CreateVertexShader(" + shaderName + ") failed").c_str());
	SetDebugName(outShader, shaderName.c_str());

	result = Device->CreateInputLayout(elements.data(), (UINT)elements.size(), bytecode.data(), bytecode.size(), outInputLayout.TypedInitPtr());
	ThrowIfFailed(result, ("CreateInputLayout(" + inputLayoutName + ") failed").c_str());
	SetDebugName(outInputLayout, inputLayoutName.c_str());
}

void D3D11RenderDevice::CreatePixelShader(ComPtr<ID3D11PixelShader>& outShader, const std::string& shaderName, const std::string& filename, const std::vector<std::string> defines)
{
	std::vector<uint8_t> bytecode = CompileHlsl(filename, "ps", defines);
	HRESULT result = Device->CreatePixelShader(bytecode.data(), bytecode.size(), nullptr, outShader.TypedInitPtr());
	ThrowIfFailed(result, ("CreatePixelShader(" + shaderName + ") failed").c_str());
	SetDebugName(outShader, shaderName.c_str());
}

void D3D11RenderDevice::SetDebugName(ID3D11Device* obj, const char* name)
{
	if (UseDebugLayer)
		obj->SetPrivateData(WKPDID_D3DDebugObjectName, (UINT)strlen(name), name);
}

void D3D11RenderDevice::SetDebugName(ID3D11DeviceChild* obj, const char* name)
{
	if (UseDebugLayer)
		obj->SetPrivateData(WKPDID_D3DDebugObjectName, (UINT)strlen(name), name);
}

std::vector<uint8_t> D3D11RenderDevice::CompileHlsl(const std::string& filename, const std::string& shadertype, const std::vector<std::string> defines)
{
	std::string code = D3D11FileResource::readAllText(filename);

	std::string target;
	switch (FeatureLevel)
	{
	default:
	case D3D_FEATURE_LEVEL_11_1: target = shadertype + "_5_0"; break;
	case D3D_FEATURE_LEVEL_11_0: target = shadertype + "_5_0"; break;
	case D3D_FEATURE_LEVEL_10_1: target = shadertype + "_4_1"; break;
	case D3D_FEATURE_LEVEL_10_0: target = shadertype + "_4_0"; break;
	}

	std::vector<D3D_SHADER_MACRO> macros;
	for (const std::string& define : defines)
	{
		D3D_SHADER_MACRO macro = {};
		macro.Name = define.c_str();
		macro.Definition = "1";
		macros.push_back(macro);
	}
	macros.push_back({});

	ComPtr<ID3DBlob> blob;
	ComPtr<ID3DBlob> errors;
	HRESULT result = D3DCompile(code.data(), code.size(), filename.c_str(), macros.data(), nullptr, "main", target.c_str(), D3DCOMPILE_ENABLE_STRICTNESS | D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, blob.TypedInitPtr(), errors.TypedInitPtr());
	if (FAILED(result))
	{
		std::string msg((const char*)errors->GetBufferPointer(), errors->GetBufferSize());
		if (!msg.empty() && msg.back() == 0) msg.pop_back();
		throw std::runtime_error("Could not compile shader '" + filename + "':" + msg);
	}
	ThrowIfFailed(result, "D3DCompile failed");

	std::vector<uint8_t> bytecode;
	bytecode.resize(blob->GetBufferSize());
	memcpy(bytecode.data(), blob->GetBufferPointer(), bytecode.size());
	return bytecode;
}
