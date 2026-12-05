#pragma once
// DxbcCbufferMap: decode every constant-buffer layout a compiled shader uses, straight from its bytecode.
//
// Two independent sources, no guessing:
//   1. RDEF reflection (when the container keeps it): every cbuffer's name, bind slot and size, and every
//      variable's name, byte offset and size.
//   2. The program itself (SHEX/SHDR), always present: each cbuffer's declared size from dcl_constantbuffer,
//      and a data-flow trace of the POSITION input through dp4/dp3/mul/mad chains. A chain that reads POSITION
//      and a cbuffer row is a transform; one that reads the result of an earlier transform is the next stage.
//      Stage 1 rows feeding stage 2 rows are object-to-world; stage 1 rows going straight to SV_Position are
//      object-to-clip.
//
// Original work, MIT.
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace raw::dxbc
{

struct CbVariable
{
    std::string name;
    uint32_t    offsetBytes = 0;
    uint32_t    sizeBytes   = 0;
};

struct CbLayout
{
    std::string             name;          // RDEF name, empty when the container has no RDEF
    uint32_t                slot = 0xFFFFFFFFu;
    uint32_t                sizeBytes = 0; // RDEF size, or 16 x dcl_constantbuffer rows
    std::vector<CbVariable> vars;
};

struct CbTransform
{
    bool     found     = false;
    uint8_t  slot      = 0;     // cbuffer register (b#)
    uint16_t firstRow  = 0;     // first float4 row of the matrix
    uint8_t  rowCount  = 0;     // 3 for a 3x4 world, 4 for a 4x4
    bool     columnForm = false; // true when built with mul/mad broadcasts (columns), false for dp4 rows
};

struct ShaderCbMap
{
    bool                  parsed     = false;
    bool                  hasRdef    = false;
    bool                  isVertex   = false;
    uint64_t              hash       = 0;     // FNV-1a over the bytecode
    std::vector<CbLayout> buffers;            // one per declared cbuffer, sorted by slot
    CbTransform           world;              // object -> world (camera-relative in Skyrim)
    CbTransform           viewProj;           // world -> clip, when the shader splits the transform
    CbTransform           worldViewProj;      // object -> clip, when the shader does it in one step
    std::string           worldSource;        // "rdef:<name>", "flow", or empty
};

// Fills `out` from the bytecode. False when the container or program cannot be read.
bool DecodeShaderCbMap(const void* bytecode, size_t size, ShaderCbMap& out);

// One line per cbuffer and transform, for the atlas file.
std::string DescribeShaderCbMap(const ShaderCbMap& m);

} // namespace raw::dxbc
