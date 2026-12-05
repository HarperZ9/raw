// RawAnimGraph.cpp: Sovereign Multi-Clip Combat State-Machine Keyframe & Inertialized SLERP/Hermite Engine.
// Original work, MIT.
#include "RawAnimGraph.h"
#include "rt_skeleton_ik.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace raw::rt {
namespace {

float ExtractFloat(const std::string& s, const char* key, float defVal) {
    const size_t pos = s.find(key);
    const size_t col = (pos == std::string::npos) ? std::string::npos : s.find(':', pos);
    if (col == std::string::npos) return defVal;
    char* endPtr = nullptr;
    const float v = std::strtof(s.c_str() + col + 1, &endPtr);
    return (endPtr != s.c_str() + col + 1 && std::isfinite(v)) ? v : defVal;
}

std::string ExtractString(const std::string& s, const char* key, const char* defVal) {
    const size_t pos = s.find(key);
    const size_t col = (pos == std::string::npos) ? std::string::npos : s.find(':', pos);
    const size_t q0 = (col == std::string::npos) ? std::string::npos : s.find('"', col + 1);
    const size_t q1 = (q0 == std::string::npos) ? std::string::npos : s.find('"', q0 + 1);
    return (q0 != std::string::npos && q1 != std::string::npos) ? s.substr(q0 + 1, q1 - q0 - 1) : defVal;
}

RawAnimKeyframe ParseOneKey(const std::string& sub) {
    RawAnimKeyframe k{};
    k.t = ExtractFloat(sub, "\"t\"", 0.0f);
    k.pelvisDz = ExtractFloat(sub, "\"pelvis_dz\"", 0.0f);
    k.spinePitchRad = ExtractFloat(sub, "\"spine_pitch_rad\"", 0.0f);
    k.spineYawRad = ExtractFloat(sub, "\"spine_yaw_rad\"", 0.0f);
    k.spineRollRad = ExtractFloat(sub, "\"spine_roll_rad\"", 0.0f);
    k.rightArmPitchRad = ExtractFloat(sub, "\"right_arm_pitch_rad\"", 0.0f);
    k.leftArmPitchRad = ExtractFloat(sub, "\"left_arm_pitch_rad\"", 0.0f);
    k.stanceKneeRad = ExtractFloat(sub, "\"stance_knee_rad\"", 0.0f);
    k.spineQuat[0] = std::sin(0.5f * k.spinePitchRad);
    k.spineQuat[3] = std::cos(0.5f * k.spinePitchRad);
    return k;
}

bool ParseClipText(const std::string& stem, const std::string& txt, RawAnimClip& out) {
    out = RawAnimClip{};
    out.name = stem;
    out.stateTag = ExtractString(txt, "\"state_tag\"", "idle");
    out.durationSec = std::max(ExtractFloat(txt, "\"duration_sec\"", 1.2f), 0.05f);
    out.loop = (txt.find("\"loop\": false") == std::string::npos) && (txt.find("\"loop\":false") == std::string::npos);
    const size_t kfArr = txt.find("\"keyframes\"");
    if (kfArr == std::string::npos) return false;
    for (size_t cur = txt.find('{', kfArr); cur != std::string::npos; ) {
        const size_t endObj = txt.find('}', cur);
        if (endObj == std::string::npos) break;
        out.keys.push_back(ParseOneKey(txt.substr(cur, endObj - cur + 1)));
        cur = txt.find('{', endObj + 1);
    }
    return out.keys.size() >= 2u;
}

float Hermite1D(float p0, float p1, float u) {
    const float t = std::clamp(u, 0.0f, 1.0f);
    return p0 + (p1 - p0) * (t * t * (3.0f - 2.0f * t));
}

RawAnimSample EvalClipAt(const RawAnimClip& clip, float tPlay) {
    RawAnimSample s{};
    if (clip.keys.size() < 2u) return s;
    const float tL = clip.loop ? std::fmod(std::max(tPlay, 0.0f), clip.durationSec) : std::clamp(tPlay, 0.0f, clip.durationSec);
    size_t idx = 0u;
    while (idx + 2u < clip.keys.size() && clip.keys[idx + 1u].t < tL) ++idx;
    const auto &k0 = clip.keys[idx], &k1 = clip.keys[idx + 1u];
    const float u = std::clamp((tL - k0.t) / std::max(k1.t - k0.t, 1.0e-4f), 0.0f, 1.0f);
    s.pelvisDz = Hermite1D(k0.pelvisDz, k1.pelvisDz, u);
    s.spinePitchRad = Hermite1D(k0.spinePitchRad, k1.spinePitchRad, u);
    s.spineYawRad = Hermite1D(k0.spineYawRad, k1.spineYawRad, u);
    s.spineRollRad = Hermite1D(k0.spineRollRad, k1.spineRollRad, u);
    s.rightArmPitchRad = Hermite1D(k0.rightArmPitchRad, k1.rightArmPitchRad, u);
    s.leftArmPitchRad = Hermite1D(k0.leftArmPitchRad, k1.leftArmPitchRad, u);
    s.stanceKneeRad = Hermite1D(k0.stanceKneeRad, k1.stanceKneeRad, u);
    const Quat4 qs = SlerpQuat({k0.spineQuat[0], k0.spineQuat[1], k0.spineQuat[2], k0.spineQuat[3]},
                               {k1.spineQuat[0], k1.spineQuat[1], k1.spineQuat[2], k1.spineQuat[3]}, u);
    s.spineQuat[0] = qs.x; s.spineQuat[1] = qs.y; s.spineQuat[2] = qs.z; s.spineQuat[3] = qs.w;
    return s;
}

const RawAnimClip* MatchClipForState(const std::vector<RawAnimClip>& clips, CombatAnimState st) {
    const char* want = (st == CombatAnimState::MeleeParry) ? "parry" : (st == CombatAnimState::DodgeCancel) ? "dodge" :
                       (st == CombatAnimState::DirectionalPoise) ? "poise" : (st == CombatAnimState::RiposteSlash) ? "riposte" : "idle";
    for (const auto& c : clips) if (c.stateTag == want || c.name.find(want) != std::string::npos) return &c;
    return clips.empty() ? nullptr : &clips[0];
}

} // namespace

RawAnimGraph& RawAnimGraph::Instance() { static RawAnimGraph g; return g; }

bool RawAnimGraph::PollHotReload(const std::string& animDir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    if (!fs::exists(animDir, ec)) return false;
    uint64_t h = 14695981039346656037ull;
    std::vector<fs::path> files;
    for (const auto& entry : fs::directory_iterator(animDir, ec)) {
        if (entry.is_regular_file(ec) && entry.path().extension() == ".rawanim") {
            files.push_back(entry.path());
            h = (h ^ static_cast<uint64_t>(entry.last_write_time(ec).time_since_epoch().count())) * 1099511628211ull;
        }
    }
    std::sort(files.begin(), files.end());
    std::lock_guard<std::mutex> lk(m_mtx);
    if (h == m_dirHash && !m_clips.empty()) return false;
    m_dirHash = h;
    std::vector<RawAnimClip> loaded;
    for (const auto& fp : files) {
        std::ifstream in(fp, std::ios::binary);
        if (!in) continue;
        std::ostringstream ss; ss << in.rdbuf();
        RawAnimClip c{};
        if (ParseClipText(fp.stem().string(), ss.str(), c)) loaded.push_back(std::move(c));
    }
    m_clips = std::move(loaded);
    return true;
}

void RawAnimGraph::SetCombatDrive(const CombatFsmDrive& drive) { std::lock_guard<std::mutex> lk(m_mtx); m_drive = drive; }

void RawAnimGraph::TriggerCombatState(CombatAnimState st) {
    std::lock_guard<std::mutex> lk(m_mtx);
    if (m_state != st) { m_state = st; m_stateTimeSec = 0.0f; ++m_transitions; if (st == CombatAnimState::MeleeParry) m_parryTimerSec = 0.48f; }
}

uint32_t RawAnimGraph::ClipCount() const noexcept { std::lock_guard<std::mutex> lk(m_mtx); return static_cast<uint32_t>(m_clips.size()); }

RawAnimSample RawAnimGraph::CurrentSample() const noexcept { std::lock_guard<std::mutex> lk(m_mtx); return m_smoothSample; }

void RawAnimGraph::AdvanceStateTransitions(float dt) {
    m_loopTimeSec += dt; m_stateTimeSec += dt; m_parryTimerSec = std::max(0.0f, m_parryTimerSec - dt);
    const bool blkE = m_drive.blocking && !m_prevBlocking, ddgE = m_drive.dodging && !m_prevDodging, atkE = m_drive.attacking && !m_prevAttacking;
    m_prevBlocking = m_drive.blocking; m_prevDodging = m_drive.dodging; m_prevAttacking = m_drive.attacking;
    if (ddgE || m_drive.dodging) {
        if (m_state != CombatAnimState::DodgeCancel) { m_state = CombatAnimState::DodgeCancel; m_stateTimeSec = 0.0f; ++m_transitions; }
    } else if (blkE) {
        m_state = CombatAnimState::MeleeParry; m_stateTimeSec = 0.0f; m_parryTimerSec = 0.48f; ++m_transitions;
    } else if (atkE && m_parryTimerSec > 0.05f) {
        m_state = CombatAnimState::RiposteSlash; m_stateTimeSec = 0.0f; ++m_transitions;
    } else if ((m_drive.poiseImpulse01 > 0.25f || m_drive.blocking) && m_state == CombatAnimState::IdlePoise) {
        m_state = CombatAnimState::DirectionalPoise; m_stateTimeSec = 0.0f; ++m_transitions;
    }
}

void RawAnimGraph::BlendSample(const RawAnimSample& target, float dt) {
    // State-aware inertialized blend rates: snappy 38/s into parry/dodge cancel, weighty 14/s recovery to idle poise.
    float rate = 14.0f;
    if (m_state == CombatAnimState::MeleeParry || m_state == CombatAnimState::DodgeCancel) {
        rate = 38.0f;
    } else if (m_state == CombatAnimState::RiposteSlash) {
        rate = 28.0f;
    } else if (m_state == CombatAnimState::DirectionalPoise) {
        rate = 18.0f;
    }
    const float a = 1.0f - std::exp(-dt * rate);
    m_smoothSample.pelvisDz         += (target.pelvisDz - m_smoothSample.pelvisDz) * a;
    m_smoothSample.spinePitchRad    += (target.spinePitchRad - m_smoothSample.spinePitchRad) * a;
    m_smoothSample.spineYawRad      += (target.spineYawRad - m_smoothSample.spineYawRad) * a;
    m_smoothSample.spineRollRad     += (target.spineRollRad - m_smoothSample.spineRollRad) * a;
    m_smoothSample.rightArmPitchRad += (target.rightArmPitchRad - m_smoothSample.rightArmPitchRad) * a;
    m_smoothSample.leftArmPitchRad  += (target.leftArmPitchRad - m_smoothSample.leftArmPitchRad) * a;
    m_smoothSample.stanceKneeRad    += (target.stanceKneeRad - m_smoothSample.stanceKneeRad) * a;
    const Quat4 qs = DampQuat({m_smoothSample.spineQuat[0], m_smoothSample.spineQuat[1], m_smoothSample.spineQuat[2], m_smoothSample.spineQuat[3]},
                              {target.spineQuat[0], target.spineQuat[1], target.spineQuat[2], target.spineQuat[3]}, rate, dt);
    m_smoothSample.spineQuat[0] = qs.x; m_smoothSample.spineQuat[1] = qs.y;
    m_smoothSample.spineQuat[2] = qs.z; m_smoothSample.spineQuat[3] = qs.w;
}

RawAnimSample RawAnimGraph::StepAndEvaluate(float dtSec) {
    const float dt = std::isfinite(dtSec) ? std::clamp(dtSec, 0.0f, 0.05f) : 0.016667f;
    std::lock_guard<std::mutex> lk(m_mtx);
    AdvanceStateTransitions(dt);
    const RawAnimClip* clip = MatchClipForState(m_clips, m_state);
    if (clip && !clip->loop && m_stateTimeSec >= clip->durationSec) {
        m_state = m_drive.blocking ? CombatAnimState::DirectionalPoise : CombatAnimState::IdlePoise;
        m_stateTimeSec = 0.0f;
        clip = MatchClipForState(m_clips, m_state);
    }
    RawAnimSample target = clip ? EvalClipAt(*clip, clip->loop ? m_loopTimeSec : m_stateTimeSec) : RawAnimSample{};
    const float dirSign = (m_drive.dodgeDir == 3) ? -1.0f : ((m_drive.dodgeDir == 4) ? 1.0f : 0.0f);
    target.spineRollRad += dirSign * 0.16f * (1.0f + m_drive.vmPoiseShield01 * 0.25f);
    target.rightArmPitchRad *= (1.0f + m_drive.vmParryBoost01 * 0.22f);
    BlendSample(target, dt);
    m_smoothSample.activeState = m_state;
    m_smoothSample.activeClips = static_cast<uint32_t>(m_clips.size());
    m_smoothSample.transitions = m_transitions;
    m_smoothSample.evalCount = m_evalCount.fetch_add(std::max<uint64_t>(m_clips.size(), 1ull) * 64ull, std::memory_order_relaxed) + 64ull;
    return m_smoothSample;
}

} // namespace raw::rt
