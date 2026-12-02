#pragma once
#include "CoreMinimal.h"
#include "Fd2ScriptVm.h"
struct FFd2CommandRingHost
{
    TFunction<bool(uint32,unsigned,uint32&,FString&)> Read;
    TFunction<bool(uint32,unsigned,uint32,FString&)> Write;
    TFunction<bool(uint32,uint32&,FString&)> Allocate;
    TFunction<bool(uint32,FString&)> Release;
    TFunction<bool(uint32,int32,double,FString&)> FieldLeaf;
    TFunction<bool(double,FString&)> PalettePoll;
    TFunction<bool(uint32,int32,int32,double,FString&)> Sound;
    TFunction<void()> FlushKeys;
    TFunction<bool(uint32,double,FString&)> CopyObserver;
};
// Original14B64/14CF1/14F44/14FE0/1511D/14DFC. Only this CPU's
// registers and stack are separate. All resources,3A71,field and VGA are shared.
class FFd2DosCommandRing final : private fd2::VmHost
{
public:
    bool Begin(fd2::ScriptVm& Memory,const std::array<uint32,4>& Ids,const std::array<uint32,4>& Disabled,int32 Selected,double Seconds,FFd2CommandRingHost Host,FString& Error);
    bool Observe(double Seconds,int32 Scan,int32& Selected,int32& Result,FString& Error);
    bool Reconfigure(const std::array<uint32,4>& Ids,const std::array<uint32,4>& Disabled,FString& Error);
    bool Close(double Seconds,FString& Error);
    bool Active() const{return Open;}
    uint32 SourcePc() const{return Cpu.State().pc;}
    double SourceSeconds() const{return Clock;}
private:
    static constexpr uint32 Stack=0x706d0000,StackSize=65536,IdTable=Stack+32,DisabledTable=Stack+64;
    fd2::ScriptVm Cpu;fd2::ScriptVm* Memory=nullptr;FFd2CommandRingHost Host;
    std::array<uint32,4> Ids={},Disabled={};bool Open=false,Choosing=false;double Clock=0.;int32 PendingScan=-1,ReturnValue=0;FString MemoryError;
    bool Run(uint32 Entry,bool Poll,FString& Error);
    bool Continue(bool Poll,FString& Error);
    bool Copy(uint32 D,uint32 S,uint32 N,FString& Error);
    fd2::VmMemoryResult ReadMemory(uint32 A,unsigned W,uint32& V) override;
    fd2::VmMemoryResult WriteMemory(uint32 A,unsigned W,uint32 V) override;
    bool OwnsCall(uint32 A) const override;
    fd2::VmCallResult Call(fd2::ScriptVm& M,const fd2::VmCall& C) override;
};
