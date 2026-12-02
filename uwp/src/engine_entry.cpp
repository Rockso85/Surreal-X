// Entry point the UWP host calls to start Surreal Engine. Kept in its own
// translation unit so the WinRT host code never has to include engine headers
// (Precomp.h drags in the whole engine).
#include "Precomp.h"
#include "GameApp.h"

#include <cstdio>
#include <cwchar>

// Crash forensics: the console has no debugger, so every boot stage is appended
// to a file on the USB stick (E:), which can be read from the PC afterwards.
static wchar_t StageLogPath[MAX_PATH] = {};

// The host knows the package LocalState path; the engine writes markers there as well,
// because E:\ access depends on the file-system privacy toggle.
extern "C" void SurrealSetStageLogPath(const wchar_t* path)
{
	wcscpy_s(StageLogPath, path ? path : L"");
}

extern "C" void SurrealStageLog(const char* msg)
{
	FILE* f = nullptr;

	// The host hands over the package LocalState log, which is always writable and
	// readable over Device Portal. The USB stick is only a fallback, because E:\
	// writes depend on the file-system privacy toggle being granted.
	if (StageLogPath[0] != 0 && _wfopen_s(&f, StageLogPath, L"a") == 0 && f)
	{
		fprintf(f, "%s\n", msg);
		fflush(f);
		fclose(f);
		return;
	}

	if (_wfopen_s(&f, L"E:\\surreal-uwp-stage.log", L"a") == 0 && f)
	{
		fprintf(f, "%s\n", msg);
		fflush(f);
		fclose(f);
	}
}

extern "C" int SurrealConsoleMain()
{
	SurrealStageLog("entry: console main entered");

	// Construction runs the engine's global setup, so it gets its own marker: a
	// fault between here and the next one is not inside GameApp::main at all.
	GameApp app;
	SurrealStageLog("entry: GameApp constructed");

	// The console has no command line. GameApp already defaults the game folder
	// to E:\Unreal (the USB drive) in console builds; these mirror the frontend's
	// arguments so play starts on the map rather than in Unreal's menu.
	Array<std::string> args;
	args.push_back("SurrealEngine");
	args.push_back("--gamedir=E:\\Unreal");
	args.push_back("--url=Unreal.unr");
	args.push_back("--noentrymap");
	SurrealStageLog("entry: calling GameApp::main");

	int result = app.main(args);
	SurrealStageLog("engine_entry: GameApp::main returned");
	return result;
}
