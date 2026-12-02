# Changelog

All notable changes to RAW DX12 (`HarperZ9/raw`) are documented in this file. Every graphics pass, Creation Engine runtime hook, binary offset table, and asset parser is held to deterministic build and runtime verification checks.

## 7.1.0 (2026-12-01)

RAW DX12 7.1.0 unifies the Wave 1 DirectX 12 translation and lighting suite, the 583-check Creation Engine runtime verification harness, the BuildLang Mod SDK ABI v2.0, and the Superframe v2.1.0 D3D12 RHI bridge under the 2026-12-01 Sovereign Stack release standard.

- **Wave 1 Zero-Loss DirectX 12 & Lighting Migration (`#423`):** Shipped full D3D11-to-D3D12 proxy translation (`d3d11.dll` / `raw::tx`), zero-copy typeless depth sharing (`D24_UNORM_S8_UINT` to `R24G8_TYPELESS`), volumetric froxels, screen-space global illumination (SSGI), GTAO, Apex-70 HLSL/DXIL shaders (Shader Model 6.6 plus retail-signed DXC 1.9 Shader Model 6.9 DXIL), DXR ray-tracing acceleration, and a `96/96` moving-camera DX12 stability pass.
- **583/583 Runtime Verification Suite (`ce_runtime_check.exe`):** Verified `100%` pass rate across Zydis startup instruction-offset checks, clean-room ESM/BSA/BA2/NIF/DDS/glTF 2.0 parsers, Tamriel streaming, hydrology/biome/flora synthesis, navmesh and game-theory AI, softbody/skeleton IK, adaptive audio DSP, and crash forensics.
- **Universal Runtime Version Layer & Mod SDK ABI v2.0:** Verified static tables for Skyrim SE `1.6.1170.0` and `1.7.104.0` (`99.85%` agreement) plus universal runtime RTTI/Setting scanning, `raw_skse.dll` standalone plugin hosting, `raw_forge_cli.exe`, and synchronized `CMakeLists.txt`, `vcpkg.json`, `STATUS.md`, and `ROADMAP.md` on `v7.1.0`.
