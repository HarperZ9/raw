#pragma once
// SPDX-FileCopyrightText: 2026 Zain Dana Harper
// SPDX-License-Identifier: MIT
//
// RAW Bridge ABI v7.3 (N138 Coupled Wet-Porosity Arcade & 3D Granular-Water Interop Contract).
// Connects RAW DX12 7.3.0, Superframe 2.2.0, and Low Water across five fixed 64-byte
// cache-line descriptors (320 bytes total, 0-byte struct layout drift across C++23, BuildLang, and HLSL):
//   1. RawBridgeFrameDescV73         (64 B): frame dimensions, consumer mask, Merkle lo32
//   2. RawBridgeHybridDepthDescV73   (64 B): SVO voxel + polygon depth + reversed-Z HiZ SRV slots
//   3. RawBridgeWetSurfaceDescV73    (64 B): Lekner-Dorfman wet porosity, puddle ripples, lamp-cone weather
//   4. RawBridgeGranularFluidDescV73 (64 B): 3D Drucker-Prager sand, capillary cohesion, Beer-Lambert caustics
//   5. RawBridgeDirectorRoomDescV73  (64 B): sandboxed bounded-fuel NPC reflex VM & memory-room invariants

#ifdef RAW_HLSL_SHADER

cbuffer RawBridgeCBV73 : register(b9)
{
    uint4 FrameHeader0;
    uint4 FrameHeader1;
    uint4 FrameHeader2;
    uint4 FrameHeader3;
    uint4 HybridDepth0;
    uint4 HybridDepth1;
    uint4 HybridDepth2;
    uint4 HybridDepth3;
    int4  WetSurface0;
    int4  WetSurface1;
    int4  WetSurface2;
    int4  WetSurface3;
    int4  GranularFluid0;
    int4  GranularFluid1;
    int4  GranularFluid2;
    int4  GranularFluid3;
    int4  DirectorRoom0;
    int4  DirectorRoom1;
    int4  DirectorRoom2;
    int4  DirectorRoom3;
};

#else

#ifdef __cplusplus
#include <cstddef>
#include <cstdint>
#else
#include <stddef.h>
#include <stdint.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum RawBridgeConstantsV73 {
    RAW_BRIDGE_MAGIC_V73           = 0x52415737u, // "RAW7" (1380013879)
    RAW_BRIDGE_ABI_VERSION_V73     = 730u,        // v7.3.0
    RAW_BRIDGE_DESC_BYTES_V73      = 64u,
    RAW_BRIDGE_PACKET_BYTES_V73    = 320u,

    // Canonical RAW SRV bindings
    RAW_SRV_HIZ_PYRAMID_V73        = 19u,         // t19 reversed-Z HiZ depth
    RAW_SRV_SSGI_OUTPUT_V73        = 26u,         // t26 diffuse GI
    RAW_SRV_LINEAR_DEPTH_V73       = 31u,         // t31 view-space Z
    RAW_SRV_VOLUMETRIC_CLOUDS_V73  = 37u,         // t37 cloud scatter + transmittance

    // Capability sandbox bits for NPC reflex VM
    RAW_CAP_SAFE_MASK_V73          = 0x0000003Fu,
    RAW_CAP_FORBIDDEN_EXEC_V73     = 0x40000000u
};

enum RawBridgeErrorV73 {
    RAW_BRIDGE_OK_V73              = 0,
    RAW_ERR_LAYOUT_OR_MAGIC_V73    = -7301,
    RAW_ERR_HIZ_SRV_HAZARD_V73     = -7302,
    RAW_ERR_DEPTH_CLIP_SEAM_V73    = -7303,
    RAW_ERR_WET_ALBEDO_CLIP_V73    = -7304,
    RAW_ERR_SANDBOX_OR_FUEL_V73    = -7305,
    RAW_ERR_ROOM_OR_HASH_V73       = -7306,
    RAW_ERR_LAMP_CONE_STREAK_V73   = -7307,
    RAW_ERR_GRANULAR_MASS_V73      = -7308
};

typedef struct RawBridgeFrameDescV73 {
    uint32_t magic;
    uint32_t abi_version;
    uint32_t frame_index;
    uint32_t width;
    uint32_t height;
    uint32_t flags;
    uint32_t consumer_mask;
    uint32_t struct_bytes;
    uint32_t total_packet_bytes;
    uint32_t svo_brick_count;
    uint32_t cad_bvh_tri_count;
    uint32_t spectral_spp;
    uint32_t active_grain_count;
    uint32_t puddle_basin_count;
    uint32_t quest_dag_epoch;
    uint32_t frame_merkle_lo32;
} RawBridgeFrameDescV73;

typedef struct RawBridgeHybridDepthDescV73 {
    uint32_t svo_root_mask;
    uint32_t brick_dim;
    uint32_t voxel_size_q16;
    uint32_t clearance_eps_q16;
    uint32_t seam_margin_q16;
    uint32_t z_near_q16;
    uint32_t z_far_q16;
    uint32_t reversed_z_sky_eps_q16;
    uint32_t hiz_srv_slot;
    uint32_t linear_depth_srv_slot;
    uint32_t ssgi_srv_slot;
    uint32_t cloud_srv_slot;
    uint32_t seam_weld_count;
    uint32_t clipping_violations;
    uint32_t bvh_culled_count;
    uint32_t struct_bytes;
} RawBridgeHybridDepthDescV73;

typedef struct RawBridgeWetSurfaceDescV73 {
    int32_t porosity_q16;
    int32_t internal_refl_q16;
    int32_t wet_darkening_ratio_q16;
    int32_t dry_roughness_q16;
    int32_t wet_roughness_q16;
    int32_t puddle_roughness_q16;
    int32_t puddle_coverage_q16;
    int32_t capillary_ripple_amp_q16;
    int32_t capillary_freq_q16;
    int32_t sodium_lamp_kelvin;
    int32_t lamp_cone_half_deg_q16;
    int32_t lamp_cone_weather_only;
    int32_t fullscreen_streak_clutter;
    int32_t max_tonemap_u8;
    int32_t furnace_err_ppm;
    int32_t struct_bytes;
} RawBridgeWetSurfaceDescV73;

typedef struct RawBridgeGranularFluidDescV73 {
    int32_t grain_count;
    int32_t friction_deg_q16;
    int32_t measured_repose_deg_q16;
    int32_t saturation_q16;
    int32_t capillary_cohesion_pa;
    int32_t pore_pressure_pa;
    int32_t shields_theta_q16;
    int32_t water_ior_q16;
    int32_t beer_sigma_r_q16;
    int32_t beer_sigma_g_q16;
    int32_t beer_sigma_b_q16;
    int32_t caustic_gain_q16;
    int32_t mass_drift_ppb;
    int32_t momentum_coupled;
    int32_t substeps;
    int32_t struct_bytes;
} RawBridgeGranularFluidDescV73;

typedef struct RawBridgeDirectorRoomDescV73 {
    int32_t sandbox_cap_mask;
    int32_t fuel_budget_ops;
    int32_t fuel_consumed_ops;
    int32_t unsandboxed_exec_attempts;
    int32_t dag_cycle_detected;
    int32_t room_extent_x_mm;
    int32_t room_extent_y_mm;
    int32_t room_extent_z_mm;
    int32_t overlap_collisions;
    int32_t out_of_bounds_placements;
    int32_t anchor_hash_lo32;
    int32_t anchor_hash_hi32;
    int32_t moral_scars_preserved;
    int32_t reflex_latency_us;
    int32_t flags;
    int32_t struct_bytes;
} RawBridgeDirectorRoomDescV73;

typedef struct RawBridgePacketV73 {
    RawBridgeFrameDescV73         frame;
    RawBridgeHybridDepthDescV73   depth;
    RawBridgeWetSurfaceDescV73    wet;
    RawBridgeGranularFluidDescV73 granular;
    RawBridgeDirectorRoomDescV73  director;
} RawBridgePacketV73;

#ifdef __cplusplus
static_assert(sizeof(RawBridgeFrameDescV73) == 64, "RawBridgeFrameDescV73 must be 64 bytes");
static_assert(sizeof(RawBridgeHybridDepthDescV73) == 64, "RawBridgeHybridDepthDescV73 must be 64 bytes");
static_assert(sizeof(RawBridgeWetSurfaceDescV73) == 64, "RawBridgeWetSurfaceDescV73 must be 64 bytes");
static_assert(sizeof(RawBridgeGranularFluidDescV73) == 64, "RawBridgeGranularFluidDescV73 must be 64 bytes");
static_assert(sizeof(RawBridgeDirectorRoomDescV73) == 64, "RawBridgeDirectorRoomDescV73 must be 64 bytes");
static_assert(sizeof(RawBridgePacketV73) == 320, "RawBridgePacketV73 must be 320 bytes");
static_assert(offsetof(RawBridgePacketV73, frame) == 0, "frame offset must be 0");
static_assert(offsetof(RawBridgePacketV73, depth) == 64, "depth offset must be 64");
static_assert(offsetof(RawBridgePacketV73, wet) == 128, "wet offset must be 128");
static_assert(offsetof(RawBridgePacketV73, granular) == 192, "granular offset must be 192");
static_assert(offsetof(RawBridgePacketV73, director) == 256, "director offset must be 256");
#endif

static inline uint64_t raw_bridge_fnv1a64_bytes_v73(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

static inline int32_t raw_bridge_validate_packet_v73(const RawBridgePacketV73* p) {
    if (p == nullptr) {
        return RAW_ERR_LAYOUT_OR_MAGIC_V73;
    }
    if (p->frame.magic != RAW_BRIDGE_MAGIC_V73 ||
        p->frame.abi_version != RAW_BRIDGE_ABI_VERSION_V73 ||
        p->frame.struct_bytes != RAW_BRIDGE_DESC_BYTES_V73 ||
        p->depth.struct_bytes != RAW_BRIDGE_DESC_BYTES_V73 ||
        p->wet.struct_bytes != static_cast<int32_t>(RAW_BRIDGE_DESC_BYTES_V73) ||
        p->granular.struct_bytes != static_cast<int32_t>(RAW_BRIDGE_DESC_BYTES_V73) ||
        p->director.struct_bytes != static_cast<int32_t>(RAW_BRIDGE_DESC_BYTES_V73) ||
        p->frame.total_packet_bytes != RAW_BRIDGE_PACKET_BYTES_V73) {
        return RAW_ERR_LAYOUT_OR_MAGIC_V73;
    }
    if (p->depth.hiz_srv_slot != RAW_SRV_HIZ_PYRAMID_V73 ||
        p->depth.linear_depth_srv_slot != RAW_SRV_LINEAR_DEPTH_V73 ||
        p->depth.ssgi_srv_slot != RAW_SRV_SSGI_OUTPUT_V73 ||
        p->depth.cloud_srv_slot != RAW_SRV_VOLUMETRIC_CLOUDS_V73 ||
        p->depth.reversed_z_sky_eps_q16 == 0u ||
        p->depth.z_near_q16 >= p->depth.z_far_q16) {
        return RAW_ERR_HIZ_SRV_HAZARD_V73;
    }
    if (p->depth.clipping_violations != 0u || p->depth.clearance_eps_q16 == 0u) {
        return RAW_ERR_DEPTH_CLIP_SEAM_V73;
    }
    // Wet porosity must darken stone (0 < ratio < 65536), white-furnace <= 100 ppm, max_tonemap_u8 <= 248
    if (p->wet.wet_darkening_ratio_q16 <= 0 || p->wet.wet_darkening_ratio_q16 >= 65536 ||
        p->wet.wet_roughness_q16 > p->wet.dry_roughness_q16 ||
        p->wet.max_tonemap_u8 > 248 || p->wet.furnace_err_ppm > 100) {
        return RAW_ERR_WET_ALBEDO_CLIP_V73;
    }
    // Lamp-is-the-weather law: weather resolves inside lamp cone only; fullscreen 2D rain streaks banned
    if (p->wet.lamp_cone_weather_only != 1 || p->wet.fullscreen_streak_clutter != 0 ||
        p->wet.sodium_lamp_kelvin < 1800 || p->wet.sodium_lamp_kelvin > 2600) {
        return RAW_ERR_LAMP_CONE_STREAK_V73;
    }
    // Drucker-Prager granular mass drift must stay < 1 ppb (1e-9) and momentum coupling active
    if (p->granular.mass_drift_ppb < 0 || p->granular.mass_drift_ppb >= 1 ||
        p->granular.grain_count <= 0 || p->granular.momentum_coupled != 1 ||
        p->granular.water_ior_q16 < 85196) {
        return RAW_ERR_GRANULAR_MASS_V73;
    }
    if ((static_cast<uint32_t>(p->director.sandbox_cap_mask) & RAW_CAP_FORBIDDEN_EXEC_V73) != 0u ||
        (static_cast<uint32_t>(p->director.sandbox_cap_mask) & ~RAW_CAP_SAFE_MASK_V73) != 0u ||
        p->director.unsandboxed_exec_attempts != 0 ||
        p->director.fuel_budget_ops <= 0 ||
        p->director.fuel_consumed_ops > p->director.fuel_budget_ops ||
        p->director.dag_cycle_detected != 0) {
        return RAW_ERR_SANDBOX_OR_FUEL_V73;
    }
    if (p->director.overlap_collisions != 0 ||
        p->director.out_of_bounds_placements != 0 ||
        p->director.room_extent_x_mm <= 0 ||
        p->director.room_extent_y_mm <= 0 ||
        p->director.room_extent_z_mm <= 0) {
        return RAW_ERR_ROOM_OR_HASH_V73;
    }
    return RAW_BRIDGE_OK_V73;
}

#ifdef __cplusplus
}
#endif

#endif // RAW_HLSL_SHADER
