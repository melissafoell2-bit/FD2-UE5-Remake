#pragma once
#include "Fd2SourceMdi502.h"

namespace fd2 {
struct SourceMusicServiceResult {
    VmInitialRegisters returned;
    std::uint64_t instructions=0,hardwareCalls=0,unknownStackBytes=0;
    SourceMdi502Stats mdi;
};
// One real409B8 invocation on current shared memory. The caller supplies its
// current IRQ register/stack frame; this API creates no clock or IRQ count.
// memory.invalidate preserves opaque stack bytes while dropping knowledge of
// the3C85B/DPMI private prefix that the software device bridge does not execute.
CommandResult ExecuteSourceMusicService(const SourceDriverMemory&,const SourceDriverCallFrame&,
    const SourceMdi502Config&,const SourceMdi502Ports&,SourceMusicServiceResult&);
}
