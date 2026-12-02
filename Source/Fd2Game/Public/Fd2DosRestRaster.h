#pragma once
#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2ScriptVm.h"

struct FFd2RestRasterHost
{
    // Context owns globals and actor fields; Vm owns the one physical backing.
    TFunction<bool(uint32,unsigned,uint32&,FString&)> ReadSource;
    TFunction<bool(uint32,unsigned,uint32,FString&)> WriteSource;
    // Original3A61 frame table resolves cacheSlot*12+facing*3+phase.
    // Shared heap reads actual bytes. Legacy snapshots explicitly resolve the
    // same frame through their saved3B17 table and immutable FDICON.B24.
    TFunction<bool(uint32,uint32,uint8&,FString&)> ReadIconByte;
    TFunction<bool(uint32,int32,int32,double,FString&)> Sound;
    // Compose exactly F3F4 into3A49, with clocks/cursor/HUD/DAC, NO F5F8.
    TFunction<bool(double,FFd2IndexedCanvas&,FString&)> DrawFull;
};

// Original17A53..17C0D player rest prefix. No private VM, allocation, number
// animation or extra dwell. The caller enters NPC/D only after Finished().
class FFd2DosRestRaster
{
public:
    bool Begin(fd2::ScriptVm& Vm,const FFd2IndexedCanvas& Screen,double Seconds,FFd2RestRasterHost Host,FString& Error);
    bool Advance(double Delta,FString& Error);
    void Render(FFd2IndexedCanvas& Out) const { Out=Frame; }
    bool Active() const { return Running; }
    bool Finished() const { return Complete; }
    double SourceSeconds() const { return Clock; }
    double UnusedSeconds() const { return Unused; }
    uint32 SourcePc() const { return Pc; }
    void SetFrameObserver(TFunction<void(const TCHAR*,uint32,double,const FFd2IndexedCanvas&)> Observer) { FrameObserver=MoveTemp(Observer); }
    void SetEventObserver(TFunction<void(const TCHAR*,uint32,double,int32)> Observer) { EventObserver=MoveTemp(Observer); }
private:
    fd2::ScriptVm* Vm=nullptr;
    FFd2RestRasterHost Host;
    FFd2IndexedCanvas Frame;
    TFunction<void(const TCHAR*,uint32,double,const FFd2IndexedCanvas&)> FrameObserver;
    TFunction<void(const TCHAR*,uint32,double,int32)> EventObserver;
    bool Running=false,Complete=false;
    double Clock=0.,Deadline=0.,Unused=0.;
    uint32 Field=0,Pc=0;
    bool Read(uint32 Address,unsigned Width,uint32& Value,FString& Error) const;
    bool Write(uint32 Address,unsigned Width,uint32 Value,FString& Error);
    bool Snapshot(uint32 Address,uint32 Length,std::vector<uint8>& Bytes,std::vector<uint8>& Known,FString& Error) const;
    bool CopyViewport(FString& Error);
    bool Observe(const TCHAR* Kind,uint32 SourcePc,FString& Error);
    bool Eligible(uint32 Slot,uint32& Address,uint32& Hp,uint32& MaxHp,bool& Result,FString& Error) const;
    bool DrawIcon(uint32 ActorAddress,bool Tint,FString& Error);
    bool FinishPrefix(FString& Error);
    bool Timer(FString& Error);
    void Event(const TCHAR* Kind,uint32 SourcePc,int32 Value=0) { Pc=SourcePc;if(EventObserver)EventObserver(Kind,Pc,Clock,Value); }
};
