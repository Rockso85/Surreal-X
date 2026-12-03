# Surreal X — Unreal Gold on Xbox Series

Surreal X runs **Unreal Gold** natively on Xbox Series in Developer Mode. It builds Unreal
Engine 1 through [Surreal Engine](https://github.com/dpjudas/SurrealEngine) and presents it
through D3D11 in a UWP app: no emulator and no streaming. The package contains the engine only;
maps, textures, sounds and music are read from your own Unreal Gold install on a USB drive.

## Status

1.1.54 is a playable single-player build. Working on hardware: boot to the campaign, level travel,
save and load, XAudio2 music and sound, gamepad movement and combat, rumble, and the console menu
(new game, save, load, settings, quit).

Not in this build: per-light shadow occlusion for the relief (the level's lights bend it, they
do not shadow it), specular from the texture's specs, video playback, multiplayer, and any form
of retail Store distribution — this is a Developer Mode homebrew package.

## Requirements

- An Xbox One or Xbox Series console in **Developer Mode**. A retail console cannot install this.
- **Unreal Gold 226b**, the GOG release.
- A USB drive formatted **NTFS**.
- A Windows PC with the Windows SDK, which provides `WinAppDeployCmd.exe`.

## Install

1. **Developer Mode.** Activate it on the console with Microsoft's Dev Mode activation app, and
   turn on Device Portal in Dev Home.
2. **Trust the signing certificate.** The package is signed with a self-signed certificate,
   `CN=SurrealUWPDev`. Install `dist/SurrealUWPDev.cer` on the console first — Device Portal →
   Certificates, or copy it over and choose *Install Certificate* → *Local Machine* → *Trusted
   People*. Without this the console refuses the package.
3. **Prepare the USB drive.** Dev Mode maps the stick to `E:\`, so the game folder must be
   `E:\Unreal` with the normal Unreal Gold layout inside it: `System\`, `Maps\`, `Textures\`,
   `Sounds\`, `Music\` and the `.u` packages. Nothing from the PC path is hardcoded.
4. **Deploy.**

        WinAppDeployCmd.exe install -file dist\SurrealX-1.1.54.msix -ip <console-ip>

   The first pairing also needs `-pin <pin>` from Dev Home → *Show Visual Studio Pin*; later
   deploys only need the IP.
5. **Start it.** The app appears as **Surreal X** on the dashboard. A map load takes about a
   second and shows a loading screen naming the destination.

Settings and saves are written next to the game on the USB drive, so they survive a package
update. The runtime log is `LocalState\surreal-uwp.log` inside the package; see
[Reading the log](docs/NOTES.md#reading-the-log-without-touching-the-console) for how to pull it
without touching the console.

## Controls

| Input | Action |
| --- | --- |
| Left stick | Move (stick position is speed) |
| Right stick | Look |
| A | Jump |
| B | Duck |
| X or right trigger | Fire |
| Left trigger | Alt fire |
| LB / RB | Previous / next weapon |
| D-pad left / right | Inventory |
| Y | Use inventory item |
| View | Translator |
| Start | Console menu |

Deadzone, look inversion, sensitivity, auto aim, crosshair, vibration, brightness, HUD scale,
field of view, shadows, music and sound volume, the bump and height maps with their per-pixel lighting,
relief intensity and the level lighting mode all live in the console menu under **Settings**.

## Console menu

Start opens an engine-drawn overlay and pauses the game: **Resume**, **New game** (picks a
difficulty), **Save game** (eight slots), **Load game**, **Settings**, **Quit to dashboard**. The
list scrolls when HUD scale leaves too few rows on screen, and closing it ignores the pad for a
moment so the press that closed it does not fire in game.

## Texture packs

External texture packs are read from the game folder on the USB drive, using the layout the
Unreal DirectX 11 renderer packs use:

    E:\Unreal\Textures\<Package>\<Group>\<Name>.dds          base texture
    E:\Unreal\Textures\<Package>\<Group>\<Name>.bump.dds     normal map
    E:\Unreal\Textures\<Package>\<Group>\<Name>.height.dds   height map

`Wall.BRIXK3` from `Ancient.utx` is therefore `Textures\Ancient\Wall\BRIXK3.dds`, exactly as the
mod page describes. Base textures support DXT1/DXT3/DXT5, BC5, BC7 and uncompressed 32-bit
DDS, with their mip chains; the override is resolved once per texture and logged as
`Texture pack: <Package>.<Group>.<Name> <- <format> <w>x<h>, N mip(s)`.

Both maps are used on level geometry. The height map is traced as a short occlusion march
(eight steps, refined between the last two) along the view ray, so recessed texels slip behind
raised ones instead of the whole texture moving; the depth is a few percent of the texture and is
scaled by the `Relief intensity` slider (0.4-3.6%). The normal map is shaded per pixel from the level's own
lights: up to eight lights near each surface come from the engine's light tree, so a torch lights
the side of a brick that faces it and the relief changes as lights move. Unreal's lightmap stays
the diffuse term, so shadows and overall brightness are unchanged; only the direction the relief
bends to comes from those lights. Most of Unreal's lighting is baked into the lightmap, so a
surface with no light actor near it is left exactly as vanilla, with no invented light painted
over it. The `Relief intensity` slider scales the whole effect - shading strength and parallax
depth - so at 0% a wall is indistinguishable from the original game.

Actor meshes get the same per-pixel lighting: the smooth normals are interpolated and the same
ambient, scale glow and light list the vertex light used are evaluated per pixel, so characters
and items shade smoothly as they move through a room. Geometry without the maps keeps its
original shading.

Three rows control this: `Bump and height maps` (the pack as a whole), `Per-pixel lighting` (the
level's lights, for both geometry and actors; off leaves the relief unshaded and actors on their
vertex lighting) and `Relief intensity` (0-100%). They are saved as `SurrealConsole/DetailMaps`,
`SurrealConsole/PerPixelLighting` and `SurrealConsole/ReliefIntensity`, so a pack can also be
compared against the original look by switching the first row off.

## Lighting

`Settings > Lighting` picks how level geometry is lit: `Baked` (default) or `Dynamic`. It is saved as
`SurrealConsole/DynamicLighting`.

Baked is Unreal's own model, computed by this port at load: the zone's ambient plus every light that
touches a surface, each with attenuation and n.l, shadow-tested against the level and written into
that surface's lightmap. The pixel shader multiplies the texture by that lightmap.

Dynamic skips the lightmap entirely and evaluates the same formula per pixel every frame, from the
zone's ambient and up to eight lights gathered per surface from the engine's light tree - the same
lights and the same falloff the bake uses, so the brightness matches. The point is that the lighting
is live: a light that changes during play changes the walls with it.

Dynamic also gives every light a shadow. When the mode is first used on a level, the strongest 32
lights each get a depth cube, rendered once: six 128x128 faces per light in one texture array, drawn
from the level's BSP polygons that fall within that light's radius. The light loop samples it with a
four-tap PCF comparison, so light no longer passes through walls and corners go dark. A light that
moves has its cube re-rendered from its new position, one light per frame at most.

The bake is a load-time hitch of a moment on the first frame of a level, and it costs about 12 MB of
texture memory. Only static geometry casts: things that move do not, so their shadows stay where the
bake left them. Lights beyond the first 32 (by brightness times radius squared) keep their light but
cast no shadow, and directional sky lighting is not involved at all - Unreal Gold's lights are point
lights.

Cost of Dynamic: the light query runs for every visible level surface instead of only pack surfaces,
the fragment shader runs up to eight lights per pixel with a shadow lookup each, where the baked path
used one lightmap sample. Expect a measurable frame-rate cost; Baked remains the default.

## Building from source

Needs Visual Studio 2022 Build Tools with MSVC 14.44, Windows SDK 10.0.26100 and Python 3 (the
engine build script generates its source list from the project's CMake files).

    bash uwp/build-engine-uwp.sh          # engine -> uwp/out-engine
    powershell -File uwp/make-layout.ps1  # stage uwp/layout
    powershell -File uwp/make-msix.ps1    # pack and sign -> uwp/msix/SurrealX.msix

`uwp/generated/winrt` holds the C++/WinRT projections the build compiles against, committed so a
clone builds without regenerating them. `make-msix.ps1` creates a local signing certificate on
first run and exports it to `uwp/msix/`; the private key is never committed, so a release package
is signed on one machine and your own builds by yours.

`docs/NOTES.md` documents the traps that cost real time here — the hanging `vcvars64`, the store
CRT, the mandatory activation factory — so they do not have to be rediscovered.

## Repository layout

- `src/SurrealEngine/` — upstream Surreal Engine at `4e693679`, plus the Surreal X changes
- `uwp/` — UWP host, package definition, build and packaging scripts, Device Portal client
- `dist/` — the signed package and certificate published with each release
- `docs/` — engineering notes (`docs/NOTES.md`) and development screenshots

## Licence

The Surreal X additions are zlib ([LICENSE](LICENSE)). The upstream engine, its bundled libraries
and the platform components keep their own terms, summarised in [THIRD-PARTY.md](THIRD-PARTY.md);
`src/SurrealEngine/LICENSE.md` is the authoritative notice file. Unreal Gold itself is not
included and must be supplied by the user.

This fork is out of tree on purpose: upstream asks that AI-assisted changes not be sent as pull
requests, so the fork is distributed here instead.

## Roadmap

**Next: specular from the texture's specs.** The pack has no specular map, but with the light
data already on the GPU a specular term from `Texture.Specular` is a small addition. After that,
per-light occlusion traces for the relief, and a quality setting for the actor light loop if
the Series S notices the cost.

After that, roughly in order: asynchronous map loading to cut the load screen short, autosave and
suspend/resume handling, controller remapping and per-axis aim tuning, and loading custom maps
from `E:\Unreal\Maps`.
