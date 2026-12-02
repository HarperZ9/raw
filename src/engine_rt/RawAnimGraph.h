#pragma once
// RawAnimGraph.h: Sovereign Multi-Clip Combat State-Machine Keyframe & Inertialized SLERP/Hermite Engine.
// Original work, MIT.

#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace raw::rt {

enum class CombatAnimState : uint8_t {
    IdlePoise        = 0,
    MeleeParry       = 1,
    DodgeCancel      = 2,
    DirectionalPoise = 3,
    RiposteSlash     = 4,
};

struct RawAnimKeyframe {
    float t                = 0.0f;
    float pelvisDz         = 0.0f;
    float spinePitchRad    = 0.0f;
    float spineYawRad      = 0.0f;
    float spineRollRad     = 0.0f;
    float rightArmPitchRad = 0.0f;
    float leftArmPitchRad  = 0.0f;
    float stanceKneeRad    = 0.0f;
    float spineQuat[4]     = {0.0f, 0.0f, 0.0f, 1.0f};
};

struct RawAnimClip {
    std::string                  name;
    std::string                  stateTag;
    float                        durationSec = 1.0f;
    bool                         loop        = true;
    std::vector<RawAnimKeyframe> keys;
};

struct CombatFsmDrive {
    bool  weaponDrawn     = false;
    bool  blocking        = false;
    bool  attacking       = false;
    bool  dodging         = false;
    int   dodgeDir        = 0;
    float poiseImpulse01  = 0.0f;
    float vmParryBoost01  = 0.0f;
    float vmPoiseShield01 = 0.0f;
};

struct RawAnimSample {
    float           pelvisDz         = 0.0f;
    float           spinePitchRad    = 0.0f;
    float           spineYawRad      = 0.0f;
    float           spineRollRad     = 0.0f;
    float           rightArmPitchRad = 0.0f;
    float           leftArmPitchRad  = 0.0f;
    float           stanceKneeRad    = 0.0f;
    float           spineQuat[4]     = {0.0f, 0.0f, 0.0f, 1.0f};
    CombatAnimState activeState      = CombatAnimState::IdlePoise;
    uint32_t        activeClips      = 0;
    uint32_t        transitions      = 0;
    uint64_t        evalCount        = 0;
};

class RawAnimGraph {
public:
    static RawAnimGraph& Instance();
    bool PollHotReload(const std::string& animDir);
    void SetCombatDrive(const CombatFsmDrive& drive);
    void TriggerCombatState(CombatAnimState st);
    RawAnimSample StepAndEvaluate(float dtSec);
    RawAnimSample CurrentSample() const noexcept;
    uint32_t ClipCount() const noexcept;
    uint64_t TotalEvals() const noexcept { return m_evalCount.load(std::memory_order_relaxed); }

private:
    void AdvanceStateTransitions(float dt);
    void BlendSample(const RawAnimSample& target, float dt);

    mutable std::mutex       m_mtx;
    std::vector<RawAnimClip> m_clips;
    CombatFsmDrive           m_drive{};
    CombatAnimState          m_state         = CombatAnimState::IdlePoise;
    float                    m_stateTimeSec  = 0.0f;
    float                    m_loopTimeSec   = 0.0f;
    bool                     m_prevBlocking  = false;
    bool                     m_prevDodging   = false;
    bool                     m_prevAttacking = false;
    float                    m_parryTimerSec = 0.0f;
    uint32_t                 m_transitions   = 0;
    uint64_t                 m_dirHash       = 0;
    RawAnimSample            m_smoothSample{};
    std::atomic<uint64_t>    m_evalCount{0};
};

} // namespace raw::rt
