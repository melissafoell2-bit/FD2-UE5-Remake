#pragma once
#include "Fd2SourceHeapVm.h"

namespace fd2 {
struct SourceStartupArena {
    std::uint32_t requestedBytes=0;
    SourceHeapRegion returned;
};
// Immutable original OS return metadata; no resident heap payload mirror.
struct SourceStartupArenaStep {
    std::uint32_t requestedBytes=0,address=0,length=0;
    std::string bytesDigest,knownDigest;
};
struct SourceStartupArenaSelection { std::size_t history=0,index=0; bool captured=true; };
// Existing admitted extents reconstruct a captured request prefix only when all
// compatible histories agree on its requests. Ambiguous bytes/masks stay unbound.
SourceHeapResult SelectSourceStartupArena(
    std::span<const std::pair<std::uint32_t,std::uint32_t>> initial,
    std::span<const std::vector<SourceStartupArenaStep>> histories,
    std::span<const SourceHeapRegion> admitted,std::uint32_t requested,
    SourceStartupArenaSelection& selected,bool allowUncaptured=false);
struct SourceStartupInput {
    SourceHeapInstall afterAudio;
    std::vector<SourceStartupArena> arenaReturns;
};
struct SourceStartupBinding {
    std::uint32_t sourceGlobal=0,writePc=0,pointer=0,length=0;
    std::uint8_t archive=0;
    std::int32_t chunk=-1;
};
struct SourceStartupResult {
    std::uint32_t partyPointer=0,fieldPointer=0,flagsPointer=0;
    std::vector<SourceStartupBinding> bindings;
    std::vector<SourceArchiveRead> reads;
};
using SourceStartupArchiveReader=std::function<SourceHeapResult(std::uint8_t,std::vector<std::uint8_t>&)>;
// Canonical captured DOS driver/CRT state at233AB, followed by every original
// resource/file-buffer/allocation write up to234AE. No final party bytes input.
SourceHeapResult BuildSourceStartup(ScriptVm& vm,const SourceStartupInput& input,
                                   const SourceStartupArchiveReader& archives,SourceStartupResult& result);
} // namespace fd2
