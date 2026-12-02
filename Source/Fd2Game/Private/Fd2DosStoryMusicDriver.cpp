#include "Fd2DosStory.h"
#include "Fd2DosSourceStartup.h"
#include "Fd2SourceDriverLibrary.h"
#include "Fd2SourceMdi503.h"
#include "Fd2SourceMusicPrograms.inl"

namespace {
constexpr uint32 DriverObject2=0x1ec000u,DriverObject2Length=0x56b0u;
constexpr uint32 MdiAddress=0xf710u,MdiLength=16541u;

// Read the current physical owner. Nested VM calls must not re-enter the
// gameplay host's semantic projections or replace an unknown physical byte.
bool DriverPhysicalRead(const fd2::ScriptVm& Vm,uint32 Address,unsigned Width,uint32& Value,bool& Present)
{
    Present=false;if(Width!=1 && Width!=2 && Width!=4)return false;
    for(const auto& Region:Vm.State().memory)
    {
        const uint64 End=uint64(Region.address)+Region.bytes.size();
        if(Address<Region.address || uint64(Address)>=End)continue;
        Present=true;if(uint64(Address)+Width>End)return false;
        Value=0;for(unsigned I=0;I<Width;++I){const size_t At=Address-Region.address+I;
            if(!Region.initialized[At])return false;Value|=uint32(Region.bytes[At])<<(I*8);}
        return true;
    }
    return false;
}
}

bool FFd2DosStory::CallSourceMusicLibrary(uint32 Entry,std::initializer_list<uint32> Arguments,FString& Error)
{
    if(!HasSourceHeap()){Error=TEXT("Original music library requires its physical source heap");return false;}
    if(Entry!=0x3853d && Entry!=0x38636 && Entry!=0x386a3 && Entry!=0x3886c && Entry!=0x388ee)
    {Error=TEXT("Original music caller is outside the admitted synchronous domain");return false;}
    // The complete MDI allocation was admitted at233AB. A restored checkpoint
    // must carry its own live cache; absent history is never reinitialized here.
    bool Mapped=false;for(const auto& Region:Vm.State().memory)
        if(Region.address==MdiAddress && Region.bytes.size()==MdiLength)Mapped=true;
    if(!Mapped){Error=TEXT("Original music has no current initialized SBPRO2.MDI allocation");return false;}
    fd2::SourceDriverMemory Memory;
    Memory.read=[&](uint32 Address,unsigned Width,uint32& Value)
    {
        bool Present=false;if(DriverPhysicalRead(Vm,Address,Width,Value,Present))return true;
        if(Present)return false;
        return Address>=DriverObject2 && uint64(Address)+Width<=uint64(DriverObject2)+DriverObject2Length &&
            Context.ReadGlobal(Address-DriverObject2,Width,Value).ok;
    };
    Memory.write=[&](uint32 Address,unsigned Width,uint32 Value)
    {
        if(Width!=1 && Width!=2 && Width!=4)return false;
        for(const auto& Region:Vm.State().memory)
        {
            const uint64 End=uint64(Region.address)+Region.bytes.size();
            if(Address<Region.address || uint64(Address)>=End)continue;
            if(uint64(Address)+Width>End)return false;
            uint8 Bytes[4];for(unsigned I=0;I<Width;++I)Bytes[I]=static_cast<uint8>(Value>>(I*8));
            return Vm.WriteMemoryKnown(Address,std::span<const uint8>(Bytes,Width)).ok;
        }
        return Address>=DriverObject2 && uint64(Address)+Width<=uint64(DriverObject2)+DriverObject2Length &&
            Context.BindGlobal(Address-DriverObject2,Width,Value).ok;
    };
    const fd2::SourceDriverHardware Hardware=[&](const fd2::SourceDriverCommand& Command,fd2::SourceDriverReply& Reply)->fd2::CommandResult
    {
        const TSharedPtr<FJsonObject>* Profile=nullptr;std::vector<uint8> Sample;
        if(!Database || !Database->TryGetObjectField(TEXT("source_startup"),Profile))
            return {false,"Original music has no startup input profile"};
        if(!FFd2DosSourceStartup::ReadMusicSampleOpl(*Profile,Sample,Error))return {false,TCHAR_TO_UTF8(*Error)};
        fd2::SourceMdi503Stats Stats;
        return fd2::ExecuteSourceMdi503({MdiAddress,MdiLength},Memory,Sample,Command,Reply,Stats);
    };
    static const auto Programs=SourceMusicPrograms();
    fd2::SourceDriverLibrary Library;auto Result=Library.Initialize(Programs,Memory,Hardware);
    uint32 Returned=0;uint64 Instructions=0;
    if(Result.ok)Result=Library.CallOriginal(0x19e8b8u+Entry,std::span<const uint32>(Arguments.begin(),Arguments.size()),Returned,Instructions);
    if(!Result.ok){Error=FString::Printf(TEXT("Original music0x%x: %s"),Entry,UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    return true;
}

bool FFd2DosStory::PreserveSourceMusicBuffer(const fd2::ScriptVm& Previous,FString& Error)
{
    constexpr uint32 IrqStack=DriverObject2+0x2bfcu,IrqStackLength=0xa00u;
    bool FoundDriver=false;
    for(const auto& Region:Previous.State().memory)
    {
        if(Region.address!=MdiAddress && Region.address!=IrqStack)continue;
        const uint32 Length=Region.address==MdiAddress?MdiLength:IrqStackLength;
        if(Region.bytes.size()!=Length){Error=TEXT("Original music memory extent changed during code-domain reset");return false;}
        const auto Copied=Vm.MapMemoryKnown(Region.address,Region.bytes,Region.initialized,true);
        if(!Copied.ok){Error=UTF8_TO_TCHAR(Copied.message.c_str());return false;}
        FoundDriver|=Region.address==MdiAddress;
    }
    if(!FoundDriver){Error=TEXT("Original MDI allocation is absent during code-domain reset");return false;}
    // An older checkpoint without IRQ history keeps that history absent.
    // Only fresh233AB startup may construct the original private stack.
    return true;
}
