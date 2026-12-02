#pragma once
#include "CoreMinimal.h"
#include "Fd2DosFieldEffects.h"

struct FFd2SpecialHost
{
    FFd2FieldEffectHost Field;
    TArray<FColor> SourcePaletteBase;
    TFunction<void(FFd2IndexedCanvas&,const fd2::Unit&,FIntPoint)> DrawHud;
    // External 3D playback can consume all original blade/summon results, then
    // hold the original return/cleanup until its visual clock has caught up.
    bool bYieldAtBladeResults=false;
    bool bYieldAtSummonResults=false;
};

// Original2A678 blade and2AF55 summon consumers, including their distinct
// field returns. The ordinary0..9 mode VM is not entered by these callers.
class FFd2DosSpecial
{
public:
    bool Initialize(const TSharedPtr<FJsonObject>& Data,FString& Error);
    static bool Accepts(const fd2::PendingAction& Action);
    bool Begin(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext& Source,
               const FFd2IndexedCanvas& Current,FFd2SpecialHost Host);
    bool Advance(double Seconds);
    void Render(FFd2IndexedCanvas& Canvas) const { Canvas=Frame; }
    bool Active() const { return Stage!=EStage::Idle; }
    bool BladeResultsReady() const { return bBladeResultsReady; }
    bool BladeVisible() const { return Active()&&!Summon; }
    bool SummonResultsReady() const { return bSummonResultsReady; }
    bool SummonVisible() const { return Active()&&Summon; }
    FString Error() const { return LastError; }
    void Reset();
    TArray<FFd2SourceAudioCue> DrainAudio();
    TSharedRef<FJsonObject> Diagnostics() const;
    TSharedRef<FJsonObject> BattlePresentation() const;
private:
    enum class EStage : uint8 { Idle,EntryFade,Cast,Blade,BladeHold,ExitFade,FieldFade,
        SummonHold,CasterOut,SummonIn,SummonFrames,SummonCycle,SummonReturn,Tail };
    struct FFrame { FString Image;int32 X=0,Y=0,Latency=0,Hit=0,Sound=0; };
    struct FSequence { TArray<FFrame> Frames;int32 Prefix=0,AudioChunk=-1; };
    TMap<int32,FSequence> Sequences,UiSequences;
    TSharedPtr<FJsonObject> Data;
    fd2::Game* Core=nullptr;
    fd2::SourceRuntimeContext* Source=nullptr;
    FFd2DosAssets* Assets=nullptr;
    FFd2SpecialHost Host;
    FFd2DosFieldEffects Tail;
    FFd2IndexedCanvas Frame,FieldStart,Backdrop;
    TArray<FFd2IndexedImage> BackgroundVariants,PlatformVariants;
    TArray<FColor> BasePalette,Palette;
    TArray<FFd2SourceAudioCue> Audio;
    TArray<TSharedPtr<FJsonValue>> TargetReceipts,CostReceipts;
    TSharedPtr<FJsonObject> CurrentReceipt;
    EStage Stage=EStage::Idle;
    FString LastError,InitializationError;
    fd2::RuntimeSlot Caster;
    int32 Spell=-1,CastId=-1,IdleId=-1,AudioChunk=-1,CasterBackground=-1,TargetBackground=-1,Platform=-1;
    int32 Index=0,Subtick=0,IdleFrame=0,IdleTicks=0,Shake=0,Tint=-1,Shade=-1,FlashTicks=0;
    int32 EntryCopies=0,TargetPanCopies=0,PrefixFrames=0,SuffixFrames=0,HitMarkers=0,PaletteWrites=0;
    int32 LastTarget=-1;
    bool Summon=false,FrameEntered=false,FlashActive=false,FlashRestored=false;
    bool bBladeResultsReady=false,bSummonResultsReady=false;
    double SourceTime=0.,Elapsed=0.,Remaining=0.,TickElapsed=0.,SummonExitElapsed=0.;
    FColor SummonColor=FColor::Black,FlashColor=FColor::Black;
    bool Check(fd2::CommandResult Result);
    bool Fail(const FString& Why);
    double BiosWait(int32 Ticks) const;
    int32 CellBackground(fd2::Cell Cell) const;
    const fd2::Unit* Target() const;
    bool DrawImage(const FString& Key,int32 X,int32 Y,int32 Stride=320,int32 Color=-1);
    bool DrawSequence(int32 Id,int32 FrameIndex,int32 Offset=0,int32 Color=-1,int32 Stride=640);
    bool BuildBackdrop(bool WithTarget,bool UseTargetBackground);
    bool DrawEntry();
    bool EnterCastFrame();
    bool DrawCastTick();
    bool BeginBladeTarget();
    bool FinishBladeTarget();
    bool EnterBladeFrame();
    bool DrawBladeTick();
    void StepIdle(bool CastTiming);
    bool SetStage(EStage Next);
    bool FinishWait();
    void SetFade(int32 Level);
    void SetSummonPalette(int32 Factor);
    bool DrawSummon(int32 FrameIndex,int32 Offset=0,int32 Stride=320);
    bool ReturnField(bool Summoned);
    void Sound(int32 Chunk,int32 Sub,int32 Channel=0);
};
