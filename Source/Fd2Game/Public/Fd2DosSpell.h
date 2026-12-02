#pragma once
#include "CoreMinimal.h"
#include "Fd2Core.h"
#include "Fd2DosFxVm.h"

struct FFd2DosSequence;

// Original 2D649 offensive spell caller. The effect VM owns drawing/RNG,
// while Game owns MP, prepared HP ordinals and deferred deaths.
class FFd2DosSpell
{
public:
    void Initialize(const TSharedPtr<FJsonObject>& Data);
    static bool Accepts(const fd2::PendingAction& Action);
    bool Begin(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext& Context,
               const TMap<int32,FFd2DosSequence>& Sequences,int32 Background,int32 Platform);
    bool Advance(double Seconds);
    void Render(FFd2IndexedCanvas& Canvas,TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud) const;
    bool Active() const { return Stage!=EStage::Idle; }
    const FString& Error() const { return LastError; }
    void Reset();
    TArray<FFd2SourceAudioCue> DrainAudio();
    TSharedRef<FJsonObject> Diagnostics() const;
private:
    enum class EStage : uint8 { Idle,Cast,Pre,Target,Outgoing,Incoming,Outro,Restore,Hold,DeathHold };
    EStage Stage=EStage::Idle;
    TSharedPtr<FJsonObject> Data;
    fd2::Game* Core=nullptr;
    FFd2DosAssets* Assets=nullptr;
    const TMap<int32,FFd2DosSequence>* Sequences=nullptr;
    FFd2DosFxVm Fx;
    fd2::RuntimeSlot Caster;
    TArray<fd2::RuntimeSlot> Targets;
    TArray<FFd2IndexedImage> Backgrounds,Platforms;
    TArray<FFd2FxDraw> Behind,Front;
    TArray<FFd2SourceAudioCue> Audio;
    FString LastError,InitializationError;
    int32 SpellId=-1,CastId=-1,CastCount=0,CastFrame=0,CastSubtick=0,AudioChunk=-1;
    int32 TargetIndex=0,HudTargetIndex=0,PhaseTick=0,PhaseCount=0,IdleFrame=0,IdleTicks=0,DrawIdleFrame=0;
    int32 Shade=-1,ShakePhase=3,ShakeSign=-1,ColorCycle=8,DrawTint=-1,BackgroundJitter=0,MainBackgroundJitter=0;
    int32 FlashTicks=0,HitCount=0,DrawCasterId=-1,DrawCasterFrame=0,DrawTargetHp=-1;
    int32 TotalModeCalls=0,TotalMarkers=0;
    // Observation only: one entry for each original target pass, retaining
    // every original hit marker. Never used to calculate or commit damage.
    TArray<TSharedPtr<FJsonValue>> TargetReceipts;
    TSharedPtr<FJsonObject> CurrentReceipt;
    int32 SourceDepartureCopies=0,SourceReturnCopies=0;
    FIntPoint TargetOffset=FIntPoint::ZeroValue;
    FColor FlashColor=FColor::Black;
    bool Ready=false,Paid=false,TickPrepared=false,FlashActive=false,CastEntered=false;
    double TickElapsed=0.;
    const FFd2DosSequence* Sequence(int32 Id) const;
    const fd2::Unit* Target() const;
    bool BeginPhase(EStage Next);
    bool PrepareTick();
    bool FinishTick();
    void StepIdle(bool CastTiming);
    bool Mode(int32 ModeId,int32& Result,TArray<FFd2FxDraw>* Commands=nullptr);
    bool PrepareBackdrops(int32 Background,int32 Platform);
};
