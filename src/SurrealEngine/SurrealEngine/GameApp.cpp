
#include "Precomp.h"
#include "Utils/Exception.h"
#include "Utils/Logger.h"
#include "Utils/CommandLine.h"
#include "GameApp.h"
#if defined(SURREAL_CONSOLE)
extern "C" void SurrealStageLog(const char* msg);
#define STAGE(msg) SurrealStageLog(msg)
#else
#define STAGE(msg)
#endif
#include "GameFolder.h"
#include "Engine.h"
#include "UI/WidgetResourceData.h"
#include "UI/ErrorWindow/ErrorWindow.h"
#include "UI/Launcher/LauncherWindow.h"
#include "Utils/File.h"
#include <stdexcept>
#include <iostream>

int GameApp::main(Array<std::string> args)
{
	STAGE("gameapp: loading widget resources");
	InitWidgetResources("dark");
	STAGE("gameapp: widget resources ready");

	try
	{
		CommandLine cmd(args);
		commandline = &cmd;

		if (ErrorWindow::CheckCrashReporter())
			return 0;

		if (commandline->HasArg("-h", "--help"))
		{
			std::cout << "SurrealEngine [--url=<mapname>] [--engineversion=X] [Path to game folder]\n";
			return 0;
		}

		// Console frontend path: an explicit game folder means the launcher window
		// must never appear. The frontend also passes --url=<map> and
		// --noentrymap so play starts straight in the chosen map, with neither the
		// Surreal launcher nor Unreal's own entry/menu map.
		std::string gameDir = commandline->GetArg("-d", "--gamedir", "");
#if defined(SURREAL_CONSOLE)
		// No command line on the console: Xbox Dev Mode maps the USB drive to E:, and the game
		// data is copied there as E:\Unreal (System/, Maps/, Textures/, *.u ...).
		if (gameDir.empty())
			gameDir = "E:\\Unreal";
#endif
		if (!gameDir.empty())
		{
			STAGE("gameapp: scanning game folder");
			GameLaunchInfo info = GameFolderSelection::GetLaunchInfoForFolder(gameDir);
			STAGE("gameapp: game folder recognised");
			if (info.gameName.empty())
				throw std::runtime_error("Not a recognised Unreal game folder: " + gameDir);

			STAGE("gameapp: constructing engine");
			Engine engine(info);
			engine.Run();

			DeinitWidgetResources();
			return 0;
		}

		int selectedGameIndex = LauncherWindow::ExecModal();
		if (selectedGameIndex >= 0)
		{
			GameLaunchInfo info = GameFolderSelection::GetLaunchInfo(selectedGameIndex);
			Engine engine(info);
			engine.Run();
		}
	}
	catch (const std::exception& e)
	{
		// The console cannot show the dialog, so the reason has to reach the stage log.
		std::string message = std::string("gameapp: exception: ") + e.what();
		STAGE(message.c_str());
		ErrorWindow::ExecModal(e.what(), Logger::Get()->GetLog());
	}

	DeinitWidgetResources();
	return 0;
}
