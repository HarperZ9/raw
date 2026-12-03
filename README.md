# RAW: Rendering Advancement Workshop

Real-time game graphics should answer to physical light transport and inspectable mathematics rather than black-box post-processing gloss. Most legacy game wrappers bolt unverified screen-space color filters onto the end of a frame after geometry, depth, and motion context have already been discarded, forcing shader authors through full game restarts and leaving players with shimmer, crushed shadows, and single-core draw bottlenecks.

**RAW (`HarperZ9/raw`)** is the Creation Engine rendering and shader engineering bridge inside [**The Playground (`HarperZ9/superframe`)**](https://github.com/HarperZ9/superframe) and the 5-flagship Sovereign Epistemics Stack anchored at [harperz9.github.io](https://harperz9.github.io/). Growing directly out of **Elder ENB (`1,004,693` Nexus Mods downloads)**, RAW takes ownership of the render pipeline from the inside: intercepting device, context, and swapchain state to classify nine mid-frame render phases, building a reversed-Z hierarchical depth pyramid (`HiZPyramid`), running Forward+ clustered lighting across 2,048 dynamic lights, and executing every HLSL pass from external disk files with sub-second **`F12` live hot-reload**, **`F11` per-pass GPU profiling**, and **`F5` full-resolution buffer capture**.

Across the unified Playground engine (`RAW DX12 v7.3.0` / `raw-rt9` Wave 1 + `Superframe 2.2.0` `RawBridge` `0x52415732` & 320-byte `RawBridge v7.3` `0x52415737` ABIs), RAW scales from mid-frame D3D11 SKSE pipeline ownership to DirectX 12 + Shader Model 6.6 hardware `RayQuery` global illumination, Lekner-Dorfman physical wet-porosity basalt darkening, 2100K sodium lamp-cone weather transport, coupled 65,536-grain 3D Drucker-Prager granular & ripple physics (`0`-byte C++23/BuildLang ABI drift), 4K RILSS 8.5-4K temporal upscaling, `48 kHz` FDN-8 spatial acoustics, `N102` watertight hybrid voxel+polygon ray-marching (`2,035,659` rays/s), `N99` 8-strip octahedral impostors (`70.17%` pixel overdraw reduction), and `40/40` bit-exact `0`-ULP BuildLang 2.2.0 parity modules.

- **Installing in MO2, hot-reloading HLSL, or migrating from ENB / Community Shaders / Unity / Unreal?** Read [**Getting Started, Developer Workflow & Domain Migration Guide (`docs/GETTING-STARTED-AND-MIGRATION.md`)**](docs/GETTING-STARTED-AND-MIGRATION.md).
- **Working on depth conventions, SRV slots (`t17..t38`), mid-frame state backup, or the 240-byte `RawBridge` ABI?** Read [**Architecture Reference (`ARCHITECTURE.md`)**](ARCHITECTURE.md).

## Core rendering & post-processing pipeline

Every shader in RAW loads from external `.hlsl` and `.hlsli` files on disk (`Data/SKSE/Plugins/RAW/Shaders/`, 85 shader sources) with `#include` support (`SharedRAW.hlsli`) and FNV-1a disk caching (`ShaderCache`).

### Mid-frame `PostGeometry` & lighting passes

| Pass / Subsystem | Published Mathematical Basis & Mechanism | Pipeline Stage & Slot |
| :- | :- | :- |
| **Reversed-Z `HiZPyramid`** | Standard-to-reversed-Z (`1.0-depth`) compute copy + full mip chain + linearized view-space Z | `t19` (Hi-Z), `t31` (linear Z) |
| **Forward+ `ClusteredLighting`** | `16 x 16 x 32` frustum cluster grid binning up to `2,048` punctual lights per frame | `t21`, `t35`, `t36` |
| **Ground-Truth Ambient Occlusion (`GTAO`)** | Jimenez et al. 2019 visibility bitmask hemisphere integration + spatial/temporal motion-vector denoise | `PostGeometry` (`t20`) |
| **Contact Shadows** | Reversed-Z screen-space directional ray march + spatial denoise | `PostGeometry` (`t28`) |
| **Hemisphere Skylighting** | Screen-space sky-dome visibility integration + temporal reprojection | `PostGeometry` (`t29`) |
| **Hi-Z Screen-Space Reflections (`SSR`)** | McGuire & Mara 2014 hierarchical depth march + temporal motion-vector resolve | `PostGeometry` (`t27`) |
| **Screen-Space Global Illumination (`SSGI`)** | Crassin 2011 4-pass voxel/screen-space cone tracing + multi-bounce temporal accumulation | `PostGeometry` (`t26`) |
| **`SceneCompositor` & Weather Modulation** | Multi-bounce AO + shadow + skylighting + GI + specular blend modulated across 9 weather categories | `PostGeometry` / `PrePresent` |

### `PreUI` HDR finishing & colour pipeline

| Stage | Mathematical Basis & Capabilities | Pipeline Stage & Slot |
| :- | :- | :- |
| **GPU `LuminanceHistogram` & Auto-Exposure** | 256-bin compute luminance reduction driving physical camera adaptation | `t17` |
| **HDR `BloomRenderer`** | Karis 2013 anti-firefly prefilter + Jimenez 2014 13-tap dual-filter downsample/upsample chain | `PreUI` |
| **`ToneMapManager` (12 Operators)** | `AgX`, `AgX Punchy`, `ACES Fitted`, `ACES Narkowicz`, `PBR Neutral (Khronos)`, `Reinhard Extended`, `Hejl-Burgess`, `Uncharted 2`, `Lottes`, `Uchimura`, `Tony McMapface`, `Linear` | `PreUI` |
| **12-Stage `ColorPipeline` & `LUTManager`** | Scene-linear film emulation, ASC CDL slope/offset/power, AgX chroma preservation, and 3D LUT transforms | `PreUI` (`t18`) |

An additional 17 specialized renderers (`SDSMCascades`, `VolumetricClouds`, `VolumetricLighting`, `Atmosphere`, `SubsurfaceScattering`, `IndirectSpecular`, `DynamicCubemap`, `GrassLighting`, `TreeLODLighting`, `WaterBlending`, `ScreenSpaceDecals`, `ParticleLighting`, `DoF`, `Lens`, `Underwater`, `TemporalSuperRes`, `FrameGenerator`) ship as preserved C++23 + HLSL modules in `src/core/` and `Shaders/` alongside the `RAW DX12 v7.0+` (`raw-rt9` Wave 1) hardware ray-tracing runtime.

## Verified peer-comparison benchmarks (`RAW` + `Superframe 2.0+` + `BuildLang 2.0.0`)

Full domain migration playbooks and reproducible commands are documented in [`docs/GETTING-STARTED-AND-MIGRATION.md`](docs/GETTING-STARTED-AND-MIGRATION.md).

| Domain & Capability | RAW / Superframe / BuildLang 2.0.0 | Legacy / Competitor Baseline | Verified Result |
| :- | :- | :- | :- |
| **Creation Engine DX12 Runtime (`RAW v7.0+`)** | `raw-rt9` Wave 1 DX12 + SM 6.6 `RayQuery` + 4K RILSS 8.5-4K + `48 kHz` FDN-8 audio | Legacy single-threaded D3D11 ENB / wrapper silos | **`96/96` moving-camera 4-scene pass**, **`583/583` runtime checks**, `0` D3D12 errors, Elder ENB `1,004,693`-download lineage |
| **Hybrid Voxel + Polygon Core (`N102`)** | `hybrid_voxel_polygon_core.bld` + 240-byte `RawBridge` (`0x52415732`) ABI | Python reference / split mesh-voxel passes | **`2,035,659` rays/s (`79.3x` vs Python)**, `0` clipping/seam leaks, `spirv-val` Vulkan 1.0 PASS, `33` shared primitives |
| **Silhouette Octahedral Impostors (`N99`)** | 8-Strip Silhouette-Fitted Impostors (`8 B/view`) | 128 KB LOD0 mesh / C Naive Alpha-Clip Quad | **`16,384x` geometry collapse**, **`70.17%` pixel overdraw reduction**, **`44.85x` vs C Naive Quad**, `0`-ULP hash `8239835575043212461` |
| **4K PBR Texture VRAM (`OPT-052`)** | `BuildLang-NTC610` latent-grid + inline MLP decoder | 64.00 MiB BC7 / 170.67 MiB RGBA8 4K PBR stack | **`10.67 MiB` (`-83.33%` VRAM vs BC7)** at `38.32` to `48.93 dB` PSNR (`SSIM >= 0.9948`) |
| **Renderer & Multi-API Shader Parity** | `40/40` `native/bld/` modules + `600/600` 5-backend GPU shaders | Single-API unverified shader binaries | **`0`-ULP bit-exact C++23 parity (`40/40`)** across `SPIR-V`, `WGSL`, `HLSL`, `GLSL`, and `MSL` |
| **Scene-Coupled Physical Acoustics (`Wave 2 DAW`)** | `Superframe` `packages/daw/` (`bld/dsp.bld`, Navier plates, 3D vocal tract) | Python DSP loops / static WAV sample banks | **`384,000` filter-ticks in `11.00 ms` (`69.35x` vs Python)**, `254/254` physics/audio tests PASS at `48 kHz` |

## Build from source

Requires Visual Studio 2022+ (MSVC C++23 and MASM), CMake 3.24+, `vcpkg` (`x64-windows-static` triplet with `CommonLibSSE-NG`, `imgui`, `RmlUi`, and `freetype`), and the Windows 10/11 SDK.

Set `$env:VCPKG_ROOT` to your local `vcpkg` installation directory and run in PowerShell 5.1+:

```powershell
cmake -B build -S . -DVCPKG_TARGET_TRIPLET=x64-windows-static "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
cmake --build build --config Release --target RAW --parallel
cmake --build build --config Release --target d3d11_proxy --parallel
```

## Deploy (Mod Organizer 2 Root Builder)

Remove conflicting D3D11 wrappers (`d3dcompiler_46e.dll`, legacy ENB `d3d11.dll`, Community Shaders, DXVK, or D3D11 ReShade) before deploying:

```text
<mod>/Root/d3d11.dll
<mod>/SKSE/plugins/RAW.dll
<mod>/SKSE/plugins/RAW/RAW.ini          (auto-generated and debounced on change)
<mod>/SKSE/plugins/RAW/Shaders/*.hlsl   (85 external hot-reloadable shader files)
<mod>/SKSE/plugins/RAW/Shaders/*.hlsli
<mod>/SKSE/plugins/RAW/ShaderCache/     (auto-generated FNV-1a bytecode cache)
```

## Live shader development workflow (zero game restarts)

Edit any `.hlsl` or `.hlsli` file in `Data/SKSE/Plugins/RAW/Shaders/`, save, and press **`F12`** in-game. `ShaderLoader` detects modified timestamps, recompiles changed shaders on the next frame, swaps the live shader object on success, or retains the working shader and displays compiler line diagnostics in the ImGui overlay on syntax error.

| Hotkey | Action |
| :- | :- |
| `INSERT` | Toggle ImGui debug GUI, preset switcher (`Performance`, `Quality`, `Ultra`), and pass inspector |
| `F5` | Dump full-resolution pass textures (`BMP`) to `Data/SKSE/Plugins/RAW/Captures/` for pixel inspection |
| `F7` | Toggle mid-frame `PostGeometry` phase dispatch (`PrePresent` fallback comparison) |
| `F8` | Toggle all compute shader passes (`A/B` isolation) |
| `F9` | Toggle all fullscreen render passes (`A/B` isolation) |
| `F10` | Record a 600-frame per-pass GPU timing trace to CSV (or cycle lighting mode on DX12 HUD builds) |
| `F11` | Toggle live per-pass GPU profiler overlay (sorted by ms cost and frame-budget share) |
| `F12` | Selective live hot-reload of modified external `.hlsl` / `.hlsli` shaders from disk |

## One unified 5-flagship stack

RAW connects Creation Engine worlds directly to the 5-flagship Sovereign Epistemics Stack at [harperz9.github.io](https://harperz9.github.io/):

- **[The Playground (`HarperZ9/superframe`)](https://github.com/HarperZ9/superframe):** Host engine housing `native/` (`raw-cert/2` AO/colour/PBR oracles), `40/40` `0`-ULP `native/bld/` modules, `N102` `RawBridge` (`0x52415732`), `OPT-052` `BuildLang-NTC610`, Wave 2 Physical-Model DAW (`254/254` tests), and `study.mjs` 3840 px diagnostic frame studies.
- **[BuildLang (`HarperZ9/buildlang`, `buildc 2.0.0`)](https://github.com/HarperZ9/buildlang):** Self-hosted zero-C compiler (`GAPS=0`) powering `RAW` Mod SDK v2.0 kernels, `N99` octahedral impostors, and `600/600` 5-backend GPU shaders.
- **[The Flywheel (`HarperZ9/flywheel`, `v2.1+`)](https://github.com/HarperZ9/flywheel)** & **[The Commons (`HarperZ9/cmmns`, `v3.11+`)](https://github.com/HarperZ9/cmmns):** Cryptographic `engine-receipt/1` sealing, Three-Plate Oracle verification, and RFC 6962 provenance proofs.

## Documentation & notices

- [`docs/GETTING-STARTED-AND-MIGRATION.md`](docs/GETTING-STARTED-AND-MIGRATION.md): Full installation, zero-restart shader authoring, Playground CLI integration, domain migration playbooks, and peer benchmarks.
- [`ARCHITECTURE.md`](ARCHITECTURE.md): Skyrim SE depth/matrix math, mid-frame state backup, mandatory shader invariants, SRV slot map (`t17..t38`), and `RawBridge` (`0x52415732`) C ABI layout.
- [`LICENSE.md`](LICENSE.md): Copyright and third-party open-source notices (`CommonLibSSE-NG`, `Dear ImGui`, `vcpkg`, `DirectX Headers`). Not affiliated with or endorsed by Bethesda Softworks, NVIDIA, or ENBSeries.

By Zain Dana Harper.
