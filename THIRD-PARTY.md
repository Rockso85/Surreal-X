# Third-party components

`src/SurrealEngine/LICENSE.md` is the authoritative notice file for the engine and everything
bundled with it. This page summarises what matters when redistributing a build or a binary.

## Engine

The root `LICENSE` applies zlib to the Surreal X additions (the UWP host in `uwp/`, the
XAudio2 device, the UWP window backend and the console menu); the files under
`src/SurrealEngine/` keep the upstream terms below.

- **Surreal Engine** — zlib. Copyright (c) 2021-2026 Magnus Norddahl, Lupert Everett and
  contributors. This fork alters it; the alterations are the commits after the upstream snapshot
  `4e693679`, which is the first commit in this repository.
- **SurrealVideo** — GNU LGPL 2.1 or later. The console build does **not** compile or ship it
  (`VideoPlayer.cpp` returns early under `SURREAL_CONSOLE`), so the packaged game carries no
  LGPL object code. The source stays in the tree with its own `README.md`.
- **SurrealWidgets / SurrealGPU** — separate parts of the Surreal Engine project, each with
  its own zlib `LICENSE.md` in its directory, except the third-party code listed below.

## Bundled libraries (all under `src/SurrealEngine/Thirdparty/`)

| Component | Licence |
| --- | --- |
| OpenMPT, including its bundled Crypto++ | BSD-3-Clause / Boost Software Licence |
| FFmpeg (under SurrealVideo) | LGPL 2.1+ |
| volk, r8brain, miniz, vk_mem_alloc, stb_vorbis | MIT |
| Vulkan headers | Apache-2.0 |
| ShaderCompiler (glslang lineage) | BSD-3-Clause |
| kissfft | BSD-3-Clause |
| dr_flac, dr_wav | Public domain / MIT-0 |
| minimp3 | CC0 |
| MurmurHash3 | Public domain |
| TinySHA1 | MIT |

## Platform and toolchain

- **C++/WinRT projections** in `uwp/generated/winrt` — generated from the Windows SDK metadata by
  Microsoft's `cppwinrt.exe`, MIT.
- Direct3D 11, DXGI, XAudio2, XInput and the Windows Runtime are operating-system components and
  are not redistributed here.
- Decompression and audio codecs are compiled into the package as described above; the package
  contains no Unreal Gold game data.

## Game data

Unreal Gold itself is not freeware. Nothing in this repository or its releases contains game
data: maps, textures, sounds, music and the `.u` packages must come from the user's own copy of
the game.
