// Console-build replacements for two desktop-only pieces of the engine.
//
// CrashReporter leans on dbghelp and console streams, neither of which exists in
// an AppContainer; the host logs through the package's LocalState instead.
// The widgets resource loader is a plain per-process singleton, and the console
// build fills it from SurrealEngine.pk3 (ResourceLoaderPK3 in WidgetResourceData).
#include "Precomp.h"
#include "Utils/CrashReporter.h"
#include <surrealwidgets/core/resourcedata.h>

void CrashReporter::Init(const std::string&, std::function<void(const std::string&)>)
{
}

CrashDumpInfo CrashReporter::GetCrashDumpInfo(const std::string&)
{
	return {};
}

static std::unique_ptr<ResourceLoader>& ConsoleLoader()
{
	static std::unique_ptr<ResourceLoader> loader;
	return loader;
}

ResourceLoader* ResourceLoader::Get()
{
	return ConsoleLoader().get();
}

void ResourceLoader::Set(std::unique_ptr<ResourceLoader> instance)
{
	ConsoleLoader() = std::move(instance);
}
