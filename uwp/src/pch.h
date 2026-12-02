// precompiled-ish header for the UWP host spike (no PCH, compiled directly)
#pragma once

#ifndef WINAPI_FAMILY
#define WINAPI_FAMILY WINAPI_FAMILY_APP
#endif

#include <wrl.h>
#include <wrl/client.h>
#include <d3d11_1.h>
#include <dxgi1_4.h>
#include <DirectXMath.h>

#include <windows.foundation.h>
#include <windows.ui.core.h>
#include <windows.applicationmodel.core.h>
#include <windows.graphics.display.h>

#include <memory>
#include <string>
#include <cstdio>

using Microsoft::WRL::ComPtr;
