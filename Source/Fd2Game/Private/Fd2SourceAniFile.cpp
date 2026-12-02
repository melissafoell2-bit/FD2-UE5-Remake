#include "Fd2SourceAniFile.h"
#include <algorithm>
namespace fd2 {
namespace {
constexpr std::uint32_t HeaderScratch=0x50710000u; // original8B stack local; not a malloc arena
SourceHeapResult No(const char* text){return {false,text};}
SourceHeapResult DecodePalette(ScriptVm& vm,std::uint32_t palette,std::span<const std::uint8_t> raw,std::uint16_t commands)
{
    std::size_t at=0;
    auto take=[&](std::size_t count){if(at>raw.size()||count>raw.size()-at)return false;at+=count;return true;};
    for(unsigned c=0;c<commands;++c){
        if(!take(1))return No("Original ANI command byte is truncated");const auto op=raw[at-1];
        if(op==0||op==1||op==2){
            std::vector<std::uint8_t> bytes;bytes.reserve(768);
            if(op==0){if(!take(1))return No("ANI palette fill is truncated");bytes.assign(768,raw[at-1]);}
            else if(op==1){if(!take(768))return No("ANI palette copy is truncated");bytes.assign(raw.begin()+at-768,raw.begin()+at);}
            else{while(bytes.size()<768){if(!take(1))return No("ANI palette RLE is truncated");const auto byte=raw[at-1];
                if((byte&192)==192){const auto count=std::size_t(byte&63);if(!take(1)||!count||count>768-bytes.size())return No("ANI palette RLE leaves its768 bytes");bytes.insert(bytes.end(),count,raw[at-1]);}
                else bytes.push_back(byte);}}
            auto result=vm.WriteMemoryKnown(palette,bytes);if(!result.ok)return {false,result.message};
        }else if(op==4){if(!take(1))return No("ANI pixel fill is truncated");}
        else if(op==5){if(!take(64000))return No("ANI raw pixel frame is truncated");}
        else if(op==6){unsigned count=0;while(count<64000){if(!take(1))return No("ANI pixel RLE is truncated");const auto byte=raw[at-1];
            if((byte&192)==192){const auto run=unsigned(byte&63);if(!take(1)||!run||run>64000-count)return No("ANI pixel RLE leaves its64000 bytes");count+=run;}else ++count;}}
        else if(op==7||op==8||op==9){
            if(!take(2))return No("ANI delta count is truncated");const unsigned count=raw[at-2]|unsigned(raw[at-1])<<8;
            for(unsigned i=0;i<count;++i){if(!take(2))return No("ANI delta offset is truncated");const unsigned start=raw[at-2]|unsigned(raw[at-1])<<8;
                if(op==7){if(start>=64000||!take(1))return No("ANI pixel delta leaves VGA");}
                else{if(!take(1))return No("ANI delta length is truncated");const unsigned length=raw[at-1];if(start+length>64000||!take(op==8?1:length))return No("ANI run delta leaves VGA");}}
        }else return No("Unbound original ANI command in fixed source package");
    }
    return at==raw.size()?SourceHeapResult{true,{}}:No("Original ANI command payload has trailing bytes");
}
}
SourceHeapResult BeginSourceAniFile(ScriptVm& vm,std::span<const std::uint8_t> file,std::uint32_t chunk,
    SourceAniFileState& state,const SourceHeapArenaProvider& provider)
{
    if(state.open)return No("Original ANI caller already has a live FILE");
    if(std::uint64_t(chunk)*4+14>file.size())return No("Original ANI chunk index leaves its exact archive");
    SourceAniFileState next;
    auto result=SourceHeapVm::Allocate(vm,768,next.palette,SourceAllocationKind::Buffer,0,-1,provider);if(!result.ok)return result;
    result=SourceHeapVm::Allocate(vm,64000,next.frame,SourceAllocationKind::Buffer,0,-1,provider);if(!result.ok)return result;
    //3471B binds pointers; it does not capture or initialize the768 bytes.
    result=SourceHeapVm::SeekFile(vm,file,next.stream,6+chunk*4,provider);if(!result.ok)return result;
    result=SourceHeapVm::ReadFile(vm,file,next.stream,next.frame,8,provider);if(!result.ok)return result;
    std::uint32_t start=0;if(!vm.ReadMemory(next.frame,4,start))return No("Original ANI table value is unknown");
    result=SourceHeapVm::SeekFile(vm,file,next.stream,start,provider);if(!result.ok)return result;
    result=SourceHeapVm::ReadFile(vm,file,next.stream,next.frame,173,provider);if(!result.ok)return result;
    std::uint32_t count=0;if(!vm.ReadMemory(next.frame+165,2,count))return No("Original AFM count is unknown");
    next.frameCount=static_cast<std::int16_t>(count);next.open=true;
    const auto scratch=vm.MapUninitialized(HeaderScratch,8,true);if(!scratch.ok)return {false,scratch.message};state=next;return {true,{}};
}
SourceHeapResult ReadSourceAniFrame(ScriptVm& vm,std::span<const std::uint8_t> file,SourceAniFileState& state,
    SourceAniFrameRead& frame,const SourceHeapArenaProvider& provider)
{
    if(!state.open||state.buffersReleased||state.nextFrame>=state.frameCount)return No("Original ANI frame lies outside its current FILE lifetime");
    SourceAniFrameRead next;next.sourceOffset=state.stream.position-state.stream.available;
    auto result=SourceHeapVm::ReadFile(vm,file,state.stream,HeaderScratch,8,provider);if(!result.ok)return result;
    std::uint32_t bytes=0,commands=0;if(!vm.ReadMemory(HeaderScratch,2,bytes)||!vm.ReadMemory(HeaderScratch+2,2,commands))return No("Original ANI frame header is unknown");
    if(bytes>64000)return No("Original ANI frame exceeds its actual64000-byte buffer");
    result=SourceHeapVm::ReadFile(vm,file,state.stream,state.frame,bytes,provider);if(!result.ok)return result;
    SourceHeapRegion payload;
    // Original3/25..27 are zero-byte, zero-command hold frames. fread(0)
    // and3473C(0) leave both actual buffers untouched.
    if(bytes){result=SourceHeapVm::Snapshot(vm,state.frame,bytes,payload);if(!result.ok)return result;}
    result=DecodePalette(vm,state.palette,payload.bytes,static_cast<std::uint16_t>(commands));if(!result.ok)return result;
    next.bytes=static_cast<std::uint16_t>(bytes);next.commands=static_cast<std::uint16_t>(commands);++state.nextFrame;frame=next;return {true,{}};
}
SourceHeapResult ReleaseSourceAniBuffers(ScriptVm& vm,SourceAniFileState& state)
{
    if(!state.open||state.buffersReleased)return No("Original ANI buffer release is outside its native lifetime");
    auto result=SourceHeapVm::Release(vm,state.palette);if(!result.ok)return result;
    result=SourceHeapVm::Release(vm,state.frame);if(!result.ok)return result;
    state.buffersReleased=true;return {true,{}};
}
SourceHeapResult CloseSourceAniFile(ScriptVm& vm,SourceAniFileState& state)
{
    if(!state.open||!state.buffersReleased)return No("Original ANI fclose must follow its buffer and sound cleanup");
    auto result=SourceHeapVm::CloseFile(vm,state.stream);if(!result.ok)return result;
    const auto scratch=vm.UnmapMemory(HeaderScratch);if(!scratch.ok)return {false,scratch.message};state={};return {true,{}};
}
}
