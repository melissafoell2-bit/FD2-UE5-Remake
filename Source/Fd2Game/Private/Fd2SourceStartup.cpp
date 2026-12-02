#include "Fd2SourceStartup.h"
#include <algorithm>
#include <array>

namespace fd2 {
SourceHeapResult SelectSourceStartupArena(
    std::span<const std::pair<std::uint32_t,std::uint32_t>> initial,
    std::span<const std::vector<SourceStartupArenaStep>> histories,
    std::span<const SourceHeapRegion> admitted,std::uint32_t requested,
    SourceStartupArenaSelection& selected,bool allowUncaptured)
{
    if(initial.empty() || admitted.size()<initial.size())
        return {false,"Original DPMI history lacks its complete startup prefix"};
    for(std::size_t i=0;i<initial.size();++i)
        if(admitted[i].address!=initial[i].first || admitted[i].bytes.size()!=initial[i].second)
            return {false,"Original DPMI startup address/extent history differs"};
    const std::size_t used=admitted.size()-initial.size();
    const std::vector<SourceStartupArenaStep>* previous=nullptr;
    const SourceStartupArenaStep* chosen=nullptr;SourceStartupArenaSelection next;
    for(std::size_t h=0;h<histories.size();++h)
    {
        const auto& history=histories[h];if(used>history.size())continue;
        bool matches=true;
        for(std::size_t i=0;i<used;++i)
            if(admitted[initial.size()+i].address!=history[i].address ||
               admitted[initial.size()+i].bytes.size()!=history[i].length){matches=false;break;}
        if(!matches)continue;
        // A save retains arena extents, not a guessed UI branch. If extents
        // cannot identify identical prior requests, do not invent that history.
        if(previous)
            for(std::size_t i=0;i<used;++i)
                if((*previous)[i].requestedBytes!=history[i].requestedBytes ||
                   (*previous)[i].bytesDigest!=history[i].bytesDigest ||
                   (*previous)[i].knownDigest!=history[i].knownDigest)
                    return {false,"Original DPMI admitted prefix has ambiguous request/byte provenance"};
        previous=&history;
        if(used==history.size() || history[used].requestedBytes!=requested)continue;
        const auto& step=history[used];
        if(chosen && (chosen->address!=step.address || chosen->length!=step.length ||
                      chosen->bytesDigest!=step.bytesDigest || chosen->knownDigest!=step.knownDigest))
            return {false,"Original DPMI request has multiple different captured returns"};
        chosen=&step;next={h,used};
    }
    if(!chosen && allowUncaptured){selected={0,used,false};return {true,{}};}
    if(!chosen)return {false,"Original malloc reached an unobserved DPMI request/history at return "+
                                std::to_string(used)+", requested "+std::to_string(requested)};
    selected=next;return {true,{}};
}
SourceHeapResult BuildSourceStartup(ScriptVm& vm,const SourceStartupInput& input,
                                   const SourceStartupArchiveReader& archives,SourceStartupResult& result)
{
    result={};ScriptVm candidate=vm;auto status=SourceHeapVm::Install(candidate,input.afterAudio);if(!status.ok)return status;
    std::vector<std::pair<std::uint32_t,std::uint32_t>> initial;
    for(const auto& region:input.afterAudio.regions)initial.emplace_back(region.address,static_cast<std::uint32_t>(region.bytes.size()));
    std::vector<std::vector<SourceStartupArenaStep>> histories(1);
    for(const auto& source:input.arenaReturns)histories[0].push_back({source.requestedBytes,source.returned.address,static_cast<std::uint32_t>(source.returned.bytes.size()),{}, {}});
    const SourceHeapArenaProvider provider=[&](std::uint32_t request,const std::vector<SourceHeapRegion>& admitted,SourceHeapRegion& returned){
        SourceStartupArenaSelection selected;auto matched=SelectSourceStartupArena(initial,histories,admitted,request,selected);
        if(!matched.ok)return matched;returned=input.arenaReturns[selected.index].returned;return SourceHeapResult{true,{}};
    };
    SourceStartupResult next;
    constexpr std::array<SourceStartupBinding,8> calls={{{0x3eec,0x233c0,0,0,'O',31},{0x3a4d,0x233da,0,0,'O',1},
        {0x3a89,0x233f4,0,0,'O',2},{0x3a6d,0x2340e,0,0,'O',3},{0x3a75,0x23428,0,0,'O',4},
        {0x3a81,0x23442,0,0,'O',5},{0x3a7d,0x2345c,0,0,'X',0},{0x3ad1,0x23476,0,0,'O',6}}};
    for(auto binding:calls){
        std::vector<std::uint8_t> file;status=archives(binding.archive,file);if(!status.ok)return status;
        SourceArchiveRead read;status=SourceHeapVm::LoadArchive(candidate,file,binding.archive,static_cast<std::uint32_t>(binding.chunk),0,read,provider);if(!status.ok)return status;
        binding.pointer=read.pointer;binding.length=read.length;next.bindings.push_back(binding);next.reads.push_back(std::move(read));
    }
    constexpr std::array<SourceStartupBinding,3> allocations={{{0x3ad5,0x23485,0,32,0,-1},{0x3a49,0x23497,0,0x25680,0,-1},{0x3bf7,0x234a9,0,0xa00,0,-1}}};
    for(auto binding:allocations){
        status=SourceHeapVm::Allocate(candidate,binding.length,binding.pointer,SourceAllocationKind::Buffer,0,-1,provider);if(!status.ok)return status;
        if(binding.sourceGlobal==0x3ad5)next.flagsPointer=binding.pointer;
        else if(binding.sourceGlobal==0x3a49)next.fieldPointer=binding.pointer;
        else next.partyPointer=binding.pointer;
        status=SourceHeapVm::BindRole(candidate,static_cast<SourceHeapRole>(binding.sourceGlobal),binding.pointer);if(!status.ok)return status;
        next.bindings.push_back(binding);
    }
    status=SourceHeapVm::Validate(candidate);if(!status.ok)return status;
    vm=std::move(candidate);result=std::move(next);return {true,{}};
}
} // namespace fd2
