# Getting Started, Developer Workflow & Domain Migration Guide

**RAW: Rendering Advancement Workshop (`HarperZ9/raw`)** brings equation-governed lighting, reversed-Z hierarchical depth, Forward+ clustered lighting, live `F12` external HLSL hot-reloading, and DirectX 12 / BuildLang 2.0.0 interoperability (`RawBridge` `0x52415732`) to Skyrim Special Edition inside [**The Playground (`HarperZ9/superframe`)**](https://github.com/HarperZ9/superframe).

This guide covers:
1. **Player & Modder Quickstart** (Mod Organizer 2 deployment, presets, and zero-restart `F12`/`F11`/`F5` shader editing).
2. **Developer Build & Companion Playground Walkthrough** (building `RAW` with portable `vcpkg`, installing `Superframe` via 1-command `SHA256SUMS`, studying captured `F5` frames, compiling `40/40` `0`-ULP BuildLang parity modules, and running the Wave 2 Physical-Model FDTD/Navier Plate DAW).
3. **Domain Migration Playbooks & Verified Peer-Comparison Benchmarks** (migrating from legacy ENB / Community Shaders / D3D11 wrappers, Unity / Unreal renderers, and static WAV sample libraries).

## 1. Player & Shader Author Quickstart (Skyrim SE / AE / GOG)

### Step 1: Prepare a Clean Graphics Baseline

Because `RAW` owns `d3d11.dll` device, context, and swapchain interception alongside mid-frame phase dispatch, disable or remove conflicting D3D11 wrappers before launching:
- Legacy **ENBSeries** (`d3d11.dll`, `d3dcompiler_46e.dll`)
- **Community Shaders**
- **DXVK** and **D3D11 ReShade**

### Step 2: Deploy Through Mod Organizer 2 (Root Builder)

Arrange your mod folder so `d3d11.dll` maps to the Skyrim SE root directory (next to `SkyrimSE.exe`) and `RAW.dll` plus the external `Shaders/` directory map to `Data/SKSE/Plugins/`:

```text
<MO2 Mod>/Root/d3d11.dll
<MO2 Mod>/SKSE/plugins/RAW.dll
<MO2 Mod>/SKSE/plugins/RAW/Shaders/*.hlsl     (85 editable HLSL files)
<MO2 Mod>/SKSE/plugins/RAW/Shaders/*.hlsli    (SharedRAW.hlsli + common headers)
```

`RAW.ini` and `ShaderCache/` are created automatically under `Data/SKSE/Plugins/RAW/` on first launch.

### Step 3: Verify Pipeline Ownership & Select a Preset In-Game

1. Launch Skyrim SE through `skse64_loader.exe`.
2. Press **`INSERT`** once in-game to open the RAW ImGui studio overlay (or **`End`** on `RAW DX12` HUD builds).
3. Inspect **Pipeline Status** to confirm proxy connection, reversed-Z `HiZPyramid` initialization, and mid-frame `PostGeometry` dispatch.
4. Select **Performance**, **Quality**, or **Ultra** (or click **Recommended** for `GTAO` + Contact Shadows + Skylighting + `AgX` linear tonemapping). Settings save automatically to `RAW.ini` two seconds after any adjustment.

### Step 4: Edit Shaders Live Without Restarting the Game (`F12`, `F11`, `F5`)

RAW eliminates the quit-recompile-relaunch modding loop:

1. Open any `.hlsl` or `.hlsli` file inside `Data/SKSE/Plugins/RAW/Shaders/` in VS Code or Visual Studio.
2. Press **`F11`** in-game to display the per-pass GPU profiler (color-coded `< 1 ms`, `1..4 ms`, `> 4 ms` with historical min/avg/max).
3. Save your `.hlsl` edit and press **`F12`**. `ShaderLoader` checks file modification timestamps, recompiles only the edited shader(s), and swaps the GPU shader object on the very next frame. If your edit contains a syntax error, RAW keeps the prior working shader active and prints the exact D3DCompiler line error in the overlay.
4. Isolate individual effects via the `SceneCompositor` **Debug View** dropdown (AO, GI, SSR, Contact Shadows, Skylighting, Linear Depth, Reconstructed Normals, or Split-Screen A/B) and press **`F5`** to write uncompressed full-resolution `BMP` plates to `Data/SKSE/Plugins/RAW/Captures/`.
5. Press **`F10`** to capture a 600-frame GPU performance CSV trace for regression benchmarking.

## 2. Building `RAW` & Running The Playground (`Superframe 2.0+`)

### 2A. Compile `RAW` and `d3d11_proxy` from Source

Install Visual Studio 2022+ (Desktop development with C++ including C++23 and MASM), CMake 3.24+, and `vcpkg` (`x64-windows-static`). Point `$env:VCPKG_ROOT` to your `vcpkg` directory and run in PowerShell 5.1+:

```powershell
cmake -B build -S . -DVCPKG_TARGET_TRIPLET=x64-windows-static "-DCMAKE_TOOLCHAIN_FILE=$env:VCPKG_ROOT/scripts/buildsystems/vcpkg.cmake"
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
cmake --build build --config Release --target RAW --target d3d11_proxy --parallel
```

### 2B. Install The Playground (`Superframe`) With 1-Command `SHA256SUMS` Verification

RAW is engineered alongside [`HarperZ9/superframe`](https://github.com/HarperZ9/superframe) (The Playground). Install the verified Playground CLI and `raw_native_cli` reference renderer in one command:

Windows (PowerShell):
```powershell
irm https://raw.githubusercontent.com/HarperZ9/superframe/main/install.ps1 | iex
```

Linux / macOS:
```sh
curl -fsSL https://raw.githubusercontent.com/HarperZ9/superframe/main/install.sh | sh
```

Pass `-WithRawDx12` (PowerShell) or `--with-raw-dx12` (POSIX) for SHA-256 verification steps on optional `RAW DX12` runtime packages.

### 2C. Study Your `RAW` `F5` Captures & Explore Playground Tools

From a [`HarperZ9/superframe`](https://github.com/HarperZ9/superframe) checkout (Node 24+, Python 3.12+, `buildc 2.0.0+`):

```sh
# 1. Measure any RAW F5 capture (palette shares, value budget, nine 3840 px plates, SHA-256 study.json)
node superframe/tools/study.mjs raw_capture.png --out out/study/raw_capture
python -I superframe/tools/study_verify.py out/study/raw_capture/study.json superframe/schemas/study.schema.json

# 2. Generate a deterministic multi-medium piece (paint, living type, SVG/plotter lines, clay, sound, haptics)
npm run make -- "warm sodium lantern through winter snow, dark basalt arch" out/lantern --seed lantern --plot a4

# 3. Explore 181 typed nodes, test a physical node, or open the private local assistive room
node superframe/cli/superframe.mjs list
node superframe/cli/superframe.mjs try chladni.sand
node superframe/cli/superframe.mjs room

# 4. Build native/ C++23 reference renderer + 40/40 bit-exact 0-ULP BuildLang 2.0.0 parity suite
cmake -S native -B native/build -DCMAKE_BUILD_TYPE=Release
cmake --build native/build --config Release
buildc build --release native/bld
./native/bld/target/release/main
buildc run --release native/bld/hybrid_voxel_polygon_core.bld

# 5. Run Wave 2 Physical-Model FDTD/Navier Plate DAW (254/254 tests, live f32 WASAPI host, storms, 3D vocal tract)
python -m pytest -q -p no:cacheprovider --import-mode=importlib packages/daw/tests
node packages/daw/engine/impacts.mjs | buildc run packages/daw/bld/main.bld -- wasapi live
```

## 3. Domain Migration Playbooks & Verified Peer Benchmarks

### Playbook 1: From Legacy ENB / Community Shaders / D3D11 Wrappers to `RAW` & `RAW DX12 v7.0+`

Legacy Skyrim graphics wrappers grew out of closed D3D11 post-present hooks without hardware ray-tracing acceleration structures, automated moving-camera regression harnesses, or cross-language numerical verification. Building on **Elder ENB (`1,004,693` Nexus Mods downloads)**, `RAW` and its `RAW DX12 v7.0+` (`raw-rt9` Wave 1 + `Superframe`) runtime modernize every layer:

- **Pipeline Ownership vs Post-Present Guessing:** `d3d11_proxy` + `PhaseDispatcher` execute lighting and occlusion at `PostGeometry` before sky, particles, and UI composite over the scene, reading reversed-Z depth from `HiZPyramid` (`t19`).
- **DX12 + Hardware `RayQuery` (`RAW DX12 v7.0+`):** Translates D3D11 draw streams into a Direct3D 12 render graph (`raw::tx`, 65K bindless heap, `ExecuteIndirect`), maintaining a persistent 360-frame `TLAS` for SM 6.6 inline `RayQuery` GI, RTAO, and sun/area shadows alongside open 4K RILSS 8.5-4K FP16 upscaling, `48 kHz` FDN-8 spatial acoustics, and GPU trails.
- **Measured Moving-Camera Reliability:** Verified across **`96/96` live 4-scene moving-camera checks**, **`583/583` runtime invariants**, and **`0` D3D12 Debug Layer errors**, while preserving native compatibility with TruePBR (`_rmaos.dds`), Complex Material (`_m.dds`), and `1.5.97` / `1.6.x` / `1.7.x` SE, AE, and GOG executables.

### Playbook 2: From Unity / Unreal / Black-Box Renderers to `Superframe 2.0+` + `N102` + `N99`

When porting custom scenes, mods, or standalone games off heavyweight commercial engines into The Playground and `BuildLang 2.0.0`:

1. **Unify Voxels & Meshes (`N102` + `RawBridge` `0x52415732`):** Target the 240-byte `#[repr(C)]` `RawBridge` ABI (`native/bld/hybrid_voxel_polygon_core.bld`) sharing `33` primitives across `raw` and `superframe`. `N102` combines sparse-brick SVO ray-marching with watertight Q16.16 BVH triangle intersection at **`2,035,659` rays/s** in BuildLang 2.0.0 (**`79.3x` faster than Python**), zero seam/clipping leaks, `spirv-val` Vulkan 1.0 PASS, and `6/6` fail-closed controls (`-1021..-1026`).
2. **Collapse Foliage Overdraw (`N99` 8-Strip Octahedral Impostors):** Replace `128 KB` alpha-clipped LOD0 foliage meshes with `8 B/view` (`2x u32`) silhouette-fitted 8-strip octahedral impostors (`engine_octa_impostor_poc_n99.bld`): **`16,384x` geometry footprint collapse**, **`70.17%` pixel overdraw reduction**, **`44.85x` faster than C Naive Alpha-Clip Quad**, **`172.23x` faster than Python 8-strip**, and `0`-ULP exact hash **`8239835575043212461`** across BuildLang, C, Rust, and Python.
3. **Slash 4K PBR VRAM by `83.33%` (`OPT-052` `BuildLang-NTC610`):** Encode `64.00 MiB` BC7 4K PBR stacks into `10.67 MiB` latent grids (`packages/world/bld/ntc610_decoder.bld`) decoding at `38.32` to `48.93 dB` PSNR (`SSIM >= 0.9948`), backed by **`40/40` `0`-ULP C++23-to-BuildLang parity modules** and **`600/600` certified 5-backend GPU shaders** (`SPIR-V`, `WGSL`, `HLSL`, `GLSL`, `MSL`).

### Playbook 3: From Sample-Pack / Closed DAW Plugins to Wave 2 Physical-Model DAW

Replace multi-gigabyte static WAV sample packs and uncoupled game audio banks with `Superframe` `packages/daw/`:
- **`254/254` Verified Physics & Audio Tests:** Navier and clamped plates (Leissa 1969), Steinway Model B stiff waveguide strings, self-oscillating two-mass vocal folds, 44 Dresden MRI vocal tracts + 3D voxelized wave-equation vocal tract (`tract3d.py`), nasal/subglottal `airways.py`, and Few 1969 tortuous N-wave thunder + Marshall-Palmer rain + Minnaert bubble `storms.py`.
- **`69.35x` Real-Time Speedup:** Native BuildLang modal synthesis (`packages/daw/bld/`) computes **`384,000` filter-ticks in `11.00 ms`** at deterministic `48 kHz` (`69.35x` faster than Python), driving live WASAPI output and zero-latency `superframe.clap` / VST3 plugins locked to the renderer's `705,600,000` flicks/s clock.
