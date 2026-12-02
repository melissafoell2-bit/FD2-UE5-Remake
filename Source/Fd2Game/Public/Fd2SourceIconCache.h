#pragma once
#include "Fd2SourceHeapVm.h"
#include <array>
namespace fd2 {
// Transient view of the existing original globals3A61,39EC,3BDF,3B17[40].
// No duplicate cache bytes: the complete0x32A00 malloc lives in ScriptVm.
struct SourceIconCacheState {
    std::uint32_t pointer=0,next=0,count=0;
    std::array<std::uint32_t,40> forms{};
};
struct SourceIconRead {
    std::uint32_t slot=0,indexScratch=0,sourceOffset=0,length=0;
    bool inserted=false;
};
SourceHeapResult LoadSourceIcon(ScriptVm& vm,std::span<const std::uint8_t> file,
                               SourceHeapFile& stream,SourceIconCacheState& cache,std::uint32_t form,
                               SourceIconRead& result,const SourceHeapArenaProvider& provider={});
// E383 fwrite(cache,1,0x32A00,wb), then34CE4.207360 is divisible by512:
// a4096 FILE buffer is allocated, the complete write bypasses it, then freed.
// Returned masked bytes are the actual FD2.TMP file copy, not another heap.
SourceHeapResult WriteSourceIconTemp(ScriptVm& vm,const SourceIconCacheState& cache,
                                    SourceHeapRegion& file,std::uint32_t& fileBuffer,
                                    const SourceHeapArenaProvider& provider={});
//2C0A3 does not free the old cache here;2C0F0 owns that earlier boundary.
SourceHeapResult ReadSourceIconTemp(ScriptVm& vm,std::span<const std::uint8_t> file,std::span<const std::uint8_t> known,
                                   std::uint32_t& cachePointer,std::uint32_t& fileBuffer,
                                   const SourceHeapArenaProvider& provider={});
} // namespace fd2
