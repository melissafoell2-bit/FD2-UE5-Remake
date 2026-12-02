#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Fd2Core.h"
#include "Fd2DosAssets.h"
#include "Fd2DosSpell.h"
namespace fd2 { struct SourceRuntimeState; }

struct FFd2DosFrame
{
    FString Image;
    FString AudioKey;
    int32 X=0,Y=0,Latency=0,AudioId=0,HitFlag=0,DrawFlags=0;
    bool Hit=false;
};
struct FFd2DosSequence
{
    int32 Id=-1;
    int32 HitCount=0;
    int32 RemoteFrame=-1;
    FString MissAudioKey;
    TArray<FFd2DosFrame> Frames;
};

class FFd2DosBattle
{
public:
    void Initialize(const TSharedPtr<FJsonObject>& Data);
    void SetSourceState(const fd2::SourceRuntimeState* State) { SourceState=State; }
    bool Advance(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext* Context,double Seconds,bool Animation);
    void Render(fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,
                TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud);
    void Reset();
    bool Visible() const { return Transition!=ETransition::Idle || ActiveId>=0 || Spell.Active(); }
    bool NeedsFieldSnapshot() const { return Transition==ETransition::FieldFadeOut && FieldFrame.Indices.IsEmpty(); }
    bool CinematicFinished() const { return CinematicSession && CinematicDone; }
    uint64 PaletteWriteRevision() const { return PaletteRevision; }
    const FString& Error() const { return LastError; }
    TSharedRef<FJsonObject> Diagnostics() const;
    TArray<FString> DrainAudio();
    TArray<FFd2SourceAudioCue> DrainSourceAudio() { return Spell.DrainAudio(); }
private:
    FFd2DosSpell Spell;
    // Fades have millisecond waits; 2C0F0's nine entry copies have no wait.
    enum class ETransition : uint8 { Idle,FieldFadeOut,Present,BattleHold,BattleFadeOut,FieldFadeIn };
    ETransition Transition=ETransition::Idle;
    double TransitionElapsed=0.;
    bool SpellSession=false,BodyStarted=false,EntryPending=false;
    bool CinematicSession=false,CinematicDone=false;
    bool AdvanceCinematic(fd2::Game& Game,fd2::SourceRuntimeContext* Context,double Seconds);
    void EnterCinematicFrame(fd2::SourceRuntimeContext& Context);
    int32 EntryCopies=0;
    uint64 PaletteRevision=0;
    FFd2IndexedImage FieldFrame;
    bool AdvanceBody(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext* Context,double Seconds);
    void RenderBody(fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,
                    TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud) const;
    void RenderEntry(fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,
                     TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud);
    void EnterFrame(fd2::Game& Game);
    void BeginFrameTick(const fd2::Game& Game);
    void EndFrameTick();
    int32 BackgroundAt(const fd2::Game& Game,fd2::Cell Cell) const;
    int32 UnitBackground(const fd2::Game& Game,const fd2::Unit& Unit) const;
    const fd2::SourceRuntimeState* SourceState=nullptr;
    TMap<int32,FFd2DosSequence> Sequences;
    TMap<int32,TArray<int32>> Backgrounds;
    TArray<int32> ChapterBackgrounds;
    int32 ActiveId=-1,FrameIndex=0,BackgroundId=-1,PlatformId=-1,PartnerStandId=-1,ActorStandId=-1;
    bool HitCommitted=false;
    double Elapsed=0;
    // Read-only telemetry measured in the original animation's source clock.
    uint64 PhysicalPresentationSerial=0;
    double PhysicalElapsedSeconds=0,PhysicalDurationSeconds=0;
    TArray<double> PhysicalMarkerSeconds;
    fd2::RuntimeSlot Actor,Partner;
    FString LastError;
    int32 EnteredFrames=0,HitCommits=0;
    TArray<int32> UnboundAudioCues;
    TArray<FString> PendingAudio;
    struct FFlash { FColor Color; double Duration=0.; };
    TArray<FFlash> Flashes;
    int32 FlashIndex=0;
    double FlashElapsed=0.;
    int32 LatencyTick=0,PartnerFrame=0,DrawPartnerFrame=0,PartnerTicks=0,ShakePhase=0,HitTint=-1,DrawTint=-1;
    bool FrameTickStarted=false;
    FIntPoint PartnerOffset=FIntPoint::ZeroValue;
};
