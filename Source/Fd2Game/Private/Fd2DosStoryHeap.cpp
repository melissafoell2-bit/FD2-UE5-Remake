#include "Fd2DosStory.h"
#include "Fd2DosSourceStartup.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2SourceStartup.h"
#include <algorithm>

bool FFd2DosStory::InitializeSourceHeap(FString& Error)
{
    const TSharedPtr<FJsonObject>* Profile=nullptr;
    if(!Database || !Database->TryGetObjectField(TEXT("source_startup"),Profile))return true; // legacy data set
    fd2::SourceStartupInput Input;if(!FFd2DosSourceStartup::Read(*Profile,Input,Error))return false;
    fd2::SourceStartupResult Built;
    const auto Archives=[&](uint8 Archive,std::vector<uint8>& File){TArray<uint8> Raw;
        if(!ReadSourceArchive(Archive,Raw,Error))return fd2::SourceHeapResult{false,TCHAR_TO_UTF8(*Error)};
        File.assign(Raw.GetData(),Raw.GetData()+Raw.Num());return fd2::SourceHeapResult{true,{}};};
    const auto Result=fd2::BuildSourceStartup(Vm,Input,Archives,Built);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    fd2::SourceHeapRegion Scratch;if(!FFd2DosSourceStartup::ReadRasterScratch(*Profile,Scratch,Error))return false;
    const auto Mapped=Vm.MapMemoryKnown(Scratch.address,Scratch.bytes,Scratch.known,true);
    if(!Mapped.ok){Error=UTF8_TO_TCHAR(Mapped.message.c_str());return false;}
    const TArray<TSharedPtr<FJsonValue>>* Globals=nullptr;
    if(!(*Profile)->TryGetArrayField(TEXT("initial_globals"),Globals))
    {Error=TEXT("Source startup profile omits its actual pointer-global prestate");return false;}
    for(const auto& Value:*Globals){const auto Row=Value->AsObject();double Address=0,Width=0,Initial=0;
        if(!Row || !Row->TryGetNumberField(TEXT("address"),Address)||!Row->TryGetNumberField(TEXT("width"),Width)||
           !Row->TryGetNumberField(TEXT("value"),Initial)||(Width!=1&&Width!=4)||Address<0||Address>0xffff||Initial<0||Initial>4294967295.)
        {Error=TEXT("Source startup pointer-global input is invalid");return false;}
        const auto Bound=Context.BindGlobal(static_cast<uint32>(Address),static_cast<unsigned>(Width),static_cast<uint32>(Initial));
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}}
    for(const auto& B:Built.bindings){const auto Bound=Context.BindGlobal(B.sourceGlobal,4,B.pointer);
        if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}}
    // Original E902 writes3BFF on each call; the following three mallocs do not.
    Context.BindGlobal(0x3bff,4,Built.reads.back().length);
    // This driver input exists at233AB, before the first music request.
    // Save/restore retains the subsequently mutated allocation verbatim.
    fd2::SourceHeapRegion Music;if(!FFd2DosSourceStartup::ReadMusicDriver(*Profile,Music,Error))return false;
    const auto Driver=Vm.MapMemoryKnown(Music.address,Music.bytes,Music.known,true);
    if(!Driver.ok){Error=UTF8_TO_TCHAR(Driver.message.c_str());return false;}
    // Same233AB before-input as the driver/heap. Timer controls have one
    // Context owner; the private2BFC/A00 stack has one physical VM owner.
    // Later source callbacks must retain these bytes and their known plane.
    fd2::SourceHeapRegion Irq;if(!FFd2DosSourceStartup::ReadMusicIrq(*Profile,Irq,Error))return false;
    constexpr uint32 StackOffset=0x2bfcu,StackLength=0xa00u,Object2=0x1ec000u;
    for(size_t I=0;I<Irq.bytes.size();++I)
    {
        const uint32 Address=Irq.address+static_cast<uint32>(I)-Object2;
        if(Address>=StackOffset && Address<StackOffset+StackLength)continue;
        if(Irq.known[I]){const auto Bound=Context.BindGlobal(Address,1,Irq.bytes[I]);
            if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}}
    }
    const size_t At=Object2+StackOffset-Irq.address;
    const auto Stack=Vm.MapMemoryKnown(Object2+StackOffset,
        std::vector<uint8>(Irq.bytes.begin()+At,Irq.bytes.begin()+At+StackLength),
        std::vector<uint8>(Irq.known.begin()+At,Irq.known.begin()+At+StackLength),true);
    if(!Stack.ok){Error=UTF8_TO_TCHAR(Stack.message.c_str());return false;}
    return true;
}

bool FFd2DosStory::BindCurrentSourcePartyAllocation(FString& Error)
{
    fd2::SourceHeapAllocation Identity;
    auto Result=fd2::SourceHeapVm::Role(Vm,fd2::SourceHeapRole::Party,Identity);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    fd2::SourceHeapRegion Payload;Result=fd2::SourceHeapVm::Snapshot(Vm,Identity.address,Identity.length,Payload);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    auto Bound=Context.BindInitialPartyAllocation(Payload.bytes,Payload.known);
    if(Bound.ok)Bound=Context.BindSourceMemoryPointer(0x3bf7,Identity.address);
    if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}return true;
}

bool FFd2DosStory::FlushSourceMemory(FString& Error)
{return FlushSourceMemory(Vm,Error);}

bool FFd2DosStory::FlushSourceMemory(fd2::ScriptVm& Machine,FString& Error) const
{
    if(!fd2::SourceHeapVm::Present(Machine))return true;
    for(const uint32 Global:{0x3bf7u,0x3a45u,0x3a51u,0x3a55u,0x3a69u,0x3ad5u})
    {
        if(Global==0x3bf7 && !Context.State().partyAllocationBound)continue;
        if(Global!=0x3bf7 && !Context.State().field.Valid())continue;
        if(Global==0x3a45 && !Context.State().usesCoreUnits)continue; // scene owner below
        uint32 Address=0;if(!Context.ReadGlobal(Global,4,Address).ok || !Address)continue;
        fd2::SourceHeapAllocation Live;const auto Found=fd2::SourceHeapVm::Allocation(Machine,Address,Live);
        if(Global==0x3a45 && Found.ok && Live.kind==fd2::SourceAllocationKind::Buffer && Live.length==160)continue; //1D1A4 title owner
        std::vector<uint8> Bytes,Known;const auto Read=Context.SnapshotSourceMemory(Global,Address,Bytes,Known);
        if(!Read.ok){Error=UTF8_TO_TCHAR(Read.message.c_str());return false;}
        if(!Found.ok || Live.length<Bytes.size()){Error=TEXT("A Core source projection outlived its physical allocation");return false;}
        // Only known source writes are overlaid. Actual memcpy with an unknown
        // source byte is applied separately at its real source-copy boundary.
        for(size_t I=0;I<Known.size();){if(!Known[I]){++I;continue;}const size_t Start=I;
            while(I<Known.size()&&Known[I])++I;
            const auto Wrote=Machine.WriteMemoryKnown(Address+static_cast<uint32>(Start),std::span(Bytes).subspan(Start,I-Start));
            if(!Wrote.ok){Error=UTF8_TO_TCHAR(Wrote.message.c_str());return false;}}
    }
    // Scene records preserve their actual malloc bytes in the same VM. Only
    // explicit semantic scene writes are projected; absent SceneBytes are not0.
    if(Context.State().field.Valid()&&!Context.State().usesCoreUnits){uint32 Address=0;
        if(!Context.ReadGlobal(0x3a45,4,Address).ok||!Address){Error=TEXT("Scene active allocation is unbound");return false;}
        fd2::SourceHeapAllocation Live;const auto Found=fd2::SourceHeapVm::Allocation(Machine,Address,Live);
        if(Found.ok&&Live.kind==fd2::SourceAllocationKind::Buffer&&Live.length==160)return true; // source1D1A4 replaced Scene with title records
        if(!Found.ok||Live.length!=0x1e00){Error=TEXT("Scene active allocation is not its original1E00 malloc");return false;}
        for(const auto& Pair:SceneBytes){if(Pair.Key<fd2::SourceRuntimeContext::UnitBuffer||Pair.Key>=fd2::SourceRuntimeContext::UnitBuffer+0x1e00u)continue;
            if(!Machine.WriteMemoryKnown(Address+Pair.Key-fd2::SourceRuntimeContext::UnitBuffer,std::span<const uint8>(&Pair.Value,1)).ok)
            {Error=TEXT("Scene source write leaves its original active allocation");return false;}}
        for(const auto& Actor:View.Actors){const uint32 Base=Address+Actor.RuntimeSlot*80;
            for(const auto& Pair:std::initializer_list<std::pair<uint32,uint32>>{{0,static_cast<uint32>(Actor.Cell.X)},{1,static_cast<uint32>(Actor.Cell.Y)},{3,static_cast<uint32>(Actor.Facing)},{4,static_cast<uint32>(Actor.WalkPhase)}})
                if(const uint8 Byte=static_cast<uint8>(Pair.second);!Machine.WriteMemoryKnown(Base+Pair.first,std::span<const uint8>(&Byte,1)).ok){Error=TEXT("Scene source pose write leaves its active allocation");return false;}}
    }
    return true;
}
