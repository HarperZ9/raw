// RawGDeflateDecompCs.hlsl: Native SM 6.9/6.10 DirectStorage GDeflate Tile GPU Decompressor.
ByteAddressBuffer SrcStream : register(t0);
RWByteAddressBuffer DstTiles : register(u0);

cbuffer GDeflateMeta : register(b0) {
    uint gTileCount;
    uint gWordsPerTile;
    uint gReserved0;
    uint gReserved1;
};

groupshared uint s_lut[256];
groupshared uint s_missBase[8];

[numthreads(256, 1, 1)]
void main(uint3 gid : SV_GroupID, uint gtid : SV_GroupThreadID) {
    const uint tileIdx = gid.x;
    if (tileIdx >= gTileCount) return;
    const uint2 desc = SrcStream.Load2(16u + tileIdx * 8u);
    const uint tileOff = desc.x;
    const uint hdrWords = SrcStream.Load(tileOff + 4u);
    s_lut[gtid] = SrcStream.Load(tileOff + 16u + gtid * 4u);
    GroupMemoryBarrierWithGroupSync();

    const uint codesOff = tileOff + 16u + 1024u;
    const uint missOff  = codesOff + hdrWords;
    uint missCursor = 0u;

    [loop]
    for (uint base = 0u; base < hdrWords; base += 256u) {
        const uint wIdx = base + gtid;
        const uint pack4 = SrcStream.Load(codesOff + (wIdx & ~3u));
        const uint code = (pack4 >> ((wIdx & 3u) * 8u)) & 0xFFu;
        const bool isMiss = (code == 255u) && (wIdx < hdrWords);
        const uint waveRank = WavePrefixCountBits(isMiss);
        const uint waveTot  = WaveActiveCountBits(isMiss);
        const uint waveId   = gtid / WaveGetLaneCount();
        if (WaveIsFirstLane()) s_missBase[waveId] = waveTot;
        GroupMemoryBarrierWithGroupSync();

        uint groupPrefix = 0u;
        const uint numWaves = 256u / WaveGetLaneCount();
        [unroll]
        for (uint w = 0u; w < 8u; ++w) {
            if (w < waveId && w < numWaves) groupPrefix += s_missBase[w];
        }
        uint totalGroupMiss = 0u;
        [unroll]
        for (uint w2 = 0u; w2 < 8u; ++w2) {
            if (w2 < numWaves) totalGroupMiss += s_missBase[w2];
        }
        if (wIdx < hdrWords) {
            const uint outVal = isMiss
                ? SrcStream.Load(missOff + (missCursor + groupPrefix + waveRank) * 4u)
                : s_lut[code];
            DstTiles.Store((tileIdx * gWordsPerTile + wIdx) * 4u, outVal);
        }
        missCursor += totalGroupMiss;
        GroupMemoryBarrierWithGroupSync();
    }
}
