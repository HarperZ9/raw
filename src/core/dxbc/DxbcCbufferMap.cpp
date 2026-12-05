// DxbcCbufferMap.cpp: constant-buffer layout and transform decoder for compiled DXBC shaders.
// See DxbcCbufferMap.h. Original work, MIT.
#include "DxbcCbufferMap.h"
#include "DxbcContainer.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <map>

namespace raw::dxbc
{
namespace
{

uint32_t U32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }

bool ReadCStr(const uint8_t* base, size_t len, uint32_t off, std::string& out)
{
    out.clear();
    if (off >= len) return false;
    for (size_t i = off; i < len; ++i) {
        if (base[i] == 0) return true;
        out.push_back(char(base[i]));
    }
    return false;
}

bool IEquals(const std::string& a, const char* b)
{
    const size_t n = std::strlen(b);
    if (a.size() != n) return false;
    for (size_t i = 0; i < n; ++i)
        if (std::tolower(uint8_t(a[i])) != std::tolower(uint8_t(b[i]))) return false;
    return true;
}

// ---------------------------------------------------------------------------------------------------
// RDEF: cbuffers, their variables and their bind slots.
// ---------------------------------------------------------------------------------------------------
bool ParseRdef(const Chunk& c, ShaderCbMap& m)
{
    const uint8_t* d = c.data.data();
    const size_t len = c.data.size();
    if (len < 28) return false;
    const uint32_t cbCount = U32(d + 0), cbOff = U32(d + 4);
    const uint32_t bindCount = U32(d + 8), bindOff = U32(d + 12);
    const uint32_t version = U32(d + 16);
    const uint32_t major = (version >> 8) & 0xFFu;
    const uint32_t minor = version & 0xFFu;
    const bool sm51 = (major == 5 && minor == 1);
    const uint32_t bindStride = sm51 ? 40u : 32u;
    const uint32_t varStride = (major >= 5) ? 40u : 24u;

    std::map<std::string, uint32_t> slotOf;
    if (size_t(bindOff) + size_t(bindCount) * bindStride <= len) {
        for (uint32_t i = 0; i < bindCount; ++i) {
            const uint8_t* b = d + bindOff + i * bindStride;
            if (U32(b + 4) != 0) continue;   // type 0 = cbuffer
            std::string name;
            if (ReadCStr(d, len, U32(b + 0), name)) slotOf[name] = U32(b + 20);
        }
    }
    if (size_t(cbOff) + size_t(cbCount) * 24u > len) return false;
    for (uint32_t i = 0; i < cbCount; ++i) {
        const uint8_t* cb = d + cbOff + i * 24u;
        CbLayout L;
        ReadCStr(d, len, U32(cb + 0), L.name);
        const uint32_t varCount = U32(cb + 4), varOff = U32(cb + 8);
        L.sizeBytes = U32(cb + 12);
        if (U32(cb + 20) != 0) continue;     // 0 = cbuffer, 1 = tbuffer
        const auto it = slotOf.find(L.name);
        L.slot = (it != slotOf.end()) ? it->second : 0xFFFFFFFFu;
        if (size_t(varOff) + size_t(varCount) * varStride <= len) {
            for (uint32_t v = 0; v < varCount; ++v) {
                const uint8_t* vd = d + varOff + v * varStride;
                CbVariable var;
                ReadCStr(d, len, U32(vd + 0), var.name);
                var.offsetBytes = U32(vd + 4);
                var.sizeBytes = U32(vd + 8);
                L.vars.push_back(std::move(var));
            }
        }
        m.buffers.push_back(std::move(L));
    }
    return true;
}

// ---------------------------------------------------------------------------------------------------
// Program reader: operands and the POSITION data-flow trace.
// ---------------------------------------------------------------------------------------------------
enum : uint32_t {
    kOpAdd = 0, kOpDp2 = 15, kOpDp3 = 16, kOpDp4 = 17, kOpMad = 50, kOpMov = 54, kOpMul = 56,
    kOpCustomData = 53, kOpDclConstantBuffer = 89,
};
enum : uint32_t { kTypeTemp = 0, kTypeInput = 1, kTypeOutput = 2, kTypeImm32 = 4, kTypeImm64 = 5, kTypeCb = 8 };

struct Operand
{
    uint32_t type = 0xFFFFFFFFu;
    uint32_t idxDim = 0;
    uint32_t idx[3] = {};
    bool     relative = false;
    uint8_t  comps[4] = {0, 1, 2, 3};
    uint8_t  compCount = 0;
    uint8_t  mask = 0;           // destination write mask
};

// Reads one operand at words[i]; advances i. False on malformed input.
bool ReadOperand(const uint32_t* w, uint32_t end, uint32_t& i, Operand& o)
{
    if (i >= end) return false;
    const uint32_t tok = w[i++];
    const uint32_t numComp = tok & 3u;
    const uint32_t sel = (tok >> 2) & 3u;
    o.type = (tok >> 12) & 0xFFu;
    o.idxDim = (tok >> 20) & 3u;
    o.compCount = 0;
    o.mask = 0;
    if (numComp == 2u) {
        if (sel == 0u) {
            o.mask = uint8_t((tok >> 4) & 0xFu);
            for (uint8_t c = 0; c < 4; ++c) if (o.mask & (1u << c)) o.comps[o.compCount++] = c;
        } else if (sel == 1u) {
            for (uint8_t c = 0; c < 4; ++c) o.comps[c] = uint8_t((tok >> (4 + 2 * c)) & 3u);
            o.compCount = 4;
            o.mask = 0xF;
        } else {
            o.comps[0] = uint8_t((tok >> 4) & 3u);
            o.compCount = 1;
            o.mask = uint8_t(1u << o.comps[0]);
        }
    } else if (numComp == 1u) {
        o.comps[0] = 0; o.compCount = 1; o.mask = 1;
    }
    bool ext = (tok & 0x80000000u) != 0;
    while (ext) {
        if (i >= end) return false;
        ext = (w[i++] & 0x80000000u) != 0;
    }
    if (o.type == kTypeImm32) { i += (numComp == 2u) ? 4u : 1u; return i <= end; }
    if (o.type == kTypeImm64) { i += (numComp == 2u) ? 8u : 2u; return i <= end; }
    o.relative = false;
    for (uint32_t k = 0; k < o.idxDim; ++k) {
        const uint32_t rep = (tok >> (22 + 3 * k)) & 7u;
        switch (rep) {
        case 0: if (i >= end) return false; o.idx[k] = w[i++]; break;                 // imm32
        case 1: if (i + 1 >= end) return false; o.idx[k] = w[i]; i += 2; break;       // imm64
        case 2: { Operand r; if (!ReadOperand(w, end, i, r)) return false; o.relative = true; break; }
        case 3: { if (i >= end) return false; o.idx[k] = w[i++]; Operand r; if (!ReadOperand(w, end, i, r)) return false; o.relative = true; break; }
        case 4: { if (i + 1 >= end) return false; o.idx[k] = w[i]; i += 2; Operand r; if (!ReadOperand(w, end, i, r)) return false; o.relative = true; break; }
        default: return false;
        }
    }
    return true;
}

struct Tag { uint8_t level = 0; uint8_t slot = 0; uint16_t row = 0; };

struct FlowState
{
    std::vector<Tag> temps;     // 4 per register
    uint32_t posReg = 0xFFFFFFFFu;
    Tag& T(uint32_t reg, uint8_t c)
    {
        const size_t k = size_t(reg) * 4u + c;
        if (k >= temps.size()) temps.resize(k + 64);
        return temps[k];
    }
};

struct Event { uint8_t level; uint8_t slot; uint16_t row; bool column; };
struct OutWrite { uint32_t reg; Tag tag; };
struct Feed { uint8_t fromSlot; uint16_t fromRow; uint8_t toSlot; uint16_t toRow; };

// The highest position level among the selected source components (immediates contribute nothing).
Tag SourceTag(FlowState& s, const Operand& o)
{
    Tag best{};
    if (o.type == kTypeInput && o.idxDim >= 1 && !o.relative && o.idx[0] == s.posReg) {
        best.level = 1;
        return best;
    }
    if (o.type != kTypeTemp || o.idxDim < 1 || o.relative) return best;
    for (uint8_t k = 0; k < o.compCount; ++k) {
        const Tag& t = s.T(o.idx[0], o.comps[k]);
        if (t.level > best.level) best = t;
    }
    return best;
}

bool IsCbRow(const Operand& o, uint8_t& slot, uint16_t& row)
{
    if (o.type != kTypeCb || o.idxDim != 2 || o.relative) return false;
    slot = uint8_t(o.idx[0]);
    row = uint16_t(o.idx[1]);
    return true;
}

void WriteDest(FlowState& s, const Operand& d, Tag t, std::vector<OutWrite>& outs)
{
    if (d.type == kTypeTemp && d.idxDim >= 1 && !d.relative) {
        for (uint8_t c = 0; c < 4; ++c) if (d.mask & (1u << c)) s.T(d.idx[0], c) = t;
    } else if (d.type == kTypeOutput && d.idxDim >= 1 && !d.relative && t.level >= 2) {
        outs.push_back({d.idx[0], t});
    }
}

struct Cluster { uint8_t slot; uint16_t first; uint16_t last; uint8_t level; bool column; bool reachesPos; bool reachesOther; bool feeds; };

int ClusterOf(const std::vector<Cluster>& cl, uint8_t slot, uint16_t row, uint8_t level)
{
    for (size_t i = 0; i < cl.size(); ++i)
        if (cl[i].slot == slot && cl[i].level == level && row >= cl[i].first && row <= cl[i].last) return int(i);
    return -1;
}

CbTransform ToTransform(const Cluster& c)
{
    CbTransform t;
    t.found = true;
    t.slot = c.slot;
    t.firstRow = c.first;
    t.rowCount = uint8_t(std::min<int>(c.last - c.first + 1, 4));
    t.columnForm = c.column;
    return t;
}

bool TraceProgram(const Chunk& prog, const std::vector<SignatureElement>& isgn, const std::vector<SignatureElement>& osgn,
                  ShaderCbMap& m)
{
    const size_t bytes = prog.data.size();
    if (bytes < 8) return false;
    const uint32_t* w = reinterpret_cast<const uint32_t*>(prog.data.data());
    const uint32_t words = std::min<uint32_t>(w[1], uint32_t(bytes / 4));
    m.isVertex = ((w[0] >> 16) & 0xFFFFu) == 1u;

    FlowState s;
    for (const auto& e : isgn)
        if (IEquals(e.semantic, "POSITION") && e.index == 0) { s.posReg = e.reg; break; }
    uint32_t posOut = 0xFFFFFFFFu;
    for (const auto& e : osgn)
        if (e.systemValue == 1u || IEquals(e.semantic, "SV_Position")) { posOut = e.reg; break; }

    std::map<uint32_t, uint32_t> declRows;   // slot -> float4 rows
    std::vector<Event> events;
    std::vector<OutWrite> outs;
    std::vector<Feed> feeds;

    for (uint32_t i = 2; i < words;) {
        const uint32_t tok = w[i];
        const uint32_t op = tok & 0x7FFu;
        uint32_t len = (tok >> 24) & 0x7Fu;
        if (op == kOpCustomData) len = (i + 1 < words) ? w[i + 1] : 0;
        if (len == 0 || i + len > words) return false;
        const uint32_t end = i + len;
        uint32_t j = i + 1;
        bool ext = (tok & 0x80000000u) != 0;
        while (ext && j < end) ext = (w[j++] & 0x80000000u) != 0;

        if (op == kOpDclConstantBuffer) {
            Operand o;
            uint32_t k = j;
            if (ReadOperand(w, end, k, o) && o.type == kTypeCb && o.idxDim >= 2) declRows[o.idx[0]] = o.idx[1];
        } else if (op == kOpDp2 || op == kOpDp3 || op == kOpDp4 || op == kOpMul || op == kOpMad ||
                   op == kOpMov || op == kOpAdd) {
            Operand d, a, b, c;
            uint32_t k = j;
            const bool okD = ReadOperand(w, end, k, d);
            const bool okA = okD && ReadOperand(w, end, k, a);
            const bool okB = okA && op != kOpMov && ReadOperand(w, end, k, b);
            const bool okC = okB && op == kOpMad && ReadOperand(w, end, k, c);
            if (!okA || (op != kOpMov && !okB) || (op == kOpMad && !okC)) { i = end; continue; }
            Tag result{};
            if (op == kOpMov) {
                result = SourceTag(s, a);
            } else {
                const Tag ta = SourceTag(s, a);
                const Tag tb = SourceTag(s, b);
                uint8_t slot = 0; uint16_t row = 0;
                const bool aCb = IsCbRow(a, slot, row);
                uint8_t slotB = 0; uint16_t rowB = 0;
                const bool bCb = IsCbRow(b, slotB, rowB);
                const Tag* posSrc = nullptr;
                if (ta.level >= 1 && bCb) { posSrc = &ta; slot = slotB; row = rowB; }
                else if (tb.level >= 1 && aCb) { posSrc = &tb; }
                if (op == kOpAdd) {
                    result = (ta.level >= tb.level) ? ta : tb;   // translation add keeps the stage
                } else if (posSrc) {
                    if (posSrc->level >= 2) feeds.push_back({posSrc->slot, posSrc->row, slot, row});
                    result.level = uint8_t(posSrc->level + 1);
                    result.slot = slot;
                    result.row = row;
                    events.push_back({result.level, slot, row, op == kOpMul || op == kOpMad});
                } else if (op == kOpMad) {
                    result = SourceTag(s, c);                    // accumulating onto an earlier stage
                }
            }
            WriteDest(s, d, result, outs);
        } else {
            // Any other instruction writing a temp clears its tags. Declarations (88 and above) and control flow
            // (no destination operand) are skipped so a source register such as `if_nz r0.x` keeps its tag.
            static constexpr uint32_t kNoDest[] = {2, 3, 4, 5, 6, 7, 8, 9, 10, 13, 18, 19, 20, 21, 22, 23, 31, 44, 48, 58, 62, 63};
            const bool noDest = std::find(std::begin(kNoDest), std::end(kNoDest), op) != std::end(kNoDest);
            if (op < 88u && !noDest) {
                Operand d;
                uint32_t k = j;
                if (k < end && ReadOperand(w, end, k, d)) WriteDest(s, d, Tag{}, outs);
            }
        }
        i = end;
    }

    for (const auto& [slot, rows] : declRows) {
        auto it = std::find_if(m.buffers.begin(), m.buffers.end(), [&](const CbLayout& L) { return L.slot == slot; });
        if (it == m.buffers.end()) {
            CbLayout L;
            L.slot = slot;
            L.sizeBytes = rows * 16u;
            m.buffers.push_back(std::move(L));
        } else if (it->sizeBytes == 0) {
            it->sizeBytes = rows * 16u;
        }
    }
    std::sort(m.buffers.begin(), m.buffers.end(), [](const CbLayout& x, const CbLayout& y) { return x.slot < y.slot; });

    // Cluster events into matrices: same slot and stage, rows no more than one apart.
    std::sort(events.begin(), events.end(), [](const Event& x, const Event& y) {
        return x.level != y.level ? x.level < y.level : x.slot != y.slot ? x.slot < y.slot : x.row < y.row;
    });
    std::vector<Cluster> cl;
    for (const auto& e : events) {
        if (!cl.empty() && cl.back().slot == e.slot && cl.back().level == e.level && e.row <= cl.back().last + 1u &&
            e.row + 0u >= cl.back().first && (e.row - cl.back().first) < 4u) {
            cl.back().last = std::max(cl.back().last, e.row);
            cl.back().column = cl.back().column || e.column;
        } else {
            cl.push_back({e.slot, e.row, e.row, e.level, e.column, false, false, false});
        }
    }
    for (const auto& o : outs) {
        const int ci = ClusterOf(cl, o.tag.slot, o.tag.row, o.tag.level);
        if (ci < 0) continue;
        if (o.reg == posOut) cl[size_t(ci)].reachesPos = true;
        else cl[size_t(ci)].reachesOther = true;
    }
    for (const auto& f : feeds) {
        for (auto& c : cl)
            if (c.slot == f.fromSlot && c.level == 2 && f.fromRow >= c.first && f.fromRow <= c.last) c.feeds = true;
    }

    const Cluster* world = nullptr;
    const Cluster* wvp = nullptr;
    const Cluster* vp = nullptr;
    for (const auto& c : cl) {
        if (c.level == 2 && c.feeds && !world) world = &c;
        if (c.level == 2 && c.reachesPos && !wvp) wvp = &c;
        if (c.level == 3 && c.reachesPos && !vp) vp = &c;
    }
    // A shader that writes object-to-clip to SV_Position and a second object-space transform to another output:
    // the second one is the world matrix the pixel shader needs.
    if (!world && wvp) {
        for (const auto& c : cl)
            if (c.level == 2 && &c != wvp && c.reachesOther && !c.reachesPos) { world = &c; break; }
    }
    if (world) { m.world = ToTransform(*world); if (m.worldSource.empty()) m.worldSource = "flow"; }
    if (vp) m.viewProj = ToTransform(*vp);
    if (wvp && !world) m.worldViewProj = ToTransform(*wvp);
    else if (wvp && wvp != world) m.worldViewProj = ToTransform(*wvp);
    return true;
}

// RDEF names override the flow trace when present: they are the compiler's own record.
void ApplyRdefNames(ShaderCbMap& m)
{
    for (const auto& L : m.buffers) {
        if (L.slot == 0xFFFFFFFFu) continue;
        for (const auto& v : L.vars) {
            CbTransform t;
            t.found = true;
            t.slot = uint8_t(L.slot);
            t.firstRow = uint16_t(v.offsetBytes / 16u);
            t.rowCount = uint8_t(std::min<uint32_t>(v.sizeBytes / 16u, 4u));
            if (t.rowCount < 3) continue;
            if (IEquals(v.name, "World") || IEquals(v.name, "WorldMatrix") || IEquals(v.name, "World3x4")) {
                m.world = t; m.worldSource = "rdef:" + v.name;
            } else if (IEquals(v.name, "WorldViewProj") || IEquals(v.name, "WorldViewProjection")) {
                m.worldViewProj = t;
            } else if (IEquals(v.name, "ViewProj") || IEquals(v.name, "ViewProjection")) {
                m.viewProj = t;
            }
        }
    }
}

uint64_t Fnv(const uint8_t* p, size_t n)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ull;
    return h;
}

} // namespace

bool DecodeShaderCbMap(const void* bytecode, size_t size, ShaderCbMap& out)
{
    out = ShaderCbMap{};
    if (!bytecode || size < 32) return false;
    out.hash = Fnv(static_cast<const uint8_t*>(bytecode), size);
    Container c;
    if (!c.Parse(bytecode, size)) return false;
    if (const Chunk* rdef = c.Find(FourCC('R', 'D', 'E', 'F'))) out.hasRdef = ParseRdef(*rdef, out);
    std::vector<SignatureElement> isgn, osgn;
    c.ReadSignature(FourCC('I', 'S', 'G', 'N'), &isgn);
    c.ReadSignature(FourCC('O', 'S', 'G', 'N'), &osgn);
    const Chunk* prog = c.Program();
    if (!prog) return false;
    if (!TraceProgram(*prog, isgn, osgn, out)) return false;
    if (out.hasRdef) ApplyRdefNames(out);
    out.parsed = true;
    return true;
}

std::string DescribeShaderCbMap(const ShaderCbMap& m)
{
    std::string s;
    char b[192];
    std::snprintf(b, sizeof b, "%016llx\t%s\t%s", static_cast<unsigned long long>(m.hash), m.isVertex ? "vs" : "ps",
                  m.hasRdef ? "rdef" : "flow");
    s += b;
    for (const auto& L : m.buffers) {
        std::snprintf(b, sizeof b, "\tcb%u[%u]%s%s", L.slot, L.sizeBytes, L.name.empty() ? "" : ":", L.name.c_str());
        s += b;
        for (const auto& v : L.vars) {
            std::snprintf(b, sizeof b, "{%s@%u+%u}", v.name.c_str(), v.offsetBytes, v.sizeBytes);
            s += b;
        }
    }
    auto tf = [&](const char* tag, const CbTransform& t) {
        if (!t.found) return;
        std::snprintf(b, sizeof b, "\t%s=cb%u[%u..%u]%s", tag, t.slot, t.firstRow, t.firstRow + t.rowCount - 1u,
                      t.columnForm ? "c" : "r");
        s += b;
    };
    tf("world", m.world);
    tf("viewproj", m.viewProj);
    tf("wvp", m.worldViewProj);
    if (!m.worldSource.empty()) { s += "\tsrc="; s += m.worldSource; }
    return s;
}

} // namespace raw::dxbc
