#pragma once
// Fire, torch and magic light for the ray tracer: light names and glowing emitters (RAW engine runtime).
// Original work, MIT.
//
// Lights: the NiLight's name and its parents' names (NiObjectNET +0x10, NiAVObject parent +0x30) name what a light
// belongs to; LightFlagsFromNames turns them into the flags below.
// Emitters: the game's effect and particle shaders (BSEffectShader vftable 0x1ABFB50, BSParticleShader 0x1AC3A80)
// are hooked at SetupGeometry (slot 6). A draw whose alpha property blends additively (NiAlphaProperty +0x30:
// destination factor ONE) glows. Its geometry (BSRenderPass +0x10) gives the place (world bound +0xE4, radius
// +0xF0); its effect material (BSShaderProperty +0x78) the colour (baseColor +0x48 times baseColorScale +0x6C) and
// the texture path (+0x70) that names fire or magic. Draws within 48 units merge. The intensity and radius of
// such a light are estimates from the effect's colour and size, not values the game authored.
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "rt_image.h"

namespace raw::rt {

// EngineLight::flags bits (rt_livestate.h): 1 point light, 2 shadow caster, 4 the sun, and from here
constexpr uint32_t kLightFire = 8, kLightMagic = 16, kLightEmitter = 32;

uint32_t LightFlagsFromNames(const std::string& names);

// Deterministic draw-asset classifier shared between BSEffectShader/BSParticleShader hooks and unit tests.
enum class EffectDrawClass : uint8_t {
    Normal = 0,
    MountainFogStatic = 1,
    VanillaFireCard = 2,
    WindowGlow = 3,
};

namespace detail {
inline void EmitterLowerCopy(const char* src, char* dst, size_t dstMax) {
    if (!dst || dstMax == 0) return;
    dst[0] = '\0';
    if (!src) return;
    for (size_t i = 0; i + 1 < dstMax && src[i]; ++i) {
        const char c = src[i];
        dst[i] = (c >= 'A' && c <= 'Z') ? char(c + 32) : c;
        dst[i + 1] = '\0';
    }
}

inline bool EmitterStrContainsAny(const char* haystack, const char* const* needles) {
    if (!haystack || !haystack[0]) return false;
    for (; *needles; ++needles) {
        if (std::strstr(haystack, *needles)) return true;
    }
    return false;
}
}  // namespace detail

inline EffectDrawClass ClassifyEffectDraw(const char* texPath, const char* nodeName, bool /*additive*/) {
    static constexpr const char* kMountainFog[] = {
        "mountainfog", "fxmountainfog", "fxclouds", "fxmist", "fxfog", "fxlowfog",
        "fxambbeam", "valleyfog", "fogplane", "steamcloud", "fxcloud", "mistplane", nullptr
    };
    static constexpr const char* kExplicitFlameCard[] = {
        "fxfire", "firewith", "torchfire", "brazierfire", "candleflame",
        "flame0", "flames", "fireloop", "firecone", "firecard", "giantfire", nullptr
    };
    static constexpr const char* kLooseFireCard[] = {
        "campfire", "firepit", "hearthfire", "fireembers", nullptr
    };
    static constexpr const char* kVanillaFireKeep[] = {
        "log", "coal", "charcoal", "ash", "glowingwood", "wood", "spark", "ember", nullptr
    };
    static constexpr const char* kWindow[] = {"window", "skylight", "stainedglass", "glassglow", nullptr};

    char texBuf[128] = {};
    char nodeBuf[128] = {};
    detail::EmitterLowerCopy(texPath, texBuf, sizeof texBuf);
    detail::EmitterLowerCopy(nodeName, nodeBuf, sizeof nodeBuf);

    if (detail::EmitterStrContainsAny(texBuf, kMountainFog) || detail::EmitterStrContainsAny(nodeBuf, kMountainFog)) {
        return EffectDrawClass::MountainFogStatic;
    }
    if (detail::EmitterStrContainsAny(texBuf, kWindow) || detail::EmitterStrContainsAny(nodeBuf, kWindow)) {
        return EffectDrawClass::WindowGlow;
    }
    const bool explicitCard = detail::EmitterStrContainsAny(texBuf, kExplicitFlameCard)
                           || detail::EmitterStrContainsAny(nodeBuf, kExplicitFlameCard);
    if (explicitCard) {
        return EffectDrawClass::VanillaFireCard;
    }
    const bool looseCard = detail::EmitterStrContainsAny(texBuf, kLooseFireCard)
                        || detail::EmitterStrContainsAny(nodeBuf, kLooseFireCard);
    if (looseCard) {
        // Keep glowing logs, coals, and solid hearth meshes intact; only replace flat 2D flame flipbook cards.
        const bool isKeepSolid = detail::EmitterStrContainsAny(texBuf, kVanillaFireKeep)
                              || detail::EmitterStrContainsAny(nodeBuf, kVanillaFireKeep);
        if (!isKeepSolid) {
            return EffectDrawClass::VanillaFireCard;
        }
    }
    return EffectDrawClass::Normal;
}

struct Emitter {
    float pos[3];
    float radius;
    float color[3];
    uint32_t flags;   // kLightEmitter, plus kLightFire or kLightMagic from the texture path
    uint32_t draws;
};

// hooks on first use; `emitters` reports the last frame's list
std::string EmittersInstall(const Image& img);
void EmittersOnPresent();
std::vector<Emitter> EmittersLast();
std::string EmittersJson();

}  // namespace raw::rt
