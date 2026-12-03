#pragma once
// SPDX-FileCopyrightText: 2026 Zain Dana Harper
// SPDX-License-Identifier: MIT
//
// RAW Bridge ABI v7.2 (N102 + N131 Unified Interop Contract).
// Connects RAW DX12, Superframe Native, and Low Water across five fixed 64-byte
// cache-line descriptors (320 bytes total, 0-byte struct layout drift):
//   1. RawBridgeFrameDescV72       (64 B): frame dimensions, consumer mask, Merkle lo32
//   2. RawBridgeHybridDepthDescV72 (64 B): N102 SVO voxel + polygon depth + HiZ SRV slots
//   3. RawBridgeDiffusionGiDescV72 (64 B): N131 adaptive mesh + Poisson GI + 3D Gaussians
//   4. RawBridgeDirectorDescV72    (64 B): N131 sandboxed bounded-fuel NPC & quest DAG
//   5. RawBridgeMemoryRoomDescV72  (64 B): N131 spatial memory-room AABB layout & lux

#ifdef RAW_HLSL_SHADER

cbuffer RawBridgeCBV72 : register(b9)
{
    uint4 FrameHeader0;
    uint4 FrameHeader1;
    uint4 FrameHeader2;
    uint4 FrameHeader3;
    uint4 HybridDepth0;
    uint4 HybridDepth1;
    uint4 HybridDepth2;
    uint4 HybridDepth3;
    int4  DiffusionGi0;
    int4  DiffusionGi1;
    int4  DiffusionGi2;
    int4  DiffusionGi3;
    int4  Director0;
    int4  Director1;
    int4  Director2;
    int4  Director3;
    int4  MemoryRoom0;
    int4  MemoryRoom1;
    int4  MemoryRoom2;
    int4  MemoryRoom3;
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

enum RawBridgeConstantsV72 {
    RAW_BRIDGE_MAGIC_V72           = 0x52415737u, // "RAW7" (1380013879)
    RAW_BRIDGE_ABI_VERSION_V72     = 720u,        // v7.2.0
    RAW_BRIDGE_DESC_BYTES_V72      = 64u,
    RAW_BRIDGE_PACKET_BYTES_V72    = 320u,

    // Canonical RAW SRV bindings (ARCHITECTURE.md)
    RAW_SRV_HIZ_PYRAMID_V72        = 19u,         // t19 reversed-Z HiZ depth
    RAW_SRV_SSGI_OUTPUT_V72        = 26u,         // t26 diffuse GI
    RAW_SRV_LINEAR_DEPTH_V72       = 31u,         // t31 view-space Z
    RAW_SRV_VOLUMETRIC_CLOUDS_V72  = 37u,         // t37 cloud scatter + transmittance

    // Capability sandbox bits for NPC reflex VM
    RAW_CAP_SAFE_MASK_V72          = 0x0000003Fu, // declarative perception/quest/room ops
    RAW_CAP_FORBIDDEN_EXEC_V72     = 0x40000000u  // raw unsandboxed code execution (banned)
};

enum RawBridgeErrorV72 {
    RAW_BRIDGE_OK_V72              = 0,
    RAW_ERR_LAYOUT_OR_MAGIC_V72    = -7201,
    RAW_ERR_HIZ_SRV_HAZARD_V72     = -7202,
    RAW_ERR_DEPTH_CLIP_SEAM_V72    = -7203,
    RAW_ERR_GI_ENERGY_BOUND_V72    = -7204,
    RAW_ERR_SANDBOX_OR_FUEL_V72    = -7205,
    RAW_ERR_ROOM_OR_HASH_V72       = -7206
};

typedef struct RawBridgeFrameDescV72 {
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
    uint32_t poly_tri_count;
    uint32_t adaptive_patch_count;
    uint32_t npc_active_count;
    uint32_t memory_artifact_count;
    uint32_t quest_dag_epoch;
    uint32_t frame_merkle_lo32;
} RawBridgeFrameDescV72;

typedef struct RawBridgeHybridDepthDescV72 {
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
} RawBridgeHybridDepthDescV72;

typedef struct RawBridgeDiffusionGiDescV72 {
    int32_t uniform_verts;
    int32_t adaptive_verts;
    int32_t reduction_ratio_q16;
    int32_t adaptive_rmse_q16;
    int32_t poisson_iters;
    int32_t gi_energy_ratio_q16;
    int32_t bounce_r_q16;
    int32_t bounce_g_q16;
    int32_t bounce_b_q16;
    int32_t sun_x_q16;
    int32_t sun_y_q16;
    int32_t sun_z_q16;
    int32_t gaussian_splat_count;
    int32_t cloud_transmittance_q16;
    int32_t grazing_contrast_q16;
    int32_t struct_bytes;
} RawBridgeDiffusionGiDescV72;

typedef struct RawBridgeDirectorDescV72 {
    int32_t sandbox_cap_mask;
    int32_t fuel_budget_ops;
    int32_t fuel_consumed_ops;
    int32_t unsandboxed_exec_attempts;
    int32_t sight_rays_cast;
    int32_t occluded_sight_blocked;
    int32_t hearing_events_routed;
    int32_t muffled_wall_attenuated;
    int32_t homeostasis_stress_q16;
    int32_t homeostasis_trust_q16;
    int32_t quest_nodes_total;
    int32_t quest_nodes_completed;
    int32_t dag_cycle_detected;
    int32_t moral_scars_preserved;
    int32_t reflex_latency_us;
    int32_t struct_bytes;
} RawBridgeDirectorDescV72;

typedef struct RawBridgeMemoryRoomDescV72 {
    int32_t room_extent_x_mm;
    int32_t room_extent_y_mm;
    int32_t room_extent_z_mm;
    int32_t artifact_count;
    int32_t wall_frames_mounted;
    int32_t plinth_specimens_active;
    int32_t overlap_collisions;
    int32_t out_of_bounds_placements;
    int32_t anchor_hash_lo32;
    int32_t anchor_hash_hi32;
    int32_t sunbeam_shaft_lux_q16;
    int32_t selected_artifact_id;
    int32_t lod_facet_budget;
    int32_t acoustic_reverb_rt60_ms;
    int32_t flags;
    int32_t struct_bytes;
} RawBridgeMemoryRoomDescV72;

typedef struct RawBridgePacketV72 {
    RawBridgeFrameDescV72       frame;
    RawBridgeHybridDepthDescV72 depth;
    RawBridgeDiffusionGiDescV72 gi;
    RawBridgeDirectorDescV72    director;
    RawBridgeMemoryRoomDescV72  room;
} RawBridgePacketV72;

#ifdef __cplusplus
static_assert(sizeof(RawBridgeFrameDescV72) == 64, "RawBridgeFrameDescV72 must be 64 bytes");
static_assert(sizeof(RawBridgeHybridDepthDescV72) == 64, "RawBridgeHybridDepthDescV72 must be 64 bytes");
static_assert(sizeof(RawBridgeDiffusionGiDescV72) == 64, "RawBridgeDiffusionGiDescV72 must be 64 bytes");
static_assert(sizeof(RawBridgeDirectorDescV72) == 64, "RawBridgeDirectorDescV72 must be 64 bytes");
static_assert(sizeof(RawBridgeMemoryRoomDescV72) == 64, "RawBridgeMemoryRoomDescV72 must be 64 bytes");
static_assert(sizeof(RawBridgePacketV72) == 320, "RawBridgePacketV72 must be 320 bytes");
static_assert(offsetof(RawBridgePacketV72, frame) == 0, "frame offset must be 0");
static_assert(offsetof(RawBridgePacketV72, depth) == 64, "depth offset must be 64");
static_assert(offsetof(RawBridgePacketV72, gi) == 128, "gi offset must be 128");
static_assert(offsetof(RawBridgePacketV72, director) == 192, "director offset must be 192");
static_assert(offsetof(RawBridgePacketV72, room) == 256, "room offset must be 256");
#endif

static inline uint64_t raw_bridge_fnv1a64_bytes_v72(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= static_cast<uint64_t>(data[i]);
        h *= 1099511628211ULL;
    }
    return h;
}

static inline int32_t raw_bridge_validate_packet_v72(const RawBridgePacketV72* p) {
    if (p == nullptr) {
        return RAW_ERR_LAYOUT_OR_MAGIC_V72;
    }
    if (p->frame.magic != RAW_BRIDGE_MAGIC_V72 ||
        p->frame.abi_version != RAW_BRIDGE_ABI_VERSION_V72 ||
        p->frame.struct_bytes != RAW_BRIDGE_DESC_BYTES_V72 ||
        p->depth.struct_bytes != RAW_BRIDGE_DESC_BYTES_V72 ||
        p->gi.struct_bytes != static_cast<int32_t>(RAW_BRIDGE_DESC_BYTES_V72) ||
        p->director.struct_bytes != static_cast<int32_t>(RAW_BRIDGE_DESC_BYTES_V72) ||
        p->room.struct_bytes != static_cast<int32_t>(RAW_BRIDGE_DESC_BYTES_V72) ||
        p->frame.total_packet_bytes != RAW_BRIDGE_PACKET_BYTES_V72) {
        return RAW_ERR_LAYOUT_OR_MAGIC_V72;
    }
    if (p->depth.hiz_srv_slot != RAW_SRV_HIZ_PYRAMID_V72 ||
        p->depth.linear_depth_srv_slot != RAW_SRV_LINEAR_DEPTH_V72 ||
        p->depth.ssgi_srv_slot != RAW_SRV_SSGI_OUTPUT_V72 ||
        p->depth.cloud_srv_slot != RAW_SRV_VOLUMETRIC_CLOUDS_V72 ||
        p->depth.reversed_z_sky_eps_q16 == 0u ||
        p->depth.z_near_q16 >= p->depth.z_far_q16) {
        return RAW_ERR_HIZ_SRV_HAZARD_V72;
    }
    if (p->depth.clipping_violations != 0u || p->depth.clearance_eps_q16 == 0u) {
        return RAW_ERR_DEPTH_CLIP_SEAM_V72;
    }
    if (p->gi.gi_energy_ratio_q16 <= 0 || p->gi.gi_energy_ratio_q16 > 65536 ||
        p->gi.reduction_ratio_q16 < 294912 || p->gi.cloud_transmittance_q16 < 0 ||
        p->gi.cloud_transmittance_q16 > 65536) {
        return RAW_ERR_GI_ENERGY_BOUND_V72;
    }
    if ((static_cast<uint32_t>(p->director.sandbox_cap_mask) & RAW_CAP_FORBIDDEN_EXEC_V72) != 0u ||
        (static_cast<uint32_t>(p->director.sandbox_cap_mask) & ~RAW_CAP_SAFE_MASK_V72) != 0u ||
        p->director.unsandboxed_exec_attempts != 0 ||
        p->director.fuel_budget_ops <= 0 ||
        p->director.fuel_consumed_ops > p->director.fuel_budget_ops ||
        p->director.dag_cycle_detected != 0) {
        return RAW_ERR_SANDBOX_OR_FUEL_V72;
    }
    if (p->room.overlap_collisions != 0 ||
        p->room.out_of_bounds_placements != 0 ||
        p->room.room_extent_x_mm <= 0 ||
        p->room.room_extent_y_mm <= 0 ||
        p->room.room_extent_z_mm <= 0) {
        return RAW_ERR_ROOM_OR_HASH_V72;
    }
    return RAW_BRIDGE_OK_V72;
}

#ifdef __cplusplus
}
#endif

#endif // RAW_HLSL_SHADER
