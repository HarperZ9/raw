// RawScriptVm.cpp: Sovereign Zero-Vanilla 64-bit Register & SoA Bytecode Scripting Engine.
// Original work, MIT.
#include "RawScriptVm.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <sstream>

namespace raw::script {
namespace {

inline int32_t PackFloat(float v) {
    int32_t b = 0;
    std::memcpy(&b, &v, sizeof(float));
    return b;
}

inline float UnpackFloat(int32_t b) {
    float v = 0.0f;
    std::memcpy(&v, &b, sizeof(float));
    return v;
}

int ParseReg(const std::string& tok) {
    if (tok.size() >= 2 && (tok[0] == 'r' || tok[0] == 'R')) {
        return std::clamp(std::atoi(tok.c_str() + 1), 0, 15);
    }
    return 0;
}

uint8_t ParseFieldName(const std::string& tok) {
    static const char* const kNames[] = {
        "posx", "posy", "posz", "velx", "vely", "velz",
        "health", "stamina", "magicka", "roughness", "metallic", "emissive",
        "impulsex", "impulsey", "impulsez", "phase"
    };
    std::string low = tok;
    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (uint8_t i = 0; i < static_cast<uint8_t>(Field::Count); ++i) {
        if (low == kNames[i]) return i;
    }
    return 0;
}

bool ParseOneInsn(std::istringstream& ls, const std::string& opStr, Insn* out) {
    std::string a, b, c;
    if (opStr == "movi") {
        ls >> a >> b;
        *out = {Op::LoadImm, uint8_t(ParseReg(a)), 0, 0, PackFloat(std::strtof(b.c_str(), nullptr))};
    } else if (opStr == "ld") {
        ls >> a >> b;
        *out = {Op::LoadField, uint8_t(ParseReg(a)), ParseFieldName(b), 0, 0};
    } else if (opStr == "st") {
        ls >> a >> b;
        *out = {Op::StoreField, ParseFieldName(a), uint8_t(ParseReg(b)), 0, 0};
    } else if (opStr == "add" || opStr == "sub" || opStr == "mul" || opStr == "min" || opStr == "max") {
        ls >> a >> b >> c;
        Op op = (opStr == "add") ? Op::Add : (opStr == "sub") ? Op::Sub :
                (opStr == "mul") ? Op::Mul : (opStr == "min") ? Op::Min : Op::Max;
        *out = {op, uint8_t(ParseReg(a)), uint8_t(ParseReg(b)), uint8_t(ParseReg(c)), 0};
    } else if (opStr == "fma") {
        std::string d;
        ls >> a >> b >> c >> d;
        *out = {Op::Fma, uint8_t(ParseReg(a)), uint8_t(ParseReg(b)), uint8_t(ParseReg(c)), ParseReg(d)};
    } else if (opStr == "clamp01" || opStr == "sin" || opStr == "cos") {
        ls >> a >> b;
        Op op = (opStr == "clamp01") ? Op::Clamp01 : (opStr == "sin") ? Op::Sin : Op::Cos;
        *out = {op, uint8_t(ParseReg(a)), uint8_t(ParseReg(b)), 0, 0};
    } else if (opStr == "signal") {
        ls >> a >> b;
        *out = {Op::HostSignal, uint8_t( std::atoi(a.c_str()) ), uint8_t(ParseReg(b)), 0, 0};
    } else if (opStr == "halt") {
        *out = {Op::Halt, 0, 0, 0, 0};
    } else {
        return false;
    }
    return true;
}

}  // namespace

RawScriptVm::RawScriptVm() {
    InitDefaultArena();
    const char* kBootScript =
        "ld r2 phase\n"
        "fma r2 r1 r3 r2\n"
        "sin r4 r2\n"
        "movi r5 0.08\n"
        "movi r6 0.42\n"
        "fma r7 r4 r5 r6\n"
        "clamp01 r7 r7\n"
        "st roughness r7\n"
        "signal 1 r7\n"
        "halt\n";
    CompileSource("sovereign_core.raws", kBootScript, nullptr);
    RunSelfCheckAndBench();
}

void RawScriptVm::InitDefaultArena() {
    m_arena.count = 512;
    for (uint32_t i = 0; i < EntitySoA::kMaxEntities; ++i) {
        m_arena.cols[size_t(Field::PosX)][i]      = 0.0f;
        m_arena.cols[size_t(Field::PosY)][i]      = 0.0f;
        m_arena.cols[size_t(Field::PosZ)][i]      = 0.0f;
        m_arena.cols[size_t(Field::VelX)][i]      = 0.0f;
        m_arena.cols[size_t(Field::VelY)][i]      = 0.0f;
        m_arena.cols[size_t(Field::VelZ)][i]      = 0.0f;
        m_arena.cols[size_t(Field::Health)][i]    = 100.0f;
        m_arena.cols[size_t(Field::Stamina)][i]   = 100.0f;
        m_arena.cols[size_t(Field::Magicka)][i]   = 100.0f;
        m_arena.cols[size_t(Field::Roughness)][i] = 0.45f;
        m_arena.cols[size_t(Field::Metallic)][i]  = (i & 1u) ? 0.85f : 0.04f;
        m_arena.cols[size_t(Field::Phase)][i]     = float(i) * 0.125f;
    }
    m_tel.activeEntities = m_arena.count;
}

bool RawScriptVm::CompileSource(const std::string& name, const std::string& src, std::string* errOut) {
    std::vector<Insn> code;
    std::istringstream ss(src);
    std::string line;
    int lineNo = 0;
    while (std::getline(ss, line)) {
        ++lineNo;
        const size_t hashPos = line.find('#');
        if (hashPos != std::string::npos) line.resize(hashPos);
        std::istringstream ls(line);
        std::string opStr;
        if (!(ls >> opStr)) continue;
        for (char& c : opStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        Insn ins{};
        if (!ParseOneInsn(ls, opStr, &ins)) {
            if (errOut) *errOut = "syntax error line " + std::to_string(lineNo) + ": " + opStr;
            return false;
        }
        code.push_back(ins);
    }
    if (code.empty() || code.back().op != Op::Halt) {
        code.push_back({Op::Halt, 0, 0, 0, 0});
    }
    for (auto& p : m_progs) {
        if (p.name == name) {
            p.code = std::move(code);
            return true;
        }
    }
    m_progs.push_back({name, 0ull, std::move(code)});
    m_tel.loadedScripts = static_cast<uint32_t>(m_progs.size());
    return true;
}

uint32_t RawScriptVm::PollHotReloadDir(const std::string& dirPath) {
    if (dirPath.empty()) return 0;
    WIN32_FIND_DATAA fd{};
    HANDLE h = FindFirstFileA((dirPath + "\\*.raws").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    uint32_t reloaded = 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        const uint64_t mt = (uint64_t(fd.ftLastWriteTime.dwHighDateTime) << 32u) | fd.ftLastWriteTime.dwLowDateTime;
        const std::string fname(fd.cFileName);
        bool unchanged = false;
        for (const auto& p : m_progs) {
            if (p.name == fname && p.mtime == mt) { unchanged = true; break; }
        }
        if (unchanged) continue;
        std::ifstream in(dirPath + "\\" + fname);
        if (!in) continue;
        std::string txt((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (CompileSource(fname, txt, nullptr)) {
            for (auto& p : m_progs) {
                if (p.name == fname) p.mtime = mt;
            }
            ++reloaded;
            ++m_tel.hotReloads;
        }
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return reloaded;
}

void RawScriptVm::ExecProgramBatch(const Program& prog, float dtSec, float simTimeSec, uint64_t* insnCount) {
    const uint32_t nEnt = std::min(m_arena.count, EntitySoA::kMaxEntities);
    const Insn* code = prog.code.data();
    const size_t nCode = prog.code.size();
    for (uint32_t e = 0; e < nEnt; ++e) {
        float r[16]{};
        r[0] = dtSec;
        r[1] = simTimeSec;
        r[3] = 1.0f;
        for (size_t pc = 0; pc < nCode; ++pc) {
            const Insn& in = code[pc];
            switch (in.op) {
            case Op::LoadImm:    r[in.dst & 15] = UnpackFloat(in.immBits); break;
            case Op::LoadField:  r[in.dst & 15] = m_arena.cols[in.srcA % uint8_t(Field::Count)][e]; break;
            case Op::StoreField: m_arena.cols[in.dst % uint8_t(Field::Count)][e] = r[in.srcA & 15]; break;
            case Op::Add:        r[in.dst & 15] = r[in.srcA & 15] + r[in.srcB & 15]; break;
            case Op::Sub:        r[in.dst & 15] = r[in.srcA & 15] - r[in.srcB & 15]; break;
            case Op::Mul:        r[in.dst & 15] = r[in.srcA & 15] * r[in.srcB & 15]; break;
            case Op::Fma:        r[in.dst & 15] = r[in.srcA & 15] * r[in.srcB & 15] + r[in.immBits & 15]; break;
            case Op::Min:        r[in.dst & 15] = std::min(r[in.srcA & 15], r[in.srcB & 15]); break;
            case Op::Max:        r[in.dst & 15] = std::max(r[in.srcA & 15], r[in.srcB & 15]); break;
            case Op::Clamp01:    r[in.dst & 15] = std::clamp(r[in.srcA & 15], 0.0f, 1.0f); break;
            case Op::Sin:        r[in.dst & 15] = std::sin(r[in.srcA & 15]); break;
            case Op::Cos:        r[in.dst & 15] = std::cos(r[in.srcA & 15]); break;
            case Op::HostSignal:
                if (e == 0) {
                    if (in.dst == 0) m_tel.sunBoost = r[in.srcA & 15];
                    else if (in.dst == 1) m_tel.pbrSheen = r[in.srcA & 15];
                    else if (in.dst == 2) m_tel.parryBoost = r[in.srcA & 15];
                    else if (in.dst == 3) m_tel.dodgeImpulse = r[in.srcA & 15];
                    else if (in.dst == 4) m_tel.poiseShield = r[in.srcA & 15];
                    else if (in.dst == 5) m_tel.riposteSurge = r[in.srcA & 15];
                }
                break;
            case Op::Halt:       pc = nCode; break;
            default:             break;
            }
            ++(*insnCount);
        }
    }
}

void RawScriptVm::Tick(float dtSec, float simTimeSec) {
    LARGE_INTEGER fq{}, t0{}, t1{};
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    uint64_t totalInsns = 0;
    for (const auto& p : m_progs) {
        ExecProgramBatch(p, dtSec, simTimeSec, &totalInsns);
    }
    QueryPerformanceCounter(&t1);
    m_tel.insnsPerTick = static_cast<uint32_t>(totalInsns);
    m_tel.activeEntities = m_arena.count;
    m_tel.loadedScripts = static_cast<uint32_t>(m_progs.size());
    if (fq.QuadPart > 0) {
        m_tel.lastTickUs = float(double(t1.QuadPart - t0.QuadPart) * 1.0e6 / double(fq.QuadPart));
    }
    ++m_tickCount;
}

float RawScriptVm::RunSelfCheckAndBench() {
    LARGE_INTEGER fq{}, t0{}, t1{};
    QueryPerformanceFrequency(&fq);
    QueryPerformanceCounter(&t0);
    uint64_t totalInsns = 0;
    for (int iter = 0; iter < 64; ++iter) {
        for (const auto& p : m_progs) {
            ExecProgramBatch(p, 0.016f, float(iter) * 0.016f, &totalInsns);
        }
    }
    QueryPerformanceCounter(&t1);
    const double sec = std::max(1.0e-7, double(t1.QuadPart - t0.QuadPart) / double(fq.QuadPart));
    m_tel.benchMopsPerSec = float((double(totalInsns) / sec) * 1.0e-6);
    return m_tel.benchMopsPerSec;
}

RawScriptVm& GlobalVm() {
    static RawScriptVm s_vm;
    return s_vm;
}

}  // namespace raw::script

extern "C" {
__declspec(dllexport) void RAW_ScriptVmTick(float dtSec, float simTimeSec, const char* scriptDir) {
    static uint32_t s_pollDiv = 0;
    auto& vm = raw::script::GlobalVm();
    if (scriptDir && (++s_pollDiv % 60u) == 1u) {
        vm.PollHotReloadDir(scriptDir);
    }
    vm.Tick(dtSec, simTimeSec);
}

__declspec(dllexport) void RAW_ScriptVmGetTelemetry(raw::script::VmTelemetry* outTel) {
    if (outTel) *outTel = raw::script::GlobalVm().Telemetry();
}
}
