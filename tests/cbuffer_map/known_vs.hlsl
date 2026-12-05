// Known-answer shaders for the cbuffer decoder (tests/cbuffer_map). Compiled with fxc to vs_5_0,
// once with reflection and once with /Qstrip_reflect so the program-flow path is checked on its own.

// A: Skyrim-style split transform. World (3x4 rows) in cb2 rows 4..6, ViewProj (4x4 rows) in cb1 rows 0..3.
cbuffer PerFrame : register(b1) { float4 ViewProjRows[4]; float4 Pad1[4]; };
cbuffer PerGeometry : register(b2) { float4 Misc[4]; float4 WorldRows[3]; float4 Tail; };

struct VIn { float4 pos : POSITION; float2 uv : TEXCOORD0; };
struct VOut { float4 clip : SV_Position; float3 worldPos : TEXCOORD0; float2 uv : TEXCOORD1; };

VOut SplitVS(VIn i)
{
    VOut o;
    float4 p = float4(i.pos.xyz, 1.0f);
    float3 w;
    w.x = dot(p, WorldRows[0]);
    w.y = dot(p, WorldRows[1]);
    w.z = dot(p, WorldRows[2]);
    float4 wp = float4(w, 1.0f);
    o.clip.x = dot(wp, ViewProjRows[0]);
    o.clip.y = dot(wp, ViewProjRows[1]);
    o.clip.z = dot(wp, ViewProjRows[2]);
    o.clip.w = dot(wp, ViewProjRows[3]);
    o.worldPos = w;
    o.uv = i.uv;
    return o;
}

// B: one-step object-to-clip in cb0 rows 2..5, plus a separate world 3x4 in cb0 rows 8..10 for the pixel shader.
cbuffer Combined : register(b0) { float4 Head[2]; float4 WvpRows[4]; float4 Mid[2]; float4 WorldB[3]; };

VOut CombinedVS(VIn i)
{
    VOut o;
    float4 p = float4(i.pos.xyz, 1.0f);
    o.clip = float4(dot(p, WvpRows[0]), dot(p, WvpRows[1]), dot(p, WvpRows[2]), dot(p, WvpRows[3]));
    o.worldPos = float3(dot(p, WorldB[0]), dot(p, WorldB[1]), dot(p, WorldB[2]));
    o.uv = i.uv;
    return o;
}
