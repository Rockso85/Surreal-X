## Texture packs (DDS)

External packs are resolved per texture the first time the renderer asks for it
(`RenderSubsystem::UpdateTextureInfo` -> `UTexture::ApplyTextureOverrides`), from the game folder:

    Textures/<Package>/<Group>/<Name>.dds
    Textures/<Package>/<Group>/<Name>.bump.dds
    Textures/<Package>/<Group>/<Name>.height.dds

The path comes from `Package::GetExportName(exportIndex)`, which already produces
`Ancient.Wall.BRIXK3`; dots become directories. That matches the DirectX 11 renderer packs, so the
same folders can be dropped into `E:\Unreal\Textures`.

`DDSLoader.h` is header-only and engine-free so it can be tested without the game (it was,
against generated BC1/BC3/BC5/BC7/BGRA8 files and a truncated one). It handles legacy fourCC
(DXT1/DXT3/DXT5/ATI1/ATI2) and the DX10 extended header (BC1/2/3/4/5/7, B8G8R8A8, R8G8B8A8 with
a swizzle), and keeps whichever mip levels are complete.

`D3D11TextureUploader::GetUploader` had only BC1 among the block formats; BC2, BC3, BC4, BC5 and
BC7 were added, because otherwise a pack texture fell back to a 1x1 white texture.

Log lines, capped at 40 per run so a full pack does not bury everything else:

    Texture pack: Ancient.Wall.BRIXK3 <- BC1 512x512, 10 mip(s) bump height
    Texture pack: Ancient.Wall.BRIXK3 has bump height map(s)      (no base .dds for this one)

Bump and height paths are stored on the UTexture together with their decoded mipmaps
(`BumpMipmaps`/`HeightMipmaps`), and `D3D11RenderDevice::GetPackTexture` describes each one as a
`TextureInfo` with a high-bit cache id so the normal upload path creates the D3D11 texture. Batch
entries carry both, `DrawEntry` binds them to t4/t5 (s4/s5), and the vertex flags gain bit 128
(normal map) and 256 (height map) so the shader only runs the extra work where a map exists.

Shading lives in `shaders/Scene.frag`. The vertex shader now also passes the view space position,
which is enough to build a tangent frame from `ddx`/`ddy` of the position and the UVs: UE1 BSP
polygons have no tangents and the engine keeps no per-pixel normal, and the derivative frame is
stable inside a polygon. The normal is flipped to face the camera because winding differs between
polygons, then the frame is re-orthonormalised with `cross`.

- Height: offset mapping. One height sample is shifted along the view ray by its distance from the
  surface average, so brick faces and mortar move opposite ways and the texture as a whole stays
  where it was. An eight step occlusion march came first; its last step compared against zero,
  so it always found a hit and the low parts of the map (the mortar) slid by almost the full depth
  while the bricks stayed put, which read as the wall warping the moment the slider left zero.
  One sample is also far cheaper than eight, which is what made 1.1.4 run at a frame per second. Heights are stretched from the pack's 0.2..0.75 range to
  0..1 first; the ray enters at the surface (depth 0) and walks down to the base while the UV
  follows the view direction, and the first step where the height field rises above the ray is
  the visible texel. Only recessed texels move, which is what reads as depth. The depth is a few
  percent of the texture (0.1%..1.2% UV from `Relief intensity`, quadratic so the bottom of the
  range is nearly invisible, default 50% -> 0.38%) and fades out past 2500 view units.

  Three earlier versions were rejected. A single offset of at most 0.02 UV was invisible. A six
  step march without refinement quantised almost every pixel to the same step (the data clusters
  near 0.5), so the texture slid outwards. Centring the hit depth on the mean height (1.0.9 and
  1.1.0) moved mortar and bricks in opposite directions by half the depth, which warps the whole
  diffuse instead of adding relief: it reads as the texture being pushed out or shrunk, and gets
  worse with the slider. Keeping the base plane at the mortar is the fix.

  1.1.1 rewrote the whole lighting block around a structure that turned the world black on
  hardware while the HUD still drew, so it was rolled back to the 1.1.0 shader and only these
  two changes were re-applied. The device also logs `D3D11Drv: draws N surfaces, N gouraud,
  N stencil, N queued batches` every 240 batches; if a frame ever comes back black, that line
  says whether geometry was submitted at all.
- Normal: the map is unswizzled from BC1 RGB with the slope doubled (the pack's maps are gentle:
  red and green sit within a few levels of 128), Z reconstructed and transformed into view space.
  With per-pixel lighting on it is shaded against the level's lights (below). With no light in
  range the fallback is a fixed direction in tangent space, not the old camera-anchored light: a
  direction built from the eye vector is view dependent, so it reads as a specular highlight
  sliding over the wall rather than as relief, and most Unreal lighting is baked into the
  lightmap, so the fallback covered most surfaces. The ratio against the unperturbed normal is
  clamped to 0.85..1.25 and blended by `Relief intensity squared * 0.6`, so the slider is the strength
  of the whole effect and 0% leaves the surface exactly as vanilla. A fixed tangent-space light
  was tried as a fallback for surfaces with no light actor in range (the pack maps are gentle, so
  the shading otherwise only shows near real lights); it painted false relief over walls lit
  entirely by the lightmap and made them look embossed, so the fallback is now no shading at all.
  The normal slope is multiplied by 1.5, not 2: at 2 the mortar went black.

  Mip selection: the parallax shifts `uv` inside a loop whose trip count varies per pixel, so
  implicit derivatives taken after it jump between pixels and the texture is sampled at the
  coarsest mip. On hardware that showed as the whole wall smeared into a few big blobs, worse
  as the relief went up (`warning X3570: gradient instruction used in a loop`). The diffuse is
  now `SampleGrad` with the derivatives of the untouched `input.texCoord`, and the two pack maps
  are `SampleGrad(...)` with those same gradients.
  Forcing level 0 for every height sample was a mistake of its own: eight full-resolution samples
  per pixel made the shader run at about one frame per second (`Slow frame: 1000 ms` at the end of
  the log). At `Relief intensity` 0% the march and the shading are now skipped outright, so the
  pack costs nothing and the wall is vanilla - the reference point for judging everything above it.
Per-pixel lighting from the level's lights.

`LightSystem::CollectSurfaceLights` walks `LightActorTree::CollectLights` around the polygon's own
bounding sphere and keeps up to eight lights, filtered the way `UpdateLightList` filters them for
actors (skip coronas, match `bSpecialLit`, reject outside the light radius, weight by colour and
distance falloff). It deliberately skips the occlusion traces: the lightmap already carries the
baked shadows, these lights only supply directions. `VisibleNode` fills `SurfaceInfo`'s light
arrays only when the surface's texture has a normal map and `RenderDevice::PackNormalMaps` is set,
so a level without a pack does no extra work.

`DrawComplexSurface` transforms the positions into view space with `ObjectToView` and copies them
into `D3D11PackLightBlock` (params, ambient, 8 position/1-over-radius-squared, 8 colours), which is part of
the batch key, so surfaces needing different lights split into separate draws. `DrawEntry` uploads
it to a small constant buffer and binds it at `b1`; the shader loops over the count, applies the
same cubic falloff as `VertexLight::LightDistanceFalloff`, and accumulates `N.L` for the bump
normal and for the geometric normal. The ratio is applied to the colour, clamped to 0.55..1.7, so
the baked brightness and shadows survive and only the relief changes. With no light in range it
falls back to the old camera-anchored light.

`PackPerPixel` and `PackRelief` on the render device are set from the settings page rows
`Per-pixel lighting` and `Relief intensity`, saved in the user ini as
`SurrealConsole/PerPixelLighting` and `SurrealConsole/ReliefIntensity` (whole percent). The
switch only changes the shader path: with it off the bump maps use the camera-anchored light and
actors use their vertex light.

Actor meshes (per-pixel lighting).

`RenderDevice::SetPackLighting` carries the actor's `VertexLight::AmbientColor`, `ScaleGlow` and
up to eight lights (location, colour, 1/radius^2) to the device, which transforms them into view
space and stores them as a pending `D3D11PackLightBlock`. `VisibleMesh` calls it immediately
before each `DrawGouraudPolygon`, and the device consumes the block for that draw only, so
particles, decals and anything else that does not ask keep vertex lighting. Polygons drawn with
`PF_Modulated`/`PF_Unlit` are skipped because their vertex colour is not lighting. `GouraudVertex`
gained a world-space `Normal` (the visible mesh already computed it for the vertex light), which
the scene vertex layout passes through `AttrNormal`; the shader rotates it with `ObjectToView`,
interpolates it, and evaluates the same formula as `VertexLight::GetVertexLight` per pixel, with
`abs(N.L)` for two-sided polygons. The result is blended 65/35 with the CPU vertex light rather
than replacing it, so an actor's overall brightness does not jump when the switch is on;
`PackAmbient.rgb` carries the ambient colour with `.a` the scale glow.
Cost is up to eight lights per pixel on actor pixels; the switch turns it off.

Known limits: eight lights per surface or actor (the strongest by colour times attenuation win),
no per-light shadow test for the direction, and the relief is displaced rather than shadowed
where an actor would occlude it (actors have no pack maps).



# Engineering notes

Development history, platform traps and measurements for the Surreal X port. The
[README](../README.md) is the user-facing document; read this one before changing the engine,
the UWP host or the console UI.

Paths and package names written as `SurrealUWP.Spike` come from builds before 1.0.1, when the
package identity was renamed to `Rockso85.SurrealX`. The findings are unchanged.

## Environment traps (all cost real time)

1. `vcvars64.bat` **hangs** on this machine — `uwp/build.sh` sets `INCLUDE`/`LIB`/`PATH` directly.
2. Git Bash rewrites `/ZW`, `/nologo`, `/MD` into paths → `MSYS2_ARG_CONV_EXCL='*'` is required
   or `cl` silently ignores switches.
3. This VS install has **no x64 `platform.winmd`** (only x86), so **C++/CX cannot build x64**.
   C++/WinRT is the only option; generate the projection from
   `UnionMetadata/<ver>/Windows.winmd` with `cppwinrt.exe`.
4. Manifest `EntryPoint` is **mandatory** with `Executable`, and the shell activates that class
   over COM (`COM ActivateExtension`). The exe must export `DllGetActivationFactory`
   (`uwp/src/factory.cpp`); a bare `wWinMain` exe fails with "The app didn't start".
5. UWP CRT comes from the VCLibs framework package — the manifest must declare
   `PackageDependency Microsoft.VCLibs.140.00` (after `TargetDeviceFamily`; schema order matters)
   or activation fails with no diagnostics.
6. UWP windows are owned by `ApplicationFrameHost` (no `MainWindowHandle`): capture by title,
   and `GetWindowTextW` needs `CharSet = CharSet.Unicode`.
7. `ApplicationView::TryResizeView` is refused on desktop; `TryEnterFullScreenMode` only works
   **after** the window is activated.
8. `cl /Fo<dir>` exits 0 and writes **nothing** when given a directory path here - a whole build
   can report success with no objects. Always pass the explicit object file, and check it exists.
9. A source list written from Python in text mode gets CRLF, so `xargs`/`cl` see `Engine.cpp
`
   and report `unrecognized source file type '...Engine.cpp?'` with exit 0. Write it with
   `newline=""`.
10. **A packaged exe must export its activation factory.** The manifest activates
    `EntryPoint="SurrealUWP.App"`, so the shell looks up `DllGetActivationFactory` in the exe.
    Passing `/EXPORT:` through `cl` does not work here (cl drops it with D9002), which produces a
    package that installs cleanly and then does not start at all. `uwp/src/factory.cpp` now exports
    it with `#pragma comment(linker, ...)`; `dumpbin /exports` is the check before deploying.

**Session A — UWP window backend (in progress)**
- `SurrealWidgets/src/window/uwp/uwp_display_window.{h,cpp}`: a `DisplayWindow`
  implementation over `CoreWindow` — geometry/DPI from `DisplayInformation`, input from
  `KeyDown`/`KeyUp` (VirtualKey → `InputKey`, `KeyStatus.ScanCode` → `RawKeycode`),
  `CharacterReceived` → UTF-8 key chars, pointer events → mouse, `SizeChanged` →
  `OnWindowGeometryChanged`, one-shot timers from `ThreadPoolTimer`.
- Wired into `DisplayBackend::TryCreateBackend()` (UWP branch runs first, no fallback) plus a
  new `IsUwp()`; `CMakeLists.txt` gained `ENABLE_UWP` selecting the UWP sources instead of the
  Win32 ones.
- Verified with `uwp/check-backend.sh` (compiles the backend for `WINAPI_FAMILY_APP`,
  exit 0) and `uwp/check-widgets.sh`: **48 of 48** SurrealWidgets core translation units
  compile for the UWP toolchain, including `widget.cpp`, `canvas.cpp`, `font.cpp` and the
  whole widget set. Two portability fixes were needed: `theme_stylesheet_tokenizer.cpp`
  gated on `WIN32` (not defined by raw cl; now `_WIN32`) and used POSIX `strcasecmp`
  (now `_stricmp` on Windows).
- **The D3D11 render device now compiles for UWP with zero errors.** Portability work in
  `RenderDevice/D3D11/D3D11RenderDevice.cpp` (all guarded, desktop path untouched):
  `GetWindowHandle()` returns null on UWP (no HWND); desktop resolution comes from the window
  instead of GDI `GetDC`/`GetDeviceCaps`; the refresh rate defaults to 60 instead of
  `EnumDisplaySettings`/`DEVMODE` (twice); and the legacy
  `D3D11CreateDeviceAndSwapChain` fallback is compiled out, because that API is desktop-only —
  packaged apps must use `D3D11CreateDevice` + `CreateSwapChainForCoreWindow`, which is what the
  device already does when the CoreWindow is registered. `Utils/ComPtr.h` now includes
  `<guiddef.h>` for `IID`.
- Desktop engine rebuilt after these shared-header edits: clean (`EXIT=0`).

**UWP engine compile: in progress.** `uwp/build-engine-uwp.sh` extracts the source lists from the
project's CMake files (engine, `SurrealWidgets` incl. the UWP backend, `SurrealGPU`, openmpt) and
compiles them with raw `cl` against the full-trust desktop API family (`WINAPI_FAMILY_DESKTOP_APP`, static CRT) - the model Xbox homebrew ports use - and links
`SurrealUWP.exe`: **402 of 403** translation units compile, with zero link errors.

The remaining failures are include-path plumbing, not engine code: openmpt needs its own include
roots and `/std:c++20` (`openmpt/all/BuildSettings.hpp`, designated initializers), `SurrealGPU`
wants Vulkan/glslang/volk headers, and ALSA, `sys/socket.h`, `AL/al.h` and the system dialog
headers are desktop-only backends that UWP will not use. The engine core itself - including
`Engine.cpp`, the D3D11 renderer and the UWP display backend - compiles clean.

CMake cannot generate the UWP build on this machine: `-DCMAKE_SYSTEM_NAME=WindowsStore` fails in
its own `VCTargetsPath` probe because the VS BuildTools install has no WindowsStore platform (only
Win32/x64/ARM/ARM64). The store CRT/import libs do exist, which is what the raw-`cl` path uses.

Still to do for a running UWP game: finish the include/flag parity, link the objects into a
packaged exe (the engine's `wWinMain` in `MainGame.cpp` needs replacing with the host's `App` and
activation factory, as in `uwp/src`), `SurrealVideo` linking/`LoadPackagedLibrary`, packaged file
I/O and the content folder path. (Audio is done - see the XAudio2 section; the 278 OpenAL calls in
`Audio/OpenAL/*` are desktop only and are not compiled for the console.)
### Game data on the console

Xbox Dev Mode maps the **USB drive to `E:\`** (`D:\` is where installed apps live), so the game
folder goes on the stick as `E:\Unreal` with the normal Unreal Gold layout - `System\`, `Maps\`,
`Textures\`, `Sounds\`, `Music\` and the `.u` packages. `scripts/copy-game-to-usb.sh <letter>`
copies it from `C:\Heroic\Unreal Gold` and verifies the layout; the drive must be **NTFS** for
Dev Mode. No game data is bundled with the package - the engine only reads it, saves are written
next to the game.

`GameApp.cpp` defaults `--gamedir` to `E:\Unreal` in UWP builds (there is no command line on the
console), and the manifest declares the Dev Mode homebrew capability set: `runFullTrust`,
`broadFileSystemAccess`, `removableStorage` and `expandedResources`. Microsoft documents
`broadFileSystemAccess` as unsupported on Xbox, but the Dev Mode ports (RetroArch, Dolphin,
ScummVM, XBSX2) all ship this trio and read `E:\` with plain Win32 file APIs, which is what the
engine does.
### What the console build leaves out

The package carries the engine, the widgets UI, D3D11 and WinSock. These parts are excluded, with
the engine guarded so it degrades instead of crashing:

* `SurrealVideo` - video playback returns early (`VideoPlayer.cpp`, `SURREAL_CONSOLE`).
* nothing - the console compiles `openmpt` too, which is what decodes the `.umx` tracker music Unreal
  Gold ships. MP3/FLAC/OGG/WAV use the same decoders as the desktop build.
* `Audio/OpenAL` - desktop only. `Audio/AudioPlayer` is now compiled for the console, with
  `Audio/XAudio2/XAudio2AudioPlayer` as its sink (see the audio section).
* Vulkan/OpenGL renderers and `SurrealGPU` - D3D11 is the only device.

`uwp/src/engine_entry.cpp` is the boundary: the WinRT host calls `SurrealConsoleMain()`, which runs
`GameApp::main` with `--gamedir=E:\Unreal --url=Unreal.unr --noentrymap`. `SurrealEngine.pk3` ships
next to the exe because the widget fonts and styles load from it. Runtime diagnostics land in
`%LOCALAPPDATA%\Packages\SurrealUWP.Spike_9k9pntrdg00cg\LocalState\surreal-uwp.log`.

### Xbox only runs UWP AppContainer apps

Packing the engine as a full-trust desktop app (`EntryPoint="Windows.FullTrustApplication"`,
mediumIL) installs fine and then refuses to launch with **0x87E10006** - the console treats that
app type as unsupported. The working homebrew ports on Xbox Dev Mode (RetroArch, XBSX2, ScummVM,
dosbox-pure) are all UWP AppContainer apps that declare `broadFileSystemAccess` + `runFullTrust`
+ `expandedResources`. This build follows them:

* compiled with `WINAPI_FAMILY_APP` against the store CRT, so the imports are `api-ms-win-core-*`,
  `d3d11`, `WS2_32` and `VCRUNTIME140_APP.dll`, all loadable inside a container;
* `Utils/File.cpp` maps `CreateFile` to `CreateFile2` (the container API set has `CreateFile2`,
  `DeleteFileW`, `GetFileAttributesExW` and `FindFirstFileExW`, but not bare `CreateFile`);
* `Directory::localAppData()` returns the package `LocalState` folder instead of a shell32 known
  folder;
* dbghelp stack traces, `CrashReporter`, the Win32 window backend and the file dialogs are out;
  the shell owns the CoreWindow and the engine swaps into it.

### Where the console build stops today

The app activates, takes the CoreWindow, sizes it to 1920x1080, enters full screen, loads the widget
resources, recognises `E:\Unreal` and constructs the engine. The USB drive is visible to the
container: the host logs `probe E:\ attrs=0x16` and `probe E:\Unreal attrs=0x10` (directories), so
`broadFileSystemAccess` is enough once the app is started from the dashboard.

It used to stop at `stage: opening window` with `Render API not available on this platform`:
`LauncherSettings` defaults `RenderDevice::Type` to **Vulkan** and the console has no launcher to
change it, while D3D11 is the only backend compiled into this target. `GameWindow::Create` now
forces `RenderAPI::D3D11` on console builds - the API is not cosmetic, the window uses it to decide
how it presents.

With D3D11 selected the next stop was `Could not init D3D11RenderDevice`, with the engine log ending
at `D3D11Drv: Updating SwapChain size to 1920 x 1080`. The device, the shaders and every scene pass
had been created by then; the failure was `ResizeBuffers`. Both `UpdateSwapChain` and the fullscreen
branch of `SetRes` passed `DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH` (plus tearing), but a CoreWindow
swap chain is created with `Flags = 0`, and DXGI rejects a flags mismatch with `E_INVALIDARG`. Both
sites now call `GetSwapChainFlags()`, which returns 0 for `WINAPI_FAMILY_APP`, and a failed resize
logs its HRESULT instead of returning silently.

Two diagnostics earned this: the host probes `E:\` and `E:\Unreal` with `GetFileAttributesW` before
starting the engine, and a startup exception is written to the stage log as well. The latter exists
because an earlier crash in this same spot was not the folder scan at all - it was
`Widget::GetFrameGeometry` faulting on a null `this` (`reading address 0x8`) inside
`ErrorWindow::ExecModal`, which builds a dialog parented to a window that does not exist yet and so
hid every real error behind an access violation. On console `ExecModal` now returns immediately and
logs `fatal: <message>`.

The engine boot path is instrumented: `SurrealStageLog` (in
`uwp/src/engine_entry.cpp`) appends a line per stage, and `SetUnhandledExceptionFilter` records the
exception code, the faulting module and its offset, and for access violations whether it was a
read or a write and at which address. The stage list runs from `entry: console main entered`
through `gameapp: ...` and `stage: ...` to `stage: entering game loop`, so the last line before
the `CRASH:` line identifies the subsystem to fix.

Stage markers go to the package LocalState log, which is what `SurrealSetStageLogPath` hands to
the logger; `E:\surreal-uwp-stage.log` is only a fallback for when no path has been set. (Until
1.0.0.15 the function ignored the handed path and wrote to `E:` only, which is why the LocalState
log showed nothing but the host's own `[SurrealUWP]` lines.)

### Reading the log without touching the console

Device Portal on this console needs no authentication, so `uwp/portal.py` reads the files
directly (the portal wants the full package name, not the family name):

    python uwp/portal.py packages Surreal            # full names of installed builds
    python uwp/portal.py get <fullname> LocalState/surreal-uwp.log
    python uwp/portal.py ls  <fullname> LocalState

The same file is reachable at
`Q:\Users\UserMgr0\AppData\Local\Packages\SurrealUWP.Spike_9k9pntrdg00cg\LocalState` from a
network share. The portal serves package listings and the file API anonymously; only installs over
its REST API need credentials, so deploys still go through `WinAppDeployCmd`.
### Console menu

Menu/Start opens an engine-drawn overlay (`DrawConsoleMenuOverlay`, called from `PostRender`)
because a second top-level widget window cannot exist in an AppContainer. The world is paused
behind it through `Level.Pauser` plus `SetPause`, and the pad is released on open so a held button
cannot stay down.

- Root page: Resume, New game, Save game, Load game, Settings, Quit to dashboard. The boot
  flyover is a cutscene with no player control, so New game is the only route into gameplay.
- New game asks for a difficulty first (Easy, Medium, Hard, Unreal - `GameInfo.Difficulty` 0..3).
  The choice is remembered in `[SurrealConsole] Difficulty` and travels as `?difficulty=N` on the
  map URL, so the game has it while the level starts, before any pawn is spawned.
- Save page: eight fixed slots, labelled with the map each one holds, A overwrites. Load page: only
  the slots that exist. Both drive the same engine paths the desktop widget menu uses
  (`SaveGameToSlot`, `LoadFromSaveFile` + `PossessSavedPlayer`) and saves land in the engine's save
  folder next to the game, so a console save and a desktop save are the same file.
- Settings page: brightness, HUD scale, field of view, stick deadzone, vibration, look
  inversion, look sensitivity, auto aim, auto weapon switch, crosshair, music volume, sound
  volume, back.
  Left/right adjusts, A toggles the switches, B goes back a page, up/down wrap.
- The overlay is titled SURREAL X and lays itself out from the canvas height
  (`ViewportHeight / Canvas.uiscale`). Raising the HUD scale shrinks that space, so the list
  scrolls to keep the highlight on screen and the hint line says which rows are showing
  ("4-11 of 13") instead of the page running off the bottom.
- Start closes the menu and resumes from either page; on the root page B does the same. Closing
  ignores the pad for 0.3 s so the press that closed the menu does not act in game.

Sensitivity and auto aim are the game's own settings, so the menu cannot disagree with the rest of
the engine: sensitivity is `PlayerPawn.MouseSensitivity` with 5 as the 1x point (the pad's look rate
is scaled by it) and auto aim is `PlayerPawn.MyAutoAim`. Both persist in `User.ini` under
`[Engine.PlayerPawn]`, the keys `UPlayerPawn::LoadProperties` reads.

Look inversion is ours, `[SurrealConsole] InvertLook`, default off. `PlayerPawn.bInvertMouse` is the
setting the game's own options screen writes, but this install's look code does not consume it -
the toggle did nothing until the engine started negating `aLookUp` itself in
`ApplyGamepadGameplay`.

Brightness is `UClient.Brightness` (`[Engine.SurrealClient] Brightness` in `Unreal.ini`, 0..1 with
0.5 neutral) - the same value Unreal's own video options write. `RenderSubsystem` copies it onto the
render device every frame and D3D11 turns it into a gamma correction, so the slider is all that was
missing. HUD scale multiplies `Canvas.uiscale` (`[SurrealConsole] HudScale`, 1.4 was the hardcoded
value before), which drives the HUD, the log text and this menu together; the overlay therefore
reads it back (`RenderSubsystem::GetUICanvasScale`) to work out how many rows fit. Field of view writes
`PlayerPawn.DefaultFOV` plus the `[Engine.PlayerPawn] MainFOV` key `UPlayerPawn::LoadProperties`
reads, so the rifle scope and view triggers keep zooming from the new base instead of being
overridden. Stick deadzone replaces the fixed 0.22 radial deadzone (`[SurrealConsole] Deadzone`).

Auto weapon switch clears `Pawn.bNeverSwitchOnPickup`, the game's own `travel` flag, so pickups
stop switching weapons and the choice survives level changes. Crosshair off parks `HUD.Crosshair`
at 6, which `UnrealHUD.DrawCrossHair` treats as "draw nothing" (it returns for any value above 5);
the last style between 0 and 5 is remembered and restored when it is turned back on. Both are
written every frame because travel and save loads create a new pawn and HUD.

Vibration (0-10, 0 off) drives the pad through `SurrealSetUwpVibration`, which the UWP backend
implements next to the pad object it already polls. Each event feeds it: every shot (the
weapon's own fire sound, caught in `PlaySound`, so a held trigger only rumbles when it actually
fires something), charging (the Dispersion Pistol's `AltFiring` state holds a hum until the
bolt is released), taking damage (scaled by the health lost that frame), landing, and any view
shake the game asks for. Landing is read from the physics (falling, then back on the ground,
scaled by the speed the fall reached) because nothing in Unreal Gold's script sets
`Pawn.bJustLanded`. The view shake is `PlayerPawn.ShakeView`, which sets `shakemag`/`shaketimer`
and is what the intro's ship, explosions, weapon recoil and landing all use; the engine tracks
that timer and decays it itself, so the pad cannot be left humming. Windows.Gaming.Input exposes only the two grip motors on an Xbox
pad, so recoil is not trigger-local. The engine writes the motors only when the value changes,
and the backend zeroes them when the pad detaches and when the window is destroyed - the pad
otherwise keeps its last speed. Vibration is persisted in `[SurrealConsole] Vibration`.

Volumes are ours: `[SurrealConsole]` `MusicVolume` and `SoundVolume`, stored 0..255 and displayed
as 0..10. Both go through the engine's own paths (`USurrealAudioDevice::SetInstantMusicVolume` /
`SetInstantSoundVolume`), which scale the music stream and every sound effect.

### Audio (XAudio2)

The console build compiles `Audio/AudioPlayer` - the platform neutral software mixer - and gives it
an XAudio2 sink instead of WASAPI (`Audio/XAudio2/XAudio2AudioPlayer.cpp`). Everything above the
sink is the desktop code, so the decoders (MP3/FLAC/OGG/WAV), 3D distance gain, panning, doppler and
the volume model behave exactly as they do on desktop. `AudioDevice::Create` returns
`AudioPlayerDevice` on the console for that reason; `NullAudioDevice` is no longer selected.

The contract is a single method: `AudioMixerSource` pulls `ReadSamples(float*, count)` of 48 kHz
stereo interleaved floats. The sink keeps four 512-frame buffers (~11 ms each) submitted on one
`IXAudio2SourceVoice`; a small thread refills a buffer whenever fewer than four are queued, and the
slot it reuses has already been played because submissions and slots advance in the same ring
order. `AudioPlayerDevice` still computes distance gain, pan and pitch and hands those to the mixer;
the sink only copies samples to the hardware.

Failure is non-fatal by design: if `XAudio2Create`, `CreateMasteringVoice` or `CreateSourceVoice`
fails, the player logs the HRESULT and returns, and the game keeps running silently instead of dying
at startup - `AudioDevice::Create` runs before the first frame. A working start logs
`XAudio2: output started at 48000 Hz, 4 x 512 frames`; `xaudio2.lib` is linked in
`uwp/build-engine-uwp.sh`, which also adds the sink to the TU list because the project's CMake lists
do not know about it.

### Crosshair and aim (open issue)

The HUD is laid out from `viewport->ViewportWidth()/Height()`, which `UpdateGameLoop` sets to
`window->GetPixelWidth()/Height()` every frame, so the canvas and the 1920x1080 swapchain agree and
the crosshair is drawn at the render centre. Reported symptom after 1.0.0.28: shots land slightly
down and right of the crosshair. A once-a-second `crosshair diag` line in `RenderCanvas::PostRender`
measured this on 1.0.0.30/31 (it has since been removed, together with the aim experiments below):

```
crosshair diag: viewport WxH clip WxH uiscale S fov F pawnRot P,Y viewRot P,Y camRot P,Y eye E/B camdz D camLoc X,Y,Z
```

Measured on 1.0.0.30: viewport 1920x1080, clip 719x404, uiscale 2.66875, so the crosshair is drawn at
(959, 539) of the render target - dead centre. That rules the HUD out. The first version of the line
logged `CameraActor`, which is only the view target and equals the pawn, so it said nothing: the
values that matter are `ViewRotation` (what the weapon aims with), `CameraRotation`/`CameraLocation`
(what is drawn) and `EyeHeight` (where the muzzle starts).

Measured on 1.0.0.31: `viewRot` and `camRot` are identical every sample, and `camdz` equals
`eye` (23), so the crosshair ray is exactly the camera ray and the HUD is not at fault. What is
left comes from the weapon: a shot starts at `Location + EyeHeight + FireOffset` in view axes
(`12,8,-15` for the Dispersion Pistol) while the camera sits at `Location + EyeHeight`, and this
install fires along the view from there instead of converging on the crosshair.

Checked against the original GOG release of Unreal Gold on PC - not any of our builds - and the same
offset is there, so a shot starting from `FireOffset` rather than the crosshair is a bug in the game
itself, not in this port, and nothing here needs changing. The two aiming experiments above stay
reverted.

**Found in 1.0.0.46 - alt fire stalls with an empty Dispersion Pistol.** The stored statements from
1.0.0.45 show the cycle: `AltFiring#0: if (AmmoType.UseAmmo(1))` fails, `AltFiring#6: GotoState(Idle)`,
then `Idle#1` sees `AmmoType.AmmoAmount <= 0`, `Idle#5` sees `bAltFire != 0` and `Idle#6: AltFire(0)`
takes the Dispersion Pistol straight back to `AltFiring`. `DispersionPistol.AltFire` goes to
`AltFiring` without checking ammo, so with the trigger held and no ammo the two states bounce
inside one tick, and the ammo `SetTimer` that recharges the pistol (`DefaultAmmo`, auto state
`Idle2`, one round per 1.1 s) never gets to fire. `Frame` now counts state changes per actor tick
(reset in `UActor::Tick`) and yields after 32, so the cycle cannot spend the tick; the pistol then
recharges normally and charging works again.

**History of the stall - alt fire still stalled before that.** With the VM yielding instead of spinning, the hard
freeze became a series of stalls, all in `DispersionPistol0.AltFiring`. Measured on 1.0.0.44: each
hit burned 500k statements and the game loop logged the matching frame as 780 ms, with the same
ring every time - `at statement 7/12 after 500000, last statements: 0 1 2 3 5 6 0 6` - so the state
code is being re-entered from its own start roughly every eight statements, without the
`Sleep(2.0 + 0.6 * PowerLevel)` in its `Begin` label ever suspending. 1.0.0.45 logs the last eight
statements with their disassembly and function name, and lowers the budget to 100k (about 150 ms a
yield instead of 780 ms) while the loop is still being found.

**Reverted in 1.0.0.38 - firing is stock Unreal Gold again.** Two attempts were removed:
zeroing the player weapon's `FireOffset` every frame (accurate aim, but the shot then visibly
started at the eye, in the middle of the screen), and moving the spawned ammo from the eye to the
barrel while re-aiming it at the crosshair. The second one hung the game on Dispersion Pistol alt
fire - the log filled with `Too many VM instructions executed in a single tick` - because it called
`Trace`, which runs script events, from inside the native `Actor.Spawn` while the VM was still
evaluating the expression that asked for the spawn. Queuing the shot in `Spawn` and moving it after
`Level->Tick` (before `PlayerCalcView`, so no frame is drawn at the eye) is the right shape for a
future attempt, and needs testing with alt fire as well as primary.

Facts worth keeping for that work: the shot actor is `DispersionAmmo`, spawned at the eye at
1300 units/s, owned by neither the pawn nor the weapon, so ownership cannot identify a shot - what
identifies it is leaving the eye at speed along the view.

### Controller input

Xbox buttons never appear in `CoreWindow` key state, so `UwpDisplayWindow::UpdateGamepad` polls
`Windows.Gaming.Input.Gamepad` once per frame and pushes one plain-data snapshot to the engine
(`SurrealSetUwpGamepad`), which `ConsoleGamepad::Poll` turns into the designed
`ConsoleGamepadState`.

`PollInput()` (gamepad read plus key-edge synthesis for the widget layer) is driven from
`UwpDisplayBackend::ProcessEvents` and `RunLoop`. This matters because nothing else calls the
window's `Update()` on the console: the engine pumps the backend and the backend pumps the
dispatcher, so an input poll that only lives in `Update()` never runs and the game receives no
input at all - which is exactly what happened before `PollInput` existed.

On the console the pad path is the **only** input source. The shell also synthesises keyboard
events for gamepad input (A arrives as Enter, B as Escape), and forwarding those delivered
every button twice: an A press both jumped and used the translator sitting in the first inventory
slot, and the stick's own keys arrived alongside the analog axes. Those edges are still logged as
`kbd: vk 0x.. (not forwarded)` but no longer reach the engine (`#if !defined(SURREAL_CONSOLE)`
guards the forward). A physical keyboard on a console would need its own path again.

`ApplyGamepadGameplay` consumes that state directly, so the designed mapping applies unchanged:
**A -> jump** (`IK_Space`), **B -> duck** (`IK_C`), **X or right trigger -> fire**
(`IK_LeftMouse`, right trigger past 30/255 as in the XInput threshold), **left trigger -> alt fire**
(`IK_MiddleMouse`, which starts the charge through the binding), **LB/RB -> previous/next weapon**
(`IK_MouseWheelUp`/`Down`), **D-pad left/right -> inventory**
(`IK_LeftBracket`/`RightBracket`), **Y -> use item** (`IK_Enter`), **View -> translator**
(`IK_F2`).

The left stick writes `aStrafe`/`aForward` scaled to 6000 and clamps horizontal speed to
450 uu/s, so stick position is speed. The right stick writes `aTurn`/`aLookUp` (x4000/x5000).

Both sticks go through one **radial** dead zone of 0.22 (`ApplyRadialDeadzone`), not a per-axis
one: the engine turns a fixed rate per axis and moves at a speed set by each axis, so a per-axis
dead zone made a diagonal push stronger than the same deflection straight ahead, and the dead
region a square instead of a circle. Menu navigation still reads the raw stick values, so d-pad
style direction detection is unaffected by the rescale.

The shell closes a UWP app that ignores a back request, which is how a stray B press ended a session,
so `AppView::SetWindow` claims `SystemNavigationManager::BackRequested` and marks it handled.

### Reading the engine log after a hard kill

`SE-Log-LastRun.txt` is only written when the engine shuts down, so a terminated process leaves it
stale. Every `LogMessage` line is therefore also appended to the stage log as `log: ...`, and the end
of the game loop writes `stage: game loop exited`. If the stage log ends at `stage: entering game
loop` with no `game loop exited`, nothing in the engine exited: the process was killed from outside.

### Deploying to the console

`uwp/make-layout.ps1` refreshes the layout from `uwp/out/SurrealUWP.exe`, then
`uwp/make-msix.ps1` packs and signs `uwp/msix/SurrealX.msix` with a self-signed
`CN=SurrealUWPDev` certificate (exported as `uwp/msix/SurrealUWPDev.cer`). Deploy with:

    WinAppDeployCmd install -file ...\uwp\msix\SurrealX.msix -ip <console> -pin <pin>

The PIN comes from Dev Home -> Show Visual Studio Pin; pairing is remembered afterwards, so
later deploys need only `-ip`. The console lists the package as
`SurrealUWP.Spike_<version>_x64__9k9pntrdg00cg`. Device Portal (`https://<console>:11443`)
serves package listings anonymously, but installing over its REST API returns 403 without
credentials, so the PIN path is the one that works here.

Verified on hardware: the spike activates, takes a full-screen CoreWindow, creates the
flip-model swapchain and clears it (the blue full-screen frame). The engine is not wired into
that host yet.

## Console menu (Start replaces Unreal's UMenu)

Pressing **Start/Escape** opens the console menu instead of Unreal's own
`UMenu.UMenuRootWindow`. On desktop that is the widget `UI/ConsoleMenu/ConsoleMenuWindow`; on the
console it is an overlay drawn into the game frame by `Engine::DrawConsoleMenuOverlay` (items,
highlight and pause handling in `OpenConsoleOverlay` / `UpdateConsoleOverlay`). A second top-level
window cannot exist in an AppContainer - and constructing that widget window also created a second
D3D11 device over the same CoreWindow and took over the input target, which is why pressing Start
paused the game, showed nothing, and left the pad dead afterwards.

- `Engine::OnWindowKeyDown` intercepts `IK_Escape` before `InputEvent` reaches
  UnrealScript, so `bShowMenu` is never set and UMenu is never created. Works in the
  entry map (flyover) as well as during play.
- The menu is a **top-level SurrealWidgets window** run via a nested
  `DisplayWindow::RunLoop()`, the same machinery the engine launcher and error dialogs
  use. The game is frozen while it is up, and RESUME returns to the paused state that
  was active before it opened.
- Two earlier attempts failed and their approaches should not be repeated:
  1. A child `Widget` overlaid on `GameWindow` — `GameWindow` never paints child widgets
     (`OnPaint` was never called), and the path threw, surfacing as the engine's crash
     report dialog.
  2. Drawing into the shared `UCanvas` from `UPlayerPawnExt::PreRenderWindows` — did not
     render, and left the frame flat grey.
- Boot flow: the frontend has **no launcher menu** — no NEW GAME, no chapter list. It
  boots the game immediately with `--gamedir --url=Unreal.unr --noentrymap`, so the intro
  flyover plays and Unreal's own entry map (UMenu, the "chapter select" screen) is never loaded,
  and the app exits when the engine exits. That makes EXIT TO DASHBOARD leave the game
  entirely, which is the behaviour an Xbox title is expected to have.

### Menu contents

| Item | What it does |
| --- | --- |
| RESUME | Only shown while a level is loaded; closes the menu and unpauses |
| NEW GAME | `ClientTravel` to `[user] URL StartMap`, default `Vortex2.unr` (the campaign's first level) |
| SAVE GAME | Sub-page listing every existing slot (overwrite) plus `NEW SAVE` on the next free slot; `OnSaveRequested` saves and returns to the main page, so the menu stays open and the game stays paused |
| LOAD GAME | Sub-page listing `Save<N>.<ext>` files in the engine's save folder, with the map name from `[user] SaveGame MapName<N>`; loads via `LoadFromSaveFile("?load=N")` + `PossessSavedPlayer()` |
| SETTINGS | Sub-page: music volume (`USurrealAudioDevice::SetInstantMusicVolume`) and mouse sensitivity (the game's own `Engine.PlayerPawn` setting), applied live, `Left`/`Right` to adjust |
| EXIT TO DASHBOARD | Quits the engine; the frontend is waiting on the process and then exits too |

Navigation: `Up`/`Down` select, `Enter` confirms, `Escape` goes back (or resumes from the
main page), mouse click also works. Settings persist in the game's `SE-User.ini`.

Opening the menu pauses the level through `LevelInfo.Pauser`, which the frame loop mirrors
into `m_GamePaused`. That is the UE1 pause: `ULevel::Tick(elapsed, paused)` then ticks only
`bAlwaysTick` actors, so gameplay, AI and scripted light/animation actors freeze while
rendering and music continue; ambient looping sounds stop updating because the audio device
gates them on an empty `Pauser`. Setting `m_GamePaused` directly did nothing - the mirror
reset it on the next frame, which is why the menu never actually paused the game.
While paused, `ReleaseGamepadGameplay()` zeroes the written axes and emits releases for every
held pad button: `UpdateInput` returns into the menu before the gameplay hook runs, so
otherwise a button held as the menu opened would resume firing when it closed. Closing the
menu also arms a 0.3s `padInputDelay` and seeds every button state from the live pad, because
the menu's confirm/back (A/B) are the game's jump/crouch: without that, the press that closed
the menu fired as a jump or crouch the moment play resumed.

### Things that were fixed here, so they are not re-introduced

- **Keys not reaching the menu.** Two separate causes: `Win32DisplayWindow::Activate()`
  only called `SetFocus()`, which does not move the foreground window — Windows kept
  sending keys to the fullscreen game window; and key dispatch went through
  `FocusWidget`, which nothing had set. Now `Activate()` also calls
  `SetForegroundWindow()`, the menu handles keys in its own `OnWindowKeyDown`, and the
  game window gets focus back when the menu closes.
- **Menu going black after the first key.** `Repaint()` paints straight into the offscreen
  canvas, which is only valid inside a paint message. The menu uses `Update()`
  (invalidate → WM_PAINT) instead.
- **New Game loading the wrong level / not loading.** The map comparison kept the `.unr`
  extension, so `Dig.unr` never matched a `GetMaps()` stem; and the first playable level
  of Unreal is `Vortex2`, not `Dig`.
- **Boot crash (access violation reading 0x0).** The saved music volume was applied
  before `audiodev->InitDevice()`; the audio device does not exist until then.

- **Inventory lost on the map switch that follows a load.** Upstream Surreal never carries a
  saved pawn's items into the next map (`Docs/Status.md` lists it). The engine now keeps its own
  serialised copy of the player's inventory at every relative map switch and re-applies it when
  the next map arrives with a player but no items — before `AcceptInventory`, so the game's
  `TravelPreAccept` -> `GiveTo` -> `AddInventory` rebuild still runs for every item. It is skipped
  for `TRAVEL_Absolute` switches (New Game, level restart), which intentionally carry nothing.
  Log lines: `Travel: engine kept N inventory object(s) for the next map`,
  `Travel: travel string for Player carries N inventory object(s)`, and on a restore
  `Travel: next map arrived without items - restored N inventory object(s)`.

### Gamepad

`UI/ConsoleMenu/ConsoleGamepad` polls XInput pad 0 once per frame from the engine
loop; nothing in SurrealEngine supported a gamepad before this.

In the menu: D-pad / left stick navigate (with hold-to-repeat), `A` confirms, `B` and
`Start` go back, plus the keyboard and mouse paths.

In game: left stick = `aStrafe`/`aForward` ±6000, right stick = `aTurn` ±4000 and
`aLookUp` ±5000, and buttons are emitted as `InputEvent` presses so the game's own
`[Engine.Input]` binds decide what they do. LB/RB emit the wheel keys this install binds to
Prev/NextWeapon (`MouseWheelUp`/`MouseWheelDown`); LB previously meant Shift-walking, which is
now unbound. D-pad left/right emit `LeftBracket`/`RightBracket` (InventoryPrevious/InventoryNext)
and Y emits `Enter` (InventoryActivate). View/Back emits `F2` (ActivateTranslator);
B stays menu-back in the shell and `C` (duck) in game, so the translator needed the
button that had no binding yet.

HUD/text size: the engine already renders the whole canvas at a virtual resolution and
multiplies every primitive by `Canvas.uiscale`, but that scale was integer and truncated to
1x at 1080p (`(1080 + 384) / 768`), so the HUD was drawn at raw pixel size on a TV. It is a
float now and carries a 1.4x lift (`RenderCanvas.cpp`, `hudScale`). Because it is the canvas
scale, HUD, log text and the canvas-drawn game menus all scale together. Bitmap fonts scale
nearest-neighbour at 1.4x, so glyphs can look slightly uneven; 1.5 or 2.0 is cleaner if you
want it larger. Alt fire emits `IK_MiddleMouse` (`User.ini`: `MiddleMouse=AltFire`). Writing `Pawn.bAltFire`
directly was tried and starts nothing: the binding also runs the `AltFire` exec function, and that
call is what puts the weapon into its alt/charge state.

Known quirk: holding alt makes the game call `Weapon.AltFire` a second time a frame later (logged:
a mouse click gives pawn + weapon `AltFire`; a held trigger adds a weapon `AltFire` in
`ShootLoad`). On the Dispersion Pistol that extra call plays a normal shot before the charge.
Dropping the extra call in the VM was tried and parked the weapon in a state it never left, so the
emit stays a plain key press for now. Run speed is `maxSpeed = 450` instead of `GroundSpeed` 400 - the physics cap lives
in `UActor::PhysWalking`, so it is scaled there via `Engine::movementSpeedScale`, not by writing
`Pawn.GroundSpeed`, which the game's own movement code resets.

The left stick bounds **velocity**, it does not scale the axis. UE1's physics
(`UActor::ApplyMovementAcceleration`) accelerates toward `GroundSpeed` and only sheds
speed through friction when `Acceleration` is zero, so a smaller `aForward` just ramps
back to full speed: easing the stick back did nothing until it was centred, then you
stopped. So movement keeps the axes proportional to the stick (direction) and clamps horizontal
velocity to `400 * tilt` (speed) each frame `(speedPoints`/`axisPoints` are gone; `maxSpeed` is the only
number). Tilt now means speed in both directions. Dodges are clipped by the same clamp,
which is the trade-off.

Those numbers are **measured, not guessed** (the first guesses were ~15% of walk speed
and ~10°/s of turn). Holding each value for 1s in `Dig.unr` and reading the pawn back:

| Axis value held 1s | Result |
| --- | --- |
| `aForward` 300 / 1000 / 5000 | 59 / 212 / 368 uu/s moved, against `GroundSpeed` 400 |
| `aTurn` 400 / 4000 | ~10°/s / ~168°/s yaw |
| `aLookUp` 300 / 3000 | ~12°/s / ~99°/s pitch — in **`ViewRotation`**, not `Rotation` |

The pitch measurement is the trap worth remembering: reading `Rotation().Pitch` shows 0
the whole time (body pitch lags at 3072 while the camera is at 18000), so an earlier
probe wrongly concluded pitch was broken. The camera uses `ViewRotation`.

If left/right yaw or up/down pitch ever comes out inverted, flip the sign on those two
lines; the sign has not been checked against a rendered frame.

| Pad | Event | This install's bind |
| --- | --- | --- |
| A | `IK_Space` | Jump |
| RT or X | `IK_LeftMouse` | Fire |
| LT | `IK_MiddleMouse` | AltFire |
| LB | `IK_Shift` | Walking |
| B | `IK_C` | Duck |
| Start / Back | console menu | — |

Sticks only write while deflected and are zeroed once they recentre, so keyboard and
mouse input keep working and the player cannot end up walking on their own.

**UWP caveat:** XInput is compiled out for `WINAPI_FAMILY_APP`; the Xbox build needs
the same `ConsoleGamepad` interface backed by `Windows.Gaming.Input` (async init, then
`Gamepad::Gamepads`). Everything above the poller is platform neutral.

## Remaining work (the last gate item: intro map in UWP)

1. **UWP `DisplayWindow` backend** in SurrealWidgets. `Widget` creates its window through
   `DisplayWindow::Create(...)`, which dispatches to the Win32 backend. A UWP backend wraps
   `CoreWindow` and implements the ~40 virtuals of the `DisplayWindow` interface, returning a
   native handle that `D3D11RenderDevice` can detect as a CoreWindow.
2. **Build the engine for UWP**: exclude `SurrealWidgets`' Win32 backend, drop the Vulkan path
   (D3D11 only), replace Win32 file I/O with `ApplicationData`/packaged paths, replace OpenAL
   with XAudio2, package `SurrealVideo.dll` (loaded with `LoadPackagedLibrary`).
3. **Run the game**: `GameApp::main` with a packaged content folder instead of a CLI path;
   pre-seed `Settings.json` with `RenderDevice.Type = "D3D11"` (the default is Vulkan, which
   does not exist on UWP).
4. **Then** the payoff: 16:9 FOV, HUD scaling, 4K output, gamepad mapping.

## Layout

- `src/SurrealEngine/` — upstream Surreal Engine (base `4e693679`) plus the Surreal X changes
- `dist/` — the signed package published with each release
- `docs/images/` — the screenshots referenced in this file
- `build/` — desktop engine build (VS 2022 generator), not tracked
- `uwp/src` — UWP host: `App.h/.cpp`, `main.cpp`, `factory.cpp`
- `uwp/generated` — C++/WinRT projection (340 headers)
- `uwp/build.sh` — direct-MSVC build, no vcvars
- `uwp/AppxManifest.xml`, `uwp/layout` — package definition and installed layout
- `scripts/` — `launch-uwp.ps1`, `grab_window*.ps1`, `capture_screen.ps1`,
  `dump_windows.ps1`, `downscale.ps1`
- `logs/` — build logs, engine log, screenshots (local only, not tracked)

## Commands

    bash uwp/build-engine-uwp.sh
    powershell -File uwp/make-layout.ps1
    powershell -File uwp/make-msix.ps1
    # install on a console in Developer Mode
    WinAppDeployCmd.exe install -file uwp\msix\SurrealX.msix -ip <console-ip>
    # desktop spike build (HWND window, no package)
    bash uwp/build.sh

## Tessellation (withdrawn)

A hull/domain shader pair split walls and floors near the camera into patches and displaced every
vertex along the surface normal by the pack's height map, with the offset centred on the pack's mean
height and faded to zero at each surface's own UV edges so neighbouring surfaces could not crack
apart. The code is still in the renderer (`Scene.tesc`, `Scene.tese`, `DrawComplexSurface`),
but nothing switches it on any more.

It was withdrawn after the hardware results. With the row on, the level's walls stopped being drawn
altogether: the skybox and a handful of surfaces survived, with black backfaces where the walls had
been. Five attempts each removed a real defect - stage state leaking into the 2D pass, batches that
never filled the pack-light block being marked tessellated, a domain shader reading the diffuse map
instead of the height map at t5, a NaN normal on degenerate triangles, and missing near clipping
while the scene rasterizer runs with depth clipping disabled - and each still left the level
incomplete. Without any way to see the result while changing it, further guesses cost more than they
were worth.

If it is picked up again, the safer shape is subdivision on the CPU while the surfaces are queued:
no new pipeline stages, no state to leak between passes, and the height sample comes from the mip
already loaded in memory. The cost is vertex count, so it needs a distance gate and a hard budget per
frame. That is what 1.1.14-1.1.17 did, and it was withdrawn too - see below.

## Geometry relief (CPU subdivision, 1.1.14)

`SurrealConsole/GeometryRelief`, off by default, one settings row. Implemented in
`D3D11RenderDevice::DrawSubdividedSurfaceFaces`, called from `DrawComplexSurfaceFaces` before the
plain polygon is written, with `WriteSurfaceVertex` shared by both paths so the subdivided vertices
carry exactly the texture, lightmap, macro, detail and fog coordinates the old ones did.

What it does, per surface, in the order the code does it:

1. Refuses everything it cannot do safely: no pack height map, `Relief intensity` at zero,
   the surface behind the camera or past the distance gate, more than 32 border edges, or not
   enough of the frame's vertex budget left.
2. Reads the decoded height mip (`UTexture::HeightMipmaps[0]`) through a small CPU sampler for
   BC1 and BC2 (red channel of the RGB565 block), BC4, BC5 (first channel), BC3 (alpha) and
   BGRA8. Heights are sampled bilinearly at the same u,v the pixel shader uses, wrapped so tiling
   textures tile their heights too, through the same `saturate((h - 0.2) * 1.7)` curve and the
   same 0.52 mean.
3. Takes the polygon's plane normal from its first three vertices and flips it towards the camera,
   so the relief stands out of the wall.
4. Builds the polygon's border as inner half planes in a 2D frame on that plane. For a convex
   polygon the distance to the border is the smallest of those half-plane distances, so the fade
   costs one dot product per edge per vertex, and a displaced edge cannot tear away from the
   surface next to it.
5. Subdivides each triangle of the fan into a triangular grid, one level for the whole surface
   (a level per triangle would put T-junctions along the fan's inner edges). The level comes from
   the surface's longest edge and the distance to it: `ceil(longest / clamp(distance * 0.06, 48,
   128))`, clamped to 1-6 and then reduced until the surface fits 2048 vertices.
6. Displaces each vertex by `height * depth * fade`, `depth = 2 + 10 * relief` world units (0-12),
   and writes it with the plane normal in `AttrNormal`.

1.1.16 was correct geometry but the wrong scale: with four levels a triangle spans 30-40 units, so
the map's bricks averaged into its large-scale gradient and every wall bowed like a hilly golf green.
1.1.17 takes the spacing from the texture (`UScale` is the texture's size in world units, so 2.5
texels per vertex), raises the level cap to 24 and the surface cap to 3072, subtracts each surface's
own mean height so a wall cannot bow as a whole, and cuts the depth to `0.5 + 2.5 x relief`.

The first hardware run (1.1.14) did nothing at all, for three reasons, all of them fixed in 1.1.15:

- the pack's height maps are BC1/DXT1, not the BC4 single channel these packs usually use, so every
  surface was refused by the CPU decoder - the log said so once
  (`geometry relief needs an 8-bit height map, this pack uses BC1`);
- the depth was capped at 2 units, about a fiftieth of a wall: below what a pixel can show;
- and the level's lighting is baked into the lightmap, so a displaced vertex adds no shading of its
  own. What does read is the silhouette, and the facet tilt the pixel shader's screen-space
  derivative frame picks up when the relief is deep enough to slope.

The `centroidView.z <= 0` early-out was also removed in 1.1.15. It encoded an assumption about which
way the view matrix points; if wrong it would silently refuse every surface, and it only ever saved
work on geometry the rasterizer culls anyway.

1.1.15 then tore the level apart: long stretched triangles spanning the room, texture smeared along
them. The vertex writes used `vptr + base + offset`, but `vptr` is already `SceneVertices + vpos` and
`base` counts `vpos` again, so every vertex of every surface after the first in a ring buffer landed
`vpos` entries past the indices that referenced it - on stale vertices, and near the end of the buffer
past its end. `base` is the absolute number only for the index values. 1.1.16 addresses vertices
relative to `vptr`, which is what the plain path always did. The lesson is the same one the
tessellation work kept teaching: geometry that is off by one vertex index looks like a rendering
failure and tells you nothing about where the arithmetic went wrong.

Accounting and limits:

- `PackSubdivisionBudget` (32768 vertices per frame, ini `GeometryReliefBudget`) is checked before
  anything is written; a surface over budget falls back to its plain polygon for that frame, so the
  worst case is less relief, never a missing surface and never a stalled frame.
- `PackSubdivisionDistance` (1500 units, ini `GeometryReliefDistance`) gates on the polygon's
  centroid in view space.
- Counters reset in `Lock()` each frame and are reported in the existing 240-frame statistics line
  (`relief N verts on M surfaces, K skipped`), plus a one-time `geometry relief active` line with
  the level count, depth, budget and gate. Those two lines are what to read after the first launch.

Known limits of this version: the per-frame budget is spent in draw order, so with a very heavy
frame the relief can differ between neighbouring surfaces (subtle at a one-unit depth, but real);
subdivision happens every frame rather than being cached per surface, which is why the budget has
to exist at all; and displacement is along the polygon normal, so a surface whose neighbours are
trimmed from different planes can show a hairline at the border fade.


## Geometry relief (withdrawn)

1.1.14-1.1.17 subdivided level surfaces on the CPU and displaced the new vertices along the polygon
normal by the pack's height map, sampled from the decoded mip. `GeometryRelief` was its own settings
row, off by default. It is withdrawn in 1.1.18: the row, the ini key and `ApplyGeometryRelief` are
gone, and `PackSubdivision` stays false. The renderer code remains (`DrawSubdividedSurfaceFaces`,
`PackHeightSampler` with BC1/BC2/BC4/BC5/BC3-alpha/BGRA8 decoding, the per-surface border fade, the
budget and gate) because the accounting is sound and it may be a starting point later.

Four hardware runs, four different defects, in the order they appeared:

1. **Nothing at all** (1.1.14). The pack's height maps are DXT1, and the CPU sampler only decoded
   BC4/BC5/BC3-alpha/BGRA8, so every surface was refused. The one-shot log line named the format,
   which is the only reason this was diagnosable from the sofa.
2. **The level torn apart** (1.1.15). Vertices were written at `vptr + base + offset` while `vptr`
   already points at the surface's reserved slot and `base` counts `vpos` again, so surfaces after the
   first wrote past their own indices onto stale or out-of-range vertices. Long stretched triangles
   spanning rooms, texture smeared along them.
3. **A hilly golf green** (1.1.16). Geometry correct, scale wrong: four levels left 30-40 unit
   triangles, so the map's bricks averaged into its large-scale gradient and every wall bowed.
4. **Uneven and unconvincing** (1.1.17). Spacing taken from the texture (2.5 texels), per-surface mean
   subtracted, depth cut to `0.5 + 2.5 x relief`. Walls still swelled unevenly and some bent inward.

The reasons it cannot be tuned into shape, which is why it is withdrawn rather than fixed again:

- The maps were authored for a shader that shades a brick face. Their gradients encode shading, not a
  measured surface, so displacing vertices by them turns lighting into lumps.
- Brick-scale geometry needs a vertex every unit or two; the shared 16k-vertex ring buffer, refilled
  every frame, allows a vertex every ~10 units on a 256-unit wall. Everything finer is averaged away.
- Each surface is displaced on its own: its own mean, its own border fade, its own normal sign. Two
  surfaces that meet do not agree, which reads as walls bending in inconsistent directions.
- Unreal's level lighting is baked into the lightmap, so displaced vertices add no shading. The only
  cues are silhouette and the facet tilt picked up by the pixel shader's derivative frame.

If this is ever revisited it needs its own static vertex buffers per surface (built once, not per
frame), heights shared across neighbouring surfaces instead of per-surface means, and an acceptance
that the pack's maps are shading data - the result would still be a subtle unevenness, not carved
bricks. The per-pixel relief the pack was made for is unaffected and remains the shipped look.

## Live level lighting (1.1.19)

`Settings > Lighting`, `SurrealConsole/DynamicLighting`, off by default. When on, `DrawComplexSurface`
sets flag 2048 on lightmapped level surfaces and clears flag 1, so the shader takes the live branch
instead of the lightmap multiply: zone ambient (from `hsbtorgb` of the zone's ambient hue, saturation
and brightness, handed over in `SurfaceInfo::Ambient`) plus every light in the surface's list, each
`GetLightColor` x `LightDistanceFalloff` x n.l - the same inputs `LightmapBuilder` bakes. `VisibleNode`
now runs the light query for every level surface when the mode is on, not only for surfaces with a
normal map.

Per-frame shadow maps for every light were ruled out: a point light is six depth passes and Unreal
rooms carry ten to twenty lights in view, on a renderer already submitting a draw call per surface
batch.

## Per-light shadow cubes (1.1.20)

`Engine::UpdateLevelShadows` runs at the top of `DrawScene`. On the first frame after a level change
with live lighting on, it collects every light actor (brightness and radius above zero), sorts by
brightness x radius^2, and for the top 32 calls `BeginShadowLight` / `AddShadowCaster` /
`EndShadowLight`. `CollectShadowCasters` walks the BSP once per light, keeps the nodes whose
`model->Bounds[RenderBound]` box is within the light radius, and submits each polygon's world points
(from `model->Vertices`/`Points`, so movers are excluded).

The renderer keeps 32 cubes of six 128x128 faces in one `R32_TYPELESS` array (12 MB), a depth view per
slice, a comparison sampler, and a `Shadow.vert` that writes clip x/y from the face basis and
`(axis - near) * far / (far - near)` as z with `w = axis`. Depth is therefore linear in the distance
along the face axis, which is what the fragment shader recomputes for its comparison. Face selection
is by dominant axis in both places, with the same basis table (`ShadowFaceDirection`/`Right`/`Up` in
`D3D11RenderDevice.cpp`, inlined in `Scene.frag`); the tile orientation of a face only has to agree
between the two, so the axis signs cannot desync the lookup.

`DrawComplexSurface` sets `Shadow[i].x` to the light's first slice (`index * 6`) by matching light
locations against the baked set. The fragment shader does four `SampleCmpLevelZero` taps at half-texel
offsets with a depth bias that grows with distance, and multiplies the light's contribution by their
average. Lights without a cube keep `Shadow.x = -1` and no lookup.

A light that moves more than 8 units is re-baked in place (`BeginShadowLight(location, radius, index)`),
one per frame, so a mover cannot stall a frame. The atlas is not rebuilt when the mode is switched off;
turning it off just leaves the cubes alone.

## Shadow lookup space (1.1.21)

1.1.20 sampled the shadow cubes with the direction to the light in **view space**. The cubes are baked
in world space, so the direction's dominant axis - and therefore which face tile was read - changed
as the camera turned: shadows swam with the view. The same mistake made `axis` the distance in camera
space, which is tiny for anything near the player, so `(axis - near) / (axis)` saturated to zero and
the comparison reported everything as shadowed: the room darkened as you walked into it.

1.1.21 keeps the lighting maths in view space (it is cheaper there) but does the shadow lookup with
world-space positions: `PackShadowWorld[i]` carries each light's world position and radius, and the
fragment shader uses `input.objPos`, which is the vertex position before the view transform (world
space for level geometry). The face basis, the linear depth reference and the atlas slicing are
unchanged.

## Shader verification (1.1.22)

1.1.21 crashed before the menu because `Scene.frag` referenced `input.objPos` while its pixel input
struct never declared `PixelObjPos`: the vertex stage wrote it, the pixel stage could not read it. The
D3D11 device failed to create the pixel shader and the engine aborted with "Could not init
D3D11RenderDevice". The struct now declares it.

`uwp/check-shaders.py` compiles every embedded shader offline with `fxc` (Scene.vert, Scene.frag plain
plus ALPHATEST and DEPTHCLEAR, Shadow.vert) so a shader error is caught on this machine instead of on
the console: embedded HLSL only compiles when the app starts, which is why the build was clean and the
app still could not boot.

## Shadow depth encoding (1.1.23)

The bake wrote `(axis - near) * far / ((far - near) * axis)` with `w = axis`, which resolves to
`1 - near/axis`: at a 1600 unit light radius, two surfaces 200 units apart differ by 0.005 in depth -
the same size as the bias - so the comparison passed almost everywhere and nothing ever looked
shadowed. Both ends now use linear depth, `(axis - near) / (far - near)`, so a unit of distance is
1/1600 of the range. The bias is a flat 0.0020 (about 3 world units at that radius).

The atlas was also never cleared: a new D3D11 texture holds undefined data, so a light whose cube was
never rendered into compared against garbage - typically reading as "in shadow" over its whole face.
All 192 slices are cleared to the far plane when the atlas is created, so an unrendered slice means
"nothing occludes" instead of noise.

The bake now also logs how many polygons went into all the cubes together
("Shadows: baked depth cubes for N of M lights, P polygons"), which distinguishes a bake that finds no
geometry from one whose maps are fine.

## Surface light gathering (1.1.24)

`LightSystem::CollectSurfaceLights` decided whether a light affects a polygon from the distance to the
polygon's centre alone: `|light - centre| >= lightRadius` dropped it. Level polygons are routinely
tens of metres across, so a floor with a lamp over one corner had an empty light list for the whole
polygon and fell back to the zone's ambient - which produced dark rooms with a few isolated, single
colour patches (the polygon whose centre happened to sit inside one light).

The test now uses the distance to the polygon's nearest point, `|light - centre| - surfaceRadius`,
where `surfaceRadius` is the half diagonal of the polygon's bounding box (already passed in). Lights
that only touch a polygon's edge are now in its list, and per-pixel falloff takes care of the rest -
the shader still rejects any fragment whose distance to the light exceeds the light's radius.

Note that the selection attenuation (used only for sorting the eight strongest) is computed from the
reduced distance, so a large polygon ranks its lights by how close each one gets to any part of it.

## Shadow face basis mismatch (1.1.25)

The depth pass and the lookup each picked a face by the dominant axis of the direction to the light,
then sampled that face with its own right/up axes. Five of the six agreed. The -X face did not: the
bake used right (0,-1,0), the shader used (1,0,0), so every fragment in the -X wedge of a light
projected its lookup onto an axis that is not part of that face at all. The result is a lookup that
reads an edge texel and compares against a depth belonging to some unrelated part of the level, which
reads as broad dark patches - and as light vanishing from whichever side of a lamp the player is
standing on.

Both tables are now identical, face for face (the comment above the shader's selection lists all six).

Diagnostics added in the same build: after the first light is baked, one face is copied to a staging
texture and logged as depth range and how many texels were written, and the number of surfaces that
received a shadow slice is counted (`ShadowSlicesAssigned`). A face logged as all 1.0 means the depth
pass drew nothing; a face with a real range plus zero slices means the lookup never asks for it.

## Shadows switch (1.1.26)

`Settings > Shadows` (`SurrealConsole/Shadows`, default on) turns off only the shadow lookup in live
lighting: `DrawComplexSurface` packs `-1` for every light instead of a slice, so the fragment shader
skips the cube and lights normally. The lighting itself is untouched, which makes the switch a clean
way to tell a shadow artefact from a lighting one - if a dark region survives with shadows off, the
shadows are not producing it.

The bake's own probe reported a healthy atlas in 1.1.25: face 0 ranged 0.000211 to 1.0 with 4214 of
16384 texels written, so the depth pass runs and writes real distances.

## Unnormalised surface normal (1.1.27)

`packFrame` built the level surface normal as `cross(ddx(viewPos), ddy(viewPos))` and used it as-is for
`dot(viewNormal, lightDir)`. The length of that cross product is the world-space area of the pixel's
footprint, so it shrinks with the square of the distance to the camera. Every n.l against it therefore
scaled the same way:

* close to the camera n.l collapsed towards zero, so the light contribution vanished in a sphere around
  the player - the "anti light forcefield", and a pitch black room whenever the room was small enough to
  be inside that sphere;
* far away n.l overflowed past 1 and saturated, so distant surfaces were fully lit.

The normal is now normalised (with a camera-facing fallback if the derivatives are degenerate), which
is what a normal is. The actor path already did this (`normalize(input.viewNormal)`), which is why
models were lit while the level was not. It also means the shadow maps were being consulted but
multiplied by a n.l near zero near the player, which is why shadows were barely visible.

## Actor lights (1.1.28)

`InitVertexLight` took an actor's lights from `actor->TouchingLights.List`, which the engine fills from
touch notifications. This port does not run those for every actor, so most meshes had `NumLights == 0`
and drew with `AmbientColor` alone - black in a dark zone, and blue wherever the zone's ambient is blue,
which is what made interactive objects look black or blue.

The gather now queries the light tree around the actor's bounding sphere (already passed in by
`VisibleMesh`: world centre, `mesh->BoundingSphere.z * scale`), filtering by `LightType`, brightness and
a radius test that allows a light reaching any part of the mesh. Same rules as surfaces, so a mesh in a
lit room is lit.

Also added to the 240-frame stats line: `D3D11Drv: shadow slices on N surfaces`, the count of surfaces
that received a shadow map slice. Zero means the shadow lookup is never asked for; a healthy number
means the shader is consulting the atlas and any missing shadow is in the arithmetic or the bias.

## Actor lighting probe (1.1.29)

Meshes are still ambient-only after 1.1.28's light tree gather, and the actor path has three separate
ways to get there: no lights found near the mesh, `ScaleGlow` of zero (it multiplies the whole light
term in both `VertexLight::GetVertexLight` and the shader's actor branch), or the per-pixel actor path
never being taken. Every 240 meshes drawn, the log now reports:

    Actor lights: N meshes, E with no lights found, G with ScaleGlow 0, last ambient r/g/b glow V lights L

A growing E means the gather is still failing, G means `ScaleGlow` is zeroing the lights, and a blue
ambient with a healthy light count means the blue is the zone's ambient dominating for another reason.

## Actor light choice and shadow bias (1.1.30)

The 1.1.29 probe answered it: `Actor lights: 27840 meshes, 0 with no lights found, 100 with ScaleGlow 0,
last ambient 0/0/0 glow 1.5 lights 8`. Meshes were getting eight lights and no ambient, so the blue was
not "no lighting" - it was *which* lights. The gather took the light tree's order as it came, and it did
not filter `bSpecialLit`, so special lights (blue in most maps) were lighting ordinary meshes while the
level around them was lit by different lamps. The gather now filters on `light->bSpecialLit() ==
actor->bSpecialLit()` and keeps the eight strongest by colour times falloff, the same ranking surfaces
use.

Shadow flicker: with 128x128 faces over a 1600 unit radius, one texel spans about 25 world units near the
edge of a light's reach, so the depth stored in a texel can differ from a fragment's own by far more than
the flat 0.002 bias. Everything self-shadowed by a margin that changed as the camera moved, which crawls
and flickers. Faces are now 192x192 and the bias is scaled with the texel's world footprint,
`(axis * 2 / 192 * 1.5 + 2.0) / (far - 1)`, so it tracks the resolution instead of fighting it.
`SHADOW_FACE_SIZE` in `Scene.frag` must stay equal to `ShadowFaceSize` in `D3D11RenderDevice.h`.

## Mover lighting (1.1.31)

Doors, lifts and switches are `UMover`s, and `VisibleBrush::DrawBrushPoly` is the only path they take.
It never set `SurfaceInfo::Ambient` and never gathered a light list, so once live lighting landed in
1.1.19 they were shaded from an **uninitialised** `vec3 Ambient` - stack garbage, which is why they
came out blue (a stale colour) or black (zeros) while the room around them was lit correctly. The struct
member now defaults to zero so no path can shade from garbage again, and the mover path fills the zone
ambient plus its own surface light list exactly the way `VisibleNode` does for level geometry, using the
mover's own transform for the world-space polygon centre and radius.

## Movers lit, and why the room popped (1.1.32)

Movers went from garbage blue to black in 1.1.31, which is the gather coming back empty: the zone ambient
in this map is 0, so ambient-only is black. `VisibleBrush` now retries twice before giving up - once with
the special-lit filter dropped (a brush flagged special lit in a room lit by ordinary lamps finds nothing
under the strict rule) and once against the centre alone, for brushes larger than a light's reach. It also
logs `Mover polys: N drawn, X with no lights` every 240 polygons.

The pop: `CollectSurfaceLights` ranked candidate lights by colour times falloff. Blinking and flickering
lamps change their colour every frame, so the eight slots swapped lights from frame to frame and a room
with more than eight lights near a surface visibly popped and shimmered. Ranking is now geometry only -
distance and radius - so the set is fixed unless something moves; brightness still shades, it just no
longer decides membership.

The PCF taps also still divided by the old 128 face size after the maps went to 192, which spread the
four taps 1.5 texels apart instead of the intended one half-texel each.

## World-space shadow lookup (1.1.33)

The scene shader never had a world matrix - only `ObjectToProjection` and `ObjectToView` - and passed
`objPos` straight from the vertex attribute, which is **object space**. Level geometry happened to work
because its scene node is the identity, so object space and world space are the same vectors there.
Everything drawn through a node transform - every mover (doors, lifts), every mesh - compared world-space
lights against model-space fragments, so the cube lookup picked a face, a tile and a depth that had
nothing to do with the fragment. That is why those surfaces went black and shimmered while the walls
around them were fine.

`ObjectToWorld` is now in the scene constant buffer, both vertex paths (plain and tessellated) write a
`worldPos` interpolant, and the shadow compare uses it. `objPos` stays object space, because the relief
and normal reconstruction want it there.

## Recording analysis (04-41-08)

Measured with ffmpeg rather than by eye: whole-frame luma is 25.4 Baked vs 26.2 Dynamic over the same
view, so dynamic is not an exposure problem. The hue is: baked R23.6 G25.5 B29.2, dynamic R19.8 G30.9
B19.1 - dynamic loses blue and gains green. Frame-to-frame difference over the clip averages 0.27/255 with
833 of 844 frames under 1.0, so this recording contains no flicker to measure; the 11 outliers are the
Baked/Dynamic switches.

## Shadow floor (1.1.34)

Measured on the 04-41-08 clip at the same viewpoint: baked floor median luma 35 with 7.8% of pixels at
black; dynamic floor median 9 with 41.4% of pixels at black. Those are the chunks going black - the
floor almost entirely unlit in dynamic mode.

Cause: Unreal's bake casts no shadows from level geometry, so a lamp embedded in a ceiling lights the
whole room through that ceiling. Our cubes occlude it, and the room below loses nearly all its light;
the zone ambient in this map is 0, so there is nothing left to lift the black.

The shadow term is now `0.35 + 0.65 * sampled`, so a fully shadowed surface keeps 35% of the light: the
shadow still reads, the room stays lit. This is a deliberate departure from a physically correct
occlusion term - matching Unreal's lighting means matching its lack of level self-shadowing.

Also measured: ground-region luma in the clip oscillates 46.6 -> 53.0 -> 46.1 over about a second. That is
a pulsing lamp, smooth and periodic, not the shadow term - it is real light animation, which a static
lightmap cannot show and live lighting can.

## Actor shadows (1.1.35)

The level keeps its baked cubes; everything that is not the map now casts live shadows. Every mesh
triangle drawn goes through `AddActorShadowTriangle` (world space, the same points the mesh shader
receives), the renderer keeps the last frame's triangles, and each frame it re-bakes **one** light near
the camera with that light's static geometry as usual plus the actor triangles it can reach. Eight nearest
lights rotate, so each cube refreshes about every eighth of a second - one light a frame is a cost the
renderer already paid when a light moved.

Bounded on purpose: at most 60000 vertices are collected per frame, and triangles whose centroid is
outside the light's radius are dropped, because a triangle from across the level would still project into
a face and occlude from the wrong side of the cube.

The stats line now reports `... actor triangles for the next light`, so a run says whether meshes are
being collected at all: a number near zero means the mesh path is not feeding the collector.

## Black screen (1.1.36)

1.1.35 rendered into nothing. `RenderShadowFaces` binds its own depth-stencil view and never rebinds
the scene's render targets or viewport afterwards. That was survivable while it only ran once at level
load; 1.1.35 refreshes a light every frame, so every draw after the shadow pass went to no render target
and the backbuffer stayed as cleared. The log proved the app was alive the whole time - draw counters kept
climbing (98k surfaces, 469 actor triangles) while the screen was black, which is the signature of a lost
render target rather than a crash.

The pass now saves and restores both the OM targets and the rasteriser viewport around itself.

## The shadow pass and frame-scope state (1.1.37)

1.1.36 restored the render targets and viewport, which was still not enough. The scene binds its
**vertex shader, vertex buffer, index buffer, input layout and vertex constant buffer once per frame**
in `Clear`, and `DrawEntry` never re-binds any of them. The depth pass replaced all five, so from the
first frame of a level every subsequent scene draw transformed geometry with the depth-only shader into a
vec3 buffer: a black screen with draw counters still climbing, and no crash to point at it.

`RenderShadowFaces` now restores the OM targets, viewport, input-assembler state, vertex shader and vertex
constant buffer before returning. Any future pass that runs mid-frame has to put back exactly what
`Clear` binds once, or the frame renders into a shader it did not choose.

## 1.1.38: rollback to the 1.1.32 renderer

1.1.33 through 1.1.37 all came up black on the console. Three attempts at the cause (render targets,
viewport, input assembler and vertex shader state) each fixed a real defect the per-frame shadow pass left
behind, and none of them brought the picture back, so the guesses stop here.

1.1.38 is the 1.1.32 source, rebuilt under a higher version number because `WinAppDeployCmd` refuses
downgrades (`0x80073d06`) and uninstalling would take the app's local data with it. Withdrawn for now:
world-space shadow lookup (1.1.33), the shadow floor (1.1.34), actor shadows (1.1.35) and the two state
restoration fixes (1.1.36, 1.1.37).

The next step is not another guess: each change goes back in one at a time, built as its own version, with
the user confirming the picture before the next one lands. The actor-shadow work is the largest and goes
last, behind a console toggle that defaults to off.

## Lights were transformed by the object's matrix (1.1.39)

`DrawComplexSurface` and `SetActorPackLighting` convert light positions from world to view space. Both
used `SceneConstants.ObjectToView`, which is `WorldToView * ObjectToWorld` - the matrix for transforming
*vertices* of the current node, not world points. Level geometry never showed it because its node is the
identity; movers and every mesh had the object's own translation and rotation applied to each light, so
they were lit from a phantom light that swung round as the object turned. That is a light-and-shading
misalignment, not an animating light source, and it explains why disabling shadows changed nothing.

World-space points now use `CurrentFrame->WorldToView` alone, falling back to the old matrix only when no
scene node is set. Tessellation subdivision still uses `ObjectToView`, which is correct there because it
works in object space.

## Dynamic level lighting withdrawn (1.1.40)

The Lighting row is gone and `consoleDynamicLighting` is forced false, so the level is always shaded from
its baked lightmaps. The live-light path has been the source of nearly every defect since it landed - the
forcefield normal, the unlit movers, the blue meshes, the light-space bug, the shadow state, the black
screens - and the baked look is the one the map was built around. The Shadows toggle stays.

## Why not RTGI

Real ray-traced global illumination needs DXR, and DXR is a D3D12 feature. This renderer is D3D11 inside a
UWP app, and UWP on console does not offer DXR to a D3D11 device, so "an RTGI shader" is not a thing that
can be dropped in: it would mean a D3D12 renderer, a ray-tracing pipeline, BVH construction for level BSP,
and acceleration-structure rebuilds for movers. That is a rewrite of the renderer, not a shader.

What is achievable on this hardware and this API is a screen-space pass: SSAO from the depth and normal
buffers already in the scene target, or a cheap screen-space bounce that samples the lit colour of
neighbouring pixels. Both work on top of baked lightmaps and neither needs per-frame light maths. That is
the next thing to build, as its own change, behind its own console row.

## Screen-space global illumination (1.1.41)

Settings has a "Global illumination" row: Off / Low / Full, saved to the user ini as
`SurrealConsole.GlobalIllumination`. It is off by default.

This is the ReShade-style technique, built in rather than injected: a half resolution pass marches
short rays through the depth buffer from every pixel, along its polygon normal, and adds the colour
it hits back onto the scene. No DXR, no BVH, no acceleration structures - it only knows what is on
screen, which is exactly the trade ReShade RTGI makes, and it is why the effect is strongest in
enclosed spaces with lots of visible surfaces.

Implementation notes, for the next person:

- The pass runs after bloom in `Unlock`, inside `D3D11RenderDevice::RunGIPass`. It reads
  `PPImage[0]` plus a depth SRV, writes a half resolution `GIBuffer`, then adds that buffer over
  `PPImageView[0]` with the additive blend state bloom already uses. Present is untouched.
- The depth buffer is `D32_FLOAT_S8X24_UINT` created without `D3D11_BIND_SHADER_RESOURCE`; the SRV
  is created with format `R32_FLOAT_X8X24_TYPELESS`. Multisampled depth cannot be read, so on a
  multisampled scene buffer the pass is skipped rather than misrendering.
- View positions come back from depth analytically (`z = near / (1 - d * (far - near) / far)`, left
  handed, zero-to-positive-w) because this codebase has no mat4 inverse.
- Normals are the reconstructed polygon normal from `ddx`/`ddy` of the view position, flipped to
  face the eye. There is no normal buffer, and adding one is the obvious next upgrade.
- 8 directions x 8 steps, jittered per pixel by a frame counter. There is no temporal accumulation,
  so higher strengths will show some crawl in motion; a history buffer is the next upgrade.
- Strength adds light, so Full (0.75) is deliberately not subtle.

## Settings rows are addressed by id, not by position (1.1.42)

Removing the Lighting row in 1.1.40 shifted every row below it up by one, but both settings switches
still cast the row *index* to a `ConsoleOverlaySetting`. So from Shadows down, each row operated on
the setting above it: the Shadows row hit the emptied Lighting case and did nothing, and the new
Global illumination row toggled Sound volume. Both switches now use the id the row was added with
(`consoleOverlayActions[index]`), which is what the ids were always for.

The lesson is cheap to apply elsewhere: a row's position on the page is presentation, its id is
identity, and only one of those may be used to decide what a button does.

Global illumination strength was also raised for the first switch-on (Low 0.5, Full 1.0) because the
first build's 0.35 was too faint to judge in a dim corridor.

## Multisampled depth is readable, and the GI pass needed it (1.1.43)

Global illumination did nothing for two builds. The scene buffer is created with the default
`AntialiasMode = 2`, so it is 4x multisampled, and the first version only created the depth shader
resource view when the buffer was single sampled. Every frame the pass took its early-out and the
feature was a silent no-op: the menu logged the change, nothing else did.

Multisampled depth *is* readable in D3D11 (unlike D3D10). The depth texture now carries
`D3D11_BIND_SHADER_RESOURCE`, the view is `D3D11_SRV_DIMENSION_TEXTURE2DMS` with format
`R32_FLOAT_X8X24_TYPELESS`, and the shader reads it as `Texture2DMS<float>` with `Load(pixel, 0)`
under the `GI_MSAA` define. There is no depth resolve, so sample 0 is the one read.

Both variants (`GI.frag` and `GI.frag GI_MSAA`) are compiled in `CreateGIPass` and the pass picks by
`SceneBuffers.Multisample`. `uwp/check-shaders.py` compiles both.

The pass also logs one line the first time it either runs or skips, so silence now means the pass was
never called, not that it quietly declined.

## Depth reading costs antialiasing (1.1.44)

1.1.43 did not crash from the shader or the pass: `CreateTexture2D(DepthBuffer) failed` and the engine
refused to start. `D32_FLOAT_S8X24_UINT` cannot be created with `D3D11_BIND_SHADER_RESOURCE` while
the buffer is multisampled, and that combination was requested at 4x. The stencil is genuinely used
(volumetric masking, INCR/DECR), so the format cannot be swapped for a depth-only one either.

The depth buffer therefore only carries a shader resource view when it is single sampled, and
`SetGlobalIlluminationEnabled` drops `AntialiasMode` to 0 (and rebuilds the scene buffers) while
global illumination is on, restoring the saved mode when it is switched off. Depth readings and 4x
MSAA are mutually exclusive on this path; the setting now carries that trade rather than hiding it.

Two lessons, both expensive: a resource creation failure inside scene buffer setup aborts startup
entirely, so any new bind flag has to be added only on the configuration that is known to support
it; and `SceneBuffers.Multisample` is assigned before the textures are created, which is what makes
the single-sample check safe.

## Typeless depth, and a rebuild that cannot kill the game (1.1.45)

1.1.44 still failed the moment global illumination was switched on, and this time it took the whole
app down: the single sampled depth texture was still created as typed `D32_FLOAT_S8X24_UINT`, and a
typed depth-stencil format cannot carry `D3D11_BIND_SHADER_RESOURCE` at any sample count. The scene
buffers are now created as `R32G8X24_TYPELESS` when the buffer is single sampled, with a
depth-stencil view cast back to `D32_FLOAT_S8X24_UINT` for rendering, and the multisampled path is
left byte for byte as it was before this feature existed.

Two hard rules earned here:

- Scene buffer creation is a boot path. Anything that can throw in `ResizeSceneBuffers` must be
  reached only from configurations known to work on the target device.
- An interactive menu is not a boot path. `SetGlobalIlluminationEnabled` now catches a rebuild
  failure, restores the previous antialiasing, turns `PackGI` back off and keeps rendering, so a
  device that cannot give us a readable depth buffer loses the effect instead of the session.

## Why the first working GI looked like static (1.1.46)

With depth finally readable, the effect ran and produced white noise that got worse with strength.
Three faults, all in my own maths:

- The direction jitter was keyed to a frame counter, so every pixel picked a new random direction
  every frame. Eight rays, no history buffer, pattern changing per frame, is flicker by
  construction. The jitter now comes from interleaved gradient noise on the pixel coordinate only,
  so the pattern is fixed and the composite averages it.
- The bounce radius was 512 units with eight steps, which puts the first sample 64 units away, and
  the hit thickness was 41 units. Samples were being taken from whatever happened to be far away.
  Radius is now 128 units with ten steps and the thickness is a twentieth of it.
- Nothing was smoothed and nothing was bounded. Individual hits are now clamped to 1.0 before they
  are accumulated, the gather is clamped again on output, and the composite averages four offset
  bilinear taps of the half resolution buffer.

What is still missing, and is the honest limit of a screen-space pass without a history buffer: in
motion the pattern is stable rather than clean, so Low is the comfortable setting on this hardware.
A temporal accumulation buffer is the correct next step if it is worth the extra target.

Lesson: the pass needs its numbers chosen in the units the renderer actually uses. 512 was written
as if the scene were a few metres across.

## Artefacts that follow the camera (1.1.47)

The first functioning gather crawled: patches slid over surfaces as the view turned, and object
edges carried soft halos. Three causes, all structural rather than tuning:

- The march stepped further than its own hit tolerance. A stride of 12.8 units against a 6.4 unit
  thickness (and 64 against 41 before that) means the ray jumps clean through thin geometry, and
  whether it does depends on where the camera puts that edge on screen. Thickness now derives from
  the step length: 96 units over 16 steps, six unit stride, nine unit tolerance.
- Silhouette pixels were being marched from a normal built out of a depth discontinuity, so their
  rays went into whatever was behind the object and their light changed every frame. Pixels whose
  neighbours differ in view depth by more than eight percent now gather nothing.
- The composite blurred the half resolution term without consulting depth, painting near-surface
  light onto the background: a halo at every outline, sliding with the camera. Taps are weighted by
  depth agreement with the centre pixel.

The composite reads depth as a plain `Texture2D`, so the multisampled `Texture2DMS` gather is no
longer reachable: if the scene buffers are multisampled the pass reports that and does nothing.

## The aspect ratio went on the wrong axis (1.1.48)

The gather looked like a scrambled television signal painted onto the walls, and it followed the
camera. That is not noise, it is a projection error, and it was mine:

    frustum(-RProjZ, RProjZ, -Aspect * RProjZ, Aspect * RProjZ, ...)

`Aspect` is `FY / FX`, which is 0.5625 on a 16 by 9 target: the *vertical* half extent is the small
one. The view position reconstruction multiplied it into x instead of y, skewing every reconstructed
position by the screen ratio in both axes. The rays therefore marched through the wrong part of the
world, and the coordinates they projected to sampled arbitrary screen content, which is why the
pattern looked like tuning static and why it moved with the camera.

Correct form, and the one now in the shader:

    x = ndc.x * z * RProjZ
    y = ndc.y * z * RProjZ * Aspect

Worth remembering: every earlier attempt at this pass was tuned against a wrong position. Radius,
thickness, noise and blur were all being judged on garbage geometry, so those numbers may need
revisiting now that the reconstruction is right.

## Grain is what a randomised gather with a bad divisor looks like (1.1.49)

With the projection fixed the term was still grain over a broad bluish wash, and the screenshots of
Off, Low and Full made the two causes obvious:

- `gi = indirect / weight` divided by the *sum of the hit attenuations*, not by a constant. A pixel
  whose eight rays all landed on distant wall has a tiny denominator, so its colour was multiplied
  by ten or twenty while its neighbour was not: bright speckle, and a haze, because a broad lift was
  being added everywhere regardless of what was actually nearby.
- Eight rays with a per-pixel rotated direction give eight different colours per pixel. Even with
  the noise fixed per pixel, that is a texture, not lighting.

The gather is no longer a ray march. It samples a golden angle spiral of sixteen offsets on a disc
of screen texels, converts each to a view position, keeps it only if it is within 128 view units and
on the facing side of the surface, and weights it by the cosine between the surface normal and the
direction to the sample, times the square of the distance falloff. The total is divided by exactly
the weight it accumulated, and multiplied by a confidence term so a pixel with one grazing sample
fades out instead of being scaled up to full brightness.

There is no randomness anywhere in the pass now, so neighbouring pixels sample nearly the same
surfaces and the result varies smoothly. Strengths dropped to a quarter and a half, because the
previous numbers were chosen against a term that was being amplified.

This is a bounce approximation, not a ray traced one: it will not produce light travelling around a
corner it cannot see, and it is still screen anchored. It is, however, stable, which is what a
lighting term has to be before it can be judged.

## Stage one of the real pipeline: hemisphere rays (1.1.50)

The disc gather ghosted because it *is* the image, sampled at fixed offsets: every bright feature
reappeared shifted, and the whole term lived in screen space, so it travelled with the camera.

The gather now fires twelve hemisphere rays per pixel on a golden angle spiral and marches them
against the depth buffer, sampling the colour at the point each ray actually hits. Two properties
follow from that and only that:

- A hit is a world point on real geometry, so the term stays on the surface as the view moves. It is
  still sampled from the screen, but it is no longer a copy of the neighbourhood.
- The direction set is identical for every pixel, so there is no per pixel randomness to break up
  into grain.

Details that matter: the hit tolerance is the gap the ray just crossed (`t - previous`) so thin
geometry cannot be stepped through; the hit surface's normal is fitted from depth and the contribution
weighted by how far it faces the ray; the divisor is the ray count, never the accumulated weight.

Budget is deliberate: twelve rays of six steps is about seventy depth loads per half resolution
pixel. Temporal accumulation is stage two and is where the remaining roughness goes.

## Correct arithmetic can be invisible, and the buffer can be read (1.1.51)

Removing the amplification left the term mathematically right and visually absent: twelve rays each
contributing a fraction of a colour, divided by twelve, is a couple of percent. Two cosines now
weight each hit (the hit surface facing the ray, and the receiving surface facing the ray), the
falloff is single power rather than squared, and a gain of six brings a lit corner to roughly a fifth
of full brightness at Full.

The lesson worth keeping is the second half: I had been inferring GPU state from screenshots for
several builds. The first frame after the setting is enabled now copies the half resolution buffer to
a staging texture, reads it back, and logs

    GI: buffer peak <max> mean <mean> over <n> samples

Peak near zero means the gather genuinely produces nothing; peak sensible with no visible change means
the problem is in the composite or the gain. That distinction used to cost a build each time.

## Most rays miss, and that was the whole explanation (1.1.52)

The readback said `peak 0.0078 mean 0.0078`, peak equal to mean over 32400 samples. Two things were
wrong at once: the buffer is `R16G16B16A16_FLOAT` and the readback was reading float32, so it
resampled the same bytes and reported a constant; and 0.0078 is 1/128, which is what dividing a
handful of hits by all twelve rays produces.

The second one is the real lesson: a visible surface's hemisphere points at the *camera*, so most of
its twelve rays leave through the space behind the viewer and hit nothing. Dividing by the ray count
counts those misses as light that was not there, and throws away roughly nine tenths of what the
gather found.

The divisor is now the number of hits, floored at two so a single distant hit cannot be multiplied
into a sparkle, with a confidence term that fades pixels finding fewer than four. Combined with the
gain this is about five times brighter than 1.51 at equal strength.

The readback now converts half to float properly, and reports how many samples are lit, which
distinguishes a sparse gather from a dim one.

## Stage two: temporal reprojection (1.1.53)

The last structural weakness was that the term was rebuilt from scratch every frame out of exactly
what the camera could see, so it read as being painted on the view.

The GI buffer is now two half resolution targets that ping pong. Each frame the march writes the
current result plus the view depth of the surface that produced it into one, and reads last frame's
from the other, reprojected:

- world position from the pixel's view position through the inverse of `WorldToView`
- back into last frame's view space, then last frame's projection
- reuse the history value only if the stored depth matches the reprojected depth, which is the
  disocclusion test: a surface that was behind something last frame gets no history
- otherwise blend most of the history in (`HistoryParams.y`, 0.85) so the value persists on the
  surface instead of being recomputed from the current view

The math library has no mat4 inverse, so one is written out by cofactor expansion in the device.
That is the only reason this is possible at all: reprojection needs the camera to world direction.

Expect slower response to a newly revealed surface by design (one frame of history at 0.85 decays in
about a dozen frames), and expect the term to finally stay where the geometry is while the camera
turns.

## Texture register order (1.1.54)

1.1.53 did nothing visible because of a single ordering mistake: `texHistory` was declared between
`tex` and `texDepth` in the shader, and HLSL assigns texture registers in declaration order. The
march therefore sampled the GI buffer as if it were depth, and the depth buffer as if it were
history, so nothing sensible came out.

Rule to keep: the shader's texture declaration order *is* the binding order. Colour, depth, history -
in that order, in both places.

## A hit test needs a lateral test (1.1.55)

Floor texture was appearing on the underside of objects above it, which reads as a reflection. It was
not a reflection, it was a broken intersection test: the only thing a hit was checked against was the
depth difference. A ray can travel well to the side of a surface and still differ by a few units in
z, so that surface counted as hit and its colour was painted onto the receiving pixel.

The test now also measures the distance from the sampled point to the ray itself, perpendicular to
its direction, and rejects anything further than twice the thickness. History weight went from 0.85
to 0.9 as well, since the march can only ever see what is on screen and a heavier history is the
honest way to keep the term still.

What remains is not a bug: any screen-space gather changes when the view does, because surfaces
leaving the frustum remove their light from the gather. Temporal reprojection damps that; it does not
remove it. Removing it needs light stored in world space, not in the frame.

## Why TurboGI cannot be dropped in, and what we did instead (1.1.56)

Zenteon's TurboGI (`ZenteonFX`) is licensed under the AGNYA licence, whose section 4 reads: using
parts of the project's source code as part of another, original project requires explicit permission
from the author. Copying or translating it into this engine would need permission we do not have, so
none of it is in this codebase.

It also would not drop in even with permission: it is written against ReShade, and depends on

- motion vectors for its temporal filter (we have none: reprojection here is camera only)
- a mip chain of linearised depth and of radiance, so far rays sample blurred levels
- spherical harmonics accumulation plus a separate colour buffer
- three denoise passes plus a separate "unfiltered" history copy

What we took from it is the technique, which is not copyrightable, reimplemented here:

- **Blurred radiance.** A bounce is a colour, not a picture of the surface it came from. Hits now
  average five taps whose spread grows with distance, so floor texture no longer transfers onto the
  underside of objects above it.
- **Multi-pass, boundary-aware denoise.** Two separable passes at half resolution, seven taps each,
  weighted by depth agreement and normal agreement, so the spread cannot cross a silhouette. The
  first pass writes into the buffer that was read as history; the second writes back into the
  current result. No extra targets.

The honest difference: TurboGI's quality comes largely from its temporal filter and its mip-based
radiance, which need motion vectors and mip chains we do not have. Our filter is spatial plus the
camera reprojection from 1.53.

## Rolling the screen-space GI back to plain (1.1.57)

Fourteen builds of screen space GI produced a different artefact at every step: static, grain,
ghosting, streaks, bleeding. That is not a run of bad luck, it is the technique meeting this
renderer: half resolution, normals reconstructed from depth alone, no motion vectors, no mip chain,
and a single gather per frame. Each patch traded one artefact for another.

What is off as of 1.57:

- **Temporal history.** Off. It left the previous frame's light on screen - ghosting that was worse
  than the movement it was meant to cure. The shader branch stays for a future velocity buffer.
- **The two denoise passes.** Off. They were spreading a gather that was not worth spreading, and
  read as streaks.
- **The five tap radiance spread.** Off. It turned into lines and smearing.

What is on: twelve hemisphere rays, depth and normal weighted, lateral hit rejection, one sample per
hit, fixed divisor with a floor, and the Low/Full strengths. That is the 1.52 state, which was
described as working but subtle, plus the hit test fix from 1.55 that stopped floor colour bleeding
onto the undersides of objects.

Known and unfixed by construction: the term changes when the view does, because it can only sample
what is on screen. Everything tried to hide that made it worse.

## A real normal buffer (1.1.58)

Step one of the three inputs the screen-space pass was missing. The scene pass already draws two
targets, so the surface normal rides along as a third rather than costing another geometry pass:

- `SceneBuffers.NormalBuffer`, `R8G8B8A8_UNORM`, same size and sample count as the colour buffer
  because everything bound together must match.
- `Scene.frag` gains `SV_Target2` and writes the geometric view space normal, encoded. Not the bump
  or relief normal: bounce rays want the surface, and bump noise in this buffer becomes grain in the
  gather. A zero normal is guarded, since a NaN here poisons every ray that samples it.
- The target is bound **only while GI is on**, so it costs nothing when the setting is off. The
  shader writes the output either way; an unbound target discards.
- The third blend state entry has to be set explicitly: independent blending is enabled, so without
  a write mask the target never receives anything. The stencil pipelines write neither hit index nor
  normal.
- The gather samples this instead of fitting a normal from four depth taps, which was wrong at every
  curved edge and was the main source of noise.

Still to do for the full pipeline: a mip chain of scene colour so distant hits sample a blurred
level instead of a texture (this is what stops the reflection look), and a velocity buffer so history
can be reused without ghosting.

## Measure before fixing (1.1.59)

"Hud flicker" with the gather on has two candidate causes that look identical: the term itself
varying from frame to frame, or the frame changing under it. One sample of the buffer cannot tell
them apart, so the readback now logs eight consecutive frames from the moment the setting is
enabled:

    GI: frame 1 peak ... mean ... , n of m samples lit
    ...

If peak and mean move between frames with a static camera, the gather is unstable. If they are
identical, the gather is steady and the flicker is coming from somewhere else in the frame.

No visual change in this build on purpose: it is one launch and one log line away from knowing.

## The gather was rejecting nearly everything (1.1.60)

Eight frames of readback from 1.59: peak around 0.25 but mean 0.0003, and only about 100 of 32400
sampled pixels lit - 0.3 percent of the screen. The lit count cycled 100, 59, 80, 93 with a period of
four frames, so the term is both tiny and unstable.

A near total absence of light with a normal buffer introduced in the same build points at the buffer:
a pixel that decodes to a zero length normal sends every ray into the wall behind the surface, and
the march then breaks on the first step. That produces exactly this: bright pixels where the buffer
happens to be right, nothing anywhere else.

Two changes:

- `sampleNormal` decodes the buffer, and falls back to the depth derived fit when the decoded length
  is below 0.5. A missing normal now costs accuracy instead of costing the whole term.
- The readback also reports the normal buffer: how many sampled pixels hold a sane normal, and the
  mean length. A zero valid count means the surface pass is not writing the target at all, which is
  the next thing to fix and is a binding problem rather than a shading one.

## Global illumination withdrawn, with the measurement that justifies it (1.1.61)

Two builds of instrumentation finally produced a number that settles the argument:

    GI: frame 1 peak 0.1527 mean 0.0001, 41 of 32400 samples lit
    GI: normal buffer 8160 of 8160 valid, mean length 1.000

The normal buffer was perfect, so the normals were never the problem. The problem is that the gather
lights 0.3 percent of the screen. That is geometric, not a bug: a visible surface's hemisphere faces
the camera, so most of its rays travel through the empty air in front of the viewer and leave the
frustum or cross the near plane before reaching anything. Only grazing rays find the geometry that is
actually delivering light, and twelve rays of which two are grazing is not enough to light a room.

Everything before this was me tuning a term that was almost entirely absent. The amplification bug in
the early builds made it look present; once that was fixed, the truth was 0.3 percent.

The row is gone from the settings page and the level is forced to zero, so the pass cannot be
switched on and cannot flicker the HUD. The shaders, the buffers, the normal target and the
reprojection code all stay in the tree.

What would actually work here is light stored in world space: a coarse 3D irradiance grid built at
level load from the static lights and the static geometry, sampled per pixel. It cannot move with the
camera because it does not live in the frame, and it cannot flicker because it is not recomputed per
frame. That is the next thing to build if this is picked up again.

## World space irradiance volume and occlusion (1.1.62)

The screen space gather is gone as the source of light. What replaces it is stored where the light
actually lives.

At the end of `LightSystem::OnMapLoaded` the level is baked into a coarse RGBA8 volume:

- For every cell (160 units, at most 48x48x24) it sums the level's static lights that reach it, each
  one tested with `Collision::TraceAnyHit` against the world BSP. A light behind a wall contributes
  nothing, which is where the shadows come from.
- Six axis probes out to a little over a cell give the cell's openness. A point in the middle of a
  room sees all six; a point in a corner sees few. That is the baked ambient occlusion term, and it
  is why corners darken without anyone painting them.
- Two blur passes turn the direct field into one bounce of indirect light.

The volume is uploaded once as a `Texture3D` and sampled in the GI pass by world position
(`CameraToWorld * viewPos`), replacing the ray march when a volume exists. Because the light is not
in the frame it cannot follow the camera; because nothing is rebuilt per frame it cannot flicker.

Occlusion is the same volume's alpha, refined by eight fixed depth taps in screen space: the volume
knows the room, the depth buffer knows what the room is currently holding. The combined value is
multiplied into the image before the indirect term is added, using a `DEST_COLOR` blend.

Two things to watch on the next build: how long the bake takes (logged in milliseconds), and whether
the multiply darkens the console overlay, which is drawn before the pass runs.

## Global illumination and the shadow toggle removed (1.1.64)

Both are gone from the settings page, and both passes are gone from the tree rather than switched off.

Global illumination never lit anything. Measured, the screen space gather covered 0.3 percent of the
screen, and the world space volume baked from the level's lights came back with an empty light term.
Its occlusion multiply was the only part that reached the image, and because it ran after the overlay
was drawn it dimmed the main menu and the flyover. Reverted to the 1.1.61 source.

Shadows stay on, always. The row is removed and the value is no longer read from the ini, so there is
one behaviour rather than two.

What remains for lighting: baked lightmaps, per-pixel level lights, the shadow atlas, relief and
bump maps.

## Post processing in the present pass (1.1.65)

The present pass was doing a gamma correction, a colour correct and dither, and nothing else. Three
effects are added there, on the finished frame:

- **Sharpening.** Four taps plus the centre, contrast adaptive, at 0.45 strength. The scene is drawn
  at the panel resolution with 4x MSAA and then sampled by the present pass, so a light pass over the
  edges is what makes it read as resolved rather than soft.
- **A filmic curve.** Smoothstep pulled in by 0.35, applied per channel, then saturation lifted eight
  percent and a small warm highlight / cool shadow offset. This deepens the middle of the range
  without touching pure black or pure white, which a straight multiply cannot do.
- **A vignette.** `1 - r^2 * 0.55` in squared distance from the centre, so about twelve percent at the
  corners.

All of it lives in `shaders/Present.frag`, so it cannot interact with anything in the scene: no depth
buffer, no world data, no extra passes, and the HUD is treated exactly like the world rather than
having something drawn over it. `uwp/check-shaders.py` now builds all sixteen present variants, which
it never did before; that is the variant set the device creates at startup.

## Post processing gets one switch (1.1.67)

The grading added in 1.65 was unconditional. It is now a single row on the settings page,
"Post processing: On/Off", defaulting on and remembered in the ini.

The switch is carried to the present pass as `PostParams.x` in its constant buffer. Off takes the
plain path: sample, colour correct, gamma, dither. On takes the graded path: sharpen, filmic curve,
vignette. Because both paths run in the same shader with the same gamma and colour work, turning it
off gives back exactly the vanilla image rather than a different-looking frame.

## Average colour per texture (1.1.68)

The texture log now carries the average colour of each texture's top mip, decoded on the CPU: palette
lookups for P8, the BC1/2/3 block endpoints for compressed. A surface that looks like a pale wash is
either a pale texture or something pale drawn over it, and these numbers separate the two without
guessing from the image. Budget raised to 120 textures per map so a whole level's set fits.

## The lightmap was being doubled (1.1.69)

`oneXBlending` multiplied every lightmapped surface by 2.0 unless the launcher's `OneX` light mode
was selected, which it is not by default. That factor exists for lightmaps stored at half scale. Ours
are not: `hsbtorgb` divides by 255, so a light at brightness 255 already bakes to 1.0.

The consequence was a systematic 2x over-bright. Multiplication cannot brighten a texture on its own,
so it showed up as clipping: every pale texel of a texture was pushed past 1.0 and drawn pure white
while the dark texels stayed dark. On the NyLeve floor that reads as white pebbles tiling across the
ground, and in the corridor as pale blobs and streaks on the walls. Level 1 hides it because its
ship textures are darker, so nothing reaches the clip.

The shader now draws the lightmap at the scale it was baked at, which is the brightness vanilla
Unreal Gold has. Exposure belongs to the present pass, not to a fabricated multiplier.

## Brightness back, surfaces named (1.1.70)

Removing the lightmap doubling made the game darker than the owner wants, so it is back: the
grading stays as 1.1.68 and brightness is unchanged. The pale-pebble surface is still unexplained
and is not the doubling - it looks the same with and without it.

Every complex surface a map draws is now logged with its texture name, area, whether it faces up,
and which of the lightmap, fog map, macro texture, detail texture, bump and height maps are bound to
it. The floor rows are what matter: they name the texture under the pale surface and say whether a
fog map is what is washing it out.

## Naming the surface under the crosshair (1.1.71)

Nothing in the render path explains the pale floor: no fog map, no macro texture, no pack colour
override (the pack only ships bump and height files), and every uploaded texture in the level has a
dark average. Rather than keep inferring, the renderer now tests the crosshair ray against each
polygon it draws - BSP surfaces and gouraud polygons - and logs the name, distance, bound maps and
polyflags of whatever it passes through. That names the surface in the screenshots exactly.

## The pale floor has no material (1.1.72)

The crosshair test named it: `centre: DefaultTexture ... flags 0x80880000`. That is the engine's
missing-texture placeholder, drawn for BSP surfaces whose material is null - not a texture the level
means to use. Everything else in the level draws a real texture, which is why the level's own
textures looked fine while this one mass stayed pale.

So the question is why the surface arrives without a material. This build logs surfaces that
deserialise with a null material, and tints any surface drawn with the placeholder magenta, so the
polygons involved are obvious in one screenshot rather than inferred from a blob pattern.

## Which way the placeholder is reached (1.1.73)

The level loads with no null surface materials, yet the drawn surface is the placeholder, so the two
possibilities are now told apart in the log: a surface with no material at all, a surface whose
material is the engine's DefaultTexture object, and a surface whose material is the level's default.
Whatever kind it reports decides whether the fault is in loading or in the map data.

## Normal and height maps off, placeholder surfaces skipped (1.1.74)

Two changes, both aimed at the pale floor, and both switchable in one place each.

`GetPackTexture` returns the dummy texture immediately (`PackMapsEnabled`), so the shader gets no
bump map and no height map: relief, parallax, pack normal shading and pack height sampling cannot
run. `ApplyTextureOverrides` returns before touching the disk (`PackOverridesEnabled`), so no pack
file is read either. If the pale floor survives both, the pack is not involved.

Surfaces the level gives no material to are no longer painted with the engine's placeholder texture;
they are left out, which is what the level's own geometry expects. The draw-time probe named them:
`kind null-material`, ordinary flags, valid lightmaps.

## The pale floor: solved (1.1.75)

The floor was BSP surfaces the level gives no material to. Two things had to be true for it to
show: the surface had no texture, and the renderer painted the engine's placeholder over it anyway.
The original engine's levels expect such a surface to be left out, and skipping it removes the pale
mass completely - confirmed on the console in 1.1.74.

The pack is back on in this build. It was never bound to those surfaces (the probe showed `bump no`)
and the floor stayed clean with it re-enabled, so relief, parallax and pack shading return.

Worth knowing for anything similar: the game is read from the USB drive (E:\Unreal), so every build
sees byte-identical game files. That rules out texture data as a cause of anything here.

## A readable menu, and no accidental saves (1.1.76)

The menu draws plain text straight over the scene, so a bright level swallowed it. Level geometry
is now scaled to 45 percent while the overlay is up: the scene dims, the menu and HUD keep full
brightness, and the text has something to read against. The dim lives in the world draw paths only
(complex surfaces and gouraud polygons), so it costs nothing and cannot affect the HUD.

Save, load and quit now ask first. Each opens a confirm page with Cancel selected on arrival, so a
pad button still held from the previous page lands on the harmless choice. Saving names the slot
and, when it already holds a map, says it is overwriting it. Loading warns that unsaved progress is
lost. B on that page is the same answer as Cancel and returns to the page that asked.

## Everything but the menu dims (1.1.77)

1.1.76 dimmed level geometry only, which left the weapon, pawns and HUD at full brightness over a
darker world. The 2D layer now takes the same 45 percent scale: the canvas tile path that draws the
HUD, the crosshair and messages multiplies its colour like the geometry does. The menu turns that
scale back to 1.0 for its own text and restores it after, so it is the one thing drawn undimmed.

Two knobs, both in RenderDevice: WorldDim for geometry, CanvasDim for the canvas. The engine sets
both when the overlay opens and clears both when it closes.

## The menu gets its own typeface (1.1.78)

FutureSpace is now the overlay's font. The .ttf is embedded in the executable (21 KB) and read by
the widget library's portable TrueType reader, so the console needs no font file on the device and
no OS font support. Glyphs are rasterised once per pixel height into a P8 atlas: the palette index
is the coverage value, and the palette carries that same value as alpha, so PF_Highlighted blends
the edges softly and one atlas serves white, yellow and grey text.

Sizes are in canvas units, so the HUD scale setting still works: header 23, rows 18, hint 11. The
header is deliberately a step above the rows. Row height went from 26 to 30 to fit the larger type.
Unreal's small font remains the fallback if the face ever fails to load, so the menu cannot become
unreadable.

## Correcting the pale floor: it was the maps, not the placeholder (1.1.79)

Confirmed on the console: the pale floor was the normal and height map code, not surfaces drawn
with the placeholder texture. The pack guards are back (`PackMapsEnabled`, `PackOverridesEnabled`,
both false), so no bump or height map is bound and no pack file is read.

1.1.74 also skipped surfaces the level gives no material to, and that was wrong: it removed geometry,
leaving holes where those polygons should be. Both draw paths take the level's default texture for
such a surface again, as the original engine does. Skipping is not needed for the floor and it costs
the level its shape.

Lesson for the log: two changes went in together in 1.1.74, and the one credited with the fix was the
wrong one. One change at a time is what tells them apart.

## The normal and height maps are gone, not switched off (1.1.80)

The texture pack's bump and height maps were what painted the floor pale in Nyleve, and they never
looked right anywhere else either. 1.1.79 hid them behind flags; hiding code that does not work is
still code to maintain. All of it is removed: the `.bump.dds` and `.height.dds` probing and the
decoded mip arrays in `UTexture`, the pack texture binding and flags, the CPU subdivision path, the
hull and domain shaders and their tessellation stages, and every relief term in the scene shader.

The three pack settings rows ("Bump and height maps", "Per-pixel lighting", "Relief intensity") went
with it, so the settings page now lists only things that still do something. The pack's colour
`.dds` overrides are untouched, and so are the live level lights, per-pixel lighting for actors and
the shadow maps: those were always separate from the maps.

## Relabelling 1.0 (December 7)

The 1.0 release shipped the December 2 package from tag `v1.0.0`, which predated the loading screen
(`453370e`) and the FutureSpace menu face (1.1.78), and still used the `SurrealUWP.Spike` package
identity. The 1.0 download is now built from this tree: identity `Rockso85.SurrealX`, version
1.0.0.0, with the loading screen, the FutureSpace menu, the dim behind it, the confirm pages, the
placeholder-surface fix and the pack's normal and height maps removed rather than switched off.

Because it is 1.0.0.0, a console that still has a 1.1.x build installed refuses it until Surreal X
is removed; local development continues from 1.1.81.
