// RawScriptVm.h: Sovereign Zero-Vanilla 64-bit Register & SoA Bytecode Scripting Engine.
// Zero SKSE, zero Papyrus, zero vanilla structs, zero GC pauses. Original work, MIT.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace raw::script {

enum class Op : uint8_t {
    Nop = 0,
    LoadImm,
    LoadField,
    StoreField,
    Add,
    Sub,
    Mul,
    Fma,
    Min,
    Max,
    Clamp01,
    Sin,
    Cos,
    CmpGt,
    JmpIfFalse,
    HostSignal,
    Halt
};

enum class Field : uint8_t {
    PosX = 0, PosY, PosZ,
    VelX, VelY, VelZ,
    Health, Stamina, Magicka,
    Roughness, Metallic, Emissive,
    ImpulseX, ImpulseY, ImpulseZ,
    Phase,
    Count
};

struct alignas(8) Insn {
    Op       op = Op::Nop;
    uint8_t  dst = 0;
    uint8_t  srcA = 0;
    uint8_t  srcB = 0;
    int32_t  immBits = 0;
};

struct EntitySoA {
    static constexpr uint32_t kMaxEntities = 1024;
    uint32_t count = 256;
    alignas(64) float cols[static_cast<size_t>(Field::Count)][kMaxEntities]{};
};

struct VmTelemetry {
    uint32_t loadedScripts = 0;
    uint32_t activeEntities = 0;
    uint32_t insnsPerTick = 0;
    uint32_t hotReloads = 0;
    float    lastTickUs = 0.0f;
    float    benchMopsPerSec = 0.0f;
    float    sunBoost = 0.0f;
    float    pbrSheen = 0.0f;
    float    parryBoost = 0.0f;
    float    dodgeImpulse = 0.0f;
    float    poiseShield = 0.0f;
    float    riposteSurge = 0.0f;
};

class RawScriptVm {
public:
    RawScriptVm();
    void InitDefaultArena();
    bool CompileSource(const std::string& name, const std::string& src, std::string* errOut = nullptr);
    uint32_t PollHotReloadDir(const std::string& dirPath);
    void Tick(float dtSec, float simTimeSec);
    float RunSelfCheckAndBench();
    const VmTelemetry& Telemetry() const { return m_tel; }
    const EntitySoA& Arena() const { return m_arena; }

private:
    struct Program {
        std::string       name;
        uint64_t          mtime = 0;
        std::vector<Insn> code;
    };
    EntitySoA            m_arena{};
    std::vector<Program> m_progs;
    VmTelemetry          m_tel{};
    uint64_t             m_tickCount = 0;

    void ExecProgramBatch(const Program& prog, float dtSec, float simTimeSec, uint64_t* insnCount);
};

RawScriptVm& GlobalVm();

}  // namespace raw::script

extern "C" {
__declspec(dllexport) void RAW_ScriptVmTick(float dtSec, float simTimeSec, const char* scriptDir);
__declspec(dllexport) void RAW_ScriptVmGetTelemetry(raw::script::VmTelemetry* outTel);
}
