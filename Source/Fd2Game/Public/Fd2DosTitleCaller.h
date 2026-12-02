#pragma once
#include "CoreMinimal.h"
#include "Fd2DosAssets.h"

class FFd2DosStory;

struct FFd2TitleCallerHost
{
    // Same four native slot records and glyph renderer as the normal save UI.
    TFunction<bool(double,FFd2IndexedCanvas&,FString&)> OpenSlots;
    // OriginalF3F4(argument). The host owns field clocks and composition.
    TFunction<bool(int32,double,FFd2IndexedCanvas&,FString&)> RedrawField;
    // Synchronous original230BF call. Story owns1A11 and the music allocation;
    // false stops this caller before its next source operation.
    TFunction<bool(int32,int32,double,FString&)> RequestMusic;
};

// Presentation after original1CFDC RET. The host retains the existing atomic
// native checkpoint transaction; this class does not parse FD2.SAV records.
class FFd2DosTitleCaller
{
public:
    bool Begin(FFd2DosStory& Story,FFd2DosAssets& Assets,const FFd2IndexedCanvas& Screen,
               int32 Choice,double SourceSeconds,FFd2TitleCallerHost Host,FString& Error);
    bool Advance(double Delta,FString& Error);
    bool ResumeLoadedField(bool IsField,FString& Error);
    bool CloseSlots(int32 Selected,double SourceSeconds,FString& Error);
    void CompleteNewGame();
    void Reset();
    void Render(FFd2IndexedCanvas& Out) const;
    bool Active() const { return Stage!=EStage::Idle && Stage!=EStage::Finished; }
    bool WaitingForNewGame() const { return Stage==EStage::NewGame; }
    bool WaitingForLoad() const { return Stage==EStage::Load; }
    bool SlotsActive() const { return Stage==EStage::Slots; }
    bool BlocksInput() const { return Active() && !SlotsActive(); }
    bool Finished() const { return Stage==EStage::Finished; }
    double SourceSeconds() const { return Clock; }
    uint32 SourcePc() const { return Pc; }
    int32 PaletteChunk() const { return BaseChunk; }
    void SetFrameObserver(TFunction<void(const TCHAR*,double,const FFd2IndexedCanvas&)> Observer)
    { FrameObserver=MoveTemp(Observer); }
    FString StateJson() const;
private:
    enum class EStage : uint8 { Idle,Playing,NewGame,Load,Slots,Finished };
    enum class EOp : uint8 { Palette,WaitMs,WaitBios,ReturnChoice,FullField,Banner,Number,
        Restore,Slide,RestoreField,FinishLoad };
    struct FOp { EOp Kind;int32 Value=0; };
    FFd2DosStory* Source=nullptr;
    FFd2DosAssets* Assets=nullptr;
    FFd2TitleCallerHost Host;
    FFd2IndexedCanvas Frame,FieldFrame,SlotPrevious,SlotComposed;
    TArray<FColor> Base;
    TArray<FOp> Ops;
    TArray<uint8> Underlay;
    FIntRect SavedRect;
    TFunction<void(const TCHAR*,double,const FFd2IndexedCanvas&)> FrameObserver;
    uint32 SlotArchive=0,SlotBuffers[3]={0,0,0},Pc=0;
    int32 SelectedChoice=0,Cursor=0,BaseChunk=8,Turn=0,Track=-1;
    double Clock=0.,Deadline=0.;
    EStage Stage=EStage::Idle;
    bool Waiting=false,BiosWait=false,Visible=false;
    bool Write(uint32 Address,unsigned Width,uint32 Value,FString& Error);
    bool RequestMusic(int32 Span,int32 LoopCount,uint32 CallPc,FString& Error);
    bool SetMasterPalette(FString& Error);
    bool OpenSlots(FString& Error);
    bool SlideSlots(int32 Y,const TCHAR* Kind,FString& Error);
    bool Execute(const FOp& Op,FString& Error);
    void Add(EOp Kind,int32 Value=0) { Ops.Add({Kind,Value}); }
    void Fade(bool In);
    void Palette(int32 Level);
    void Observe(const TCHAR* Kind);
    bool Banner(int32 Image,int32 X,int32 Y,bool Field,FString& Error);
    bool Number(FFd2IndexedCanvas& Dest,int32 X,int32 Y,FString& Error);
    void Restore(FFd2IndexedCanvas& Dest);
    bool StoreBuffer(uint32 Address,const FFd2IndexedCanvas& Canvas,FString& Error);
};
