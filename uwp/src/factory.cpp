#include "App.h"

#include <winrt/Windows.Foundation.h>
#include <winstring.h>
#include <string_view>

// The package manifest says EntryPoint="SurrealUWP.App", so the shell activates
// that class over COM ("COM ActivateExtension" phase). A packaged executable is
// its own WinRT server: the loader looks for DllGetActivationFactory in the exe
// image. Hand-writing it keeps this dependency-free - no /ZW, no IDL, no
// cppwinrt-generated module - and the object it hands back is exactly the view
// provider CoreApplication::Run would take.

namespace
{
    struct AppFactory : winrt::implements<AppFactory, winrt::Windows::Foundation::IActivationFactory>
    {
        winrt::Windows::Foundation::IInspectable ActivateInstance() const
        {
            // AppView implements IFrameworkViewSource and IFrameworkView. The
            // caller QIs for what it needs.
            return winrt::make<SurrealUWP::AppView>();
        }
    };
}

// The build passes /EXPORT through cl, which drops it; exporting from the source
// guarantees the loader can find the packaged app's activation factory.
#pragma comment(linker, "/export:DllGetActivationFactory")
#pragma comment(linker, "/export:DllCanUnloadNow")

extern "C" HRESULT __stdcall DllGetActivationFactory(HSTRING classId, void** factory)
{
    if (factory == nullptr)
        return E_POINTER;

    *factory = nullptr;

    std::wstring_view name{ WindowsGetStringRawBuffer(classId, nullptr) };
    if (name != L"SurrealUWP.App")
        return CLASS_E_CLASSNOTAVAILABLE;

    *factory = winrt::detach_abi(winrt::make<AppFactory>());
    return S_OK;
}

extern "C" HRESULT __stdcall DllCanUnloadNow()
{
    return S_FALSE;
}
