// ShaderCbAtlas.cpp: see ShaderCbAtlas.h. Original work, MIT.
#include "ShaderCbAtlas.h"
#include "CBDirtyTracker.h"
#include "ProxyLog.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace SB::Proxy
{
namespace
{
std::mutex g_m;
std::unordered_map<ID3D11VertexShader*, raw::dxbc::ShaderCbMap> g_vs;
std::unordered_set<uint64_t> g_written;
ShaderCbAtlasStats g_stats;
int g_dump = -1;
std::string g_outDir;

void InitPaths()
{
    if (g_dump >= 0) return;
    char exe[MAX_PATH]{};
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    std::string dir(exe);
    dir = dir.substr(0, dir.rfind('\\') + 1);
    g_dump = GetPrivateProfileIntA("RAW", "DumpShaders", 1, (dir + "d3d11_proxy.ini").c_str());
    g_outDir = dir + "raw_engine_out\\";
    std::error_code ec;
    std::filesystem::create_directories(g_outDir + "shader_atlas", ec);
}

void Record(const raw::dxbc::ShaderCbMap& m, const char* stage, const void* code, size_t size)
{
    if (!g_written.insert(m.hash).second) return;
    {
        std::ofstream atlas(g_outDir + "shader_cb_atlas.tsv", std::ios::app);
        atlas << raw::dxbc::DescribeShaderCbMap(m) << '\n';
    }
    if (g_dump > 0 && code && size) {
        char name[64];
        std::snprintf(name, sizeof name, "%s_%016llx.dxbc", stage, static_cast<unsigned long long>(m.hash));
        const std::string path = g_outDir + "shader_atlas\\" + name;
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            std::ofstream out(path, std::ios::binary);
            out.write(static_cast<const char*>(code), std::streamsize(size));
        }
    }
}
} // namespace

void ShaderCbAtlas_OnVertexShader(ID3D11VertexShader* vs, const void* code, size_t size)
{
    if (!vs || !code) return;
    raw::dxbc::ShaderCbMap m;
    const bool ok = raw::dxbc::DecodeShaderCbMap(code, size, m);
    std::lock_guard<std::mutex> lk(g_m);
    InitPaths();
    ++g_stats.vs;
    if (!ok) { ++g_stats.failed; g_vs.erase(vs); return; }
    if (m.world.found) ++g_stats.vsWithWorld;
    if (m.worldViewProj.found) ++g_stats.vsWithWvp;
    if (m.hasRdef) ++g_stats.vsRdef;
    Record(m, "vs", code, size);
    g_vs[vs] = std::move(m);   // a new shader at a reused address replaces the old entry
    if ((g_stats.vs % 500u) == 1u)
        Log("[CbAtlas] %u VS decoded (%u with world, %u object-to-clip, %u with RDEF, %u failed), %u PS",
            g_stats.vs, g_stats.vsWithWorld, g_stats.vsWithWvp, g_stats.vsRdef, g_stats.failed, g_stats.ps);
}

void ShaderCbAtlas_OnPixelShader(ID3D11PixelShader* ps, const void* code, size_t size)
{
    if (!ps || !code) return;
    raw::dxbc::ShaderCbMap m;
    const bool ok = raw::dxbc::DecodeShaderCbMap(code, size, m);
    std::lock_guard<std::mutex> lk(g_m);
    InitPaths();
    ++g_stats.ps;
    if (!ok) { ++g_stats.failed; return; }
    Record(m, "ps", code, size);
}

const raw::dxbc::ShaderCbMap* ShaderCbAtlas_Find(ID3D11VertexShader* vs)
{
    std::lock_guard<std::mutex> lk(g_m);
    const auto it = g_vs.find(vs);
    return it == g_vs.end() ? nullptr : &it->second;
}

bool ShaderCbAtlas_DrawWorld(ID3D11DeviceContext* real, float out[12])
{
    if (!real || !out) return false;
    ID3D11VertexShader* vs = nullptr;
    real->VSGetShader(&vs, nullptr, nullptr);
    if (!vs) return false;
    raw::dxbc::CbTransform t;
    {
        std::lock_guard<std::mutex> lk(g_m);
        const auto it = g_vs.find(vs);
        if (it != g_vs.end()) t = it->second.world;
    }
    vs->Release();
    if (!t.found || t.slot >= D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT) return false;
    ID3D11Buffer* cb = nullptr;
    real->VSGetConstantBuffers(t.slot, 1, &cb);
    if (!cb) return false;
    uint32_t size = 0;
    const uint8_t* p = CBDirtyTracker::Get().Shadow(cb, &size);
    cb->Release();
    if (!p) return false;
    if (!t.columnForm) {
        if (t.rowCount < 3 || size < (uint32_t(t.firstRow) + 3u) * 16u) return false;
        std::memcpy(out, p + size_t(t.firstRow) * 16u, 48);
    } else {
        // Column form: rows of the shader's constants are the matrix columns (x, y, z axes and translation).
        if (t.rowCount < 4 || size < (uint32_t(t.firstRow) + 4u) * 16u) return false;
        float c[4][4];
        std::memcpy(c, p + size_t(t.firstRow) * 16u, 64);
        for (int r = 0; r < 3; ++r)
            for (int k = 0; k < 4; ++k) out[r * 4 + k] = c[k][r];
    }
    for (int i = 0; i < 12; ++i)
        if (!std::isfinite(out[i])) return false;
    return true;
}

ShaderCbAtlasStats ShaderCbAtlas_Stats()
{
    std::lock_guard<std::mutex> lk(g_m);
    return g_stats;
}

} // namespace SB::Proxy
