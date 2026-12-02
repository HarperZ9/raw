# RAW DX12 Roadmap (v7.1.0, 2026-12-01)

Copyright (c) 2026 Zain Dana Harper. MIT License, see `LICENSE`.

RAW bridges legacy DirectX 11 Creation Engine worlds into a deterministic, open-source DirectX 12, DXR ray-tracing, and BuildLang simulation runtime where every graphics pass and engine hook is measured against known-answer checks.

## Delivered Through v7.1.0 (2026-12-01)

1. **DirectX 12 Translation & Superframe RHI Bridge (`#423`):** Shipped `d3d11.dll` (`raw::tx`), zero-copy shared D3D11/D3D12 depth/normal/color interop, froxel volumetrics, SSGI, GTAO, water/weather coupling, and Apex-70 DXIL shaders (`96/96` moving-camera pass).
2. **Creation Engine Runtime & 583-Check Verification Harness:** Shipped `raw_engine.dll`, `raw_skse.dll` standalone plugin host, Zydis fail-closed startup offset verifier, `1.6.1170` + `1.7.104` tables + RTTI scanner, `raw_forge_cli.exe`, and `ce_runtime_check.exe` (`583/583` checks passing).
3. **Mod SDK ABI v2.0 (`sdk/raw_mod_sdk.bld`):** Deterministic BuildLang C-ABI surface for gameplay, weather, audio, and shader extensions.

## Active 2026-2027 Horizons

- **N102 Hybrid Voxel+Polygon Live GI Coupling:** Feed `Superframe` `N102` watertight voxel-polygon distance fields directly into RAW DX12 multi-bounce diffuse/specular GI and acoustic occlusion.
- **Shader Model 6.9 / DXR 1.2 Opacity Micromaps & SER:** Expand retail-signed DXIL 1.9 shader execution reordering across dense foliage and alpha-tested Tamriel meshes.
- **Two-Way Standalone Native World Runner:** Stream clean-room `raw_forge_cli` worlds directly on the standalone `Superframe` DX12/Vulkan host with zero proprietary executable dependency.
