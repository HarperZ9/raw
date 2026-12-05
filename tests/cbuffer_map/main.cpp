// cbuffer_map_check: known-answer test for raw::dxbc::DecodeShaderCbMap.
// Usage: cbuffer_map_check <split_rdef.dxbc> <split_strip.dxbc> <combined_rdef.dxbc> <combined_strip.dxbc>
// Exit 0 when every decoded transform matches the slot and rows written in known_vs.hlsl.
#include "../../src/core/dxbc/DxbcCbufferMap.h"

#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

static std::vector<char> Load(const char* path)
{
    std::ifstream f(path, std::ios::binary);
    return std::vector<char>(std::istreambuf_iterator<char>(f), {});
}

static int g_fail = 0;
static void Expect(bool ok, const char* what)
{
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) ++g_fail;
}

static bool Is(const raw::dxbc::CbTransform& t, unsigned slot, unsigned first, unsigned rows)
{
    return t.found && t.slot == slot && t.firstRow == first && t.rowCount == rows;
}

int main(int argc, char** argv)
{
    if (argc < 5) { std::printf("usage: cbuffer_map_check split_rdef split_strip combined_rdef combined_strip\n"); return 2; }
    for (int k = 1; k <= 4; ++k) {
        const auto bytes = Load(argv[k]);
        raw::dxbc::ShaderCbMap m;
        const bool ok = raw::dxbc::DecodeShaderCbMap(bytes.data(), bytes.size(), m);
        std::printf("%s\n", raw::dxbc::DescribeShaderCbMap(m).c_str());
        Expect(ok && m.parsed && m.isVertex, argv[k]);
        if (k <= 2) {
            Expect(Is(m.world, 2, 4, 3), "split: world = cb2 rows 4..6");
            Expect(Is(m.viewProj, 1, 0, 4), "split: viewproj = cb1 rows 0..3");
        } else {
            Expect(Is(m.worldViewProj, 0, 2, 4), "combined: wvp = cb0 rows 2..5");
            Expect(Is(m.world, 0, 8, 3), "combined: world = cb0 rows 8..10");
        }
        if (k == 2 || k == 4) Expect(!m.hasRdef, "stripped container decoded from program flow alone");
    }
    std::printf("%s (%d failures)\n", g_fail ? "FAILED" : "ALL PASS", g_fail);
    return g_fail ? 1 : 0;
}
