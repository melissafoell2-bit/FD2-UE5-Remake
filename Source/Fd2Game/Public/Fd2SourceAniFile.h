#pragma once
#include "Fd2SourceHeapVm.h"
namespace fd2 {
// Transient1DB69 caller state. Raw buffer bytes remain only in ScriptVm;
// the FILE descriptor models its exact native lifetime, not another heap.
struct SourceAniFileState {
    std::uint32_t palette=0,frame=0;
    SourceHeapFile stream;
    std::int32_t frameCount=0,nextFrame=0;
    bool open=false,buffersReleased=false;
};
struct SourceAniFrameRead {std::uint16_t bytes=0,commands=0;std::uint32_t sourceOffset=0;};
SourceHeapResult BeginSourceAniFile(ScriptVm& vm,std::span<const std::uint8_t> file,std::uint32_t chunk,
    SourceAniFileState& state,const SourceHeapArenaProvider& provider={});
SourceHeapResult ReadSourceAniFrame(ScriptVm& vm,std::span<const std::uint8_t> file,SourceAniFileState& state,
    SourceAniFrameRead& frame,const SourceHeapArenaProvider& provider={});
//1DCBD/1DCC6 precede optional231DE(-1)/free78; fclose runs after the sound.
SourceHeapResult ReleaseSourceAniBuffers(ScriptVm& vm,SourceAniFileState& state);
SourceHeapResult CloseSourceAniFile(ScriptVm& vm,SourceAniFileState& state);
}
