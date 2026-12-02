#include "App.h"

#include <cstdio>
#include <fstream>
#include <string>
#include <winrt/Windows.Storage.h>

// Startup logging: if the app dies before the framework view is created there is
// no UI and no debugger on the console, so the first lines go to LocalState.
static void LogStartup(const std::wstring& msg)
{
    OutputDebugStringW(msg.c_str());
    OutputDebugStringW(L"\n");

    try
    {
        auto folder = winrt::Windows::Storage::ApplicationData::Current().LocalFolder().Path();
        std::ofstream f(winrt::to_string(std::wstring(folder.c_str()) + L"\\surreal-uwp.log"), std::ios::app);
        f << winrt::to_string(msg) << std::endl;
    }
    catch (...)
    {
    }

    FILE* usb = nullptr;
    if (_wfopen_s(&usb, L"E:\\surreal-uwp-stage.log", L"a") == 0 && usb)
    {
        fprintf(usb, "%ls\n", msg.c_str());
        fflush(usb);
        fclose(usb);
    }
}

// A hard fault bypasses every catch block, so record where it happened. This is
// the only signal available when the app dies before it can draw anything.
static LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info)
{
    auto record = info ? info->ExceptionRecord : nullptr;
    const DWORD code = record ? record->ExceptionCode : 0u;
    void* address = record ? record->ExceptionAddress : nullptr;

    // Which module faulted decides the whole investigation: our exe, the CRT,
    // D3D11 or the WinRT runtime. The offset also lets a matching desktop build
    // be resolved against its map file.
    wchar_t module[MAX_PATH] = L"<unknown>";
    unsigned long long offset = 0;
    HMODULE faultingModule = nullptr;
    if (address && GetModuleHandleExW(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(address), &faultingModule) && faultingModule)
    {
        if (!GetModuleFileNameW(faultingModule, module, MAX_PATH))
            wcscpy_s(module, L"<unnamed>");
        offset = (unsigned long long)((const char*)address - (const char*)faultingModule);
    }

    wchar_t buffer[512] = {};
    if (record && code == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2)
    {
        swprintf_s(buffer,
                   L"CRASH: exception 0x%08lX at %p (%s+0x%llX) %s address %p",
                   code, address, module, offset,
                   record->ExceptionInformation[0] == 1 ? L"writing" : L"reading",
                   (void*)record->ExceptionInformation[1]);
    }
    else
    {
        swprintf_s(buffer, L"CRASH: exception 0x%08lX at %p (%s+0x%llX)",
                   code, address, module, offset);
    }

    LogStartup(buffer);
    return EXCEPTION_EXECUTE_HANDLER;
}

int __stdcall wWinMain(HINSTANCE, HINSTANCE, PWSTR, int)
{
    LogStartup(L"[SurrealUWP] wWinMain entered");
    SetUnhandledExceptionFilter(CrashFilter);

    try
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        LogStartup(L"[SurrealUWP] apartment initialised");

        winrt::Windows::ApplicationModel::Core::CoreApplication::Run(
            winrt::make<SurrealUWP::AppView>());

        LogStartup(L"[SurrealUWP] CoreApplication::Run returned");
    }
    catch (winrt::hresult_error const& e)
    {
        LogStartup(L"[SurrealUWP] wWinMain hresult 0x" + std::to_wstring((uint32_t)e.code()) + L": " + std::wstring(e.message()));
    }
    catch (...)
    {
        LogStartup(L"[SurrealUWP] wWinMain unknown exception");
    }

    return 0;
}
