#include "Fd2SourceIconCache.h"
namespace fd2 {
SourceHeapResult LoadSourceIcon(ScriptVm& vm,std::span<const std::uint8_t> file,
                               SourceHeapFile& stream,SourceIconCacheState& cache,std::uint32_t form,
                               SourceIconRead& result,const SourceHeapArenaProvider& provider)
{
    if(form>=140 || cache.count>40)return {false,"Source E761 form/cache input leaves the pinned domain"};
    ScriptVm candidate=vm;auto fileState=stream;auto next=cache;SourceIconRead read;
    auto status=SourceHeapVm::SeekFile(candidate,file,fileState,6,provider);if(!status.ok)return status;
    status=SourceHeapVm::Allocate(candidate,0x1a40,read.indexScratch,SourceAllocationKind::Buffer,0,-1,provider);if(!status.ok)return status;
    status=SourceHeapVm::ReadFile(candidate,file,fileState,read.indexScratch,0x1a40,provider);if(!status.ok)return status;
    std::array<std::uint32_t,13> offsets{};
    for(std::uint32_t i=0;i<13;++i)
        if(!candidate.ReadMemory(read.indexScratch+(form*12+i)*4,4,offsets[i]))
            return {false,"Original E761 offset table reads an unknown physical byte"};
    read.sourceOffset=offsets[0];read.length=offsets[12]-offsets[0];
    status=SourceHeapVm::Release(candidate,read.indexScratch);if(!status.ok)return status;
    if(next.count){
        for(std::uint32_t i=0;i<next.count;++i)if(next.forms[i]==form){
            read.slot=i;vm=std::move(candidate);stream=std::move(fileState);result=read;return {true,{}};
        }
    }else{
        status=SourceHeapVm::Allocate(candidate,0x32a00,next.pointer,SourceAllocationKind::Buffer,0,-1,provider);if(!status.ok)return status;
        next.next=0x780;
    }
    if(next.count==40 || next.next>0x32a00 || read.length>0x32a00-next.next)
        return {false,"Original E761 sprite write leaves its fixed cache allocation"};
    status=SourceHeapVm::SeekFile(candidate,file,fileState,offsets[0],provider);if(!status.ok)return status;
    status=SourceHeapVm::ReadFile(candidate,file,fileState,next.pointer+next.next,read.length,provider);if(!status.ok)return status;
    for(std::uint32_t i=0;i<12;++i)
        if(!candidate.WriteMemory(next.pointer+(next.count*12+i)*4,4,offsets[i]-offsets[0]+next.next))
            return {false,"Original E761 frame offset write leaves its heap owner"};
    read.slot=next.count;read.inserted=true;next.forms[next.count++]=form;next.next+=read.length;
    vm=std::move(candidate);stream=std::move(fileState);cache=next;result=read;return {true,{}};
}
SourceHeapResult WriteSourceIconTemp(ScriptVm& vm,const SourceIconCacheState& cache,
                                    SourceHeapRegion& file,std::uint32_t& fileBuffer,const SourceHeapArenaProvider& provider)
{
    ScriptVm candidate=vm;SourceHeapRegion copy;
    auto status=SourceHeapVm::Snapshot(candidate,cache.pointer,0x32a00,copy);if(!status.ok)return status;
    std::uint32_t buffer=0;status=SourceHeapVm::Allocate(candidate,4096,buffer,SourceAllocationKind::Buffer,0,-1,provider);if(!status.ok)return status;
    status=SourceHeapVm::Release(candidate,buffer);if(!status.ok)return status;
    copy.address=0;vm=std::move(candidate);file=std::move(copy);fileBuffer=buffer;return {true,{}};
}
SourceHeapResult ReadSourceIconTemp(ScriptVm& vm,std::span<const std::uint8_t> file,std::span<const std::uint8_t> known,
                                   std::uint32_t& cachePointer,std::uint32_t& fileBuffer,const SourceHeapArenaProvider& provider)
{
    if(file.size()!=0x32a00||(!known.empty()&&known.size()!=file.size()))return {false,"Original FD2.TMP read has no complete raw file/mask"};
    ScriptVm candidate=vm;std::uint32_t pointer=0;
    auto status=SourceHeapVm::Allocate(candidate,0x32a00,pointer,SourceAllocationKind::Buffer,0,-1,provider);if(!status.ok)return status;
    SourceHeapFile stream;status=SourceHeapVm::ReadFileKnown(candidate,file,known,stream,pointer,0x32a00,provider);if(!status.ok)return status;
    const auto buffer=stream.buffer;status=SourceHeapVm::CloseFile(candidate,stream);if(!status.ok)return status;
    vm=std::move(candidate);cachePointer=pointer;fileBuffer=buffer;return {true,{}};
}
} // namespace fd2
