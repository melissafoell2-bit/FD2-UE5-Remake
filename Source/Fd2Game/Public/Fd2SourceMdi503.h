#pragma once
#include "Fd2SourceDriverLibrary.h"

namespace fd2 {
// One original initialized SBPRO2.MDI allocation. All mutable cache, TIMB and
// reply bytes remain in the caller's physical memory; no second driver image.
struct SourceMdi503Config {std::uint32_t address=0,length=0;};
struct SourceMdi503Stats {std::uint64_t reads=0,writes=0,seeks=0,fileReads=0,fileBytes=0,cacheMisses=0;};
CommandResult ExecuteSourceMdi503(const SourceMdi503Config& config,const SourceDriverMemory& memory,
                                std::span<const std::uint8_t> sampleOpl,const SourceDriverCommand& command,
                                SourceDriverReply& reply,SourceMdi503Stats& stats);
}
