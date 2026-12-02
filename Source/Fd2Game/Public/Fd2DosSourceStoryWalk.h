#pragma once
#include "CoreMinimal.h"
#include "Fd2ScriptVm.h"
struct FFd2SourceStoryWalkHost
{
    TFunction<bool(uint32,unsigned,uint32&,FString&)> Read;
    TFunction<bool(uint32,unsigned,uint32,FString&)> Write;
    TFunction<bool(uint32,const TArray<uint32>&,double,FString&)> Leaf;
};
// Original single upward scene step108CD, including1118C/10580 at RET.
// This caller is independent of path-planned player10BD0 and drama10DB2.
class FFd2DosSourceStoryWalk final : private fd2::VmHost
{
public:
    bool Begin(int32 Slot,double Seconds,FFd2SourceStoryWalkHost Host,FString& Error);
    bool Advance(double Seconds,FString& Error);
    void Reset(){Cpu={};Host={};Running=false;Slot=-1;Clock=WaitEnd=0.;}
    bool Active() const{return Running;}
    int32 SourceSlot() const{return Slot;}
    uint32 SourcePc() const{return Cpu.State().pc;}
    double SourceSeconds() const{return Clock;}
    double WaitUntil() const{return WaitEnd;}
private:
    static constexpr uint32 Stack=0x707c0000u,StackSize=65536;
    fd2::ScriptVm Cpu;FFd2SourceStoryWalkHost Host;
    bool Running=false;int32 Slot=-1;double Clock=0.,WaitEnd=0.;
    bool Continue(FString& Error);
    fd2::VmMemoryResult ReadMemory(uint32,unsigned,uint32&) override;
    fd2::VmMemoryResult WriteMemory(uint32,unsigned,uint32) override;
    bool OwnsCall(uint32) const override;
    fd2::VmCallResult Call(fd2::ScriptVm&,const fd2::VmCall&) override;
};
