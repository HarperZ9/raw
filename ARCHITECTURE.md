# RAW Architecture Reference

Technical reference for **RAW: Rendering Advancement Workshop** (`HarperZ9/raw`) and its `RawBridge` (`0x52415732`) binary interface with [**The Playground (`HarperZ9/superframe`)**](https://github.com/HarperZ9/superframe).

By Zain Dana Harper.

## 1. Skyrim Engine Fundamentals

### Depth Convention
- Skyrim SE renders **standard D3D11 depth**: `near = 0.0`, `far = 1.0`.
- `HiZPyramid` (`CSCopy`) converts depth immediately to **reversed-Z**: `reversed_z = 1.0-depth`.
- Every RAW effect shader reads reversed-Z from `HiZPyramid` (`t19`) or view-space linear depth in game units from `SharedGPUResources` (`t31`).

### 9-Phase Render Order (`RenderPhaseDetector`)
`d3d11_proxy` classifies Skyrim SE's frame into nine deterministic stages via DSV-unbind and render-target transitions:

```text
Unknown(0) -> DepthPrepass(1) -> ShadowMap(2) -> GeometryMain(3)
-> Decals(4) -> Sky(5) -> AlphaBlend(6) -> PostProcess(7) -> UI(8)
```

### Projection Matrix (Row-Major)
```text
[0]  = 1 / (aspect * tan(fov / 2))
[5]  = 1 / tan(fov / 2)
[10] = f / (f-n)
[11] = -(n * f) / (f-n)
[14] = 1.0
```

### World Scale & Display Constants
```text
near  = 15.0        (~21 cm)
far   = 353840.0    (~5 km)
gamma = 1.6         (Creation Engine legacy curve prior to linear ColorPipeline)
1 unit ~ 1.43 cm
```

## 2. Mid-Frame Dispatch Lifecycle (`PhaseDispatcher`)

1. `PhaseDispatcher::OnPhaseChange` fires synchronously from the `d3d11.dll` proxy callback on phase transition (`PostGeometry` after `GeometryMain`, and `PreUI` before `UI`).
2. `SceneMatrices::UpdateFromNiCamera()` extracts live view, projection, inverse matrices, and previous-frame transforms directly from `NiCamera`.
3. `D3D11StateBackup` snapshots the complete pipeline state (`OM`, `RS`, `IA`, `VS`, `PS` + constant buffers, `CS` + UAVs/SRVs).
4. `OM` render targets and depth-stencil views are unbound cleanly to prevent D3D11 SRV/DSV read-write hazards.
5. `RenderPipeline::ExecuteStage` dispatches all registered compute and fullscreen passes for that stage and updates GPU profiler timestamps.
6. `D3D11StateBackup` restores the exact game pipeline state before returning control to the engine (`PrePresent` fallback remains toggleable via `F7`).

## 3. Mandatory Invariants for Effect Shaders

### Rule 1: Read Depth Strictly Through `HiZPyramid`
Never bind the game's live DSV texture directly inside an effect pass. Always bind `HiZPyramid` (`t19`) or linearized depth (`t31`):

```cpp
auto& hiz = HiZPyramid::Get();
if (hiz.IsInitialized() && hiz.GetSRV()) {
    depthSRV = hiz.GetSRV();
}
```

### Rule 2: Render-Target Format Guard
Any pass writing to `ctx.gameSceneRTV` must verify the RTV format before dispatch. Auxiliary engine passes occasionally bind temporary `R8G8_UNORM` targets during phase transitions.

### Rule 3: World-Radius to Screen-Pixel Projection
```hlsl
// Proj[0][0] maps view-space X/Z into NDC; multiply by half screen width for pixels:
float pixelRadius = worldRadius * Proj[0][0] / viewZ * float(ScreenDims.x) * 0.5;
```

### Rule 4: Lazy Format Matching on Scene Color Copies
`ID3D11DeviceContext::CopyResource` requires identical dimensions and DXGI format. Inspect the live scene RT descriptor each frame and recreate the scratch copy texture lazily if resolution or HDR format changes.

### Rule 5: Temporal History Initialization & Convergence
- Clear temporal UAV histories with `ClearUnorderedAccessViewFloat` rather than `ClearRenderTargetView`.
- Bypass temporal history blend on the first three frames (`FrameIndex < 3`) after cell load or resolution reset.
- Keep exponential moving-average blend factors inside `0.15` to `0.25` paired with motion-vector neighborhood clamping.

### Rule 6: `PostGeometry` Sky-Pixel Guard
At `PostGeometry`, `Sky(5)` has not executed yet. Any pass compositing into the scene RTV at `PostGeometry` must skip sky pixels (`reversed_z < 0.0001`) so sky dome radiance stays unattenuated.

## 4. Shared SRV Slot Map (`t17` to `t38`)

`SRVInjector` reserves high-register SRV slots (`t17..t38`) so game material bindings (`t0..t16`) never collide with RAW buffers:

```text
t17  LuminanceHistogram        (256-bin GPU exposure histogram)
t18  LUTManager                (3D colour grading LUTs)
t19  HiZPyramid                (reversed-Z hierarchical depth mip chain)
t20  GTAORenderer              (visibility-bitmask ambient occlusion)
t21  ClusteredLighting         (16x16x32 froxel cluster grid)
t22  TAAManager                (temporal anti-aliasing history)
t23  [reserved / Mod SDK]
t24  [reserved / Mod SDK]
t25  MaterialClassifier        (per-pixel material classification ID)
t26  SSGIRenderer              (screen-space diffuse GI)
t27  SSRRenderer               (Hi-Z specular reflections)
t28  ContactShadowRenderer     (screen-space contact shadow mask)
t29  SkylightingRenderer       (hemisphere sky visibility)
t30  SharedGPUResources        (spatiotemporal blue-noise array)
t31  SharedGPUResources        (view-space linearized depth)
t32  IndirectSpecularRenderer  (indirect specular bounce)
t33  VolumetricLighting        (froxel in-scatter + transmittance)
t34  DynamicCubemapRenderer    (captured environment cubemap)
t35  ClusteredLighting         (punctual light descriptor buffer)
t36  ClusteredLighting         (cluster light index list)
t37  VolumetricClouds          (cloud ray-march scatter + transmittance)
t38  AtmosphereRenderer        (transmittance + celestial radiance)
```

## 5. Configuration, Selective Hot-Reload & Tonemapping

### `ConfigManager` (`Data/SKSE/Plugins/RAW/RAW.ini`)
- Loads startup presets and per-pass parameters on plugin init.
- Auto-saves changes with a 2-second debounce whenever parameters change in the `INSERT` ImGui debug GUI.
- Built-in presets:
  1. **Performance:** `GTAO` (2 directions, 4 steps) + Contact Shadows + Bloom + AgX.
  2. **Quality:** `GTAO` (4 directions, 8 steps) + Contact Shadows + Skylighting + half-res `SSR` + Bloom + full `ColorPipeline`.
  3. **Ultra:** `GTAO` (6 directions, 12 steps) + Contact Shadows + Skylighting + `SSR` + 4-pass `SSGI` + full `ColorPipeline`.

### `ShaderLoader` & `ShaderReload` (`F12` Live Loop)
- Reads all 85 `.hlsl` and `.hlsli` files from `Data/SKSE/Plugins/RAW/Shaders/` using `D3D_COMPILE_STANDARD_FILE_INCLUDE`.
- Pressing **`F12`** checks `last_write_time` stamps on disk, invalidates `ShaderCache` entries only for modified shaders, recompiles live, and either swaps the active shader pointer (green status) or preserves the prior working shader while displaying D3DCompiler line numbers on the ImGui error overlay.

### 12 Linear Tonemapping Operators (`ToneMapManager` + `ColorPipeline`)
`AgX`, `AgX Punchy`, `ACES Fitted`, `ACES Narkowicz`, `PBR Neutral (Khronos)`, `Reinhard Extended`, `Hejl-Burgess`, `Uncharted 2`, `Lottes`, `Uchimura (Gran Turismo)`, `Tony McMapface`, and `Linear`.

## 6. `RawBridge` (`0x52415732`) Interop ABI & `RAW DX12 v7.0+` Architecture

To eliminate architectural duplication between `HarperZ9/raw`, `HarperZ9/superframe` (`native/` and `native/bld/`), and `games/low-water/`, RAW shares the **240-byte `#[repr(C)]` `RawBridge` ABI** (`native/bld/hybrid_voxel_polygon_core.bld` in `superframe`, `33` deduplicated primitives):

| C-Layout Struct | Byte Size | Shared Fields Across `RAW`, `Superframe`, and `BuildLang` |
| :- | :-: | :- |
| `RawBridgeFrameDesc` | `48 B` | `magic = 0x52415732` (`"RAW2"`), `abi_version`, `frame_index`, `width`, `height`, `flags`, `consumer_mask`, `struct_bytes`, `svo_brick_count`, `poly_tri_count` |
| `RawBridgeCameraDesc` | `64 B` | Q16.16 / f32 orthonormal camera basis (`origin`, `forward`, `right`, `up`), `fov_tan`, `z_near`, `z_far`, packed Halton jitter |
| `RawBridgeLightAtmoDesc` | `64 B` | Sun direction and spectral radiance, Rayleigh/Mie/ozone atmospheric scale heights, PSSM cascade count, froxel slice count, AO weight, exposure |
| `RawBridgeImpostorDesc` | `32 B` | `N99` 8-strip silhouette-fitted octahedral impostor count, strip count (`8`), `bytes_per_view` (`8`), atlas resolution, LOD switch distance |
| `RawBridgeVoxelBrickDesc` | `32 B` | `N102` SVO root octant mask, brick count/dimension, voxel scale, conservative clearance epsilon, and zero-clipping seam-weld margin |

In the **`RAW DX12 v7.0+` (`raw-rt9` Wave 1)** runtime line, `d3d11.dll` translates Creation Engine D3D11 calls directly into a Direct3D 12 render graph (`raw::tx` + 65K bindless descriptor heap + `ExecuteIndirect`), maintaining a persistent 360-frame `BLAS`/`TLAS` for Shader Model 6.6 inline `RayQuery` GI/RTAO/shadows, 4K RILSS 8.5-4K FP16 temporal upscaling, `48 kHz` FDN-8 spatial acoustics, and GPU trails (`96/96` live 4-scene moving-camera pass, `583/583` runtime checks, `0` D3D12 Debug Layer errors).

## 7. Source File Map

### Core SKSE Plugin (`src/core/`)

| File | Responsibility |
| :- | :- |
| `main.cpp`, `BootDiagnostics.cpp` | SKSE plugin entry point, deterministic subsystem initialization order, boot health log |
| `D3D11Hook.cpp/h`, `D3D11StateBackup.h` | Proxy handshake, `Present` hook, ImGui host, full pipeline state save/restore |
| `PhaseDispatcher.cpp/h`, `RenderPipeline.cpp/h` | Mid-frame proxy phase callbacks, pass stage orchestration, frame heartbeat |
| `RenderPassManager.cpp/h`, `ComputeManager.cpp/h` | Fullscreen VS+PS and CS dispatch wrappers with hazard-safe unbinding |
| `SceneData.cpp/h`, `SceneObserver.cpp` | `NiCamera` view/projection extraction and cell/weather state tracking |
| `SharedGPUResources.cpp/h`, `SRVInjector.cpp/h` | Linearized depth (`t31`), blue noise (`t30`), vanilla params (`b7`), `t17..t38` injection |
| `HiZPyramid.cpp/h`, `MotionVectorGen.cpp/h` | Standard-to-reversed-Z depth pyramid and per-pixel camera/velocity vectors |
| `ClusteredLighting.cpp/h`, `MaterialClassifier.cpp/h` | Forward+ 2,048-light froxel culling and per-pixel material classification (`t25`) |
| `ShaderLoader.cpp/h`, `ShaderReload.cpp/h`, `ShaderCache.cpp/h` | External `.hlsl` compiler, `F12` selective timestamp reload, FNV-1a bytecode cache |
| `GPUProfiler.cpp/h`, `FrameCapture.cpp/h`, `TextureDump.cpp/h` | `F11` GPU query timer overlay, `F10` 600-frame CSV trace, `F5` BMP buffer dump |
| `DebugGUI.cpp/h`, `RmlD3D11.cpp`, `NavMeshVisualizer.cpp`, `SkeletonVisualizer.cpp` | `INSERT` ImGui inspector, shader error overlay, split-screen A/B view, world visualizers |
| `GTAORenderer`, `ContactShadowRenderer`, `SkylightingRenderer`, `SSRRenderer`, `SSGIRenderer` | Active `PostGeometry` lighting, occlusion, reflection, and global illumination passes |
| `DenoiseManager`, `WeatherParameterManager`, `SceneCompositor` | Spatiotemporal bilateral/motion denoise, 9-weather modulation, multi-bounce composite |
| `LuminanceHistogram`, `BloomRenderer`, `ToneMapManager`, `ColorPipeline`, `LUTManager`, `TAAManager` | Active `PreUI` auto-exposure, 13-tap HDR bloom, 12 tonemappers, 12-stage grading, TAA |

### D3D11 Proxy (`src/d3d11_proxy/`)

| File | Responsibility |
| :- | :- |
| `proxy_main.cpp`, `ProxyAPI.h`, `d3d11_trampolines.asm` | System `d3d11.dll` forwarding exports and cross-DLL `ProxyInterface` handshake |
| `WrappedDevice.cpp/h`, `WrappedContext.cpp/h`, `WrappedSwapChain.cpp/h` | `ID3D11Device`, `ID3D11DeviceContext`, and `IDXGISwapChain` interception |
| `RenderPhaseDetector.cpp/h`, `DepthOwnership.cpp/h` | 9-phase heuristic state machine and zero-copy DSV resource capture |
| `MaterialPipeline.cpp/h`, `AlbedoExtractor.cpp/h`, `CBDirtyTracker.cpp/h`, `OcclusionCuller.cpp/h` | DXBC shader inspection, G-buffer albedo capture, constant-buffer dirty tracking, culling |
