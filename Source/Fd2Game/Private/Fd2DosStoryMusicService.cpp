#include "Fd2DosStory.h"
#include "Fd2SourceMusicService.h"

bool FFd2DosStory::RunSourceMusicService(const fd2::SourceDriverCallFrame& Frame,
    const fd2::SourceMdi502Ports& Ports,fd2::SourceMusicServiceResult& Result,FString& Error)
{
    constexpr uint32 Object2=0x1ec000u,Object2Length=0x56b0u;
    constexpr uint32 Stack=Object2+0x2bfcu,StackLength=0xa00u,Mdi=0xf710u,MdiLength=16541u;
    const auto RegionAt=[&](uint32 Address,uint32 Length)->const fd2::VmMemoryRegion*
    {
        for(const auto& Region:Vm.State().memory)
            if(Address>=Region.address && uint64(Address)+Length<=uint64(Region.address)+Region.bytes.size())return &Region;
        return nullptr;
    };
    const auto* StackOwner=RegionAt(Stack,StackLength);const auto* MdiOwner=RegionAt(Mdi,MdiLength);
    if(!StackOwner || !StackOwner->writable || !MdiOwner || !MdiOwner->writable)
    {Error=TEXT("Original music service requires its current physical IRQ stack and MDI owners");return false;}
    fd2::SourceDriverMemory Memory;
    Memory.read=[&](uint32 Address,unsigned Width,uint32& Value)
    {
        if(Width!=1 && Width!=2 && Width!=4)return false;
        // A mapped unknown byte takes precedence over a semantic DS projection.
        for(const auto& Region:Vm.State().memory)
        {
            if(Address<Region.address || uint64(Address)>=uint64(Region.address)+Region.bytes.size())continue;
            if(uint64(Address)+Width>uint64(Region.address)+Region.bytes.size())return false;
            Value=0;for(unsigned I=0;I<Width;++I)
            {
                const auto At=Address-Region.address+I;
                if(!Region.initialized[At])return false;
                Value|=uint32(Region.bytes[At])<<(I*8);
            }
            return true;
        }
        return Address>=Object2 && uint64(Address)+Width<=uint64(Object2)+Object2Length &&
            Context.ReadGlobal(Address-Object2,Width,Value).ok;
    };
    Memory.write=[&](uint32 Address,unsigned Width,uint32 Value)
    {
        if(Width!=1 && Width!=2 && Width!=4)return false;
        for(const auto& Region:Vm.State().memory)
        {
            if(Address<Region.address || uint64(Address)>=uint64(Region.address)+Region.bytes.size())continue;
            if(uint64(Address)+Width>uint64(Region.address)+Region.bytes.size())return false;
            uint8 Bytes[4];for(unsigned I=0;I<Width;++I)Bytes[I]=uint8(Value>>(I*8));
            return Vm.WriteMemoryKnown(Address,std::span<const uint8>(Bytes,Width)).ok;
        }
        return Address>=Object2 && uint64(Address)+Width<=uint64(Object2)+Object2Length &&
            Context.BindGlobal(Address-Object2,Width,Value).ok;
    };
    Memory.invalidate=[&](uint32 Address,uint32 Length)
    {
        if(Address<Stack || uint64(Address)+Length>uint64(Stack)+StackLength)return false;
        const auto* Region=RegionAt(Address,Length);if(!Region || !Region->writable)return false;
        const std::span<const uint8> Opaque(Region->bytes.data()+Address-Region->address,Length);
        const std::vector<uint8> Unknown(Length,0);
        return Vm.WriteMemoryKnown(Address,Opaque,Unknown).ok;
    };
    const auto Run=fd2::ExecuteSourceMusicService(Memory,Frame,{Mdi,MdiLength},Ports,Result);
    if(!Run.ok){Error=FString::Printf(TEXT("Original music service409B8: %s"),UTF8_TO_TCHAR(Run.message.c_str()));return false;}
    return true;
}
