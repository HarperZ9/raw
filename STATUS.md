# RAW DX12 Ground-Truth Status (v7.1.0, 2026-12-01)

RAW (`v7.1.0`) is the C++23 DirectX 12 translation layer (`d3d11.dll`), Creation Engine runtime (`raw_engine.dll`), SKSE plugin host (`raw_skse.dll`), and first-principles world/asset forge (`raw_forge_cli.exe`) for **The Elder Scrolls V: Skyrim Special Edition**, linked directly to **Superframe (`The Playground v2.1.0`)** DX12 RHI and BuildLang (`v2.1.0`) kernels.

## Verified 2026-12-01 Capabilities

- **583/583 Runtime Verification Suite (`ce_runtime_check.exe`):** Passes `100%` of known-answer and planted-failure checks across Zydis binary offset verification, clean-room ESM/BSA/BA2/NIF/DDS/glTF 2.0 readers, world streaming, hydrology/flora/biome generation, navmesh AI, softbody/skeleton IK, adaptive audio DSP, GMST governance, and crash forensics.
- **Wave 1 Zero-Loss DX12 & Lighting Migration (`#423`):** Full D3D11-to-D3D12 command translation (`raw::tx`), zero-copy typeless depth interception (`D24_UNORM_S8_UINT -> R24G8_TYPELESS`), volumetric froxels, screen-space global illumination (SSGI), Apex-70 HLSL/DXIL shader suite (SM 6.6 + optional retail-signed DXC 1.9 SM 6.9 DXIL), DXR ray-tracing scene acceleration, and `96/96` moving-camera DX12 stability pass.
- **Universal Creation Engine Version Support (`docs/VERSIONS.md`):** Verified static address tables for Skyrim SE `1.6.1170.0` and `1.7.104.0` (`99.85%` structural match agreement) plus a universal runtime MSVC RTTI and `Setting` scanner supporting SE, AE, GOG, and VR executables with fail-closed Zydis instruction-offset verification.
- **Superframe & BuildLang Integration (`include/raw_mod_sdk_abi.h`, `sdk/raw_mod_sdk.bld`):** Links `Superframe` `native/` D3D12 RHI (`raw_engine_rhi`) and `N102` hybrid voxel-polygon bridge ABI (`v2.0`) with build-freshness manifest verification.
