#pragma once
#include "CoreMinimal.h"
#include "Fd2DosAssets.h"
#include "Fd2ScriptVm.h"

enum class EFd2PhaseSide : uint8 { Enemy,Friend };
enum class EFd2PhaseFieldPart : uint8 { Terrain,Actors,Full };
struct FFd2PhaseRasterHost
{
    // Terrain is originalF636(3A49+8088,456,13,8,cameraX,cameraY).
    // Actors is originalFEF1 only. Full includes originalF3F4 clocks, terrain,
    // actors, cursor/HUD and DAC cycle. Every part writes the SAME VM3A49.
    // The presenter performs Full's finalF5F8; partial parts do not copy VGA.
    TFunction<bool(EFd2PhaseFieldPart,double,FFd2IndexedCanvas&,FString&)> DrawField;
    TFunction<bool(FString&)> ClearActedFlags; //10C7E, after1CA52
    TFunction<void()> FlushKeys; //1CA48 only; no polling/skip during animation
    TFunction<bool(uint32,unsigned,uint32&,FString&)> ReadGlobal;
    TFunction<bool(uint32,unsigned,uint32,FString&)> WriteGlobal;
    // Whole current DAC after sourceF48816..255. Field palette-cycle output
    // is returned through DrawField's Canvas. This never replaces3A65.
    TFunction<void(double,const TArray<FColor>&)> PaletteWritten;
};

// Original17A53 presentation leaves. Core owns phase/D/outcome/music and the
// same VM continuation. No synthetic source program or second VM is created.
class FFd2DosPhaseRaster
{
public:
    bool Begin(fd2::ScriptVm& Vm,const FFd2IndexedCanvas& Screen,EFd2PhaseSide Side,
               double SourceSeconds,FFd2PhaseRasterHost Host,FString& Error);
    bool Advance(double Delta,FString& Error);
    // Caller executes original17D60 at SourceSeconds before this resume.
    bool ResumeFriendMusic(FString& Error);
    void Render(FFd2IndexedCanvas& Out) const;
    bool Active() const { return Stage==EStage::Playing || Stage==EStage::FriendMusic; }
    bool Finished() const { return Stage==EStage::Finished; }
    bool NeedsFriendMusic() const { return Stage==EStage::FriendMusic; }
    double SourceSeconds() const { return Clock; }
    double UnusedSeconds() const { return Unused; }
    uint32 SourcePc() const { return Pc; }
    int32 LiveAllocationCount() const { return Live.Num(); }
    void SetFrameObserver(TFunction<void(const TCHAR*,uint32,double,const FFd2IndexedCanvas&)> Observer)
    { FrameObserver=MoveTemp(Observer); }
    void SetEventObserver(TFunction<void(const TCHAR*,double,int32)> Observer)
    { EventObserver=MoveTemp(Observer); }
private:
    enum class EStage : uint8 { Idle,Playing,FriendMusic,Finished };
    enum class EOp : uint8 { OpenAllocate,Pair,CopyField,RestorePair,SaveVga,ClearTemp,Mosaic,
        FreeTemp,Flush,WaitBios,WaitMs,CloseAllocate,Terrain,Actors,SetCursor,ClearActedFlags,
        FullField,Boundary,Banner,Number,RestoreBanner,Slide,RestoreSlide };
    struct FOp { EOp Kind;int32 Value=0;uint32 Pc=0; };
    fd2::ScriptVm* Vm=nullptr;
    FFd2PhaseRasterHost Host;
    FFd2IndexedCanvas Frame;
    TArray<FOp> Ops;
    TMap<uint32,uint32> Live;
    TFunction<void(const TCHAR*,uint32,double,const FFd2IndexedCanvas&)> FrameObserver;
    TFunction<void(const TCHAR*,double,int32)> EventObserver;
    EStage Stage=EStage::Idle;
    EFd2PhaseSide Side=EFd2PhaseSide::Enemy;
    uint32 Field=0,Temp=0,Saved[2]={0,0},BannerSaved=0,Pc=0;
    int32 Cursor=0,Card=82;
    double Clock=0.,Deadline=0.,Unused=0.;
    bool Waiting=false,BiosWait=false;
    void Add(EOp Kind,int32 Value=0,uint32 SourcePc=0) { Ops.Add({Kind,Value,SourcePc}); }
    void QueueCard(bool Opening);
    void QueueTurn();
    bool Execute(const FOp& Op,FString& Error);
    bool Read(uint32 Address,unsigned Width,uint32& Value,FString& Error) const;
    bool Write(uint32 Address,unsigned Width,uint32 Value,FString& Error);
    bool Snapshot(uint32 Address,uint32 Length,std::vector<uint8>& Bytes,std::vector<uint8>& Known,FString& Error) const;
    bool Copy(uint32 Destination,uint32 Source,uint32 Length,FString& Error);
    bool Fill(uint32 Destination,uint32 Length,uint8 Value,FString& Error);
    bool Allocate(uint32 Length,uint32& Address,FString& Error);
    bool Release(uint32& Address,FString& Error);
    bool Image(int32 Index,uint32& Picture,int32& Width,int32& Height,FString& Error);
    bool CaptureImage(int32 Index,uint32 Destination,int32 Stride,int32 X,int32 Y,uint32& SavedAddress,FString& Error);
    bool RestoreImage(uint32& SavedAddress,uint32 Destination,int32 Stride,FString& Error);
    bool NonzeroImage(uint32 Picture,uint32 Destination,int32 Stride,FString& Error);
    bool DrawNumber(uint32 Destination,int32 Stride,FString& Error);
    bool DrawMosaic(int32 BlockSize,int32 Level,FString& Error);
    bool SetPalette(int32 Level,FString& Error);
    bool CopyViewport(FString& Error);
    bool SyncFrame(FString& Error);
    bool Observe(const TCHAR* Kind,uint32 SourcePc,FString& Error);
    bool Draw(EFd2PhaseFieldPart Part,FString& Error);
    void Event(const TCHAR* Kind,int32 Value=0) const { if(EventObserver)EventObserver(Kind,Clock,Value); }
};
