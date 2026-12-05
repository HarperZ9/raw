#pragma once
// ShaderCbAtlas: every vertex and pixel shader the game creates is decoded once (DxbcCbufferMap) and kept by
// pointer, so any draw's object-to-world matrix can be read from the bound constant buffer at the exact slot and
// rows the shader's own bytecode uses. No layout is assumed.
//
// Atlas output (game folder):
//   raw_engine_out/shader_cb_atlas.tsv : one line per unique shader (hash, stage, every cbuffer, decoded transforms)
//   raw_engine_out/shader_atlas/*.dxbc : the bytecode itself, for offline re-decoding and regression tests
//                                        ([RAW] DumpShaders=1 in d3d11_proxy.ini, default 1)
// Original work, MIT.
#include <d3d11.h>
#include <cstdint>

#include "../core/dxbc/DxbcCbufferMap.h"

namespace SB::Proxy
{

void ShaderCbAtlas_OnVertexShader(ID3D11VertexShader* vs, const void* code, size_t size);
void ShaderCbAtlas_OnPixelShader(ID3D11PixelShader* ps, const void* code, size_t size);

// The decoded map of a shader, or null when it was never seen or failed to decode.
const raw::dxbc::ShaderCbMap* ShaderCbAtlas_Find(ID3D11VertexShader* vs);

// The bound vertex shader's object-to-world rows (3 rows x 4, model to camera-relative world, the same form
// SceneLights uses for lit draws), read from the bound cbuffer's shadow. False when the shader has no decoded
// world transform or the buffer is not shadowed.
bool ShaderCbAtlas_DrawWorld(ID3D11DeviceContext* real, float outRows12[12]);

struct ShaderCbAtlasStats { uint32_t vs = 0, ps = 0, vsWithWorld = 0, vsWithWvp = 0, vsRdef = 0, failed = 0; };
ShaderCbAtlasStats ShaderCbAtlas_Stats();

} // namespace SB::Proxy
