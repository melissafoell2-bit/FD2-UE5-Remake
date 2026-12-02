#pragma once
#include "CoreMinimal.h"
#include "Fd2ScriptVm.h"
struct FFd2SourceDramaHost
{
    TFunction<bool(uint32,unsigned,uint32&,FString&)> Read;
    TFunction<bool(uint32,unsigned,uint32,FString&)> Write;
    // Original graphics/audio/key leaves. Timing remains owned by this CPU.
    TFunction<bool(uint32,const TArray<uint32>&,double,FString&)> Leaf;
};
class FFd2DosSourceDrama final : private fd2::VmHost
{
public:
    bool Begin(int32 Record,double Seconds,FFd2SourceDramaHost Host,FString& Error);
    bool Advance(double Seconds,FString& Error);
    void Reset(){Cpu={};Host={};Running=false;Record=-1;Clock=WaitEnd=0.;}
    bool Active() const{return Running;}
    int32 SourceRecord() const{return Record;}
    uint32 SourcePc() const{return Cpu.State().pc;}
    double SourceSeconds() const{return Clock;}
    double WaitUntil() const{return WaitEnd;}
    uint64 Instructions() const{return Cpu.State().executed;}
private:
    static constexpr uint32 Stack=0x707d0000u,StackSize=65536;
    fd2::ScriptVm Cpu;FFd2SourceDramaHost Host;
    bool Running=false;int32 Record=-1;double Clock=0.,WaitEnd=0.;
    bool Continue(FString& Error);
    fd2::VmMemoryResult ReadMemory(uint32,unsigned,uint32&) override;
    fd2::VmMemoryResult WriteMemory(uint32,unsigned,uint32) override;
    bool OwnsCall(uint32) const override;
    fd2::VmCallResult Call(fd2::ScriptVm&,const fd2::VmCall&) override;
};
