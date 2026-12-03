# Surreal X — Unreal Gold on Xbox Series

Surreal X runs **Unreal Gold** natively on Xbox Series in Developer Mode. It builds Unreal
Engine 1 through [Surreal Engine](https://github.com/dpjudas/SurrealEngine) and presents it
through D3D11 in a UWP app: no emulator and no streaming. The package contains the engine only;
maps, textures, sounds and music are read from your own Unreal Gold install on a USB drive.

## Status

1.1.17 is a playable single-player build. Working on hardware: boot to the campaign, level travel,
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

        WinAppDeployCmd.exe install -file dist\SurrealX-1.1.17.msix -ip <console-ip>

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
field of view, music and sound volume, the bump and height maps with their per-pixel lighting,
relief intensity and geometry relief all live in the console menu under **Settings**.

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

Four rows control this: `Bump and height maps` (the pack as a whole), `Per-pixel lighting` (the
level's lights, for both geometry and actors; off leaves the relief unshaded and actors on their
vertex lighting), `Relief intensity` (0-100%) and `Geometry relief` (off by default). They are
saved as `SurrealConsole/DetailMaps`, `SurrealConsole/PerPixelLighting`,
`SurrealConsole/ReliefIntensity` and `SurrealConsole/GeometryRelief`, so a pack can also be
compared against the original look by switching the first row off.

### Geometry relief

`Geometry relief` is the only row that changes the level's geometry rather than its shading. A BSP
surface reaches the renderer as a convex polygon with a handful of vertices, far too coarse to show
the map's shape, so with the row on each surface is subdivided while it is queued and every new
vertex is pushed along the surface normal by the height sampled from the pack's own mip. The
displacement uses the same curve and mean as the pixel shader's offset mapping, is centred on the
pack's mean height, and fades to zero over the last 16 units before the polygon's border so
neighbouring surfaces still meet exactly where they always did.

Vertex spacing comes from the texture, not the distance: a vertex every 2.5 texels (the texture
scale is its size in world units), up to 24 levels and 3072 vertices per surface. Coarser spacing
averaged the map's brick detail away and left only its large-scale gradient, so walls bowed like
hills. For the same reason each surface's average height is subtracted before displacing, so only
local detail moves a vertex.

Depth is `0.5 + 2.5 x Relief intensity` world units (up to 3): enough to read in the silhouette and
in the facet tilt the pixel shader's screen-space derivative frame picks up - the level's lighting
is baked into the lightmap, so a displaced vertex adds no shading of its own - and shallow enough
that a wall cannot turn into a hill.

It is bounded in three ways, because it is the only feature here that costs CPU time per surface:

- a distance gate (surfaces further than 1500 units keep their plain polygon),
- a per-frame vertex budget (65536 vertices; surfaces past it keep their plain polygon for that
  frame, so the cost of the worst case is relief, never a missing wall or a stalled frame),
- a per-surface cap of 3072 vertices, so no single floor can exhaust a ring buffer.

The two limits are ini-only, `SurrealConsole/GeometryReliefBudget` (2048-262144) and
`SurrealConsole/GeometryReliefDistance` (256-4000), so they can be tuned on the console without a
rebuild. The first run of a session logs
`D3D11Drv: geometry relief active, N levels, depth D, budget B vertices, gate G units`, and every
240 frames the draw statistics line reports the vertices, surfaces and fallbacks for the last
frame.

Only height maps the CPU can read are used: BC1's red channel (what the console's pack ships),
BC2's red channel, BC4, BC5's first channel, BC3's alpha channel and uncompressed BGRA8. A pack
that ships its heights in another format leaves the level flat and logs `geometry relief cannot
read this height map, this pack uses <format>` once. Note that this is deliberately not the
hull/domain shader path of 1.1.7-1.1.12; see `docs/NOTES.md`.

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
