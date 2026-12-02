#pragma once
#include "CoreMinimal.h"
#include "Fd2ScriptVm.h"

struct FFd2RestWindowHost
{
    TFunction<bool(uint32,unsigned,uint32&,FString&)> ReadSource;
    TFunction<bool(uint32,unsigned,uint32,FString&)> WriteSource;
    TFunction<bool(uint32,uint32&,FString&)> Allocate;
    TFunction<bool(uint32,FString&)> Release;
    TFunction<bool(uint32,int32,uint32&,FString&)> LoadPortrait;
    TFunction<bool(uint32,double,FString&)> FieldLeaf; //100C5/F636/FEF1; no implicit F5F8
    TFunction<bool(double,FString&)> PalettePoll;
    TFunction<bool(uint32&,FString&)> Random;
    TFunction<bool(double,FString&)> DrawFull; // exact16E8A F3F4(0), including final F5F8
    TFunction<bool(uint32,double,FString&)> CopyObserver; // physical VGA already written
};

// The system menu window is16CB3/16E13, independent of13CF4/1428B.
// CPU/registers/private stack only; every picture, buffer and VGA byte is Vm.
class FFd2DosRestWindow final : private fd2::VmHost
{
public:
    bool Begin(fd2::ScriptVm& Vm,int32 Portrait,double Seconds,FFd2RestWindowHost Host,FString& Error);
    bool Close(double Seconds,FString& Error);
    bool BeginChoice(double Seconds,FString& Error);
    bool ObserveChoice(double Seconds,int32 ScanCode,FString& Error); //-1=no key; one real poll
    bool CloseChoice(double Seconds,FString& Error);
    bool ChoiceActive() const{return Choosing;}
    int32 ChoiceResult() const{return ChoiceReturn;}
    uint32 SourcePc() const{return Cpu.State().pc;}
    bool Active() const{return Open;}
    double SourceSeconds() const{return Clock;}
    uint64 Instructions() const{return Cpu.State().executed;}
    bool Copy(uint32 Destination,uint32 Source,uint32 Length,FString& Error);
private:
    static constexpr uint32 Stack=0x706c0000u,StackSize=65536;
    fd2::ScriptVm Cpu;fd2::ScriptVm* Memory=nullptr;
    FFd2RestWindowHost Host;
    bool Open=false,Choosing=false;
    int32 PendingScan=-1,ChoiceReturn=0;
    double Clock=0.;
    bool ContinueCpu(bool AllowPoll,FString& Error);
    bool Run(uint32 Entry,const std::vector<uint32>& Args,FString& Error);
    fd2::VmMemoryResult ReadMemory(uint32 Address,unsigned Width,uint32& Value) override;
    fd2::VmMemoryResult WriteMemory(uint32 Address,unsigned Width,uint32 Value) override;
    bool OwnsCall(uint32 Address) const override;
    fd2::VmCallResult Call(fd2::ScriptVm& Machine,const fd2::VmCall& Call) override;
};
