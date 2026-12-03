
#include "Precomp.h"
#if defined(SURREAL_CONSOLE)
extern "C" void SurrealStageLog(const char* msg);
#define STAGE(msg) SurrealStageLog(msg)
#else
#define STAGE(msg)
#endif
#include "Engine.h"
#include "Utils/File.h"
#include "Utils/StrTools.h"
#include "Utils/SHA1Sum.h"
#include <chrono>
#include "Render/RenderSubsystem.h"
#include "UI/ConsoleOverlay/MenuFont.h"
#include "Package/PackageManager.h"
#include "Package/ObjectStream.h"
#include "Packages/Core/UClass.h"
#include "Packages/Core/UFunction.h"
#include "Packages/Core/USubsystem.h"
#include "Packages/Core/Properties/UObjectProperty.h"
#include "Packages/Core/Properties/UStringProperty.h"
#include "Packages/Core/Properties/UFloatProperty.h"
#include "Packages/Core/Properties/UIntProperty.h"
#include "Packages/Engine/UClient.h"
#include "Packages/Engine/UConsole.h"
#include "Packages/Engine/UViewport.h"
#include "Packages/Engine/UCanvas.h"
#include "Packages/Engine/Actors/UActor.h"
#include "Packages/Engine/Actors/UHUD.h"
#include "Packages/Engine/Actors/Inventory/UWeapon.h"
#include "Packages/Engine/Actors/Pawn/UPlayerPawn.h"
#include "Packages/Engine/Actors/Info/ULevelInfo.h"
#include "Packages/Engine/Actors/Info/UGameInfo.h"
#include "Packages/Engine/Actors/Info/UZoneInfo.h"
#include "Packages/Engine/Actors/Info/UPlayerReplicationInfo.h"
#include "Packages/Engine/Resources/Level/ULevel.h"
#include "Packages/Engine/Resources/Level/UModel.h"
#include "Packages/Engine/Resources/Mesh/USkeletalMesh.h"
#include "Packages/Engine/Resources/Textures/UTexture.h"
#include "Packages/Engine/Resources/UMusic.h"
#include "Packages/Engine/Resources/USound.h"
#include "Packages/Engine/USurrealClient.h"
#include "Packages/Engine/Subsystems/UGameEngine.h"
#include "Packages/Engine/Subsystems/USurrealRenderDevice.h"
#include "Packages/Engine/Subsystems/USurrealAudioDevice.h"
#include "Packages/Engine/Subsystems/USurrealNetworkDevice.h"
#include "Packages/Extension/UPlayerPawnExt.h"
#include "Packages/Extension/Flags/UFlag.h"
#include "Packages/Extension/Flags/UFlagBase.h"
#include "Packages/Extension/Windows/UGC.h"
#include "Packages/Extension/Windows/TabGroup/URootWindow.h"
#include "Utils/CommandLine.h"
#include "UI/ConsoleMenu/ConsoleMenuWindow.h"
#include "UI/ConsoleMenu/ConsoleGamepad.h"
#include "Packages/ConSys/UConItem.h"
#include "Packages/ConSys/UConversation.h"
#include "Packages/ConSys/UConversationList.h"
#include "Packages/ConSys/UConversationMissionList.h"
#include "Packages/ConSys/Events/UConEvent.h"
#include "Packages/ConSys/Events/UConEventTransferObject.h"
#include "Packages/ConSys/Events/UConEventCheckObject.h"
#include "Packages/DeusEx/UDeusExLevelInfo.h"
#include "Packages/DeusEx/UDeusExSaveInfo.h"
#include "ObjectTravelInfo.h"
#include "Math/quaternion.h"
#include "Math/FrustumPlanes.h"
#include "GameWindow.h"
#include "RenderDevice/RenderDevice.h"
#include "VM/Frame.h"
#include "VM/ScriptCall.h"
#include "Video/VideoPlayer.h"
#include "Utils/Convert.h"
#include <chrono>
#include <set>

Engine* engine = nullptr;

Engine::Engine(GameLaunchInfo launchinfo) : LaunchInfo(launchinfo)
{
	engine = this;

	packages = std::make_unique<PackageManager>(LaunchInfo);

	std::srand((unsigned int)std::time(nullptr));

	auto transientpkg = packages->GetTransientPackage();
	auto enginepkg = packages->GetPackage("Engine");
	gameengine = UObject::Cast<UGameEngine>(transientpkg->NewObject("gameengine", enginepkg->GetClass("GameEngine"), ObjectFlags::Transient));
	audiodev = UObject::Cast<USurrealAudioDevice>(transientpkg->NewObject("audiodev", enginepkg->GetClass("SurrealAudioDevice"), ObjectFlags::Transient));
	renderdev = UObject::Cast<USurrealRenderDevice>(transientpkg->NewObject("renderdev", enginepkg->GetClass("SurrealRenderDevice"), ObjectFlags::Transient));
	netdev = UObject::Cast<USurrealNetworkDevice>(transientpkg->NewObject("netdev", enginepkg->GetClass("SurrealNetworkDevice"), ObjectFlags::Transient));
	client = UObject::Cast<USurrealClient>(transientpkg->NewObject("client", enginepkg->GetClass("SurrealClient"), ObjectFlags::Transient));
	viewport = UObject::Cast<UViewport>(transientpkg->NewObject("viewport", enginepkg->GetClass("Viewport"), ObjectFlags::Transient));
	canvas = UObject::Cast<UCanvas>(transientpkg->NewObject("canvas", enginepkg->GetClass("Canvas"), ObjectFlags::Transient));
	DefaultTexture = UObject::Cast<UTexture>(packages->GetPackage("Engine")->GetUObject("Texture", "DefaultTexture"));

	floatprop = GC::Alloc<UFloatProperty>(NameString(), nullptr, ObjectFlags::NoFlags);

	if (LaunchInfo.IsDeusEx())
	{
		auto extpkg = packages->GetPackage("Extension");
		deusExPackage = packages->GetPackage("DeusEx");
		dxgc = UObject::Cast<UGC>(transientpkg->NewObject("gc", extpkg->GetClass("GC"), ObjectFlags::Transient));
		dxgc->Canvas() = canvas;
		dxSaveInfo = UObject::Cast<UDXSaveInfo>(transientpkg->NewObject("DeusExSaveInfo", deusExPackage->GetClass("DeusExSaveInfo"), ObjectFlags::Transient));
		dxConMissionList = UObject::Cast<UConversationMissionList>(packages->GetPackage("DeusExConText")->GetUObject("ConversationMissionList", "ConMissionList"));
	}

	std::string consolestr = packages->GetIniValue("system", "Engine.Engine", "Console");
	std::string consolepkg = consolestr.substr(0, consolestr.find('.'));
	std::string consolecls = consolestr.substr(consolestr.find('.') + 1);
	console = UObject::Cast<UConsole>(transientpkg->NewObject("console", packages->GetPackage(consolepkg)->GetClass(consolecls), ObjectFlags::Transient));

	console->Viewport() = viewport;
	canvas->Viewport() = viewport;
	viewport->Console() = console;
}

Engine::~Engine()
{
	if (audiodev)
		audiodev->ShutdownDevice();

	Logger::Get()->SaveLogAsPlaintext((Directory::localAppData() / "SurrealEngine/SE-Log-LastRun.txt").string());

	engine = nullptr;
}

static std::string MapLabelFromURL(const std::string& url)
{
	std::string label = url;
	size_t query = label.find('?');
	if (query != std::string::npos)
		label = label.substr(0, query);
	size_t slash = label.find_last_of("/\\");
	if (slash != std::string::npos)
		label = label.substr(slash + 1);
	size_t dot = label.find_last_of('.');
	if (dot != std::string::npos)
		label = label.substr(0, dot);
	return label.empty() ? std::string("map") : label;
}

static std::string SaveSlotMapLabel(PackageManager* packageManager, UnrealURL url)
{
	// A save travel string carries only the slot number; the map name the save recorded is
	// what the loading screen should name.
	const std::string slot = url.GetOption("load");
	if (!slot.empty())
	{
		const std::string mapName = packageManager->GetIniValue("user", "SaveGame", "MapName" + slot);
		if (!mapName.empty())
			return MapLabelFromURL(mapName);
	}
	return "saved game";
}

static unsigned long long NowMilliseconds()
{
	using namespace std::chrono;
	return (unsigned long long)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void Engine::Run()
{
	LogMessage("Game: " + LaunchInfo.gameName + " (Version: " + LaunchInfo.gameVersionString + ")");
	// Console menu settings persist in the user ini: music volume is our own key,
	// mouse sensitivity is the game's own setting.
	consoleMenuMusicVolume = atoi(packages->GetIniValue("user", "SurrealConsole", "MusicVolume", "160").c_str());
	if (consoleMenuMusicVolume < 0 || consoleMenuMusicVolume > 255)
		consoleMenuMusicVolume = 160;
	float savedSensitivity = (float)atof(packages->GetIniValue("user", "Engine.PlayerPawn", "MouseSensitivity", "5.0").c_str());
	consoleMenuMouseSensitivity = savedSensitivity > 0.0f ? savedSensitivity : 5.0f;
	consoleMenuSoundVolume = atoi(packages->GetIniValue("user", "SurrealConsole", "SoundVolume", "200").c_str());
	if (consoleMenuSoundVolume < 0 || consoleMenuSoundVolume > 255)
		consoleMenuSoundVolume = 200;
	consoleDifficulty = atoi(packages->GetIniValue("user", "SurrealConsole", "Difficulty", "1").c_str());
	if (consoleDifficulty < 0 || consoleDifficulty > 3)
		consoleDifficulty = 1;
	// Inversion is applied by this engine, not by the game: PlayerPawn.bInvertMouse turned out
	// not to affect the look axis in this install, so it is our own key and defaults to off.
	// Auto aim is the game's own setting, read the way UPlayerPawn::LoadProperties reads it.
	consoleInvertLook = IniBool("SurrealConsole", "InvertLook", false);
	consoleAutoAim = (float)atof(packages->GetIniValue("user", "Engine.PlayerPawn", "MyAutoAim", "1.0").c_str()) > 0.0f;
	// Video and pad settings. Brightness is the game's own video option, so it is read from
	// the same ini key UClient writes; the rest are ours.
	consoleMenuBrightness = (float)atof(packages->GetIniValue("system", "Engine.SurrealClient", "Brightness", "0.5").c_str());
	if (!(consoleMenuBrightness >= 0.0f && consoleMenuBrightness <= 1.0f))
		consoleMenuBrightness = 0.5f;
	consoleMenuHudScale = (float)atof(packages->GetIniValue("user", "SurrealConsole", "HudScale", "1.4").c_str());
	if (!(consoleMenuHudScale >= 1.0f && consoleMenuHudScale <= 2.0f))
		consoleMenuHudScale = 1.4f;
	consoleMenuFov = (float)atof(packages->GetIniValue("user", "SurrealConsole", "Fov", "90").c_str());
	if (!(consoleMenuFov >= 70.0f && consoleMenuFov <= 110.0f))
		consoleMenuFov = 90.0f;
	consoleMenuDeadzone = (float)atof(packages->GetIniValue("user", "SurrealConsole", "Deadzone", "0.22").c_str());
	if (!(consoleMenuDeadzone >= 0.05f && consoleMenuDeadzone <= 0.45f))
		consoleMenuDeadzone = 0.22f;
	consoleGamepad.SetStickDeadzone(consoleMenuDeadzone);
	consoleAutoSwitch = IniBool("SurrealConsole", "AutoSwitch", true);
	consoleCrosshair = IniBool("SurrealConsole", "Crosshair", true);
	// Texture pack maps: our own switch, because the pack is applied by this port and not by
	// the game. On by default so a pack looks as intended out of the box.
	consoleSurfaceDetail = IniBool("SurrealConsole", "DetailMaps", true);
	consolePerPixel = IniBool("SurrealConsole", "PerPixelLighting", true);
	// Live level lighting: off by default until it has been seen next to the baked look.
	// Dynamic level lighting is withdrawn: it never matched the baked look, and every attempt to
	// soften the seam between it and the lightmaps moved the problem rather than fixing it.
	// Lighting is baked, always; any extra lighting has to come from a screen-space pass instead.
	consoleDynamicLighting = false;
	// Shadows are not a setting any more: they stay on, and there is no row to change it.
	consoleShadows = true;
	// The present pass grading, on by default, one switch for all of it.
	consolePostProcess = IniBool("SurrealConsole", "PostProcess", true);
	// Forced off regardless of what an old ini says. See the settings page for the measurement.
	consoleGlobalIllumination = 0;
	consoleRelief = atoi(packages->GetIniValue("user", "SurrealConsole", "ReliefIntensity", "50").c_str()) * 0.01f;
	if (!(consoleRelief >= 0.0f && consoleRelief <= 1.0f))
		consoleRelief = 0.5f;
	consoleCrosshairStyle = atoi(packages->GetIniValue("user", "SurrealConsole", "CrosshairStyle", "0").c_str());
	if (consoleCrosshairStyle < 0 || consoleCrosshairStyle > 5)
		consoleCrosshairStyle = 0;
	consoleVibration = atoi(packages->GetIniValue("user", "SurrealConsole", "Vibration", "10").c_str());
	if (consoleVibration < 0 || consoleVibration > 10)
		consoleVibration = 10;
	if (client)
		client->Brightness = consoleMenuBrightness;
	LoadEngineSettings();
	LogMessage("Loaded Engine settings");
	LoadKeybindings();
	LogMessage("Loaded key bindings");
	LogGamePackageSHA1Sums();

	STAGE("stage: opening window");
	OpenWindow();

	STAGE("stage: audio init");
	audiodev->InitDevice();
	// The audio device only exists after InitDevice, so the console menu's saved volumes can
	// only be applied here. These are the engine's own volume paths: every sound is scaled by
	// SoundVolume and the music stream by MusicVolume.
	audiodev->SetInstantMusicVolume((uint8_t)consoleMenuMusicVolume);
	audiodev->SetInstantSoundVolume((uint8_t)consoleMenuSoundVolume);
	STAGE("stage: render subsystem");
	render = std::make_unique<RenderSubsystem>(window->GetRenderDevice());
	if (RenderDevice* device = window->GetRenderDevice())
	{
		device->PackNormalMaps = consoleSurfaceDetail;
		device->PackHeightMaps = consoleSurfaceDetail;
		device->PackPerPixel = consolePerPixel;
		device->PackDynamicLighting = consoleDynamicLighting;
		device->PackShadows = consoleShadows;
		device->PostProcess = consolePostProcess;
		device->PackGI = consoleGlobalIllumination > 0;
		device->GIStrength = consoleGlobalIllumination == 1 ? 0.25f : 0.5f;
		// Needs a readable depth buffer, which means single sampled scene buffers.
		device->SetGlobalIlluminationEnabled(consoleGlobalIllumination > 0);
	// Turning live lighting on needs the light depth cubes; turning it off leaves them alone so
	// the next switch back is instant.
	ShadowLevel = nullptr;
		device->PackRelief = consoleRelief;
	}

	if (engine->LaunchInfo.ue1Version > 219 && !client->StartupFullscreen)
		viewport->bWindowsMouseAvailable() = true;

	window->LockCursor();

	if (packages->IsKlingonHonorGuard())
	{
		PlayAVI({ "playavi", "INTRO.AVI", "N" });
	}

	if (!LaunchInfo.noEntryMap)
		LoadEntryMap();

	STAGE("stage: loading map");
	if (LaunchInfo.url.empty())
		LoadMap(GetDefaultURL(packages->GetIniValue("system", "URL", "LocalMap")));
	else
		LoadMap(UnrealURL(GetDefaultURL(packages->GetIniValue("system", "URL", "LocalMap")), LaunchInfo.url));

	STAGE("stage: login player");
	LoginPlayer();

	auto objprop = GC::Alloc<UObjectProperty>(NameString(), nullptr, ObjectFlags::NoFlags);
	auto vecprop = GC::Alloc<UStructProperty>(NameString(), nullptr, ObjectFlags::NoFlags);
	auto rotprop = GC::Alloc<UStructProperty>(NameString(), nullptr, ObjectFlags::NoFlags);

	bool firstCall = true;
	int slowFrameLogs = 0;

	float currentZoneTimeDilation = 1.0f; // Unreal 227 allows zones to specify their own time dilations

	STAGE("stage: entering game loop");
	while (!quit)
	{
		// Main game loop should consist of these 4 steps:
		// Tick everything
		// Render the scene
		// Check if there is a request to save the game: save the game if that's the case
		// Check if there is a new map to load (next level, saved game etc.): load it if that's the case

		// Tick everything
		if (LaunchInfo.IsUnreal1_227() && viewport->Actor())
			currentZoneTimeDilation = viewport->Actor()->PlayerReplicationInfo()->PlayerZone()->ZoneTimeDilation();

		float realTimeElapsed = CalcTimeElapsed();
		// A stall is otherwise invisible in the log: name it so a report of "mini freezes" can
		// be matched against the frame that caused it.
		if (realTimeElapsed > 0.1f && slowFrameLogs < 100)
		{
			slowFrameLogs++;
			LogMessage("Slow frame: " + std::to_string((int)(realTimeElapsed * 1000.0f)) + " ms");
		}
		float entryLevelElapsed = EntryLevel ? realTimeElapsed * clamp(EntryLevelInfo->TimeDilation() * currentZoneTimeDilation, 0.0025f, 25.0f) : 0.0f;
		float levelElapsed = realTimeElapsed * clamp(LevelInfo->TimeDilation() * currentZoneTimeDilation, 0.0025f, 25.0f);

		TotalTime += realTimeElapsed;

		if (EntryLevel && EntryLevel != Level)
			EntryLevelInfo->TimeSeconds() += entryLevelElapsed;
		if (Level)
			LevelInfo->TimeSeconds() += levelElapsed;

		Logger::Get()->SetTimeSeconds(LevelInfo->TimeSeconds());

		// Update the time fields
		std::time_t now = std::time(nullptr);
		std::tm* timedesc = std::localtime(&now);

		LevelInfo->Year() = timedesc->tm_year;
		LevelInfo->Month() = timedesc->tm_mon;
		LevelInfo->Day() = timedesc->tm_mday;
		LevelInfo->DayOfWeek() = timedesc->tm_wday;
		LevelInfo->Hour() = timedesc->tm_hour;
		LevelInfo->Minute() = timedesc->tm_min;
		LevelInfo->Second() = timedesc->tm_sec;
		LevelInfo->Millisecond() = 0; // No timedesc equivalent for LevelInfo->Millisecond()

		// To do: set these to true if the frame rate is too low
		if (LaunchInfo.ue1Version >= 436)
		{
			LevelInfo->bDropDetail() = false;
			LevelInfo->bAggressiveLOD() = false;
		}

		UpdateInput(realTimeElapsed);

		SetPause(!LevelInfo->Pauser().empty());

		// Do NOT pause this Tick event otherwise some messages will stay on screen forever.
		CallEvent(console, EventName::Tick, { ExpressionValue::FloatValue(levelElapsed) });

		if (EntryLevel && EntryLevel != Level)
			EntryLevel->Tick(entryLevelElapsed, m_GamePaused);
		Level->Tick(levelElapsed, m_GamePaused);

		// Pawn and HUD settings (auto switch, crosshair, FOV) can only be written once
		// those objects exist, and they are recreated by travel and by save loads.
		ApplyConsoleGameplaySettings();
		UpdateRumble(levelElapsed);


		if (dxRootWindow)
			dxRootWindow->Tick(levelElapsed); // Should this maybe be realTimeElapsed?

		// To do: improve CallEvent so parameter passing isn't this painful
		UFunction* funcPlayerCalcView = viewport->Actor() ? FindEventFunction(viewport->Actor(), "PlayerCalcView") : nullptr;
		if (funcPlayerCalcView)
		{
			vecprop->Struct = UObject::Cast<UStructProperty>(funcPlayerCalcView->Properties[1])->Struct;
			rotprop->Struct = UObject::Cast<UStructProperty>(funcPlayerCalcView->Properties[2])->Struct;
			CameraActor = viewport->Actor();
			CameraLocation = viewport->Actor()->Location();
			CameraRotation = viewport->Actor()->Rotation();
			CameraFovAngle = viewport->Actor()->FovAngle();
			CallEvent(viewport->Actor(), EventName::PlayerCalcView, {
				ExpressionValue::Variable(&CameraActor, objprop),
				ExpressionValue::Variable(&CameraLocation, vecprop),
				ExpressionValue::Variable(&CameraRotation, rotprop)
				});
		}

		UpdateAudio();

		viewport->SetViewportRect(0, 0, engine->window->GetPixelWidth(), engine->window->GetPixelHeight());
		render->DrawGame(levelElapsed);

		// Save the game if there is a request for it
		if (SaveGameInfo.SaveGameSlot != DONT_SAVE_GAME)
		{
			SaveGameToSlot(SaveGameInfo.SaveGameSlot, SaveGameInfo.SaveGameDescription);

			SaveGameInfo.SaveGameSlot = DONT_SAVE_GAME;
			SaveGameInfo.SaveGameDescription.clear();
		}

		// Check if there is a new map to load
		if (!LevelInfo->NextURL().empty())
		{
			LevelInfo->NextSwitchCountdown() -= levelElapsed;
			if (LevelInfo->NextSwitchCountdown() <= 0.0f)
			{
				// LoginPlayer only transfers travel actors when ClientTravelInfo.TravelType is
				// TRAVEL_Relative, and TravelType is otherwise assigned only in ClientTravel. These
				// NextURL routes never go through ClientTravel, so without setting it here they
				// inherit whatever the last ClientTravel left behind (or TRAVEL_Absolute, the
				// default) - which silently discarded the inventory the bNextItems branch exists
				// specifically to carry. State the intent explicitly on each branch instead of
				// depending on leftover state.
				if (UnrealURL(LevelInfo->NextURL()).HasOption("restart"))
				{
					// Passes the level's own TravelInfo back in, so it means to preserve it.
					ClientTravelInfo.TravelType = ETravelType::TRAVEL_Relative;
					pendingInventoryTravel.clear();
					BeginLoadingScreen(MapLabelFromURL(LevelInfo->URL.Map));
					LoadMap(LevelInfo->URL, Level->TravelInfo);
					EndLoadingScreen();
					LoginPlayer();
				}
				else if (LevelInfo->bNextItems())
				{
					ClientTravelInfo.TravelType = ETravelType::TRAVEL_Relative;
					CaptureTravelInventory();
					BeginLoadingScreen(MapLabelFromURL(UnrealURL(LevelInfo->URL, LevelInfo->NextURL()).Map));
					LoadMap(UnrealURL(LevelInfo->URL, LevelInfo->NextURL()), CreateTravelInfo(true));
					EndLoadingScreen();
					LoginPlayer();
				}
				else
				{
					// Deliberately carries nothing - it passes no travel info at all.
					ClientTravelInfo.TravelType = ETravelType::TRAVEL_Absolute;
					pendingInventoryTravel.clear();
					BeginLoadingScreen(MapLabelFromURL(UnrealURL(LevelInfo->URL, LevelInfo->NextURL()).Map));
					LoadMap(UnrealURL(LevelInfo->URL, LevelInfo->NextURL()), {});
					EndLoadingScreen();
					LoginPlayer();
				}
			}
		}

		if (ClientTravelInfo.URL.HasOption("restart"))
		{
			BeginLoadingScreen(MapLabelFromURL(LevelInfo->URL.Map));
			LoadMap(LevelInfo->URL, Level->TravelInfo);
			EndLoadingScreen();
			LoginPlayer();
		}

		if (ClientTravelInfo.URL.HasOption("load"))
		{
			UnrealURL url(ClientTravelInfo.URL);
			BeginLoadingScreen(SaveSlotMapLabel(packages.get(), url));
			LoadFromSaveFile(url);
			EndLoadingScreen();
			PossessSavedPlayer();
		}

		if (!ClientTravelInfo.URL.Map.empty())
		{
			// To do: need to do something about that travel type and transfering of items

			UnrealURL url(ClientTravelInfo.URL);
			LogMessage("Client travel to " + url.ToString());
			LogMessage("Client travel: type " + std::to_string((int)ClientTravelInfo.TravelType) + ", items " + (ClientTravelInfo.TransferItems ? "requested" : "not requested"));
			if (ClientTravelInfo.TravelType == ETravelType::TRAVEL_Relative)
				CaptureTravelInventory();
			else
				pendingInventoryTravel.clear();
			BeginLoadingScreen(MapLabelFromURL(url.Map));
			LoadMap(url, CreateTravelInfo(ClientTravelInfo.TransferItems));
			EndLoadingScreen();
			LoginPlayer();
		}

		if (ClientTravelInfo.TravelToEntryLevel)
		{
			ClientTravelInfo.TravelToEntryLevel = false;
			if (EntryLevel && Level != EntryLevel)
			{
				LogMessage("Client travel to entry");
				audiodev->StopSounds();
				UnloadMap();
				LevelPackage = EntryLevelPackage;
				Level = EntryLevel;
				LevelInfo = EntryLevelInfo;
				GameInfo = EntryGameInfo;
				LoginPlayer();
			}
		}
	}

	// Reached only when the game loop ends on its own, so its absence means the
	// process was killed from outside (the shell, or a fault that bypassed the filter).
	STAGE("stage: game loop exited");

	LogMessage("Shutting down...");
	window->UnlockCursor();

	LogMessage("Saving configurations...");
	if (packages->MissingSESystemIni())
	{
		// Add the missing Subsystem entries
		client->SaveConfig();
		audiodev->SaveConfig();
		renderdev->SaveConfig();
	}
	packages->SetIniValue("System", "Engine.SurrealWindowSystem", "WindowSystem", windowingSystemName);
	packages->SaveAllIniFiles();

	LogMessage("Closing window...");
	CloseWindow();
}

void Engine::PlayAVI(const Array<std::string>& args)
{
	if (args.size() < 3)
		return;

	// What did KHG request?
	std::string buildup, breakdown, video;
	if (args.size() > 4 && args[2] == "C")
	{
		buildup = args[1];
		video = args[3];
		breakdown = "breakdn.avi";
	}
	else if (args.size() > 3 && args[2] == "Y")
	{
		buildup = "buildup.avi";
		video = args[1];
		breakdown = "breakdn.avi";
	}
	else
	{
		video = args[1];
	}

	playingAvi = true;
	skipAvi = false;

	ReleaseAllInput();

	try
	{
		// Load the videos

		std::unique_ptr<VideoPlayer> buildupPlayer, videoPlayer, breakdownPlayer;
		if (!buildup.empty())
			buildupPlayer = VideoPlayer::Create(packages->GetVideoFilename(buildup));
		if (!video.empty())
			videoPlayer = VideoPlayer::Create(packages->GetVideoFilename(video));
		if (!breakdown.empty())
			breakdownPlayer = VideoPlayer::Create(packages->GetVideoFilename(breakdown));

		CalcTimeElapsed(); // Reset so load time doesn't affect playback

		UnrealMipmap* background = nullptr;
		if (buildupPlayer)
		{
			background = PlayVideo(buildupPlayer.get(), nullptr);
			if (!background)
			{
				CalcTimeElapsed();
				return;
			}

			// Cut a hole in the background image
			uint32_t* pixels = (uint32_t*)background->Data.data();
			int w = background->Width;
			int h = background->Height;

			ivec2 v0 = { 232, 125 };
			ivec2 v1 = { 161, 246 };
			ivec2 v2 = { 406, 125 };
			ivec2 v3 = { 475, 246 };
			ivec2 v4 = { 258, 125 };
			ivec2 v5 = { 270, 144 };
			ivec2 v6 = { 380, 125 };
			ivec2 v7 = { 368, 144 };
			ivec2 v8 = { 210, 327 };
			ivec2 v9 = { 427, 327 };

			for (int y = 126; y < 144; y++)
			{
				int x0 = (int)(v0.x + 0.5f + (y - v0.y + 0.5f) * (v1.x - v0.x) / (v1.y - v0.y));
				int x1 = (int)(v4.x + 0.5f + (y - v4.y + 0.5f) * (v5.x - v4.x) / (v5.y - v4.y));
				int x2 = (int)(v6.x + 0.5f + (y - v6.y + 0.5f) * (v7.x - v6.x) / (v7.y - v6.y));
				int x3 = (int)(v2.x + 0.5f + (y - v2.y + 0.5f) * (v3.x - v2.x) / (v3.y - v2.y));

				pixels[x0 + y * w] = 0x80000000;
				pixels[x1 - 1 + y * w] = 0x80000000;
				for (int x = x0 + 1; x < x1 - 1; x++)
					pixels[x + y * w] = 0;

				pixels[x2 + y * w] = 0x80000000;
				pixels[x3 - 1 + y * w] = 0x80000000;
				for (int x = x2 + 1; x < x3 - 1; x++)
					pixels[x + y * w] = 0;
			}

			for (int y = 144; y < 246; y++)
			{
				int x0 = (int)(v0.x + 0.5f + (y - v0.y + 0.5f) * (v1.x - v0.x) / (v1.y - v0.y));
				int x1 = (int)(v2.x + 0.5f + (y - v2.y + 0.5f) * (v3.x - v2.x) / (v3.y - v2.y));
				pixels[x0 + y * w] = 0x80000000;
				pixels[x1 - 1 + y * w] = 0x80000000;
				for (int x = x0 + 1; x < x1 - 1; x++)
					pixels[x + y * w] = 0;
			}

			for (int y = 246; y < 325; y++)
			{
				int x0 = (int)(v1.x + 0.5f + (y - v1.y + 0.5f) * (v8.x - v1.x) / (v8.y - v1.y));
				int x1 = (int)(v3.x + 0.5f + (y - v3.y + 0.5f) * (v9.x - v3.x) / (v9.y - v3.y));
				pixels[x0 + y * w] = 0x80000000;
				pixels[x1 - 1 + y * w] = 0x80000000;
				for (int x = x0 + 1; x < x1 - 1; x++)
					pixels[x + y * w] = 0;
			}
		}

		if (videoPlayer)
		{
			if (!PlayVideo(videoPlayer.get(), background))
			{
				playingAvi = false;
				CalcTimeElapsed();
				return;
			}
		}

		if (breakdownPlayer)
		{
			PlayVideo(breakdownPlayer.get(), nullptr);
		}
	}
	catch (const std::exception& e)
	{
		LogMessage("Error playing " + video + ": " + e.what());
	}

	playingAvi = false;
	CalcTimeElapsed(); // Reset so game isn't affected
}

UnrealMipmap* Engine::PlayVideo(VideoPlayer* video, UnrealMipmap* background)
{
	UnrealMipmap* frame = nullptr;

	TextureInfo texinfo[2];
	texinfo[0].CacheID = 0xffffffff'ffffffffULL;
	texinfo[0].Format = TextureFormat::BGRA8;
	texinfo[0].NumMips = 1;

	if (background)
	{
		texinfo[1].CacheID = 0xffffffff'fffffffeULL;
		texinfo[1].Format = TextureFormat::BGRA8;
		texinfo[1].NumMips = 1;
		texinfo[1].Mips = background;
		texinfo[1].USize = background->Width;
		texinfo[1].VSize = background->Height;
		texinfo[1].bRealtimeChanged = true;
	}

	audiodev->SetViewport(nullptr);
	audiodev->PlayMusic(video->GetAudio());

	float timestamp = 0.0f;
	int curframe = -1;
	while (!quit && !skipAvi)
	{
		timestamp += CalcTimeElapsed();

		bool done = false;
		while (curframe < video->GetFrameIndexForTime(timestamp))
		{
			while (true)
			{
				UnrealMipmap* nextframe = video->NextVideoFrame();
				if (nextframe)
				{
					frame = nextframe;
					curframe++;
					texinfo[0].bRealtimeChanged = true;
					break;
				}
				if (!video->Decode())
				{
					done = true;
					break;
				}
			}
			if (done)
				break;
		}
		if (done)
			break;

		audiodev->Update();
		GameWindow::ProcessEvents();

		if (frame)
		{
			texinfo[0].Mips = frame;
			texinfo[0].USize = frame->Width;
			texinfo[0].VSize = frame->Height;

			viewport->SetViewportRect(0, 0, engine->window->GetPixelWidth(), engine->window->GetPixelHeight());
			render->DrawVideoFrame(&texinfo[0], background ? &texinfo[1] : nullptr);
		}
	}

	audiodev->StopMusic();

	if (quit || skipAvi)
		return nullptr;

	return frame;
}

UConversationList* Engine::GetDeusExMission()
{
	if (!dxConMissionList || !DeusExLevelInfo)
		return nullptr;

	int missionNumber = DeusExLevelInfo->MissionNumber();
	for (UConItem* item = dxConMissionList->missions(); item; item = item->Next())
	{
		auto mission = UObject::Cast<UConversationList>(item->ConObject());
		if (mission->missionNumber() == missionNumber)
		{
			return mission;
		}
	}
	return nullptr;
}

void Engine::UpdateAudio()
{
	audiodev->SetViewport(viewport);
	audiodev->Update();
}

void Engine::BeginLoadingScreen(const std::string& mapLabel)
{
#if defined(SURREAL_CONSOLE)
	// A map load blocks the game loop for about a second and the compositor keeps showing
	// the last presented frame, so the game looks frozen on the frame that triggered the
	// switch. Present one frame with the destination on it before the load starts; the
	// overlay stays up until EndLoadingScreen, once the new map and its player exist.
	if (!render || !window || !Level || !LevelInfo)
		return;
	if (loadingScreenVisible)
		return;
	loadingScreenLabel = mapLabel;
	loadingScreenStartMs = NowMilliseconds();
	loadingScreenVisible = true;
	LogMessage("Loading screen: " + mapLabel);
	render->DrawGame(0.0f);
#else
	(void)mapLabel;
#endif
}

void Engine::EndLoadingScreen()
{
#if defined(SURREAL_CONSOLE)
	if (!loadingScreenVisible)
		return;
	loadingScreenVisible = false;
	LogMessage("Map load took " + std::to_string(NowMilliseconds() - loadingScreenStartMs) + " ms (" + loadingScreenLabel + ")");
#endif
}

void Engine::DrawLoadingOverlay(RenderSubsystem& render)
{
#if defined(SURREAL_CONSOLE)
	if (!loadingScreenVisible)
		return;

	// MedFont is the largest font the canvas carries for HUD-sized text; fall back if an
	// install does not provide it.
	UFont* font = canvas ? (canvas->MedFont() ? canvas->MedFont() : canvas->SmallFont()) : nullptr;
	if (!font)
		return;

	auto text = [&](const std::string& s, const vec4& color, float x, float y)
	{
		float curX = x, curY = y, curXL = 0.0f, curYL = 0.0f;
		render.DrawText(font, color, 0.0f, 0.0f, curX, curY, curXL, curYL, false, s, PF_NoSmooth | PF_Masked, false);
	};

	// Canvas units, so HUD scale moves this with everything else.
	const float spaceX = viewport ? viewport->ViewportWidth() / render.GetUICanvasScale() : 0.0f;
	const float spaceY = viewport ? viewport->ViewportHeight() / render.GetUICanvasScale() : 720.0f;
	if (spaceX <= 0.0f)
		return;

	const std::string line = "Now Loading '" + loadingScreenLabel + "'";
	const vec2 size = render.GetTextSize(font, line);
	const float x = (spaceX - size.x) * 0.5f;
	const float y = (spaceY - size.y) * 0.5f;

	// There is no bold bitmap font, and scaling one up smears it, so the line is drawn
	// twice one canvas unit apart over a shadow.
	const vec4 shadow(0.0f, 0.0f, 0.0f, 1.0f);
	const vec4 color(1.0f, 1.0f, 1.0f, 1.0f);
	text(line, shadow, x + 2.0f, y + 2.0f);
	text(line, color, x, y);
	text(line, color, x + 1.0f, y);
#else
	(void)render;
#endif
}

void Engine::ClientTravel(const std::string& newURL, ETravelType travelType, bool transferItems)
{
	UnrealURL url(newURL);

	if (url.HasOption("entry"))
	{
		// Intro map travels to ?entry when escape is pressed.
		// It wants EntryLevel to be active.
		ClientTravelInfo.TravelToEntryLevel = true;
		return;
	}

	// If the URL doesn't contain the player info, add them here.
	// As they have to persist somehow
	for (std::string optionKey : { "Name", "Class", "team", "skin", "Face", "Voice", "OverrideClass" })
	{
		if (engine->LaunchInfo.ue1Version > 219)
		{
			if (url.HasOption(optionKey))
				engine->packages->SetIniValue("User", "DefaultPlayer", optionKey, url.GetOption(optionKey));
			else
				url.AddOrReplaceOption(optionKey + "=" + packages->GetIniValue("user", "DefaultPlayer", optionKey));
		}
		else
		{
			if (url.HasOption(optionKey))
				engine->packages->SetIniValue("System", "URL", optionKey, url.GetOption(optionKey));
			else
				url.AddOrReplaceOption(optionKey + "=" + packages->GetIniValue("System", "URL", optionKey));
		}
	}

	if (travelType == ETravelType::TRAVEL_Absolute)
		ClientTravelInfo.URL = url;
	else if (travelType == ETravelType::TRAVEL_Partial)
	{
		auto name = ClientTravelInfo.URL.GetOption("name");
		ClientTravelInfo.URL = url;
		ClientTravelInfo.URL.AddOrReplaceOption("name=" + name);
	}
	else if (travelType == ETravelType::TRAVEL_Relative)
	{
		ClientTravelInfo.URL = UnrealURL(ClientTravelInfo.URL, url);
		// Add difficulty if it isn't there
		if (ClientTravelInfo.URL.GetOption("Difficulty").empty())
		{
			ClientTravelInfo.URL.AddOrReplaceOption("Difficulty=" + std::to_string(GameInfo->Difficulty()));
		}
	}

	ClientTravelInfo.TravelType = travelType;
	ClientTravelInfo.TransferItems = transferItems;
}

UnrealURL Engine::GetDefaultURL(const std::string& map)
{
	UnrealURL url;
	std::string teleporterTag = "";
	std::string finalMapName = map;

	size_t tagPos = map.find('#');

	if (tagPos != std::string::npos)
	{
		teleporterTag = map.substr(tagPos + 1);
		finalMapName = map.substr(0, tagPos);
	}
	if (map.find("." + packages->GetMapExtension()) == std::string::npos)
		url.Map = finalMapName + "." + packages->GetMapExtension();
	else
		url.Map = finalMapName;

	if (!teleporterTag.empty())
		url.Portal = teleporterTag;
	for (std::string optionKey : { "Name", "Class", "team", "skin", "Face", "Voice", "OverrideClass" })
	{
		url.Options.push_back(optionKey + "=" + packages->GetIniValue("user", "DefaultPlayer", optionKey));
	}
	return url;
}

void Engine::LoadEntryMap()
{
	// The entry map is the map you see in the game when no other map is playing. For example when disconnected from a server. It is always loaded and running.
	const auto entryMapName = packages->GetIniValue("System", "URL", "EntryMap", "Entry");
	LoadMap(GetDefaultURL(entryMapName));
	EntryLevelPackage = LevelPackage;
	EntryLevel = Level;
	EntryLevelInfo = LevelInfo;
	EntryGameInfo = GameInfo;
	LevelPackage = nullptr;
	Level = nullptr;
	LevelInfo = nullptr;
	GameInfo = nullptr;
	viewport->Actor() = nullptr;
}

void Engine::UnloadMap()
{
	if (LevelPackage && LevelPackage != EntryLevelPackage)
		packages->UnloadPackage(LevelPackage);

	LevelPackage = nullptr;
	Level = nullptr;
	LevelInfo = nullptr;
	GameInfo = nullptr;
	DeusExLevelInfo = nullptr;
	dxRootWindow = nullptr;
	viewport->Actor() = nullptr;

	// GC::Collect();
}

void Engine::LoadMap(const UnrealURL& url, const std::map<std::string, std::string>& travelInfo)
{
	ClientTravelInfo.URL.Clear();

	if (Level)
		CallEvent(console, EventName::NotifyLevelChange);

	audiodev->StopSounds();
	UnloadMap();

	// Load map objects

	LevelPackage = packages->LoadMap(url.Map);

	GetLevelInfoObject();

	LevelInfo->ComputerName() = "MyComputer";
	LevelInfo->HubStackLevel() = 0; // To do: handle level hubs
	LevelInfo->EngineVersion() = LaunchInfo.gameVersionString + " SE";
	if (LaunchInfo.ue1Version > 219)
		LevelInfo->MinNetVersion() = LaunchInfo.gameVersionString + " SE";
	LevelInfo->bHighDetailMode() = true;
	LevelInfo->NetMode() = 0; // NM_StandAlone
	LevelInfo->DefaultTexture() = engine->DefaultTexture;

	LevelInfo->URL = url;

	GetLevelObject();

	Level->TravelInfo = travelInfo; // Initially used travel info for level restart

	// Remove the actors meant for the editor (to do: should we do this at the package manager level?)
	for (UActor*& actor : Level->Actors)
	{
		if (actor && AllFlags(actor->Flags, ObjectFlags::NotForServer))
		{
			actor->bDeleteMe() = true;
			actor = nullptr;
		}
	}

	LinkActorsToLevel();

	// Find the game info class
	UClass* gameInfoClass = packages->FindClass(LevelInfo->URL.GetOption("game"));
	if (!gameInfoClass)
		gameInfoClass = LevelInfo->DefaultGameType();
	if (!gameInfoClass)
		gameInfoClass = packages->FindClass(packages->GetIniValue("system", "Engine.Engine", "DefaultGame"));
	if (!gameInfoClass)
		gameInfoClass = packages->FindClass("Botpack.DeathMatchPlus");
	if (!gameInfoClass)
		Exception::Throw("Could not find any gameinfo class!");

	// Spawn GameInfo actor
	GameInfo = UObject::Cast<UGameInfo>(LevelPackage->NewObject("gameinfo", gameInfoClass, ObjectFlags::NoFlags));
	GameInfo->XLevel() = Level;
	GameInfo->Level() = LevelInfo;
	Level->Collision.AddToCollision(GameInfo);
	GameInfo->Tag() = gameInfoClass->Name;
	GameInfo->bTicked() = false;
	GameInfo->InitActorZone();
	GameInfo->Index = (int)Level->Actors.size();
	Level->Actors.push_back(GameInfo);

	LevelInfo->Game() = GameInfo;

	if (!LevelInfo->bBegunPlay())
	{
		LevelInfo->TimeSeconds() = 0.0f;
		LevelInfo->bBegunPlay() = true;

		std::string options = url.GetOptions();

		auto stringProp = GC::Alloc<UStringProperty>("", nullptr, ObjectFlags::NoFlags);
		std::string error;

		LevelInfo->bStartup() = true;
		CallEvent(GameInfo, EventName::InitGame, { ExpressionValue::StringValue(options), ExpressionValue::Variable(&error, stringProp) });
		if (!error.empty())
			Exception::Throw("InitGame failed: " + error);

		// Note: the events may spawn actors. We can't use iterators here.
		// Spawned objects must be initialized twice.
		// DX breaks if SetInitialState isn't called a second time on the spawned inventory after DeusExCarcass.PostBeginPlay finishes.
		for (size_t i = 0; i < Level->Actors.size(); i++) { if (Level->Actors[i]) CallEvent(Level->Actors[i], EventName::PreBeginPlay); }
		for (size_t i = 0; i < Level->Actors.size(); i++) { if (Level->Actors[i]) CallEvent(Level->Actors[i], EventName::BeginPlay); }
		for (size_t i = 0; i < Level->Actors.size(); i++) { if (Level->Actors[i]) CallEvent(Level->Actors[i], EventName::PostBeginPlay); }
		for (size_t i = 0; i < Level->Actors.size(); i++) { if (Level->Actors[i]) CallEvent(Level->Actors[i], EventName::SetInitialState); }

		if (engine->LaunchInfo.IsDeusEx())
		{
			for (size_t i = 0; i < Level->Actors.size(); i++) { if (Level->Actors[i]) CallEvent(Level->Actors[i], "PostPostBeginPlay"); }
		}

		for (size_t i = 0; i < Level->Actors.size(); i++) { if (Level->Actors[i]) Level->Actors[i]->InitBase(); }
		LevelInfo->bStartup() = false;
	}

	if (LevelInfo->Game())
		CallEvent(LevelInfo->Game(), "DetailChange", {});
}

void Engine::LoadFromSaveFile(const UnrealURL& url)
{
	ClientTravelInfo.URL.Clear();
	pendingInventoryTravel.clear(); // Loading a save is not a map switch - nothing to carry over

	if (Level)
		CallEvent(console, EventName::NotifyLevelChange);

	Package* savefilePackage = nullptr;
	uint32_t slotNum = 0;

	if (url.HasOption("load"))
	{
		slotNum = Convert::to_uint32(url.GetOption("load"));
		savefilePackage = packages->LoadSaveSlot(slotNum);
	}

	if (!savefilePackage)
		return;

	audiodev->StopSounds();
	UnloadMap();

	LevelPackage = savefilePackage;

	GetLevelInfoObject();

	// Same as LoadMap: these are session/engine identity, not save data, and must be
	// re-established on every load regardless of what the package/save file contains.
	LevelInfo->ComputerName() = "MyComputer";
	LevelInfo->HubStackLevel() = 0; // To do: handle level hubs
	LevelInfo->EngineVersion() = LaunchInfo.gameVersionString + " SE";
	if (LaunchInfo.ue1Version > 219)
		LevelInfo->MinNetVersion() = LaunchInfo.gameVersionString + " SE";
	LevelInfo->bHighDetailMode() = true;
	LevelInfo->NetMode() = 0; // NM_StandAlone
	LevelInfo->DefaultTexture() = engine->DefaultTexture;

	// LevelInfo->URL is not serialized, so it is
	// never restored by loading the save package and must be rebuilt
	std::string realMapName = packages->GetIniValue("user", "SaveGame", "MapName" + std::to_string(slotNum));
	if (realMapName.empty())
		realMapName = LevelPackage->GetPackageName().ToString();
	LevelInfo->URL = UnrealURL(realMapName);

	GetLevelObject();

	LinkActorsToLevel();

	// engine->GameInfo is otherwise only assigned in LoadMap, so without this it keeps
	// pointing at the previous, now-unloaded level's GameInfo. LevelInfo->Game() is a normal
	// script property, so it round-trips through the save correctly; just re-point at it.
	GameInfo = UObject::Cast<UGameInfo>(LevelInfo->Game());
	if (!GameInfo)
		Exception::Throw("Save file has no GameInfo actor for " + LevelPackage->GetPackageName().ToString() + "!");
}

void Engine::PossessSavedPlayer()
{
	// Loading a save must not reuse LoginPlayer, because that always calls GameInfo.Login,
	// which always spawns a brand new pawn. The save package already contains the actual saved
	// pawn - deserialized with its real position, health and inventory - sitting in
	// Level->Actors. Find and possess that one directly instead.
	UPlayerPawn* pawn = nullptr;
	for (UActor* actor : Level->Actors)
	{
		UPlayerPawn* p = UObject::TryCast<UPlayerPawn>(actor);
		if (p && p->bIsPlayer())
		{
			pawn = p;
			break;
		}
	}

	if (!pawn)
		Exception::Throw("Save file has no player pawn for " + LevelPackage->GetPackageName().ToString() + "!");

	if (auto pawnExt = UObject::TryCast<UPlayerPawnExt>(pawn))
	{
		// FlagBase is Transient (not saved), so it needs the same reconstruction LoginPlayer
		// does for a fresh spawn.
		if (!pawnExt->FlagBase())
		{
			auto flagBaseCls = packages->FindClass("Extension.FlagBase");
			pawnExt->FlagBase() = UObject::Cast<UFlagBase>(packages->GetTransientPackage()->NewObject("FlagBase", flagBaseCls, ObjectFlags::Transient));
		}
	}

	viewport->Actor() = pawn;
	viewport->Actor()->Player() = viewport;
	CallEvent(viewport->Actor(), EventName::Possess);

	render->OnMapLoaded();
}

void Engine::SaveGameToSlot(int32_t slotNum, const std::string& saveDescription) const
{
	if (slotNum < -1 || (!packages->IsDeusEx() && slotNum < 0))
		Exception::Throw("Invalid save slot: " + std::to_string(slotNum));

	// First and foremost ensure the Save folder exists
	const auto saveFolderPath = packages->GetSaveFolderPath();
	if (!fs::exists(saveFolderPath))
		fs::create_directory(saveFolderPath);

	if (packages->IsDeusEx())
	{
		// Saving a game on Deus Ex does the following:
		// - Create a folder using the slotNum (e.g. 1 -> "Save0001")
		// - Save the level package using the name [MapName].dxs
		// - Save the associated DeusExSaveInfo class as SaveInfo.dxs within that same folder,
		// in which saveDescription parameter will be used in DeusExSaveInfo.Description
		auto slotNumStr = std::to_string(slotNum);
		slotNumStr.insert(0, 4 - slotNumStr.length(), '0'); // Pad it with 0s
		auto saveFolder = "Save" + slotNumStr;

		auto saveSlotFolder = saveFolderPath / saveFolder;
		if (!fs::exists(saveSlotFolder) || !fs::is_directory(saveSlotFolder))
			fs::create_directory(saveSlotFolder);

		auto levelName = Level->package->GetPackageName().ToString() + "." + packages->GetSaveExtension();
		auto saveInfoName = "SaveInfo." + packages->GetSaveExtension();
		auto saveFileFullPath = (saveSlotFolder / levelName).string();
		auto saveInfoFullPath = (saveSlotFolder / saveInfoName).string();
		LevelPackage->Save(Level, saveFileFullPath);

		dxSaveInfo->DirectoryIndex() = slotNum;
		dxSaveInfo->Description() = saveDescription;
		dxSaveInfo->MissionLocation() = DeusExLevelInfo ? DeusExLevelInfo->MissionLocation() : "";
		dxSaveInfo->MapName() = Level->package->GetPackageName().ToString();
		dxSaveInfo->UpdateTimeStamp();
		deusExPackage->Save(dxSaveInfo, saveInfoFullPath);
	}
	else
	{
		const std::string saveFileName = "Save" + std::to_string(slotNum) + "." + packages->GetSaveExtension();
		const std::string saveFileFullPath = (saveFolderPath / saveFileName).string();
		LevelPackage->Save(Level, saveFileFullPath);

		// The save package is later reloaded by its slot filename ("SaveN"), not by the original
		// map name, so record the real map name here for LoadFromSaveFile() to recover.
		packages->SetIniValue("user", "SaveGame", "MapName" + std::to_string(slotNum), Level->package->GetPackageName().ToString());
	}
}

// The travel string puts a '?' after every object, so the count of them is the object count.
static int CountTravelObjects(const std::string& travel)
{
	int count = 0;
	for (char c : travel)
	{
		if (c == '?')
			count++;
	}
	return count;
}

void Engine::CaptureTravelInventory()
{
	pendingInventoryTravel.clear();
	if (!Level)
		return;

	for (UActor* actor : Level->Actors)
	{
		UPlayerPawn* pawn = UObject::TryCast<UPlayerPawn>(actor);
		if (pawn && pawn->Player())
		{
			pendingInventoryTravel = ActorTravelInfo::Create(pawn, true);
			LogMessage("Travel: engine kept " + std::to_string(CountTravelObjects(pendingInventoryTravel) - 1) + " inventory object(s) for the next map");
			break;
		}
	}
}

std::map<std::string, std::string> Engine::CreateTravelInfo(bool transferItems)
{
	auto travelInfo = Level->TravelInfo;
	for (UActor* actor : Level->Actors)
	{
		UPlayerPawn* pawn = UObject::TryCast<UPlayerPawn>(actor);
		if (pawn && pawn->Player())
		{
			std::string playerName = engine->LaunchInfo.ue1Version > 219 ? pawn->PlayerReplicationInfo()->PlayerName() : std::string("Player"); // To do: how to get the travel player name?
			travelInfo[playerName] = ActorTravelInfo::Create(pawn, transferItems);
			LogMessage("Travel: travel string for " + playerName + " carries " + std::to_string(CountTravelObjects(travelInfo[playerName]) - 1) + " inventory object(s)" + (transferItems ? "" : " (items not requested)"));
		}
	}
	return travelInfo;
}

void Engine::LoginPlayer()
{
	UnrealURL url = LevelInfo->URL;
	std::map<std::string, std::string> travelInfo = Level->TravelInfo;

	auto stringProp = GC::Alloc<UStringProperty>("", nullptr, ObjectFlags::NoFlags);
	std::string error, failcode;

	std::string portal = url.GetPortal();
	std::string options = url.GetOptions();

	std::string playerPawnClass = url.GetOption("Class");
	if (playerPawnClass.empty())
		playerPawnClass = packages->GetIniValue("system", "URL", "Class");
	UClass* pawnClass = packages->FindClass(playerPawnClass);

	// Perform PreLogin check (used for early rejection in network games)
	CallEvent(LevelInfo->Game(), EventName::PreLogin, {
		ExpressionValue::StringValue(options),
		ExpressionValue::Variable(&error, stringProp),
		ExpressionValue::Variable(&failcode, stringProp),
		});
	if (!error.empty() || !failcode.empty())
		Exception::Throw("GameInfo prelogin failed: " + error + " (" + failcode + ")");

	// Did the console menu's difficulty survive the travel?
	if (auto info = UObject::TryCast<UGameInfo>(LevelInfo->Game()))
		LogMessage("Level difficulty: " + std::to_string((int)info->Difficulty()) + " (requested " + url.GetOption("difficulty") + ")");

	// Create viewport pawn
	size_t numActors = Level->Actors.size();
	UPlayerPawn* pawn = UObject::Cast<UPlayerPawn>(CallEvent(LevelInfo->Game(), EventName::Login, {
		ExpressionValue::StringValue(portal),
		ExpressionValue::StringValue(options),
		ExpressionValue::Variable(&error, stringProp),
		ExpressionValue::ObjectValue(pawnClass)
		}).ToObject());
	if (!pawn || !error.empty())
		Exception::Throw("GameInfo login failed: " + error);
	bool actorActuallySpawned = Level->Actors.size() != numActors;

	pawn->LoadProperties();

	if (auto pawnExt = UObject::TryCast<UPlayerPawnExt>(pawn))
	{
		// Unclear if this is how DeusEx spawned this object
		if (!pawnExt->FlagBase())
		{
			auto flagBaseCls = packages->FindClass("Extension.FlagBase");
			pawnExt->FlagBase() = UObject::Cast<UFlagBase>(packages->GetTransientPackage()->NewObject("FlagBase", flagBaseCls, ObjectFlags::Transient));
		}
	}

	// Assign the pawn to the viewport
	viewport->Actor() = pawn;
	viewport->Actor()->Player() = viewport;
	CallEvent(viewport->Actor(), EventName::Possess);

	// Transfer travel actors to the new map

	CallEvent(pawn, EventName::TravelPreAccept);

	Array<UObject*> acceptedObjects;
	if (actorActuallySpawned && ClientTravelInfo.TravelType == ETravelType::TRAVEL_Relative)
	{
		std::string playerName = url.GetOption("Name");
		if (playerName.empty())
			playerName = packages->GetIniValue("system", "URL", "Name");

		auto it = travelInfo.find(playerName);
		if (!playerName.empty() && it != travelInfo.end())
		{
			acceptedObjects = ActorTravelInfo::Accept(pawn, it->second);
		}
		else
		{
			if (travelInfo.empty())
				LogMessage("Skipping travel transfer. No travel data");
			else if (playerName.empty())
				LogMessage("Skipping travel transfer. Player name is empty");
			else
				LogMessage("Skipping travel transfer. Player '" + playerName + "' not found in travel info");
		}
	}

	// The switch after loading a save arrives with the player but no items, because the saved
	// pawn's inventory belongs to the save package rather than the map being travelled from.
	// The engine kept its own copy at the switch; give it back here, before AcceptInventory, so
	// the normal TravelPreAccept -> GiveTo -> AddInventory rebuild still runs for every item.
	if (acceptedObjects.size() <= 1 && !pendingInventoryTravel.empty() && !pawn->Inventory() && CountTravelObjects(pendingInventoryTravel) > 1)
	{
		acceptedObjects = ActorTravelInfo::Accept(pawn, pendingInventoryTravel);
		LogMessage("Travel: next map arrived without items - restored " + std::to_string(acceptedObjects.size() - 1) + " inventory object(s)");
	}
	pendingInventoryTravel.clear();

	for (UObject* object : acceptedObjects)
		CallEvent(object, EventName::TravelPreAccept);

	CallEvent(LevelInfo->Game(), EventName::AcceptInventory, { ExpressionValue::ObjectValue(pawn) });

	for (UObject* object : acceptedObjects)
		CallEvent(object, EventName::TravelPostAccept);

	CallEvent(pawn, EventName::TravelPostAccept);
	CallEvent(LevelInfo->Game(), EventName::PostLogin, { ExpressionValue::ObjectValue(pawn) });

	render->OnMapLoaded();
}

UZoneInfo* Engine::GetZoneActor(int zoneIndex)
{
	if (auto zone = UObject::TryCast<UZoneInfo>(Level->Model->Zones[zoneIndex].ZoneActor))
		return zone;
	else
		return LevelInfo;
}

UObject* Engine::FindObject(NameString name, NameString className)
{
	for (auto actor : Level->Actors)
	{
		if (actor && actor->Name == name && UObject::GetUClassFullName(actor) == className)
			return actor;
	}

	return nullptr;
}

float Engine::CalcTimeElapsed()
{
	using namespace std::chrono;

	uint64_t currentTime = duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
	if (lastTime == 0)
		lastTime = currentTime;

	uint64_t deltaTime = currentTime - lastTime;
	lastTime = currentTime;
	return clamp(deltaTime / 1'000'000.0f, 0.0f, 1.0f);
}

std::string Engine::ParseClassName(std::string className)
{
	// Workaround for broken unrealscript code referencing windrv.windowsclient directly
	if (className == "windrv.windowsclient")
	{
		className = "ini:Engine.ViewportManager";
	}

	if (className.size() < 4 || className.substr(0, 4) != "ini:")
		return className;

	size_t pos = className.find_last_of('.');
	if (pos == std::string::npos)
		Exception::Throw("Parse error");

	NameString sectionName = className.substr(4, pos - 4);
	NameString keyName = className.substr(pos + 1);

	// Override the ini file for things that are internal in Surreal Engine
	if (sectionName == "Engine.Engine")
	{
		if (keyName == "GameRenderDevice" || keyName == "WindowedRenderDevice")
		{
			return renderdev->Class;
		}
		else if (keyName == "AudioDevice")
		{
			return audiodev->Class;
		}
		else if (keyName == "NetworkDevice")
		{
			return netdev->Class;
		}
		else if (keyName == "ViewportManager")
		{
			return client->Class;
		}
	}

	return packages->GetIniValue("system", sectionName, keyName);
}

std::string Engine::ConsoleCommand(UObject* context, const std::string& commandline, BitfieldBool& found)
{
	found = false;

	Array<std::string> args = GetArgs(commandline);
	if (args.empty())
	{
		return {};
	}

	std::string command = args[0];
	for (char& c : command) c = std::tolower(c);

	found = true;
	if (command == "exit" || command == "quit")
	{
		quit = true;
	}
	else if (command == "timedemo" && args.size() == 2)
	{
		render->ShowTimedemoStats = args[1] == "1";
	}
	else if (command == "stat" && args.size() == 2)
	{
		render->ShowRenderStats = false;
		render->ShowAudioStats = false;

		if (args[1] == "render")
			render->ShowRenderStats = true;
		else if (args[1] == "audio")
			render->ShowAudioStats = true;
	}
	else if (command == "collisiondebug" && args.size() == 2)
	{
		render->ShowCollisionDebug = args[1] == "1";
	}
	else if (command == "dxwindowdebug" && LaunchInfo.IsDeusEx())
	{
		m_DrawDebugDXWindowHierarchy = !m_DrawDebugDXWindowHierarchy;
	}
	else if (command == "showlog")
	{
		//Frame::ShowDebuggerWindow();
	}
	/*else if (command == "playsong")
	{
		auto music = LevelInfo->Song();
		if (music)
			audio->PlayMusic(AudioSource::CreateMod(music->Data, true, 0, LevelInfo->SongSection()));
	}
	else if (command == "stopsong")
	{
		audio->PlayMusic(nullptr);
	}*/
	else if (command == "getres")
	{
		if (LaunchInfo.IsHarryPotter1()) // FEOptionsPage.IsSupportedResolution is so sad :)
			return "1024x768";
		return window->GetAvailableResolutions();
	}
	else if (command == "getcolordepths")
	{
		return "32 16";
	}
	else if (command == "getcurrentres")
	{
		int width = window->GetPixelWidth();
		int height = window->GetPixelHeight();

		return std::to_string(width) + "x" + std::to_string(height);
	}
	else if (command == "getcurrentcolordepth")
	{
		return "32";
	}
	else if (command == "getping")
	{
		return "0";
	}
	else if (command == "getloss")
	{
		return "0";
	}
	else if (command == "keyname" && args.size() == 2)
	{
		uint8_t index = Convert::to_uint8(args[1]);
		return keynames[index];
	}
	else if (command == "keybinding" && args.size() == 2)
	{
		const std::string& name = args[1];
		return keybindings[name];
	}
	else if ((command == "open" || command == "start") && args.size() == 2)
	{
		const std::string& maparg = args[1];

		UnrealURL url(maparg);

		for (auto& map : packages->GetMaps())
		{
			std::string mapname = fs::path(map).stem().string();

			if (StrTools::equals_ignore_case(mapname, url.Map))
			{
				ClientTravel(url.ToString(), ETravelType::TRAVEL_Absolute, false);
				return {};
			}	
		}

		LogMessage("Couldn't find map " + maparg);
	}
	else if (command == "switchlevel" && args.size() == 2)
	{
		// This works like open/start, but keeps the difficulty level
		// As well as the game type
		const std::string& maparg = args[1];

		UnrealURL url(maparg);

		// First check if the provided URL has a difficulty option
		std::string difficulty = url.GetOption("difficulty");

		// If there isn't, try to get it from the current level's options
		if (difficulty.empty())
			difficulty = LevelInfo->URL.GetOption("difficulty");

		// If there still isn't, refer to GameInfo for difficulty
		if (difficulty.empty())
			difficulty = std::to_string(GameInfo->Difficulty());

		if (!difficulty.empty())
			url.AddOrReplaceOption("difficulty=" + difficulty);

		for (auto& map : packages->GetMaps())
		{
			std::string mapname = fs::path(map).stem().string();

			if (StrTools::equals_ignore_case(mapname, url.Map))
			{
				LevelInfo->NextURL() = url.ToString();
				return {};
			}
		}

		LogMessage("Couldn't find map " + maparg);
	}
	else if (command == "savegame" && (args.size() == 2 || args.size() == 3))
	{

		int32_t slotNum;
		// slotNum not being parsable shouldn't cause a crash
		try
		{
			slotNum = Convert::to_int32(args[1]);
		}
		catch (...)
		{
			return {};
		}

		SaveGameInfo.SaveGameSlot = slotNum;

		if (args.size() == 3)
			SaveGameInfo.SaveGameDescription = args[2];

		// SaveGameToSlot(slotNum, "");

		//LogMessage("SaveGame command not fully implemented yet!");
		return {};
	}
	else if (command == "get" && args.size() == 3)
	{
		NameString className = ParseClassName(args[1]);
		NameString propertyName = args[2];

		UClass* cls = packages->FindClass(className);
		if (!cls)
		{
			LogMessage("Could not find class '" + className.ToString() + "': " + commandline);
			return {};
		}

		if (className == renderdev->Class)
		{
			return renderdev->GetPropertyAsString(propertyName);
		}
		else if (className == audiodev->Class)
		{
			return audiodev->GetPropertyAsString(propertyName);
		}
		else if (className == netdev->Class)
		{
			return netdev->GetPropertyAsString(propertyName);
		}
		else if (className == client->Class)
		{
			return client->GetPropertyAsString(propertyName);
		}
		else
		{
			try
			{
				return cls->GetPropertyAsString(propertyName);
			}
			catch (const std::exception&)
			{
				LogMessage("Could not get property '" + propertyName.ToString() + "': " + commandline);
				return {};
			}
		}
	}
	else if (command == "set" && args.size() == 4)
	{
		NameString className = ParseClassName(args[1]);
		NameString propertyName = args[2];
		std::string value = args[3];

		// Special input setting handling
		if (className == "input")
		{
			keybindings[propertyName.ToString()] = value;
			packages->SetIniValue("user", "Engine.Input", propertyName, value);
			return {};
		}

		if (LaunchInfo.IsDeusEx() && className == "inputext")
		{
			// DeusEx version of input handling. How does this differ from the other one?
			keybindings[propertyName.ToString()] = value;
			packages->SetIniValue("user", "Engine.Input", propertyName, value);
			return {};
		}

		UClass* cls = packages->FindClass(className);
		if (!cls)
		{
			LogMessage("Could not find class '" + className.ToString() + "': " + commandline);
			return {};
		}

		if (className == renderdev->Class)
		{
			renderdev->SetPropertyFromString(propertyName, value);
		}
		else if (className == audiodev->Class)
		{
			audiodev->SetPropertyFromString(propertyName, value);
		}
		else if (className == netdev->Class)
		{
			netdev->SetPropertyFromString(propertyName, value);
		}
		else if (className == client->Class)
		{
			client->SetPropertyFromString(propertyName, value);
		}
		else
		{
			try
			{
				cls->SetPropertyFromString(propertyName, value);
			}
			catch (const std::exception&)
			{
				LogMessage("Could not set property '" + propertyName.ToString() + "': " + commandline);
			}
			return {};
		}
	}
	else if (command == "setres" && args.size() == 2)
	{
		window->SetResolution(args[1]);
	}
	else if (command == "togglefullscreen")
	{
		bool isFullscreen = window->IsFullscreen();

		// Get the resolution to SWITCH TO
		int width = isFullscreen ? client->WindowedViewportX : client->FullscreenViewportX;
		int height = isFullscreen ? client->WindowedViewportY : client->FullscreenViewportY;

		Size resolution;
		resolution.width = width;
		resolution.height = height;

		window->ToggleWindowFullscreen(resolution);
		viewport->SetViewportRect(0, 0, width, height);

		return {};
	}
	else if (command == "prsq")
	{
		// Klingon Honor Guard: CD check
		// "mpgameplay"
		// "mpinstall"
		return "mpgameplay";
	}
	else if (command == "os")
	{
		// 227 Seems to have this command
#ifdef WIN32
		return "Windows";
#elif __APPLE__
		return "macOS";
#else
		return "Linux"; // With apologies to BSD, Haiku and others...
#endif
	}
	else if (command == "getsplash")
	{
		return khgSplashScreen ? "true" : "false";
	}
	else if (command == "setsplash")
	{
		khgSplashScreen = true;
		return {};
	}
	else if (command == "playavi")
	{
		PlayAVI(args);
		return {};
	}
	else if (command == "flush")
	{
		engine->render->Device->Flush(1);
		return {};
	}
	else
	{
		if (!ExecCommand(args))
		{
			LogMessage("Unknown command: " + commandline);
			found = false;
		}
	}
	return {};
}

Array<std::string> Engine::GetArgs(const std::string& commandline)
{
	Array<std::string> args;
	size_t i = 0;
	while (i < commandline.size())
	{
		size_t j = commandline.find_first_not_of(" \t", i);
		if (j == std::string::npos)
			break;
		i = j;
		j = commandline.find_first_of(" \t", i);
		if (j == std::string::npos)
			j = commandline.size();
		if (j > i)
			args.push_back(commandline.substr(i, j - i));
		i = j;
	}
	return args;
}

Array<std::string> Engine::GetSubcommands(const std::string& command)
{
	Array<std::string> subcommands;
	size_t pos = 0;
	while (pos < command.size())
	{
		size_t endpos = command.find('|', pos);
		if (endpos == std::string::npos)
			endpos = command.size();

		std::string subcommand = command.substr(pos, endpos - pos);
		if (!subcommand.empty())
			subcommands.push_back(subcommand);
		pos = endpos + 1;
	}
	return subcommands;
}

void Engine::LoadEngineSettings()
{
	if (packages->MissingSESystemIni())
	{
		client->LoadProperties("WinDrv.WindowsClient");
		audiodev->LoadProperties("Galaxy.GalaxyAudioSubsystem");
		renderdev->LoadProperties("D3DDrv.Direct3DRenderDevice");
	}
	else
	{
		client->LoadProperties();
		audiodev->LoadProperties();
		renderdev->LoadProperties();
	}

#ifdef WIN32
	windowingSystemName = packages->GetIniValue("System", "Engine.SurrealWindowSystem", "WindowSystem", "Win32");
#else
	windowingSystemName = packages->GetIniValue("System", "Engine.SurrealWindowSystem", "WindowSystem", "SDL2");
#endif
}

void Engine::LoadKeybindings()
{
	for (int i = 0; i < 256; i++)
	{
		std::string keyname = keynames[i];
		keybindings[keyname] = packages->GetIniValue("user", "Engine.Input", keyname);
	}

	for (int i = 0; i < 40; i++)
	{
		std::string alias = packages->GetIniValue("user", "Engine.Input", "Aliases[" + std::to_string(i) + "]");

		// Total trash parsing, but it will do for the aliases I have! Feel free to improve it!
		std::string commandStart = "(Command=\"";
		std::string commandSplit = "\",Alias=";
		std::string commandEnd = ")";
		if (alias.size() > commandStart.size() + commandSplit.size() + commandEnd.size())
		{
			size_t pos = alias.find(commandSplit, commandStart.size());
			if (pos != std::string::npos)
			{
				size_t pos2 = alias.find(commandEnd, pos);
				if (pos2 != std::string::npos)
				{
					std::string aliasCommand = alias.substr(commandStart.size(), pos - commandStart.size());
					std::string aliasName = alias.substr(pos + commandSplit.size(), pos2 - pos - commandSplit.size());
					if (!aliasName.empty() && aliasName != "None")
						inputAliases[aliasName] = aliasCommand;
				}
			}
		}
	}
}

void Engine::UpdateInput(float timeElapsed)
{
	if (timeElapsed <= 0.0f)
		return;

	TickWindow();
	if (tickDebugger)
		tickDebugger();

	ConsoleGamepadState pad = consoleGamepad.Poll(timeElapsed);

	if (padInputDelay > 0.0f)
		padInputDelay = std::max(0.0f, padInputDelay - timeElapsed);

	// While the game is paused (or briefly after the menu closes), nothing the pad writes
	// can take effect - and the menu path below returns before ApplyGamepadGameplay, so a
	// button held when it opened would stay pressed. Release everything instead.
	if (m_GamePaused || padInputDelay > 0.0f)
		ReleaseGamepadGameplay();

	if (consoleOverlayVisible)
	{
		// The console overlay owns the pad while it is up; the game is paused behind it.
		UpdateConsoleOverlay(pad);
		return;
	}

	if (consoleMenu)
	{
		// While the menu is up it owns the input; the game is paused behind it.
		UpdateConsoleMenu(pad);
		return;
	}

	if (pad.Start)
	{
		OpenConsoleMenu();
		return;
	}

	if (!viewport->Actor())
		return;

	for (auto& it : activeInputButtons)
		viewport->Actor()->SetBool(it.first, true);
	for (auto& it : activeInputAxes)
	{
		if (it.first == "aMouseX" || it.first == "aMouseY")
		{
			viewport->Actor()->SetFloat(it.first, it.second.Value / (timeElapsed * 150.0f));
		}
		else
		{
			viewport->Actor()->SetFloat(it.first, it.second.Value);
		}
	}

	ApplyGamepadGameplay(pad);

}

void Engine::ReleaseGamepadGameplay()
{
	// Nothing is held while gameplay is released (menu, pause, input delay), so the
	// sustained rumble has to stop with the rest of the pad state.
	SetRumbleSustain(0.0f, 0.0f);

	if (viewport && viewport->Actor())
	{
		if (padWroteMovement)
		{
			viewport->Actor()->SetFloat("aStrafe", 0.0f);
			viewport->Actor()->SetFloat("aForward", 0.0f);
			padWroteMovement = false;
		}
		if (padWroteLook)
		{
			viewport->Actor()->SetFloat("aTurn", 0.0f);
			viewport->Actor()->SetFloat("aLookUp", 0.0f);
			padWroteLook = false;
		}
	}

	auto release = [this](bool& wasDown, EInputKey key)
	{
		if (wasDown)
		{
			wasDown = false;
			InputEvent(key, EInputType::IST_Release, 0);
		}
	};
	release(padJumpDown, IK_Space);
	release(padFireDown, IK_LeftMouse);
	release(padAltFireDown, IK_MiddleMouse);
	release(padPrevWeaponDown, IK_MouseWheelUp);
	release(padNextWeaponDown, IK_MouseWheelDown);
	release(padPrevItemDown, IK_LeftBracket);
	release(padNextItemDown, IK_RightBracket);
	release(padUseItemDown, IK_Enter);
	release(padTranslatorDown, IK_F2);
}

void Engine::ApplyGamepadGameplay(const ConsoleGamepadState& pad)
{
	if (!viewport || !viewport->Actor() || !pad.Connected)
	{
		movementSpeedScale = 1.0f;
		return;
	}

	if (padInputDelay > 0.0f)
		return;


	if (!padLoggedConnected)
	{
		padLoggedConnected = true;
		LogMessage("Console menu: gamepad connected (XInput pad 0)");
	}

	// Movement: the keyboard binds use "Axis aStrafe/aForward Speed=+300", so the
	// same scale makes the stick feel like the keys at full deflection.
	const float movementScale = 6000.0f;   // measured: full tilt ~= GroundSpeed (400 uu/s)

	// UE1 accelerates toward GroundSpeed and only loses speed through friction when
	// Acceleration is zero, so a smaller axis value merely ramps back up to full speed:
	// easing the stick back did nothing until it was centred. Bound the horizontal
	// velocity by tilt instead, so stick position *is* speed, in both directions.
	const float maxSpeed = 450.0f;   // a little above GroundSpeed (400); also raises the physics cap
	movementSpeedScale = maxSpeed / 400.0f;

	if (pad.LeftX != 0.0f || pad.LeftY != 0.0f)
	{
		// Axes stay proportional to the stick: the game normalises Acceleration, so this
		// is what keeps a diagonal push diagonal. Only the speed is clamped below.
		viewport->Actor()->SetFloat("aStrafe", pad.LeftX * movementScale);
		viewport->Actor()->SetFloat("aForward", pad.LeftY * movementScale);
		padWroteMovement = true;

		const float tilt = std::min(1.0f, std::sqrt(pad.LeftX * pad.LeftX + pad.LeftY * pad.LeftY));
		const float wantSpeed = maxSpeed * tilt;
		vec3& velocity = viewport->Actor()->Velocity();
		const float horizontal = std::sqrt(velocity.x * velocity.x + velocity.y * velocity.y);
		if (horizontal > wantSpeed && horizontal > 0.0f)
		{
			const float scale = wantSpeed / horizontal;
			velocity.x *= scale;
			velocity.y *= scale;
		}
	}
	else if (padWroteMovement)
	{
		// Give the axes back when the stick recentres, otherwise the last stick
		// value would leave the player walking on their own.
		viewport->Actor()->SetFloat("aStrafe", 0.0f);
		viewport->Actor()->SetFloat("aForward", 0.0f);
		padWroteMovement = false;
	}

	// Look: aTurn/aLookUp are per-frame rotation deltas; the Look aliases use +/-100.
	// Sensitivity is the game's own PlayerPawn.MouseSensitivity, 5 being the default, so the
	// slider scales the stick exactly as it scales the mouse. Inversion is not applied here:
	// bInvertMouse is the game's setting and its look code flips the axis itself.
	const float lookScale = std::max(0.1f, consoleMenuMouseSensitivity / 5.0f);
	const float invert = consoleInvertLook ? -1.0f : 1.0f;
	if (pad.RightX != 0.0f || pad.RightY != 0.0f)
	{
		viewport->Actor()->SetFloat("aTurn", pad.RightX * 4000.0f * lookScale);    // measured: ~168 deg/s at full tilt
		viewport->Actor()->SetFloat("aLookUp", pad.RightY * 5000.0f * lookScale * invert);  // ~165 deg/s at full tilt
		padWroteLook = true;
	}
	else if (padWroteLook)
	{
		viewport->Actor()->SetFloat("aTurn", 0.0f);
		viewport->Actor()->SetFloat("aLookUp", 0.0f);
		padWroteLook = false;
	}

		// Captured before the button edges are processed, so a trigger press can be told apart
	// from a trigger being held down.
	const bool fireWasDown = padFireDown;
	const bool altFireWasDown = padAltFireDown;

	// Buttons go through the normal keybinding path, so the game's own binds apply.
	// Every edge is logged: a button that acts as two things at once is otherwise
	// indistinguishable from a stray binding elsewhere in the input stack.
	auto button = [this](const char* name, bool down, bool& wasDown, EInputKey key)
	{
		if (down == wasDown)
			return;
		wasDown = down;
		LogMessage(std::string("pad button: ") + name + (down ? " down" : " up"));
		InputEvent(key, down ? EInputType::IST_Press : EInputType::IST_Release, 0);
	};

	button("jump", pad.JumpHeld, padJumpDown, IK_Space);
	// Alt fire sends the MiddleMouse binding (User.ini: MiddleMouse=AltFire). Writing
	// Pawn.bAltFire directly starts nothing - the binding also runs the AltFire exec, which is
	// what actually starts the charge.
	button("alt fire", pad.AltFireHeld, padAltFireDown, IK_MiddleMouse);

	button("fire", pad.FireHeld, padFireDown, IK_LeftMouse);
	// LB/RB -> the wheel keys this install already binds to Prev/NextWeapon.
	button("prev weapon", pad.PrevWeaponHeld, padPrevWeaponDown, IK_MouseWheelUp);
	button("next weapon", pad.NextWeaponHeld, padNextWeaponDown, IK_MouseWheelDown);
	// D-pad left/right cycle inventory (LeftBracket/RightBracket in User.ini), Y uses the item
	// (Enter=InventoryActivate).
	button("prev item", pad.PrevItemHeld, padPrevItemDown, IK_LeftBracket);
	button("next item", pad.NextItemHeld, padNextItemDown, IK_RightBracket);
	button("use item", pad.UseItemHeld, padUseItemDown, IK_Enter);
	// View/Back opens the translator: User.ini has F2=ActivateTranslator.
	button("translator", pad.TranslatorHeld, padTranslatorDown, IK_F2);
	button("duck", pad.DuckHeld, padDuckDown, IK_C);

	// Firing: a short pulse per trigger press, plus a steady level while a trigger is held.
	// The pulse alone meant a held trigger rumbled once (and a charge shot, which fires
	// nothing until release, rumbled not at all). Windows.Gaming.Input exposes only the two
	// grip motors on an Xbox pad, so recoil is not trigger-local.
	if (padFireDown && !fireWasDown)
		TriggerRumble(0.35f, 0.35f, 0.05f);
	if (padAltFireDown && !altFireWasDown)
		TriggerRumble(0.5f, 0.5f, 0.08f);
}

void Engine::OpenWindow()
{
	if (!window)
		window = GameWindow::Create(this);

	int width = client->StartupFullscreen ? client->FullscreenViewportX : client->WindowedViewportX;
	int height = client->StartupFullscreen ? client->FullscreenViewportY : client->WindowedViewportY;
	bool fullscreen = client->StartupFullscreen;

	std::string versionString = !LaunchInfo.gameVersionString.empty() ? " (v" + LaunchInfo.gameVersionString + ")" : "";

	window->SetWindowTitle(LaunchInfo.gameName + versionString + " - Surreal X");
	window->SetFrameGeometry(Rect::xywh(0.0, 0.0, width, height));
	viewport->SetViewportRect(0, 0, width, height);

	if (fullscreen)
		window->ShowFullscreen();
	else
		window->ShowNormal();
}

void Engine::CloseWindow()
{
	window.reset();
}

void Engine::TickWindow()
{
	if (window && engine->LaunchInfo.ue1Version > 219)
	{
		if (viewport->bShowWindowsMouse() && viewport->bWindowsMouseAvailable())
			window->UnlockCursor();
		else
			window->LockCursor();
	}

	InputEvent(IK_MouseX, IST_Axis, 0);
	InputEvent(IK_MouseY, IST_Axis, 0);

	GameWindow::ProcessEvents();

	if (MouseMoveX != 0 || MouseMoveY != 0)
	{
		int dx = MouseMoveX;
		int dy = MouseMoveY;
		MouseMoveX = 0;
		MouseMoveY = 0;

		// Send to input subsystem.
		if (dx)
			InputEvent(IK_MouseX, IST_Axis, dx);
		if (dy)
			InputEvent(IK_MouseY, IST_Axis, -dy);
	}
}

void Engine::OnWindowPaint()
{
}

void Engine::OnWindowMouseMove(const Point& pos)
{
	if (playingAvi)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowMouseMove(pos))
		return;

	if (engine->LaunchInfo.ue1Version > 219)
	{
		viewport->WindowsMouseX() = (float)(pos.x * window->GetDpiScale());
		viewport->WindowsMouseY() = (float)(pos.y * window->GetDpiScale());
	}
}

void Engine::OnWindowMouseDown(const Point& pos, EInputKey key)
{
	if (playingAvi)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowMouseDown(pos, key))
	{
		ReleaseAllInput();
		return;
	}

	InputEvent(key, IST_Press);
}

void Engine::OnWindowMouseDoubleclick(const Point& pos, EInputKey key)
{
	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowMouseDoubleclick(pos, key))
	{
		ReleaseAllInput();
		return;
	}

	// Double click event sequence is: mouse down, up, doubleclick, up
	// Since we don't have double click events in the UE1 event system, the second click
	// should be treated as a normal mouse down event.
	InputEvent(key, IST_Press);
}

void Engine::OnWindowMouseUp(const Point& pos, EInputKey key)
{
	if (playingAvi)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowMouseUp(pos, key))
	{
		ReleaseAllInput();
		return;
	}

	InputEvent(key, IST_Release);
}

void Engine::OnWindowMouseWheel(const Point& pos, EInputKey key)
{
	if (playingAvi)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowMouseWheel(pos, key))
	{
		ReleaseAllInput();
		return;
	}

	InputEvent(key, IST_Press);
	InputEvent(key, IST_Release);
}

void Engine::OnWindowRawMouseMove(int dx, int dy)
{
	if (playingAvi)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowRawMouseMove(dx, dy))
		return;

	MouseMoveX += dx;
	MouseMoveY += dy;
}

void Engine::OnWindowKeyChar(std::string chars)
{
	if (playingAvi)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowKeyChar(chars))
	{
		ReleaseAllInput();
		return;
	}

	Key(chars);
}

void Engine::OnWindowKeyDown(EInputKey key)
{
	if (playingAvi)
	{
		if (key == EInputKey::IK_Escape)
			skipAvi = true;
		return;
	}

	// Console front end: Start/Escape opens our own menu instead of Unreal's
	// UMenu. The key is swallowed so UnrealScript never sets bShowMenu, which is
	// what would create UMenuRootWindow.
	if (key == EInputKey::IK_Escape)
	{
		OpenConsoleMenu();
		return;
	}

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowKeyDown(key))
	{
		ReleaseAllInput();
		return;
	}

	InputEvent(key, IST_Press);
}

void Engine::OnWindowKeyUp(EInputKey key)
{
	if (playingAvi)
		return;

	if (consoleMenuVisible)
		return;

	if (engine->dxRootWindow && engine->dxRootWindow->OnWindowKeyUp(key))
	{
		ReleaseAllInput();
		return;
	}

	InputEvent(key, IST_Release);
}

void Engine::OnWindowGeometryChanged()
{
}

void Engine::OnWindowClose()
{
	quit = true;
}

void Engine::OnWindowActivated()
{
	//SetPause(false);
}

void Engine::OnWindowDeactivated()
{
	ReleaseAllInput();
	//SetPause(true);
}

void Engine::OnWindowDpiScaleChanged()
{
}

void Engine::LockCursor()
{
	if (window)
		window->LockCursor();
}

void Engine::UnlockCursor()
{
	if (window)
		window->UnlockCursor();
}

void Engine::Key(std::string key)
{
	if (Frame::RunState != FrameRunState::Running || playingAvi)
		return;

	if (LaunchInfo.IsDeusEx() && key == "~" && window->GetKeyState(IK_Shift))
	{
		// Did they REALLY hack UE1 to do something as lame as this??
		console->GotoState("Typing", {});
	}

	for (char c : key)
	{
		CallEvent(console, EventName::KeyType, { ExpressionValue::ByteValue(c) });
	}
}

void Engine::ReleaseAllInput()
{
	for (auto it = activeInputButtons.begin(); it != activeInputButtons.end();)
	{
		if (viewport->Actor())
			viewport->Actor()->SetBool(it->first, false);
		it = activeInputButtons.erase(it);
	}

	for (auto it = activeInputAxes.begin(); it != activeInputAxes.end();)
	{
		if (viewport->Actor())
			viewport->Actor()->SetFloat(it->first, 0.0f);
		it = activeInputAxes.erase(it);
	}
}

void Engine::InputEvent(EInputKey key, EInputType type, int delta)
{
	if (Frame::RunState != FrameRunState::Running || playingAvi)
		return;

	bool handled = CallEvent(console, EventName::KeyEvent, { ExpressionValue::ByteValue(key), ExpressionValue::ByteValue(type), ExpressionValue::FloatValue((float)delta) }).ToBool();
	
	if (!handled)
	{
		if ((type == EInputType::IST_Press || type == EInputType::IST_Axis) && key >= 0 && key < 256)
		{
			if (type == EInputType::IST_Press)
				delta = 20;
			else
				delta *= 16;

			for (const std::string& command : GetSubcommands(keybindings[keynames[key]]))
			{
				auto it = inputAliases.find(command);
				if (it != inputAliases.end())
				{
					InputCommand(it->second, key, delta);
				}
				else
				{
					InputCommand(command, key, delta);
				}
			}
		}
		else if (type == EInputType::IST_Release)
		{
			for (auto it = activeInputButtons.begin(); it != activeInputButtons.end();)
			{
				if (it->second == key)
				{
					if (viewport->Actor())
						viewport->Actor()->SetBool(it->first, false);
					it = activeInputButtons.erase(it);
				}
				else
				{
					++it;
				}
			}

			for (auto it = activeInputAxes.begin(); it != activeInputAxes.end();)
			{
				if (it->second.Key == key)
				{
					if (viewport->Actor())
						viewport->Actor()->SetFloat(it->first, 0.0f);
					it = activeInputAxes.erase(it);
				}
				else
				{
					++it;
				}
			}
		}
	}
}

bool Engine::ExecCommand(const Array<std::string>& args)
{
	for (UObject* target : { static_cast<UObject*>(viewport->Actor()), static_cast<UObject*>(console) })
	{
		if (!target)
			continue;

		UFunction* func = FindEventFunction(target, args[0]);
		if (func && AllFlags(func->FuncFlags, FunctionFlags::Exec))
		{
			Array<ExpressionValue> vmArgs;
			int argindex = 0;
			for (UField* field = func->Children; field != nullptr; field = field->Next)
			{
				UProperty* prop = UObject::TryCast<UProperty>(field);
				if (!prop)
					continue;

				if (AllFlags(prop->PropFlags, PropertyFlags::ReturnParm))
					continue;

				if (!AllFlags(prop->PropFlags, PropertyFlags::Parm))
					continue;

				if (argindex + 1 < args.size())
				{
					const std::string& arg = args[1 + argindex];
					switch (prop->ValueType)
					{
					case ExpressionValueType::Nothing: vmArgs.push_back(ExpressionValue::NothingValue()); break;
					case ExpressionValueType::ValueByte: vmArgs.push_back(ExpressionValue::ByteValue(std::atoi(arg.c_str()))); break;
					case ExpressionValueType::ValueInt: vmArgs.push_back(ExpressionValue::IntValue(std::atoi(arg.c_str()))); break;
					case ExpressionValueType::ValueBool: vmArgs.push_back(ExpressionValue::BoolValue(arg == "1" || arg == "true")); break;
					case ExpressionValueType::ValueFloat: vmArgs.push_back(ExpressionValue::FloatValue((float)std::atof(arg.c_str()))); break;
					case ExpressionValueType::ValueString: vmArgs.push_back(ExpressionValue::StringValue(arg)); break;
					case ExpressionValueType::ValueName: vmArgs.push_back(ExpressionValue::NameValue(arg)); break;
					default: LogMessage("Unsupported value type found in Engine.ExecCommand"); return false;
					}
				}
				else if (AllFlags(prop->PropFlags, PropertyFlags::OptionalParm))
				{
					vmArgs.push_back(ExpressionValue::NothingValue());
				}
				else
				{
					switch (prop->ValueType)
					{
					case ExpressionValueType::Nothing: vmArgs.push_back(ExpressionValue::NothingValue()); break;
					case ExpressionValueType::ValueByte: vmArgs.push_back(ExpressionValue::ByteValue(0)); break;
					case ExpressionValueType::ValueInt: vmArgs.push_back(ExpressionValue::IntValue(0)); break;
					case ExpressionValueType::ValueBool: vmArgs.push_back(ExpressionValue::BoolValue(false)); break;
					case ExpressionValueType::ValueFloat: vmArgs.push_back(ExpressionValue::FloatValue(0.0f)); break;
					case ExpressionValueType::ValueString: vmArgs.push_back(ExpressionValue::StringValue({})); break;
					case ExpressionValueType::ValueName: vmArgs.push_back(ExpressionValue::NameValue({})); break;
					default: LogMessage("Unsupported value type found in Engine.ExecCommand"); return false;
					}
				}
				argindex++;
			}

			CallEvent(target, func->Name, vmArgs);
			return true;
		}
	}

	return false;
}

void Engine::InputCommand(const std::string& commands, EInputKey key, int delta)
{
	for (const std::string& commandline : GetSubcommands(commands))
	{
		Array<std::string> args = GetArgs(commandline);
		if (!args.empty())
		{
			std::string command = args[0];
			for (char& c : command) c = std::tolower(c);

			if (command == "button" && args.size() == 2)
			{
				activeInputButtons[args[1]] = key;
			}
			else if (command == "axis" && args.size() == 3)
			{
				float speed = 1.0f;
				if (args[2].size() > 6 && args[2].substr(0, 6) == "Speed=")
					speed = (float)std::atof(args[2].substr(6).c_str());
				activeInputAxes[args[1]] = { speed * delta, key };
			}
			else
			{
				ExecCommand(args);
			}
		}
	}
}

std::vector<Engine::SaveSlot> Engine::CollectSaveSlots()
{
	// List the save slots the engine can actually load: Save<N>.<ext> files in the engine's
	// own save folder, plus the real map name SaveGameToSlot recorded in [user] SaveGame
	// (the slot filename is not the map name).
	std::vector<SaveSlot> saves;
	fs::path saveFolder = packages->GetSaveFolderPath();
	if (fs::exists(saveFolder))
	{
		std::string ext = "." + packages->GetSaveExtension();
		for (char& c : ext) c = (char)std::tolower((unsigned char)c);

		for (const auto& entry : fs::directory_iterator(saveFolder))
		{
			if (!entry.is_regular_file())
				continue;

			std::string name = entry.path().filename().string();
			std::string lower = name;
			for (char& c : lower) c = (char)std::tolower((unsigned char)c);

			if (lower.size() <= 4 + ext.size() || lower.compare(0, 4, "save") != 0)
				continue;
			if (lower.compare(lower.size() - ext.size(), ext.size(), ext) != 0)
				continue;

			std::string digits = lower.substr(4, lower.size() - 4 - ext.size());
			if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos)
				continue;

			int slot = atoi(digits.c_str());
			std::string mapName = packages->GetIniValue("user", "SaveGame", "MapName" + std::to_string(slot));
			if (mapName.empty())
				mapName = name;

			saves.push_back({ slot, mapName });
		}
	}

	std::sort(saves.begin(), saves.end(), [](const SaveSlot& a, const SaveSlot& b)
	{
		return a.Slot < b.Slot;
	});

	return saves;
}

void Engine::OpenConsoleMenu()
{
#if defined(SURREAL_CONSOLE)
	OpenConsoleOverlay();
	return;
#else
	if (consoleMenu || consoleMenuVisible)
		return;
#endif

	consoleMenuVisible = true;
	ReleaseAllInput();

	std::vector<ConsoleMenuWindow::SaveEntry> saves;
	for (const SaveSlot& save : CollectSaveSlots())
		saves.push_back({ save.Slot, save.MapName });

	consoleMenuWasPaused = m_GamePaused;
	// UE1 pauses through Level.Pauser, and the frame loop mirrors that into
	// m_GamePaused every frame. Calling SetPause() alone was undone on the next
	// frame because Pauser stayed empty, so the game never actually stopped.
	consoleMenuPauser = LevelInfo ? LevelInfo->Pauser() : std::string();
	if (LevelInfo && consoleMenuPauser.empty())
		LevelInfo->Pauser() = "Player";
	SetPause(true);

	const bool inGame = Level != nullptr;
	consoleMenu = std::make_unique<ConsoleMenuWindow>(std::move(saves), consoleMenuMusicVolume, consoleMenuMouseSensitivity, inGame, inGame);
	consoleMenu->OnMusicVolumeChanged = [this](int volume) { ApplyMusicVolume(volume); };
	consoleMenu->OnMouseSensitivityChanged = [this](float sensitivity) { ApplyMouseSensitivity(sensitivity); };
	consoleMenu->OnSaveRequested = [this](int slot) { return SaveGameFromMenu(slot); };
	consoleMenu->Show();
	consoleMenu->SetFocus();
}

#if defined(SURREAL_CONSOLE)
namespace
{
	// Settings page rows, in drawing and navigation order.
	enum class ConsoleOverlaySetting
	{
		Brightness = 0,
		HudScale = 1,
					FieldOfView = 2,
			StickDeadzone = 3,
			Vibration = 4,
			InvertLook = 5,
			LookSensitivity = 6,
			AutoAim = 7,
			AutoSwitch = 8,
			Crosshair = 9,
			SurfaceDetail = 10,
			PerPixelLighting = 11,
			ReliefIntensity = 12,
			DynamicLighting = 13,
			Shadows = 14,
			MusicVolume = 15,
			SoundVolume = 16,
			GlobalIllumination = 17,
			Back = 18,
			PostProcessing = 19
	};

	// Fixed number of writable slots; the load page lists only the ones that exist.
	const int MaxSaveSlots = 8;

	std::string GILabel(int level)
	{
		return level <= 0 ? "Off" : (level == 1 ? "Low" : "Full");
	}

	std::string OnOff(bool value)
	{
		return value ? "On" : "Off";
	}

	// The engine stores volumes as 0..255; ten steps is what a stick can pick on a pad.
	std::string VolumeLabel(int volume)
	{
		return std::to_string((int)(volume * 10.0 / 255.0 + 0.5)) + " / 10";
	}

	std::string OneDecimal(float value)
	{
		const int tenths = (int)(value * 10.0f + 0.5f);
		return std::to_string(tenths / 10) + "." + std::to_string(tenths % 10);
	}

	std::string Percent(float value)
	{
		return std::to_string((int)(value * 100.0f + 0.5f)) + "%";
	}

	std::string TwoDecimals(float value)
	{
		const int hundredths = (int)(value * 100.0f + 0.5f);
		return std::to_string(hundredths / 100) + "." + (hundredths % 100 < 10 ? "0" : "") + std::to_string(hundredths % 100);
	}
}

void Engine::BuildConsoleOverlayPage()
{
	consoleOverlayItems.clear();
	consoleOverlayActions.clear();
	consoleOverlayScroll = 0;

	auto addItem = [this](const std::string& label, int action)
	{
		consoleOverlayItems.push_back(label);
		consoleOverlayActions.push_back(action);
	};

	if (consoleOverlayPage == ConsoleOverlayPage::Root)
	{
		addItem("Resume", 0);
		// The flyover the app boots into is a cutscene with no player control, so New game is the
		// only route into a level - and it asks for a difficulty before it starts.
		addItem(Level ? "New game" : "Start game", 1);
		// Save and load next: checking a control change means getting back to the same spot.
		addItem("Save game", 2);
		addItem("Load game", 3);
		addItem("Settings", 4);
		addItem("Quit to dashboard", 5);
	}
	else if (consoleOverlayPage == ConsoleOverlayPage::Difficulty)
	{
		// Unreal Gold's four difficulties; the number is what GameInfo.Difficulty uses.
		addItem("Easy", 0);
		addItem("Medium", 1);
		addItem("Hard", 2);
		addItem("Unreal", 3);
		addItem("Back", -1);
	}
	else if (consoleOverlayPage == ConsoleOverlayPage::Settings)
	{
		// Values are part of the label: the overlay has no column layout to align them to.
		addItem("Brightness: " + Percent(consoleMenuBrightness), 0);
		addItem("HUD scale: " + OneDecimal(consoleMenuHudScale) + "x", 1);
		addItem("Field of view: " + std::to_string((int)(consoleMenuFov + 0.5f)), 2);
		addItem("Stick deadzone: " + TwoDecimals(consoleMenuDeadzone), 3);
		addItem("Vibration: " + (consoleVibration == 0 ? std::string("Off") : std::to_string(consoleVibration) + " / 10"), 4);
		addItem("Look inversion: " + OnOff(consoleInvertLook), 5);
		addItem("Look sensitivity: " + OneDecimal(consoleMenuMouseSensitivity), 6);
		addItem("Auto aim: " + OnOff(consoleAutoAim), 7);
		addItem("Auto weapon switch: " + OnOff(consoleAutoSwitch), 8);
		addItem("Crosshair: " + OnOff(consoleCrosshair), 9);
		// Texture pack maps, as one switch: they only do anything where a pack supplies them.
		addItem("Bump and height maps: " + OnOff(consoleSurfaceDetail), 10);
		addItem("Per-pixel lighting: " + OnOff(consolePerPixel), 11);
		addItem("Relief intensity: " + Percent(consoleRelief), 12);
		// Sharpening, the filmic curve and the vignette in the present pass, as one switch.
		addItem("Post processing: " + OnOff(consolePostProcess), 19);
		// The Lighting and Shadows rows are gone: baked lightmaps and the shadow atlas run as they
		// are, with nothing on this page to switch them off.
		addItem("Music volume: " + VolumeLabel(consoleMenuMusicVolume), 15);
		addItem("Sound volume: " + VolumeLabel(consoleMenuSoundVolume), 16);
		// No global illumination row. The screen space gather was measured on the target console at
		// 0.3 percent of the screen lit: a visible surface's hemisphere points at the camera, so its
		// rays leave through the empty air in front of the viewer and die at the near plane. What did
		// reach the image flickered over the HUD. The pass and its setting are kept in the code but
		// there is nothing to switch on until light exists in world space rather than in the frame.
		addItem("Back", 18);
	}
	else if (consoleOverlayPage == ConsoleOverlayPage::Confirm)
	{
		// Cancel is listed first and selected on arrival, so a pad button still held from the
		// previous page lands on the harmless choice.
		addItem("Cancel", 0);
		addItem(consoleConfirmPrompt, 1);
	}
	else if (consoleOverlayPage == ConsoleOverlayPage::Save)
	{
		// Fixed slots, so a save can overwrite an existing one. The map name comes from the
		// ini entry SaveGameToSlot writes, which is the only place a slot's map is recorded.
		consoleSaveSlots = CollectSaveSlots();
		for (int slot = 0; slot < MaxSaveSlots; slot++)
		{
			std::string map = "empty";
			for (const SaveSlot& save : consoleSaveSlots)
			{
				if (save.Slot == slot)
					map = save.MapName;
			}
			addItem("Slot " + std::to_string(slot + 1) + ": " + map, slot);
		}
		addItem("Back", -1);
	}
	else
	{
		// Only slots that exist can be loaded, so this page is as long as the save folder is.
		consoleSaveSlots = CollectSaveSlots();
		if (consoleSaveSlots.empty())
			addItem("No saves", -2);
		for (const SaveSlot& save : consoleSaveSlots)
			addItem("Slot " + std::to_string(save.Slot + 1) + ": " + save.MapName, save.Slot);
		addItem("Back", -1);
	}
}

void Engine::OpenConsoleOverlay()
{
	if (consoleOverlayVisible)
		return;

	consoleOverlayVisible = true;
	consoleOverlayPage = ConsoleOverlayPage::Root;
	consoleOverlayIndex = 0;
	BuildConsoleOverlayPage();

	// UE1 pauses through Level.Pauser, so setting the pauser and SetPause together is what
	// actually stops the world; either one alone is undone by the next frame.
	consoleMenuWasPaused = m_GamePaused;
	consoleMenuPauser = LevelInfo ? LevelInfo->Pauser() : std::string();
	if (LevelInfo && consoleMenuPauser.empty())
		LevelInfo->Pauser() = "Player";
	SetPause(true);
	ReleaseAllInput();
	// Dim the level behind the menu: the scene is what the text has to read against, and a bright
	// one swallows plain text. Only level geometry is scaled, so the menu keeps full brightness.
	if (window && window->GetRenderDevice())
	{
		window->GetRenderDevice()->WorldDim = 0.45f;
		window->GetRenderDevice()->CanvasDim = 0.45f;
	}
	LogMessage("Console menu: overlay opened");
}

void Engine::UpdateConsoleOverlay(const ConsoleGamepadState& pad)
{
	if (!consoleOverlayVisible)
		return;

	// Start is the universal exit: from any page it closes the menu and resumes the game.
	if (pad.Start)
	{
		CloseConsoleOverlay();
		return;
	}

	if (pad.Back)
	{
		// B walks back one page instead of dropping straight into the game.
		if (consoleOverlayPage == ConsoleOverlayPage::Confirm)
		{
			// Back is the same answer as Cancel: return to the page that asked.
			consoleOverlayPage = consoleConfirmKind == 1 ? ConsoleOverlayPage::Save
				: (consoleConfirmKind == 2 ? ConsoleOverlayPage::Load : ConsoleOverlayPage::Root);
			consoleConfirmKind = 0;
			consoleConfirmSlot = -1;
			consoleConfirmPrompt.clear();
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		else if (consoleOverlayPage == ConsoleOverlayPage::Settings)
		{
			consoleOverlayPage = ConsoleOverlayPage::Root;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		else
		{
			CloseConsoleOverlay();
		}
		return;
	}

	// Wrap around: the pad's up/down repeats, so a list with a dead end is annoying.
	const int count = (int)consoleOverlayItems.size();
	if (count > 0)
	{
		if (pad.Up)
			consoleOverlayIndex = (consoleOverlayIndex + count - 1) % count;
		if (pad.Down)
			consoleOverlayIndex = (consoleOverlayIndex + 1) % count;
	}

	const bool settingsPage = consoleOverlayPage == ConsoleOverlayPage::Settings;

	// Left/right adjust the focused setting; confirm toggles the switches.
	const float step = (pad.Left ? -1.0f : 0.0f) + (pad.Right ? 1.0f : 0.0f);
	if (settingsPage && step != 0.0f)
	{
		const int stepAction = consoleOverlayIndex < (int)consoleOverlayActions.size() ? consoleOverlayActions[consoleOverlayIndex] : -1;
		switch ((ConsoleOverlaySetting)stepAction)
		{
		default:
			break;
		case ConsoleOverlaySetting::Brightness:
			ApplyBrightness(consoleMenuBrightness + step * 0.05f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::HudScale:
			ApplyHudScale(consoleMenuHudScale + step * 0.1f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::FieldOfView:
			ApplyFov(consoleMenuFov + step * 5.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::StickDeadzone:
			ApplyDeadzone(consoleMenuDeadzone + step * 0.02f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::Vibration:
			ApplyVibration(consoleVibration + (int)step);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::InvertLook:
			ApplyLookInversion(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::LookSensitivity:
			ApplyMouseSensitivity(consoleMenuMouseSensitivity + step * 0.5f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::AutoAim:
			ApplyAutoAim(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::AutoSwitch:
			ApplyAutoSwitch(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::Crosshair:
			ApplyCrosshair(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::SurfaceDetail:
			ApplySurfaceDetail(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::PerPixelLighting:
			ApplyPerPixelLighting(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::ReliefIntensity:
			ApplyReliefIntensity(consoleRelief + step * 0.05f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::PostProcessing:
			ApplyPostProcessing(step > 0.0f);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::DynamicLighting:
			break;
		case ConsoleOverlaySetting::GlobalIllumination:
			ApplyGlobalIllumination(consoleGlobalIllumination + (step > 0.0f ? 1 : -1));
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::MusicVolume:
			ApplyMusicVolume(consoleMenuMusicVolume + (int)(step * 26.0f));
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::SoundVolume:
			ApplySoundVolume(consoleMenuSoundVolume + (int)(step * 26.0f));
			BuildConsoleOverlayPage();
			break;
		}
	}

	if (!pad.Confirm)
		return;

	const int action = consoleOverlayIndex < (int)consoleOverlayActions.size() ? consoleOverlayActions[consoleOverlayIndex] : -1;

	if (settingsPage)
	{
		switch ((ConsoleOverlaySetting)action)
		{
		case ConsoleOverlaySetting::InvertLook:
			ApplyLookInversion(!consoleInvertLook);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::AutoAim:
			ApplyAutoAim(!consoleAutoAim);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::AutoSwitch:
			ApplyAutoSwitch(!consoleAutoSwitch);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::Crosshair:
			ApplyCrosshair(!consoleCrosshair);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::SurfaceDetail:
			ApplySurfaceDetail(!consoleSurfaceDetail);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::PerPixelLighting:
			ApplyPerPixelLighting(!consolePerPixel);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::PostProcessing:
			ApplyPostProcessing(!consolePostProcess);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::DynamicLighting:
			break;
		case ConsoleOverlaySetting::GlobalIllumination:
			ApplyGlobalIllumination(consoleGlobalIllumination >= 2 ? 0 : consoleGlobalIllumination + 1);
			BuildConsoleOverlayPage();
			break;
		case ConsoleOverlaySetting::Back:
			consoleOverlayPage = ConsoleOverlayPage::Root;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
			break;
		default:
			break;   // sliders only move with left/right
		}
		return;
	}

	if (consoleOverlayPage == ConsoleOverlayPage::Difficulty)
	{
		if (action == -1)
		{
			consoleOverlayPage = ConsoleOverlayPage::Root;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		else if (action >= 0)
		{
			// Remembered, so the next New game opens on the same difficulty.
			consoleDifficulty = action;
			packages->SetIniValue("user", "SurrealConsole", "Difficulty", std::to_string(action));
			CloseConsoleOverlay();
			StartNewGame();
		}
		return;
	}

	if (consoleOverlayPage == ConsoleOverlayPage::Confirm)
	{
		const int kind = consoleConfirmKind;
		const int slot = consoleConfirmSlot;
		consoleConfirmKind = 0;
		consoleConfirmSlot = -1;
		consoleConfirmPrompt.clear();
		if (action != 1 || kind == 0)
		{
			// Cancel, or a question that lost its subject: back to where it came from.
			consoleOverlayPage = kind == 1 ? ConsoleOverlayPage::Save
				: (kind == 2 ? ConsoleOverlayPage::Load : ConsoleOverlayPage::Root);
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		else if (kind == 1)
		{
			// Stay on the save page so the slot shows the map it just took.
			consoleOverlayPage = ConsoleOverlayPage::Save;
			consoleOverlayIndex = slot < 0 ? 0 : slot;
			SaveGameFromMenu(slot);
			BuildConsoleOverlayPage();
		}
		else if (kind == 2)
		{
			LoadConsoleSaveSlot(slot);
		}
		else
		{
			CloseConsoleOverlay();
			quit = true;
		}
		return;
	}

	if (consoleOverlayPage == ConsoleOverlayPage::Save)
	{
		if (action == -1)
		{
			consoleOverlayPage = ConsoleOverlayPage::Root;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		else if (action >= 0)
		{
			// Writing over a save is worth one question, and the slot may already hold a map.
			std::string map;
			for (const SaveSlot& save : consoleSaveSlots)
			{
				if (save.Slot == action)
					map = save.MapName;
			}
			consoleConfirmKind = 1;
			consoleConfirmSlot = action;
			consoleConfirmPrompt = map.empty()
				? "Save to slot " + std::to_string(action + 1) + "?"
				: "Overwrite slot " + std::to_string(action + 1) + " (" + map + ")?";
			consoleOverlayPage = ConsoleOverlayPage::Confirm;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		return;
	}

	if (consoleOverlayPage == ConsoleOverlayPage::Load)
	{
		if (action == -1)
		{
			consoleOverlayPage = ConsoleOverlayPage::Root;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		else if (action >= 0)
		{
			// Loading throws away whatever is in progress, so it asks first.
			consoleConfirmKind = 2;
			consoleConfirmSlot = action;
			consoleConfirmPrompt = "Load slot " + std::to_string(action + 1) + "? Unsaved progress is lost";
			consoleOverlayPage = ConsoleOverlayPage::Confirm;
			consoleOverlayIndex = 0;
			BuildConsoleOverlayPage();
		}
		return;
	}

	switch (action)
	{
	case 0:
		CloseConsoleOverlay();
		break;
	case 1:
		consoleOverlayPage = ConsoleOverlayPage::Difficulty;
		consoleOverlayIndex = consoleDifficulty;
		BuildConsoleOverlayPage();
		break;
	case 2:
		consoleOverlayPage = ConsoleOverlayPage::Save;
		consoleOverlayIndex = 0;
		BuildConsoleOverlayPage();
		break;
	case 3:
		consoleOverlayPage = ConsoleOverlayPage::Load;
		consoleOverlayIndex = 0;
		BuildConsoleOverlayPage();
		break;
	case 4:
		consoleOverlayPage = ConsoleOverlayPage::Settings;
		consoleOverlayIndex = 0;
		BuildConsoleOverlayPage();
		break;
	case 5:
		consoleConfirmKind = 3;
		consoleConfirmSlot = -1;
		consoleConfirmPrompt = "Quit to the dashboard?";
		consoleOverlayPage = ConsoleOverlayPage::Confirm;
		consoleOverlayIndex = 0;
		BuildConsoleOverlayPage();
		break;
	}
}

void Engine::LoadConsoleSaveSlot(int slot)
{
	// Unpause first, exactly as the desktop menu does before it travels.
	CloseConsoleOverlay();
	LogMessage("Console menu: loading save slot " + std::to_string(slot));
	try
	{
		LoadFromSaveFile(UnrealURL("?load=" + std::to_string(slot)));
		PossessSavedPlayer();
		LogMessage("Console menu: loaded " + (Level && Level->package ? Level->package->GetPackageName().ToString() : std::string("?")));
	}
	catch (const std::exception& e)
	{
		// A damaged or incompatible save must not take the whole game down.
		LogMessage(std::string("Console menu: load failed: ") + e.what());
	}
}

void Engine::CloseConsoleOverlay()
{
	consoleOverlayVisible = false;
	if (window && window->GetRenderDevice())
	{
		window->GetRenderDevice()->WorldDim = 1.0f;
		window->GetRenderDevice()->CanvasDim = 1.0f;
	}
	if (LevelInfo)
		LevelInfo->Pauser() = consoleMenuPauser;
	SetPause(consoleMenuWasPaused);

	// The button that closed the menu is still held down; ignore the pad briefly so the
	// confirming press does not immediately act in game.
	padInputDelay = 0.3f;
	ReleaseAllInput();
	LogMessage("Console menu: overlay closed");
}

void Engine::DrawConsoleMenuOverlay(RenderSubsystem& render)
{
	if (!consoleOverlayVisible)
		return;

	UFont* font = canvas ? canvas->SmallFont() : nullptr;
	if (!font)
		return;

	// Everything else is dimmed while the menu is up; the menu itself is the exception.
	float savedCanvasDim = 1.0f;
	if (render.Device)
	{
		savedCanvasDim = render.Device->CanvasDim;
		render.Device->CanvasDim = 1.0f;
	}

	// The menu has its own typeface; Unreal's small font stays as the fallback so a face that will
	// not load cannot make the menu unreadable.
	const bool truetype = MenuFont::Available();

	auto text = [&](const std::string& s, const vec4& color, float x, float y, float size)
	{
		if (truetype)
		{
			MenuFont::Draw(render, s, x, y, size, color);
			return;
		}
		float curX = x, curY = y, curXL = 0.0f, curYL = 0.0f;
		render.DrawText(font, color, 0.0f, 0.0f, curX, curY, curXL, curYL, false, s, PF_NoSmooth | PF_Masked, false);
	};

	// The header sits a step above the rows, as asked; the hint is the smallest line.
	const float titleSize = 23.0f;
	const float rowSize = 18.0f;
	const float hintSize = 11.0f;

	// There is no widget layer to draw a panel, so every line is shadowed: the scene
	// behind it is bright and plain text would disappear into it.
	// Text is drawn in canvas units, so HUD scale shrinks the space available: the same
	// menu that fits at 1.0x runs off the bottom at 2.0x. Everything below is laid out from
	// that space and the list scrolls instead of leaving the screen.
	const float spaceY = viewport ? viewport->ViewportHeight() / render.GetUICanvasScale() : 0.0f;
	const float rowHeight = 30.0f;
	float y = std::min(200.0f, spaceY * 0.25f);
	std::string title = "SURREAL X";
	if (consoleOverlayPage == ConsoleOverlayPage::Difficulty) title += " - NEW GAME";
	else if (consoleOverlayPage == ConsoleOverlayPage::Settings) title += " - SETTINGS";
	else if (consoleOverlayPage == ConsoleOverlayPage::Save) title += " - SAVE GAME";
	else if (consoleOverlayPage == ConsoleOverlayPage::Load) title += " - LOAD GAME";
	else if (consoleOverlayPage == ConsoleOverlayPage::Confirm) title += " - PLEASE CONFIRM";
	text(title, vec4(0.0f, 0.0f, 0.0f, 1.0f), 82.0f, y + 2.0f, titleSize);
	text(title, vec4(1.0f), 80.0f, y, titleSize);
	y += 44.0f;

	const float hintY = spaceY - 48.0f;
	const int count = (int)consoleOverlayItems.size();
	int visibleRows = (int)((hintY - 8.0f - y) / rowHeight);
	if (visibleRows < 1)
		visibleRows = 1;

	// Follow the selection, so the stick can walk past the last visible row.
	int first = consoleOverlayScroll;
	if (consoleOverlayIndex < first) first = consoleOverlayIndex;
	if (consoleOverlayIndex >= first + visibleRows) first = consoleOverlayIndex - visibleRows + 1;
	if (count <= visibleRows) first = 0;
	first = std::max(0, std::min(first, count - visibleRows));
	consoleOverlayScroll = first;

	const int last = std::min(count, first + visibleRows);
	for (int i = first; i < last; i++)
	{
		const bool selected = i == consoleOverlayIndex;
		const std::string label = (selected ? "> " : "  ") + consoleOverlayItems[i];
		const vec4 color = selected ? vec4(1.0f, 0.85f, 0.2f, 1.0f) : vec4(1.0f);
		text(label, vec4(0.0f, 0.0f, 0.0f, 1.0f), 82.0f, y + 2.0f, rowSize);
		text(label, color, 80.0f, y, rowSize);
		y += rowHeight;
	}

	// The pad has no pointer, so the bindings have to be on screen.
	std::string hint = "A select   B resume   Start resume";
	if (consoleOverlayPage == ConsoleOverlayPage::Difficulty)
		hint = "A start   B back   Start resume";
	else if (consoleOverlayPage == ConsoleOverlayPage::Settings)
		hint = "A toggle   left/right adjust   B back   Start resume";
	else if (consoleOverlayPage == ConsoleOverlayPage::Save || consoleOverlayPage == ConsoleOverlayPage::Load)
		hint = "A select   B back   Start resume";
	else if (consoleOverlayPage == ConsoleOverlayPage::Confirm)
		hint = "A select   B cancel   Start resume";
	// Say that the list continues, so a scrolled view is not mistaken for the whole page.
	if (last - first < count)
		hint += "   " + std::to_string(first + 1) + "-" + std::to_string(last) + " of " + std::to_string(count);
	text(hint, vec4(0.0f, 0.0f, 0.0f, 1.0f), 82.0f, hintY + 2.0f, hintSize);
	text(hint, vec4(0.75f, 0.75f, 0.75f, 1.0f), 80.0f, hintY, hintSize);

	if (render.Device)
		render.Device->CanvasDim = savedCanvasDim;
}
#endif

void Engine::UpdateConsoleMenu(const ConsoleGamepadState& pad)
{
	if (!consoleMenu)
		return;

	// The menu is frame driven, so the gamepad is polled here rather than inside a
	// nested message loop.
	if (pad.Up) consoleMenu->HandleInput(ConsoleMenuInput::Up);
	if (pad.Down) consoleMenu->HandleInput(ConsoleMenuInput::Down);
	if (pad.Left) consoleMenu->HandleInput(ConsoleMenuInput::Left);
	if (pad.Right) consoleMenu->HandleInput(ConsoleMenuInput::Right);
	if (pad.Confirm) consoleMenu->HandleInput(ConsoleMenuInput::Confirm);
	if (pad.Back || pad.Start) consoleMenu->HandleInput(ConsoleMenuInput::Back);

	if (!consoleMenu->IsFinished())
		return;

	ConsoleMenuResult result = consoleMenu->GetResult();
	consoleMenu.reset();
	consoleMenuVisible = false;

	// The menu's confirm/back buttons are the game's jump/crouch, so the press that closed
	// the menu would immediately act in game. Ignore the pad for a moment and start from the
	// buttons' current state, so nothing fires until they are actually pressed again.
	padInputDelay = 0.3f;
	padJumpDown = pad.JumpHeld;
	padFireDown = pad.FireHeld;
	padAltFireDown = pad.AltFireHeld;
	padPrevWeaponDown = pad.PrevWeaponHeld;
	padNextWeaponDown = pad.NextWeaponHeld;
	padPrevItemDown = pad.PrevItemHeld;
	padNextItemDown = pad.NextItemHeld;
	padUseItemDown = pad.UseItemHeld;
	padTranslatorDown = pad.TranslatorHeld;

	// Put back whatever pauser was there before the menu (normally none).
	if (LevelInfo)
		LevelInfo->Pauser() = consoleMenuPauser;
	SetPause(consoleMenuWasPaused);

	// The game window owned the keyboard before the menu and has to get it back.
	if (window)
		window->SetFocus();

	ReleaseAllInput();

	switch (result.Action)
	{
	case ConsoleMenuAction::NewGame:
		StartNewGame();
		break;
	case ConsoleMenuAction::LoadGame:
		LogMessage("Console menu: loading save slot " + std::to_string(result.SaveSlot));
		try
		{
			LoadFromSaveFile(UnrealURL("?load=" + std::to_string(result.SaveSlot)));
			PossessSavedPlayer();
			LogMessage("Console menu: loaded " + (Level && Level->package ? Level->package->GetPackageName().ToString() : std::string("?")));
		}
		catch (const std::exception& e)
		{
			// A damaged or incompatible save must not take the whole game down.
			LogMessage(std::string("Console menu: load failed: ") + e.what());
		}
		break;
	case ConsoleMenuAction::ExitToDashboard:
		quit = true;
		break;
	default:
		break;
	}
}

bool Engine::SaveGameFromMenu(int slot)
{
	if (!Level)
		return false;

	// The menu asks for a slot, so the player can overwrite a save or start a new one.
	// The menu stays open and the game stays paused across the save.
	const std::string description = Level->package->GetPackageName().ToString();
	try
	{
		SaveGameToSlot(slot, description);
		LogMessage("Console menu: saved slot " + std::to_string(slot) + " (" + description + ")");
		return true;
	}
	catch (const std::exception& e)
	{
		LogMessage(std::string("Console menu: save failed: ") + e.what());
		return false;
	}
}

void Engine::StartNewGame()
{
	// Start at the campaign's first map, overridable from the user ini so an
	// install without the default map can be pointed elsewhere.
	std::string startMap = packages->GetIniValue("user", "URL", "StartMap", "Vortex2.unr");

	// GetMaps() entries are paths, so compare bare stems: the ini value may carry
	// the .unr extension ("Dig.unr"), which never matches a stem on its own.
	std::string wanted = fs::path(startMap).stem().string();

	std::string mapName;
	for (auto& map : packages->GetMaps())
	{
		std::string candidate = fs::path(map).stem().string();
		if (StrTools::equals_ignore_case(candidate, wanted))
		{
			mapName = candidate;
			break;
		}
	}

	if (mapName.empty())
	{
		LogMessage("Console menu: New Game could not find map " + startMap);
		return;
	}

	// The difficulty travels as a URL option: GameInfo reads it while the level starts, before
	// the pawn is spawned, which is what makes monster health and ammo match the choice.
	LogMessage("Console menu: New Game -> " + mapName + " (difficulty " + std::to_string(consoleDifficulty) + ")");
	ClientTravel(mapName + ".unr?difficulty=" + std::to_string(consoleDifficulty), ETravelType::TRAVEL_Absolute, false);
}

void Engine::ApplyMusicVolume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 255) volume = 255;

	consoleMenuMusicVolume = volume;
	if (audiodev)
		audiodev->SetInstantMusicVolume((uint8_t)volume);
	packages->SetIniValue("user", "SurrealConsole", "MusicVolume", std::to_string(volume));
}

bool Engine::IniBool(const char* section, const char* key, bool defaultValue)
{
	const std::string value = packages->GetIniValue("user", section, key, defaultValue ? "True" : "False");
	if (value == "True" || value == "true" || value == "1") return true;
	if (value == "False" || value == "false" || value == "0") return false;
	return defaultValue;
}

void Engine::ApplyLookInversion(bool invert)
{
	// Applied where the look axis is written (ApplyGamepadGameplay): PlayerPawn.bInvertMouse is
	// not consumed by this game's look code, so setting it changed nothing.
	consoleInvertLook = invert;
	packages->SetIniValue("user", "SurrealConsole", "InvertLook", invert ? "True" : "False");
}

void Engine::ApplyAutoAim(bool enabled)
{
	consoleAutoAim = enabled;
	if (viewport && viewport->Actor())
	{
		if (auto pawn = UObject::TryCast<UPlayerPawn>(viewport->Actor()))
			pawn->MyAutoAim() = enabled ? 1.0f : 0.0f;
	}
	packages->SetIniValue("user", "Engine.PlayerPawn", "MyAutoAim", enabled ? "1.0" : "0.0");
}

void Engine::ApplySoundVolume(int volume)
{
	if (volume < 0) volume = 0;
	if (volume > 255) volume = 255;

	consoleMenuSoundVolume = volume;
	// The engine's own switch: USurrealAudioDevice scales every sound by SoundVolume / 255.
	if (audiodev)
		audiodev->SetInstantSoundVolume((uint8_t)volume);
	packages->SetIniValue("user", "SurrealConsole", "SoundVolume", std::to_string(volume));
}

void Engine::ApplyMouseSensitivity(float sensitivity)
{
	if (!(sensitivity > 0.0f)) sensitivity = 5.0f;
	if (sensitivity < 0.5f) sensitivity = 0.5f;
	if (sensitivity > 20.0f) sensitivity = 20.0f;

	consoleMenuMouseSensitivity = sensitivity;
	if (viewport && viewport->Actor())
		viewport->Actor()->MouseSensitivity() = sensitivity;
	packages->SetIniValue("user", "Engine.PlayerPawn", "MouseSensitivity", std::to_string(sensitivity));
}

void Engine::ApplyBrightness(float brightness)
{
	if (!(brightness >= 0.0f)) brightness = 0.0f;
	if (brightness > 1.0f) brightness = 1.0f;

	consoleMenuBrightness = brightness;
	// UClient.Brightness is the game's own video option: RenderSubsystem copies it onto the
	// render device every frame and D3D11 turns it into a gamma correction, so writing the
	// member is all it takes. 0.5 is neutral (the shader maps 0..1 to gamma 0.05..2).
	if (client)
		client->Brightness = brightness;
	packages->SetIniValue("system", "Engine.SurrealClient", "Brightness", std::to_string(brightness));
}

void Engine::ApplyHudScale(float scale)
{
	if (!(scale >= 1.0f)) scale = 1.0f;
	if (scale > 2.0f) scale = 2.0f;

	// Read by RenderSubsystem::ResetCanvas for every canvas primitive, so the HUD, the log
	// text and this menu all scale together.
	consoleMenuHudScale = scale;
	packages->SetIniValue("user", "SurrealConsole", "HudScale", std::to_string(scale));
}

void Engine::ApplyFov(float fov)
{
	if (!(fov >= 70.0f)) fov = 70.0f;
	if (fov > 110.0f) fov = 110.0f;

	consoleMenuFov = fov;
	// DefaultFOV is what the game's own zoom (rifle scope, view triggers) works from, so the
	// per-frame camera angle stays script-owned rather than overridden here.
	if (viewport && viewport->Actor())
	{
		if (auto pawn = UObject::TryCast<UPlayerPawn>(viewport->Actor()))
		{
			pawn->DefaultFOV() = fov;
			pawn->DesiredFOV() = fov;
			pawn->FovAngle() = fov;
		}
	}
	packages->SetIniValue("user", "Engine.PlayerPawn", "MainFOV", std::to_string(fov));
}

void Engine::ApplyDeadzone(float deadzone)
{
	if (!(deadzone >= 0.05f)) deadzone = 0.05f;
	if (deadzone > 0.45f) deadzone = 0.45f;

	consoleMenuDeadzone = deadzone;
	consoleGamepad.SetStickDeadzone(deadzone);
	packages->SetIniValue("user", "SurrealConsole", "Deadzone", std::to_string(deadzone));
}

void Engine::ApplyAutoSwitch(bool enabled)
{
	consoleAutoSwitch = enabled;
	if (viewport && viewport->Actor())
	{
		if (auto pawn = UObject::TryCast<UPlayerPawn>(viewport->Actor()))
			pawn->bNeverSwitchOnPickup() = !enabled;
	}
	packages->SetIniValue("user", "SurrealConsole", "AutoSwitch", enabled ? "True" : "False");
}



void Engine::ApplyPerPixelLighting(bool enabled)
{
	consolePerPixel = enabled;
	if (window && window->GetRenderDevice())
		window->GetRenderDevice()->PackPerPixel = enabled;
	packages->SetIniValue("user", "SurrealConsole", "PerPixelLighting", enabled ? "True" : "False");
	LogMessage(std::string("Console menu: per-pixel lighting ") + (enabled ? "on" : "off"));
}

void Engine::ApplyReliefIntensity(float value)
{
	if (value < 0.0f) value = 0.0f;
	if (value > 1.0f) value = 1.0f;
	consoleRelief = value;
	if (window && window->GetRenderDevice())
		window->GetRenderDevice()->PackRelief = value;
	// Whole percent in the ini: std::to_string on a float follows the C locale.
	packages->SetIniValue("user", "SurrealConsole", "ReliefIntensity", std::to_string((int)(value * 100.0f + 0.5f)));
	LogMessage("Console menu: relief intensity " + std::to_string((int)(value * 100.0f + 0.5f)) + "%");
}

void Engine::UpdateLevelShadows()
{
	RenderDevice* device = window ? window->GetRenderDevice() : nullptr;
	if (!device || !device->PackDynamicLighting || !Level || !Level->Model)
		return;

	if (ShadowLevel != Level)
	{
		BakeLevelShadows(device);
		return;
	}

	// A light that moved still has the cube it was baked with. Re-bake at most one light per
	// frame, so a mover cannot stall the frame it appears in.
	for (int i = 0; i < ShadowBakedLightCount; i++)
	{
		UActor* actor = ShadowLightActors[i];
		if (!actor)
			continue;

		vec3 location = actor->Location();
		vec3 offset = location - ShadowLightLocations[i];
		if (dot(offset, offset) < 64.0f)
			continue;

		float radius = actor->WorldLightRadius();
		ShadowLightLocations[i] = location;
		if (device->BeginShadowLight(location, radius, i) < 0)
			continue;
		CollectShadowCasters(device, location, radius);
		device->EndShadowLight();
		break;
	}
}

void Engine::BakeLevelShadows(RenderDevice* device)
{
	device->ClearShadowLights();
	ShadowLevel = Level;
	ShadowBakedLightCount = 0;

	// Strongest lights first: the renderer keeps a fixed number of cubes, and the ones that
	// matter are the lamps that actually light a room.
	int totalCasters = 0;
	std::vector<std::pair<float, UActor*>> candidates;
	candidates.reserve(Level->Actors.size());
	for (UActor* actor : Level->Actors)
	{
		if (!actor || actor->LightType() == LT_None || actor->LightBrightness() == 0 || actor->LightRadius() == 0)
			continue;
		float radius = actor->WorldLightRadius();
		candidates.push_back(std::make_pair((float)actor->LightBrightness() * radius * radius, actor));
	}
	std::sort(candidates.begin(), candidates.end(), [](const std::pair<float, UActor*>& a, const std::pair<float, UActor*>& b)
	{
		return a.first > b.first;
	});

	for (size_t i = 0; i < candidates.size() && ShadowBakedLightCount < 32; i++)
	{
		UActor* actor = candidates[i].second;
		vec3 location = actor->Location();
		float radius = actor->WorldLightRadius();
		if (device->BeginShadowLight(location, radius) < 0)
			break;
		CollectShadowCasters(device, location, radius);
		device->EndShadowLight();

		totalCasters += ShadowCasterCount;
		ShadowLightActors[ShadowBakedLightCount] = actor;
		ShadowLightLocations[ShadowBakedLightCount] = location;
		ShadowBakedLightCount++;
	}

	LogMessage("Shadows: baked depth cubes for " + std::to_string(ShadowBakedLightCount) + " of " + std::to_string(candidates.size()) + " lights, " + std::to_string(totalCasters) + " polygons");
}

void Engine::CollectShadowCasters(RenderDevice* device, const vec3& location, float radius)
{
	// Every BSP node whose bounding box is within reach of the light contributes its polygon.
	// Static geometry only: movers are left out, so something that moves leaves its shadow behind
	// rather than dragging a stale cube around.
	UModel* model = Level->Model;
	float radiusSqr = radius * radius;
	ShadowCasterCount = 0;
	for (BspNode& node : model->Nodes)
	{
		if (node.RenderBound < 0 || node.VertPool < 0 || node.NumVertices < 3)
			continue;

		const BBox& bounds = model->Bounds[node.RenderBound];
		vec3 closest(
			location.x < bounds.min.x ? bounds.min.x : (location.x > bounds.max.x ? bounds.max.x : location.x),
			location.y < bounds.min.y ? bounds.min.y : (location.y > bounds.max.y ? bounds.max.y : location.y),
			location.z < bounds.min.z ? bounds.min.z : (location.z > bounds.max.z ? bounds.max.z : location.z));
		vec3 offset = closest - location;
		if (dot(offset, offset) > radiusSqr)
			continue;

		int numverts = node.NumVertices;
		if (numverts > 64)
			continue;

		vec3 points[64];
		const BspVert* verts = &model->Vertices[node.VertPool];
		for (int j = 0; j < numverts; j++)
			points[j] = model->Points[verts[j].Vertex];
		device->AddShadowCaster(points, numverts);
		ShadowCasterCount++;
	}
}

void Engine::ApplyShadows(bool enabled)
{
	// Only the shadow lookup; the lighting itself is untouched. Useful on its own terms, and the
	// fastest way to tell a shadow artefact from a lighting one.
	consoleShadows = enabled;
	if (window && window->GetRenderDevice())
		window->GetRenderDevice()->PackShadows = enabled;
	packages->SetIniValue("user", "SurrealConsole", "Shadows", enabled ? "True" : "False");
	LogMessage(std::string("Console menu: shadows ") + (enabled ? "on" : "off"));
}

void Engine::ApplyGlobalIllumination(int level)
{
	// A screen-space ray march, not ray tracing: it bounces the colours already on screen along
	// the depth buffer, which lights what the baked lightmaps cannot know about - a barrel in a
	// doorway, the corner under a staircase. Two strengths because it multiplies the scene.
	level = std::clamp(level, 0, 2);
	consoleGlobalIllumination = level;
	if (window && window->GetRenderDevice())
	{
		window->GetRenderDevice()->PackGI = level > 0;
		window->GetRenderDevice()->GIStrength = level == 1 ? 0.25f : 0.5f;
		// The depth buffer is only readable single sampled, so the two switch together.
		window->GetRenderDevice()->SetGlobalIlluminationEnabled(level > 0);
	}
	packages->SetIniValue("user", "SurrealConsole", "GlobalIllumination", std::to_string(level));
	LogMessage("Console menu: global illumination " + GILabel(level));
}

void Engine::ApplyDynamicLighting(bool enabled)
{
	// Live lighting costs a light query per level surface every frame and a per-pixel loop, so
	// it is its own switch and says which mode it is in when it changes.
	consoleDynamicLighting = enabled;
	if (window && window->GetRenderDevice())
		window->GetRenderDevice()->PackDynamicLighting = enabled;
	packages->SetIniValue("user", "SurrealConsole", "DynamicLighting", enabled ? "True" : "False");
	LogMessage(std::string("Console menu: level lighting ") + (enabled ? "dynamic" : "baked"));
}

void Engine::ApplySurfaceDetail(bool enabled)
{
	// One switch for both maps. They are split only inside the renderer, where the normal map and
	// the parallax offset are separate pieces of shader work.
	consoleSurfaceDetail = enabled;
	if (window && window->GetRenderDevice())
	{
		window->GetRenderDevice()->PackNormalMaps = enabled;
		window->GetRenderDevice()->PackHeightMaps = enabled;
	}
	packages->SetIniValue("user", "SurrealConsole", "DetailMaps", enabled ? "True" : "False");
	LogMessage(std::string("Console menu: bump and height maps ") + (enabled ? "on" : "off"));
}

void Engine::ApplyCrosshair(bool enabled)
{
	consoleCrosshair = enabled;
	packages->SetIniValue("user", "SurrealConsole", "Crosshair", enabled ? "True" : "False");
	ApplyConsoleGameplaySettings();
}

void Engine::ApplyConsoleGameplaySettings()
{
	if (!viewport || !viewport->Actor())
		return;

	UPlayerPawn* pawn = UObject::TryCast<UPlayerPawn>(viewport->Actor());
	if (!pawn)
		return;

	// Unreal 226's Pawn.bNeverSwitchOnPickup is a travel flag, so the weapon pickup code
	// keeps honouring it across level changes.
	pawn->bNeverSwitchOnPickup() = !consoleAutoSwitch;

	// Charging: the Dispersion Pistol's alt fire sits in state AltFiring and fires nothing
	// until it is released, so its hum follows that state rather than the trigger being held.
	// Every other weapon's alt fire is a normal shot, which its fire sound already rumbles.
	UWeapon* heldWeapon = pawn->Weapon();
	const bool charging = !m_GamePaused && heldWeapon && heldWeapon->GetStateName().ToString() == "AltFiring";

	// Landing: nothing in Unreal Gold's script ever sets Pawn.bJustLanded, so it is read from the
	// physics change instead - falling, then back on the ground - and scaled by the speed the fall
	// reached, so a step down is nothing and a long drop is a jolt.
	const uint8_t physics = pawn->Physics();
	if (physics == PHYS_Falling)
	{
		rumbleFallSpeed = std::max(rumbleFallSpeed, -pawn->Velocity().z);
	}
	else if (rumbleLastPhysics == PHYS_Falling)
	{
		if (rumbleFallSpeed > 250.0f)
		{
			const float jolt = std::min(0.9f, rumbleFallSpeed / 900.0f);
			TriggerRumble(jolt, jolt, 0.1f);
		}
		rumbleFallSpeed = 0.0f;
	}
	rumbleLastPhysics = physics;

	// Everything else that shakes the view arrives as a view shake: PlayerPawn.ShakeView sets
	// shakemag and shaketimer, and the ship in the intro, nearby explosions, weapon recoil and the
	// landing itself all go through it. The timer is tracked here as well as in the game's own
	// ViewShake, so the pad cannot be left humming if that decay ever stops.
	const float shakeTimer = pawn->shaketimer();
	if (shakeTimer > rumbleShakeLeft && shakeTimer < 10.0f)
	{
		rumbleShakeLeft = shakeTimer;
		rumbleShakeMag = (float)pawn->shakemag();
	}
	float shakeSustain = 0.0f;
	if (!m_GamePaused && rumbleShakeLeft > 0.0f && rumbleShakeMag > 0.0f)
		shakeSustain = std::min(1.0f, rumbleShakeMag / 500.0f);

	const float sustain = std::max(charging ? 0.3f : 0.0f, shakeSustain);
	SetRumbleSustain(sustain, sustain);

	// Taking damage: there is no damage event to hook, but the health drop per frame is the
	// same information and needs no engine changes.
	if (rumblePawn != pawn)
	{
		// A new pawn after travel, a save load or a respawn starts from its own health, height
		// and shake state.
		rumblePawn = pawn;
		rumbleLastHealth = pawn->Health();
		rumbleLastPhysics = pawn->Physics();
		rumbleFallSpeed = 0.0f;
		rumbleShakeLeft = 0.0f;
		rumbleShakeMag = 0.0f;
	}
	else
	{
		const int health = pawn->Health();
		if (health < rumbleLastHealth)
		{
			const float damage = (float)(rumbleLastHealth - health);
			const float intensity = std::min(1.0f, 0.3f + damage / 40.0f);
			TriggerRumble(intensity, intensity, 0.12f);
		}
		rumbleLastHealth = health;
	}

	UHUD* hud = pawn->myHUD();
	if (!hud)
		return;

	if (consoleCrosshair)
	{
		// UnrealHUD.DrawCrossHair returns without drawing anything when Crosshair > 5, so
		// hiding it means parking the game's own value at 6 and restoring it on the way back.
		if (hud->Crosshair() > 5)
			hud->Crosshair() = consoleCrosshairStyle;
		else
			consoleCrosshairStyle = hud->Crosshair();
	}
	else if (hud->Crosshair() != 6)
	{
		hud->Crosshair() = 6;
	}
}

void Engine::OnActorPlayedSound(UActor* actor, USound* sound)
{
	if (!sound || !viewport || !viewport->Actor())
		return;

	UPlayerPawn* pawn = UObject::TryCast<UPlayerPawn>(viewport->Actor());
	if (!pawn)
		return;

	UWeapon* weapon = pawn->Weapon();
	if (!weapon)
		return;

	// Only the player's own weapon: NPC fire, footsteps and pickups must stay silent.
	if (actor != pawn && actor != weapon)
		return;

	// One rumble per shot. PlayFiring plays these on every shot, including rapid fire and
	// the charged bolt, so this is more accurate than watching ammo or a held trigger.
	if (sound == weapon->FireSound() || sound == weapon->AltFireSound())
		TriggerRumble(0.4f, 0.4f, 0.04f);
}

void Engine::ApplyVibration(int intensity)
{
	if (intensity < 0) intensity = 0;
	if (intensity > 10) intensity = 10;

	consoleVibration = intensity;
	if (intensity == 0)
	{
		// Drop the output now instead of waiting for the decay, so switching it off is felt.
		rumbleLeft = {};
		rumbleRight = {};
	}
	packages->SetIniValue("user", "SurrealConsole", "Vibration", std::to_string(intensity));
}

void Engine::TriggerRumble(float left, float right, float holdSeconds)
{
	if (consoleVibration <= 0)
		return;

	if (left < 0.0f) left = 0.0f;
	if (right < 0.0f) right = 0.0f;

	// Strongest pending event wins, and the hold keeps a one-frame event from being felt
	// as a single frame of rumble.
	rumbleLeft.Value = std::max(rumbleLeft.Value, left);
	rumbleRight.Value = std::max(rumbleRight.Value, right);
	rumbleLeft.Hold = std::max(rumbleLeft.Hold, holdSeconds);
	rumbleRight.Hold = std::max(rumbleRight.Hold, holdSeconds);
}

void Engine::SetRumbleSustain(float left, float right)
{
	rumbleSustainLeft = std::min(1.0f, std::max(0.0f, left));
	rumbleSustainRight = std::min(1.0f, std::max(0.0f, right));
}

void Engine::UpdateRumble(float timeElapsed)
{
	const float scale = consoleVibration / 10.0f;

	// The view shake runs on its own clock, so the pad follows it even if the game's shaketimer
	// handling changes.
	if (rumbleShakeLeft > 0.0f)
	{
		rumbleShakeLeft -= timeElapsed;
		if (rumbleShakeLeft <= 0.0f)
		{
			rumbleShakeLeft = 0.0f;
			rumbleShakeMag = 0.0f;
		}
	}

	auto channel = [timeElapsed](RumbleChannel& rumble)
	{
		if (rumble.Hold > 0.0f)
		{
			rumble.Hold -= timeElapsed;
			if (rumble.Hold < 0.0f) rumble.Hold = 0.0f;
		}
		else if (rumble.Value > 0.0f)
		{
			// Roughly a quarter second tail after the hold expires.
			rumble.Value -= timeElapsed * 4.0f;
			if (rumble.Value < 0.0f) rumble.Value = 0.0f;
		}
		return rumble.Value;
	};

	const float impulseLeft = channel(rumbleLeft);
	const float impulseRight = channel(rumbleRight);

	// Quantised to tenths: the host then only writes to the pad when the level really
	// changes, instead of on every frame of a decay.
	auto output = [scale](float value)
	{
		value = std::min(1.0f, std::max(0.0f, value * scale));
		return (float)((int)(value * 10.0f + 0.5f)) / 10.0f;
	};

	const float left = output(std::max(impulseLeft, rumbleSustainLeft));
	const float right = output(std::max(impulseRight, rumbleSustainRight));

	// Windows.Gaming.Input holds the motors at their last value, so only write when the
	// output actually changes; that also leaves them at zero once the last event decays.
	if (left == rumbleWrittenLeft && right == rumbleWrittenRight)
		return;

	rumbleWrittenLeft = left;
	rumbleWrittenRight = right;
	SurrealSetUwpVibration(left, right);
}

void Engine::SetPause(bool value)
{
	m_GamePaused = value;
}

void Engine::LogGamePackageSHA1Sums() const
{
	auto systemPath = packages->GetSystemFolderPath();

	LogMessage("SHA1Sums of some system files:");
	LogMessage("Core.u: " + SHA1Sum::of_file(systemPath / "Core.u"));
	LogMessage("Engine.u: " + SHA1Sum::of_file(systemPath / "Engine.u"));

	if (packages->IsUnrealTournament())
	{
		LogMessage("Botpack.u: " + SHA1Sum::of_file(systemPath / "Botpack.u"));
		LogMessage("UnrealI.u: " + SHA1Sum::of_file(systemPath / "UnrealI.u"));
		LogMessage("UnrealShare.u: " + SHA1Sum::of_file(systemPath / "UnrealShare.u"));
	}
	else if (packages->IsUnreal1())
	{
		LogMessage("UnrealI.u: " + SHA1Sum::of_file(systemPath / "UnrealI.u"));
		LogMessage("UnrealShare.u: " + SHA1Sum::of_file(systemPath / "UnrealShare.u"));
	}
	else if (packages->IsKlingonHonorGuard())
	{
		LogMessage("Klingons.u: " + SHA1Sum::of_file(systemPath / "Klingons.u"));
	}
}

void Engine::GetLevelInfoObject()
{
	LevelInfo = UObject::Cast<ULevelInfo>(LevelPackage->GetUObject("LevelInfo", "LevelInfo0"));
	if (LaunchInfo.ue1Version < 300) // Unknown when this changed
	{
		for (int grr = 1; !LevelInfo && grr < 20; grr++)
			LevelInfo = UObject::Cast<ULevelInfo>(LevelPackage->GetUObject("LevelInfo", "LevelInfo" + std::to_string(grr)));
	}
	if (!LevelInfo)
		Exception::Throw("Could not find the LevelInfo object for " + LevelPackage->GetPackageName().ToString() + "!");
}

void Engine::GetLevelObject()
{
	Level = UObject::Cast<ULevel>(LevelPackage->GetUObject("Level", "MyLevel"));
	if (!Level)
		Exception::Throw("Could not find the Level object for" + LevelPackage->GetPackageName().ToString() + "!");

	Level->SetOwner(LevelInfo);

	if (LaunchInfo.IsDeusEx())
	{
		// Also try to find DeusExLevelInfo
		DeusExLevelInfo = UObject::Cast<UDeusExLevelInfo>(LevelPackage->GetUObject("DeusExLevelInfo", "DeusExLevelInfo0"));

		// Didn't find it. Keep searching.
		for (int grr = 1; !DeusExLevelInfo && grr < 20; grr++)
			DeusExLevelInfo = UObject::Cast<UDeusExLevelInfo>(LevelPackage->GetUObject("DeusExLevelInfo", "DeusExLevelInfo" + std::to_string(grr)));

		// Entry.dx does not have a DeusExLevelInfo
		/*
		if (!DeusExLevelInfo)
			Exception::Throw("Could not find the DeusExLevelInfo object for " + url.Map + "!");
		*/

		// Link giveObject for all events in the mission
		if (UConversationList* conList = GetDeusExMission())
		{
			for (UConItem* item = conList->conversations(); item; item = item->Next())
			{
				auto conversation = UObject::Cast<UConversation>(item->ConObject());
				for (UConEvent* e = conversation->eventList(); e; e = e->nextEvent())
				{
					EEventType eventType = (EEventType)e->eventType();
					if (eventType == EEventType::TransferObject)
					{
						if (auto transfer = UObject::Cast<UConEventTransferObject>(e))
						{
							UClass* cls = engine->packages->FindClass("DeusEx." + transfer->ObjectName());
							if (!cls)
								LogMessage("Could not find class for TransferObject: " + transfer->ObjectName());
							transfer->giveObject() = cls;
						}
					}
					else if (eventType == EEventType::CheckObject)
					{
						if (auto eventCheckObject = UObject::Cast<UConEventCheckObject>(e))
						{
							if (eventCheckObject->ObjectName().starts_with("NK_"))
							{
								eventCheckObject->checkObject() = nullptr;
							}
							else
							{
								UClass* cls = engine->packages->FindClass("DeusEx." + eventCheckObject->ObjectName());
								if (!cls)
									LogMessage("Could not find class for CheckObject: " + eventCheckObject->ObjectName());
								eventCheckObject->checkObject() = cls;
							}
						}
					}
				}

				// Remove comments from event lists:
				while (conversation->eventList() && (EEventType)conversation->eventList()->eventType() == EEventType::Comment)
					conversation->eventList() = conversation->eventList()->nextEvent();
				UConEvent* cur = conversation->eventList();
				while (cur != nullptr)
				{
					auto next = cur->nextEvent();
					if (next && (EEventType)next->eventType() == EEventType::Comment)
					{
						cur->nextEvent() = next->nextEvent();
					}
					else
					{
						cur = next;
					}
				}
			}
		}
	}
}

void Engine::LinkActorsToLevel()
{
	// Link actors to the level
	for (UActor* actor : Level->Actors)
	{
		if (actor)
		{
			actor->XLevel() = Level;
			Level->Collision.AddToCollision(actor);
		}
	}

	// BasedActors (who is standing on me, so I carry them when I move) is native, runtime-only
	// state - never serialized - while ActorBase() (what am I standing on) is a normal property
	// that does round-trip through a package/save. Without this, an actor that starts a level (or
	// a load) already resting on a mover has its own ActorBase() pointer intact, but the mover's
	// own BasedActors list is empty, so the mover has no way to carry it along once it moves.
	for (UActor* actor : Level->Actors)
	{
		if (actor)
			actor->RelinkBasedActor();
	}
}

const char* Engine::keynames[256] =
{
	/*00*/ "None", "LeftMouse", "RightMouse", "Cancel",
	/*04*/ "MiddleMouse", "Unknown05", "Unknown06", "Unknown07",
	/*08*/ "Backspace", "Tab", "Unknown0A", "Unknown0B",
	/*0C*/ "Unknown0C", "Enter", "Unknown0E", "Unknown0F",
	/*10*/ "Shift", "Ctrl", "Alt", "Pause",
	/*14*/ "CapsLock", "Unknown15", "Unknown16", "Unknown17",
	/*18*/ "Unknown18", "Unknown19", "Unknown1A", "Escape",
	/*1C*/ "Unknown1C", "Unknown1D", "Unknown1E", "Unknown1F",
	/*20*/ "Space", "PageUp", "PageDown", "End",
	/*24*/ "Home", "Left", "Up", "Right",
	/*28*/ "Down", "Select", "Print", "Execute",
	/*2C*/ "PrintScrn", "Insert", "Delete", "Help",
	/*30*/ "0", "1", "2", "3",
	/*34*/ "4", "5", "6", "7",
	/*38*/ "8", "9", "Unknown3A", "Unknown3B",
	/*3C*/ "Unknown3C", "Unknown3D", "Unknown3E", "Unknown3F",
	/*40*/ "Unknown40", "A", "B", "C",
	/*44*/ "D", "E", "F", "G",
	/*48*/ "H", "I", "J", "K",
	/*4C*/ "L", "M", "N", "O",
	/*50*/ "P", "Q", "R", "S",
	/*54*/ "T", "U", "V", "W",
	/*58*/ "X", "Y", "Z", "Unknown5B",
	/*5C*/ "Unknown5C", "Unknown5D", "Unknown5E", "Unknown5F",
	/*60*/ "NumPad0", "NumPad1", "NumPad2", "NumPad3",
	/*64*/ "NumPad4", "NumPad5", "NumPad6", "NumPad7",
	/*68*/ "NumPad8", "NumPad9", "GreyStar", "GreyPlus",
	/*6C*/ "Separator", "GreyMinus", "NumPadPeriod", "GreySlash",
	/*70*/ "F1", "F2", "F3", "F4",
	/*74*/ "F5", "F6", "F7", "F8",
	/*78*/ "F9", "F10", "F11", "F12",
	/*7C*/ "F13", "F14", "F15", "F16",
	/*80*/ "F17", "F18", "F19", "F20",
	/*84*/ "F21", "F22", "F23", "F24",
	/*88*/ "Unknown88", "Unknown89", "Unknown8A", "Unknown8B",
	/*8C*/ "Unknown8C", "Unknown8D", "Unknown8E", "Unknown8F",
	/*90*/ "NumLock", "ScrollLock", "Unknown92", "Unknown93",
	/*94*/ "Unknown94", "Unknown95", "Unknown96", "Unknown97",
	/*98*/ "Unknown98", "Unknown99", "Unknown9A", "Unknown9B",
	/*9C*/ "Unknown9C", "Unknown9D", "Unknown9E", "Unknown9F",
	/*A0*/ "LShift", "RShift", "LControl", "RControl",
	/*A4*/ "UnknownA4", "UnknownA5", "UnknownA6", "UnknownA7",
	/*A8*/ "UnknownA8", "UnknownA9", "UnknownAA", "UnknownAB",
	/*AC*/ "UnknownAC", "UnknownAD", "UnknownAE", "UnknownAF",
	/*B0*/ "UnknownB0", "UnknownB1", "UnknownB2", "UnknownB3",
	/*B4*/ "UnknownB4", "UnknownB5", "UnknownB6", "UnknownB7",
	/*B8*/ "UnknownB8", "UnknownB9", "Semicolon", "Equals",
	/*BC*/ "Comma", "Minus", "Period", "Slash",
	/*C0*/ "Tilde", "UnknownC1", "UnknownC2", "UnknownC3",
	/*C4*/ "UnknownC4", "UnknownC5", "UnknownC6", "UnknownC7",
	/*C8*/ "Joy1", "Joy2", "Joy3", "Joy4",
	/*CC*/ "Joy5", "Joy6", "Joy7", "Joy8",
	/*D0*/ "Joy9", "Joy10", "Joy11", "Joy12",
	/*D4*/ "Joy13", "Joy14", "Joy15", "Joy16",
	/*D8*/ "UnknownD8", "UnknownD9", "UnknownDA", "LeftBracket",
	/*DC*/ "Backslash", "RightBracket", "SingleQuote", "UnknownDF",
	/*E0*/ "JoyX", "JoyY", "JoyZ", "JoyR",
	/*E4*/ "MouseX", "MouseY", "MouseZ", "MouseW",
	/*E8*/ "JoyU", "JoyV", "UnknownEA", "UnknownEB",
	/*EC*/ "MouseWheelUp", "MouseWheelDown", "Unknown10E", "Unknown10F",
	/*F0*/ "JoyPovUp", "JoyPovDown", "JoyPovLeft", "JoyPovRight",
	/*F4*/ "UnknownF4", "UnknownF5", "Attn", "CrSel",
	/*F8*/ "ExSel", "ErEof", "Play", "Zoom",
	/*FC*/ "NoName", "PA1", "OEMClear", ""
};

void Engine::ApplyPostProcessing(bool enabled)
{
	// One switch for the whole present pass grading: sharpening, the filmic curve and the vignette.
	// It runs on the finished frame, so turning it off restores the vanilla image exactly.
	consolePostProcess = enabled;
	if (window && window->GetRenderDevice())
		window->GetRenderDevice()->PostProcess = enabled;
	packages->SetIniValue("user", "SurrealConsole", "PostProcess", enabled ? "True" : "False");
	LogMessage(std::string("Console menu: post processing ") + (enabled ? "on" : "off"));
}

