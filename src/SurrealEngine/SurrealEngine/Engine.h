#pragma once

#include "UI/ConsoleMenu/ConsoleGamepad.h"

#include "Utils/Logger.h"
#include "Math/vec.h"
#include "Math/mat.h"
#include "Math/floating.h"
#include "RenderDevice/RenderDevice.h"
#include "GameWindow.h"
#include "Packages/Engine/Actors/UActor.h"
#include "UnrealURL.h"
#include "GameFolder.h"
#include <set>
#include <list>

class RenderSubsystem;
class PackageManager;
class UObject;
class USound;
class ULevel;
class UModel;
class GameWindow;
class UTexture;
class UActor;
class UFont;
class UMesh;
class ULodMesh;
class USkeletalMesh;
class ULevelSummary;
class ULevelInfo;
class UZoneInfo;
class UClient;
class UViewport;
class UCanvas;
class UConsole;
class UPlayerPawn;
class UGameInfo;
class UGameReplicationInfo;
class UPlayerReplicationInfo;
class UGameEngine;
class USurrealRenderDevice;
class USurrealAudioDevice;
class USurrealNetworkDevice;
class USurrealClient;
class BspSurface;
class BspNode;
class LightMapIndex;
class FrustumPlanes;
class AudioSubsystem;
class Rotator;
class UActor;
class ExpressionValue;
class UnrealURL;
class VideoPlayer;
class UnrealMipmap;
class UFloatProperty;
class UConversationMissionList;
class UConversationList;
class UDXSaveInfo;
class UDeusExLevelInfo;
class URootWindow;
class UGC;
struct TextureInfo;
struct ConsoleGamepadState;
class ConsoleMenuWindow;
struct SceneNode;
struct SurfaceFacet;
struct MeshFace;

static constexpr int32_t DONT_SAVE_GAME = -2; // Since -1 might be used as the autosave slot in some UE1 games...

class Engine : public GameWindowHost
{
public:
	Engine(GameLaunchInfo launchinfo);
	~Engine();

	void Run();
	void ClientTravel(const std::string& URL, ETravelType travelType, bool transferItems);
	UnrealURL GetDefaultURL(const std::string& map);
	void LoadEntryMap();
	void LoadMap(const UnrealURL& url, const std::map<std::string, std::string>& travelInfo = {});
	void LoadFromSaveFile(const UnrealURL& url);
	void SaveGameToSlot(int32_t slotNum, const std::string& saveDescription) const;
	void UnloadMap();
	void LoginPlayer();
	void PossessSavedPlayer();

	UObject* FindObject(NameString name, NameString className);

	std::string ConsoleCommand(UObject* context, const std::string& command, BitfieldBool& found);

	void UpdateInput(float timeElapsed);
	void InputCommand(const std::string& command, EInputKey key, int delta);

	void LockCursor();
	void UnlockCursor();

	bool ExecCommand(const Array<std::string>& args);
	Array<std::string> GetArgs(const std::string& commandline);
	Array<std::string> GetSubcommands(const std::string& commandline);

	void PlayAVI(const Array<std::string>& args);
	UnrealMipmap* PlayVideo(VideoPlayer* video, UnrealMipmap* background);

	UConversationList* GetDeusExMission();

	void UpdateAudio();

	void OpenWindow();
	void CloseWindow();
	void TickWindow();

	void Key(std::string key);
	void InputEvent(EInputKey key, EInputType type, int delta = 0);
	void ReleaseAllInput();

	void OnWindowPaint() override;
	void OnWindowMouseMove(const Point& pos) override;
	void OnWindowMouseDown(const Point& pos, EInputKey key) override;
	void OnWindowMouseDoubleclick(const Point& pos, EInputKey key) override;
	void OnWindowMouseUp(const Point& pos, EInputKey key) override;
	void OnWindowMouseWheel(const Point& pos, EInputKey key) override;
	void OnWindowRawMouseMove(int dx, int dy) override;
	void OnWindowKeyChar(std::string chars) override;
	void OnWindowKeyDown(EInputKey key) override;
	void OnWindowKeyUp(EInputKey key) override;
	void OnWindowGeometryChanged() override;
	void OnWindowClose() override;
	void OnWindowActivated() override;
	void OnWindowDeactivated() override;
	void OnWindowDpiScaleChanged() override;

	void SetPause(bool value);

	// Console front end menu. Replaces Unreal's UMenu screen entirely.
	void OpenConsoleMenu();
	void UpdateConsoleMenu(const ConsoleGamepadState& pad);
	void ApplyGamepadGameplay(const ConsoleGamepadState& pad);
	void ReleaseGamepadGameplay();
	bool SaveGameFromMenu(int slot);
	struct SaveSlot
	{
		int Slot = 0;
		std::string MapName;
	};
	// Save<N>.<ext> files in the engine's save folder, ordered by slot number.
	std::vector<SaveSlot> CollectSaveSlots();
	void StartNewGame();
	void ApplyMusicVolume(int volume);
	void ApplyMouseSensitivity(float sensitivity);
	void ApplyBrightness(float brightness);
	void ApplyHudScale(float scale);
	void ApplyFov(float fov);
	void ApplyDeadzone(float deadzone);
	void ApplyAutoSwitch(bool enabled);
	void ApplyCrosshair(bool enabled);
	void ApplySurfaceDetail(bool enabled);
	void ApplyDynamicLighting(bool enabled);
	void ApplyShadows(bool enabled);
	void ApplyPostProcessing(bool enabled);
	void ApplyGlobalIllumination(int level);

	// Live lighting shadows: bake one depth cube per level light (at level load and whenever a
	// light moves). Cheap to call every frame; it only does work when something changed.
	void UpdateLevelShadows();
	void ApplyPerPixelLighting(bool enabled);
	void ApplyReliefIntensity(float value);
	void ApplyVibration(int intensity);
	// Called for every sound an actor plays, so a shot can be felt the moment it is fired
	// rather than guessed from a held trigger.
	void OnActorPlayedSound(UActor* actor, USound* sound);
	// Rumble channels, 0..1 with a hold time; the pad keeps its last value until told
	// otherwise, so the write only happens when the output actually changes.
	void TriggerRumble(float left, float right, float holdSeconds);
	// Level rumble applied while a button is held, replaced every frame (0 when released).
	void SetRumbleSustain(float left, float right);
	void UpdateRumble(float timeElapsed);
	// Settings that live on the pawn and HUD, which only exist once a level is running.
	// Called every frame so it also catches pawns spawned by travel and by save loads.
	void ApplyConsoleGameplaySettings();

	UZoneInfo* GetZoneActor(int zoneIndex);

	std::string ParseClassName(std::string className);

	UGameEngine* gameengine = nullptr;
	USurrealRenderDevice* renderdev = nullptr;
	USurrealAudioDevice* audiodev = nullptr;
	USurrealNetworkDevice* netdev = nullptr;
	USurrealClient* client = nullptr;
	UViewport* viewport = nullptr;
	UCanvas* canvas = nullptr;
	UGC* dxgc = nullptr;
	UDXSaveInfo* dxSaveInfo = nullptr;
	UConversationMissionList* dxConMissionList = nullptr;
	UConsole* console = nullptr;
	URootWindow* dxRootWindow = nullptr;

	bool consoleMenuVisible = false;
	std::unique_ptr<ConsoleMenuWindow> consoleMenu;
	bool consoleMenuWasPaused = false;
	// Pauser string the menu installed, so closing restores whatever was there before.
	std::string consoleMenuPauser;
	ConsoleGamepad consoleGamepad;
	bool padJumpDown = false;
	bool padFireDown = false;
	bool padAltFireDown = false;
	bool padPrevWeaponDown = false;
	bool padNextWeaponDown = false;
	bool padPrevItemDown = false;
	bool padNextItemDown = false;
	bool padUseItemDown = false;
	bool padTranslatorDown = false;
	bool padDuckDown = false;
	bool padWroteMovement = false;
	bool padWroteLook = false;
	bool padLoggedConnected = false;
	// Physics clamps walking speed to Pawn.GroundSpeed; the pad raises that cap.
	float movementSpeedScale = 1.0f;
	// Ignore gameplay input briefly after the menu closes: its A/B are jump/crouch.
	float padInputDelay = 0.0f;
	bool padBothTriggersLogged = false;
	int consoleMenuMusicVolume = 160;
	int consoleMenuSoundVolume = 200;
	// 0 Easy, 1 Medium, 2 Hard, 3 Unreal - the same numbering GameInfo.Difficulty uses.
	int consoleDifficulty = 1;
	float consoleMenuMouseSensitivity = 5.0f;
	// Mirrors of the game's own PlayerPawn settings (bInvertMouse / MyAutoAim). Kept here
	// because the overlay can open with no player pawn at all - the boot flyover has none.
	bool consoleInvertLook = false;
	bool consoleAutoAim = true;
	// Video options. Brightness is the game's own UClient.Brightness (0..1), the value the
	// renderer turns into gamma; the others are ours.
	float consoleMenuBrightness = 0.5f;
	// Multiplier on the canvas UI scale (1.4 was the fixed value this used to be).
	float consoleMenuHudScale = 1.4f;
	float consoleMenuFov = 90.0f;
	float consoleMenuDeadzone = 0.22f;
	bool consoleAutoSwitch = true;
	bool consoleCrosshair = true;
	bool consoleSurfaceDetail = true;
	bool consolePerPixel = true;
	// Live level lighting instead of the baked lightmaps. Off by default.
	bool consoleDynamicLighting = false;
	bool consoleShadows = true;
	bool consolePostProcess = true;
	int consoleGlobalIllumination = 0;	// 0 = off, 1 = low, 2 = full

	// The level the shadow cubes were baked for, and which lights own them.
	ULevel* ShadowLevel = nullptr;
	UActor* ShadowLightActors[32] = {};
	vec3 ShadowLightLocations[32] = {};
	int ShadowBakedLightCount = 0;
	int ShadowCasterCount = 0;
	void BakeLevelShadows(RenderDevice* device);
	void CollectShadowCasters(RenderDevice* device, const vec3& location, float radius);
	float consoleRelief = 0.5f;
	// 0..10, 0 meaning off; firing, taking damage and landing scale by it.
	int consoleVibration = 10;
	struct RumbleChannel
	{
		float Value = 0.0f;
		float Hold = 0.0f;
	};
	RumbleChannel rumbleLeft;
	RumbleChannel rumbleRight;
	float rumbleSustainLeft = 0.0f;
	float rumbleSustainRight = 0.0f;
	// Baseline for the damage rumble, reset whenever the pawn changes.
	UActor* rumblePawn = nullptr;
	int rumbleLastHealth = -1;
	uint8_t rumbleLastPhysics = 0;
	float rumbleFallSpeed = 0.0f;
	// View shake asked for through PlayerPawn.ShakeView, tracked here so it always decays.
	float rumbleShakeLeft = 0.0f;
	float rumbleShakeMag = 0.0f;
	float rumbleWrittenLeft = -1.0f;
	float rumbleWrittenRight = -1.0f;
	// The game's own HUD.Crosshair value (0..5) to restore; above 5 means "draw none".
	int consoleCrosshairStyle = 0;
	bool IniBool(const char* section, const char* key, bool defaultValue);
	void ApplyLookInversion(bool invert);
	void ApplyAutoAim(bool enabled);
	void ApplySoundVolume(int volume);

	// The widget ConsoleMenuWindow is a second top-level window, which a packaged app
	// cannot create - and creating one stole the D3D11 device and the input target. The
	// console therefore draws its own overlay into the game frame and keeps its state here.
	bool consoleOverlayVisible = false;
	// Two pages, so the top level list stays short enough to read from a couch.
	enum class ConsoleOverlayPage { Root, Difficulty, Settings, Save, Load, Confirm };
	ConsoleOverlayPage consoleOverlayPage = ConsoleOverlayPage::Root;
	int consoleOverlayIndex = 0;
	// First visible row. The list is taller than the canvas once HUD scale shrinks it.
	int consoleOverlayScroll = 0;
	std::vector<std::string> consoleOverlayItems;
	// Parallel to consoleOverlayItems. Root: 0 resume, 1 new game, 2 settings, 3 quit.
	// Settings: the row index is the setting itself (see UpdateConsoleOverlay).
	std::vector<int> consoleOverlayActions;
	std::vector<SaveSlot> consoleSaveSlots;
	// A destructive choice waiting on an answer: 1 save, 2 load, 3 quit.
	int consoleConfirmKind = 0;
	int consoleConfirmSlot = -1;
	std::string consoleConfirmPrompt;
	void BuildConsoleOverlayPage();
	void LoadConsoleSaveSlot(int slot);
	void OpenConsoleOverlay();
	void UpdateConsoleOverlay(const ConsoleGamepadState& pad);
	void CloseConsoleOverlay();
	void DrawConsoleMenuOverlay(RenderSubsystem& render);

	// Map loads block the game loop; the frame drawn just before one carries this state.
	void BeginLoadingScreen(const std::string& mapLabel);
	void EndLoadingScreen();
	void DrawLoadingOverlay(RenderSubsystem& render);
	bool loadingScreenVisible = false;
	std::string loadingScreenLabel;
	unsigned long long loadingScreenStartMs = 0;

	UFloatProperty* floatprop = nullptr;

	double TotalTime = 0.0;

	Package* EntryLevelPackage = nullptr;
	ULevel* EntryLevel = nullptr;
	ULevelInfo* EntryLevelInfo = nullptr;
	UGameInfo* EntryGameInfo = nullptr;

	Package* LevelPackage = nullptr;
	ULevel* Level = nullptr;
	ULevelInfo* LevelInfo = nullptr;
	UGameInfo* GameInfo = nullptr;
	UDeusExLevelInfo* DeusExLevelInfo = nullptr;

	UTexture* DefaultTexture = nullptr;

	Package* deusExPackage = nullptr;
	struct
	{
		UnrealURL URL;
		ETravelType TravelType = ETravelType::TRAVEL_Absolute;
		bool TransferItems = false;
		bool TravelToEntryLevel = false;
	} ClientTravelInfo;

	struct
	{
		int32_t SaveGameSlot = DONT_SAVE_GAME;
		std::string SaveGameDescription;
	} SaveGameInfo;

	GameLaunchInfo LaunchInfo;
	std::unique_ptr<PackageManager> packages;
	std::unique_ptr<GameWindow> window;
	std::unique_ptr<RenderSubsystem> render;

	int MouseMoveX = 0;
	int MouseMoveY = 0;

	float CalcTimeElapsed();

	UActor* CameraActor = nullptr;
	vec3 CameraLocation = vec3(0.0f);
	Rotator CameraRotation = Rotator(0,0,0);
	float CameraFovAngle = 95.0f;

	std::string windowingSystemName;

	// Collision debug
	BspNode* PlayerBspNode = nullptr;
	vec3 PlayerHitNormal = vec3(0.0f);
	vec3 PlayerHitLocation = vec3(0.0f);

	bool quit = false;

	uint64_t lastTime = 0;

	void LoadEngineSettings();

	void LoadKeybindings();
	std::map<std::string, std::string> keybindings;
	std::map<std::string, std::string> inputAliases;
	static const char* keynames[256];

	struct ActiveInputAxis
	{
		float Value;
		EInputKey Key;
	};

	std::map<std::string, EInputKey> activeInputButtons;
	std::map<std::string, ActiveInputAxis> activeInputAxes;

	std::function<void()> tickDebugger;

	bool getEditorMode() const { return m_EditorMode; }
	void setEditorMode(const bool value) { m_EditorMode = value; }

	bool getDXWindowDebugMode() const { return m_DrawDebugDXWindowHierarchy; }

private:
	std::map<std::string, std::string> CreateTravelInfo(bool transferItems);
	void CaptureTravelInventory();

	// The player's inventory as the engine itself serialised it at the last map switch. Used when
	// the next map arrives without items, which is what happens on the hop after a save load.
	std::string pendingInventoryTravel;

	void LogGamePackageSHA1Sums() const;
	void GetLevelInfoObject();
	void GetLevelObject();
	void LinkActorsToLevel();

	bool m_EditorMode = false; // Set this to true to allow rendering of invisible polys.
	bool m_GamePaused = false;

	bool m_DrawDebugDXWindowHierarchy = false; // If set to true, engine will show the Deus Ex window hierarchy

	bool khgSplashScreen = false;
	bool playingAvi = false;
	bool skipAvi = false;
};

extern Engine* engine;
