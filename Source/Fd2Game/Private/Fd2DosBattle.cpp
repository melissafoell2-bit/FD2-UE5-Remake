#include "Fd2DosBattle.h"
#include "Fd2SourceRuntime.h"

namespace
{
constexpr double BiosTickSeconds=65536.0/1193182.0;
int32 N(const TSharedPtr<FJsonObject>& O,const TCHAR* Key,int32 Default=0)
{ double V; return O && O->TryGetNumberField(Key,V) ? static_cast<int32>(V) : Default; }
const TArray<TSharedPtr<FJsonValue>>& A(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{ static const TArray<TSharedPtr<FJsonValue>> Empty; const TArray<TSharedPtr<FJsonValue>>* Rows; return O && O->TryGetArrayField(Key,Rows) ? *Rows : Empty; }
}
void FFd2DosBattle::Initialize(const TSharedPtr<FJsonObject>& Data)
{
    Sequences.Empty(); Backgrounds.Empty();ChapterBackgrounds.Empty();
    const TSharedPtr<FJsonObject>* Layout=nullptr;
    if(Data->TryGetObjectField(TEXT("battle_layout"),Layout))
        for(const auto& V:A(*Layout,TEXT("chapter_default_backgrounds"))) ChapterBackgrounds.Add(V->AsNumber());
    TMap<int32,FString> MissSounds;
    for(const auto& V:A(Data,TEXT("sfx_refs")))
    { const auto S=V->AsObject(); if(N(S,TEXT("sub"),-1)==0) MissSounds.Add(N(S,TEXT("chunk"),-1),S->GetStringField(TEXT("audio_key"))); }
    for(const auto& V:A(Data,TEXT("animations")))
    {
        auto O=V->AsObject(); FFd2DosSequence Sequence; Sequence.Id=N(O,TEXT("id"),-1);
        Sequence.RemoteFrame=N(O,TEXT("remote_frame"),-1);
        if(const auto* Key=MissSounds.Find(47+N(O,TEXT("audio_group")))) Sequence.MissAudioKey=*Key;
        for(const auto& F:A(O,TEXT("frames")))
        {
            auto P=F->AsObject(); FFd2DosFrame Frame; Frame.Image=P->GetStringField(TEXT("image_key"));
            Frame.X=N(P,TEXT("x")); Frame.Y=N(P,TEXT("y")); Frame.Latency=N(P,TEXT("latency")); Frame.AudioId=N(P,TEXT("audio_id"));
            Frame.DrawFlags=N(P,TEXT("reserved"));
            P->TryGetStringField(TEXT("audio_key"),Frame.AudioKey);
            P->TryGetBoolField(TEXT("is_hit"),Frame.Hit); Frame.HitFlag=N(P,TEXT("hit_flag_raw"),Frame.Hit ? 1 : 0);
            if(Frame.HitFlag) ++Sequence.HitCount; Sequence.Frames.Add(MoveTemp(Frame));
        }
        Sequences.Add(Sequence.Id,MoveTemp(Sequence));
    }
    for(const auto& V:A(Data,TEXT("maps")))
    {
        auto M=V->AsObject(); TArray<int32> Table; const auto& Controls=A(M,TEXT("shape_controls"));
        for(const auto& Row:A(M,TEXT("tiles"))) for(const auto& Id:Row->AsArray())
        { const int32 I=static_cast<int32>(Id->AsNumber()); Table.Add(Controls.IsValidIndex(I) ? N(Controls[I]->AsObject(),TEXT("battle_background"),-1) : -1); }
        Backgrounds.Add(N(M,TEXT("id"),-1),MoveTemp(Table));
    }
    Spell.Initialize(Data);Reset();
}
void FFd2DosBattle::Reset()
{ Spell.Reset();Transition=ETransition::Idle;TransitionElapsed=0.;SpellSession=BodyStarted=EntryPending=CinematicSession=CinematicDone=false;FieldFrame={};EntryCopies=0;
  PhysicalPresentationSerial=0;PhysicalElapsedSeconds=PhysicalDurationSeconds=0;PhysicalMarkerSeconds.Empty();
  ActiveId=-1; FrameIndex=0; BackgroundId=PlatformId=-1; PartnerStandId=-1; ActorStandId=-1; HitCommitted=false; Elapsed=0; LastError.Empty(); PendingAudio.Empty(); Flashes.Empty(); FlashIndex=0; FlashElapsed=0.; LatencyTick=PartnerFrame=DrawPartnerFrame=PartnerTicks=ShakePhase=0; FrameTickStarted=false; HitTint=DrawTint=-1; PartnerOffset=FIntPoint::ZeroValue; }
int32 FFd2DosBattle::BackgroundAt(const fd2::Game& Game,fd2::Cell Cell) const
{
    const auto* Map=Game.CurrentMap(); if(!Map || !Map->Contains(Cell)) return -1;
    const int32 Index=Cell.y*Map->width+Cell.x;
    if(SourceState && SourceState->field==Map->id && SourceState->usesCoreUnits)
    {
        const int32 Offset=4+Index*4;
        if(Offset+1>=static_cast<int32>(SourceState->cells.size())) return -1;
        const int32 Shape=SourceState->cells[Offset]+((SourceState->cells[Offset+1]&3)<<8),Control=Shape*4+2;
        return Control<static_cast<int32>(SourceState->shapeControls.size()) ? SourceState->shapeControls[Control] : -1;
    }
    const auto* Table=Backgrounds.Find(Map->id.value); return Table && Table->IsValidIndex(Index) ? (*Table)[Index] : -1;
}
int32 FFd2DosBattle::UnitBackground(const fd2::Game& Game,const fd2::Unit& Unit) const
{
    // 2BAED..2BBA1: BG and TAI belong to their respective units, with a
    // chapter sky only for source job19/race4 or5 (form28 remains grounded).
    const int32 Chapter=Game.State().chapter.value-1;
    if(!ChapterBackgrounds.IsValidIndex(Chapter)) return -1;
    const int32 Default=ChapterBackgrounds[Chapter];
    if((Unit.job==19 || Unit.race==4 || Unit.race==5) && Unit.form.value!=28 && Default!=0) return Default;
    return BackgroundAt(Game,Unit.cell);
}
void FFd2DosBattle::EnterFrame(fd2::Game& Game)
{
    const auto* Sequence=Sequences.Find(ActiveId); if(!Sequence || !Sequence->Frames.IsValidIndex(FrameIndex)) return;
    const auto& Frame=Sequence->Frames[FrameIndex]; ++EnteredFrames;
    Flashes.Empty(); FlashIndex=0; FlashElapsed=0.; LatencyTick=0; FrameTickStarted=false;
    const auto& Prepared=Game.State().pending.physical;
    if(Frame.AudioId)
    {
        const FString& Key=Frame.HitFlag && !Prepared.result.hit ? Sequence->MissAudioKey : Frame.AudioKey;
        if(!Key.IsEmpty()) PendingAudio.Add(Key); else UnboundAudioCues.AddUnique(Frame.AudioId);
    }
    if(Frame.HitFlag)
    {
        const auto R=Game.AdvancePhysicalHit(); if(!R) { LastError=UTF8_TO_TCHAR(R.message.c_str()); return; }
        HitCommitted=true; ++HitCommits;
        if(Game.State().pending.physical.result.hit) { ShakePhase=5; HitTint=0x21; }
    }
}
void FFd2DosBattle::BeginFrameTick(const fd2::Game& Game)
{
    FrameTickStarted=true; Flashes.Empty(); FlashIndex=0; FlashElapsed=0.; Elapsed=0.;
    const auto* Sequence=Sequences.Find(ActiveId); if(!Sequence || !Sequence->Frames.IsValidIndex(FrameIndex)) return;
    // Original stack tables copied from DS266C/2684 in 2C354..2C370.
    static const int32 ShakeX[6]={0,4,9,14,18,14},ShakeY[6]={0,2,4,6,8,10};
    const auto* Attacker=Game.FindUnit(Actor); const int32 Sign=Attacker && Attacker->camp==fd2::Camp::Enemy ? 1 : -1;
    PartnerOffset=FIntPoint(Sign*ShakeX[ShakePhase],Sequence->RemoteFrame<0 ? Sign*ShakeY[ShakePhase] : 0); DrawTint=HitTint;DrawPartnerFrame=PartnerFrame;
    if(CinematicSession)return; // nonzero4133 zeroes poison/critical result words.
    const auto& Physical=Game.State().pending.physical;
    if(Sequence->Frames[FrameIndex].HitFlag==1 && Physical.hitsApplied==Physical.hitCount)
    {
        // Source repeats DAC0 effects inside every latency subtick, before wait1.
        if(Physical.result.poisonRounds>0) { Flashes.Add({FColor(4,128,0),0.020}); Flashes.Add({FColor::Black,0.0}); }
        if(Physical.result.critical) { Flashes.Add({FColor(252,252,252),0.020}); Flashes.Add({FColor::Black,0.040}); }
    }
}
void FFd2DosBattle::EndFrameTick()
{
    const auto* Standing=Sequences.Find(PartnerStandId);
    if(Standing && Standing->Frames.IsValidIndex(PartnerFrame))
    {
        PartnerTicks=(PartnerTicks+1)&255;
        if(PartnerTicks==Standing->Frames[PartnerFrame].Latency) { PartnerTicks=0; PartnerFrame=(PartnerFrame+1)%Standing->Frames.Num(); }
    }
    ShakePhase=FMath::Max(0,ShakePhase-1); HitTint=-1; ++LatencyTick; FrameTickStarted=false;
}
bool FFd2DosBattle::Advance(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext* Context,double Seconds,bool Animation)
{
    if(CinematicSession || (Context && Context->State().cinematicBattle))return AdvanceCinematic(Game,Context,Seconds);
    //3AF9 is a source AI caller choice. GI dispatches its distinct on-field
    // consumer; player1670E and D55 always retain this complete battle path.
    (void)Animation;
    if(!LastError.IsEmpty()) return false;
    if(Transition==ETransition::Idle && Game.HasPendingAction())
    {
        const auto& P=Game.State().pending;
        const fd2::PendingStep* Physical=nullptr;
        for(size_t I=P.cursor;I<P.steps.size();++I)if(P.steps[I].kind==fd2::StepKind::Physical){Physical=&P.steps[I];break;}
        SpellSession=FFd2DosSpell::Accepts(P);
        if(Physical || SpellSession)
        {
            const fd2::Unit* Initiator=Game.FindUnit(Physical?Physical->actor:P.actor);
            const fd2::Unit* Other=Physical?Game.FindUnit(Physical->target):nullptr;
            if(!Physical)for(const auto& S:P.steps)if(S.kind==fd2::StepKind::SpellTarget){Other=Game.FindUnit(S.target);break;}
            if(!Initiator || !Other){LastError=TEXT("Original battle entry has no participants");return false;}
            Actor=Initiator->slot;Partner=Other->slot;ActorStandId=Initiator->form.value*3;PartnerStandId=Other->form.value*3;
            const bool Enemy=Initiator->camp==fd2::Camp::Enemy;
            const fd2::Unit* GroundOwner=Other;
            if(SpellSession)for(const auto& S:P.steps)if(S.kind==fd2::StepKind::SpellTarget)if(const auto* U=Game.FindUnit(S.target))
                if(!((U->job==19||U->race==4||U->race==5)&&U->form.value!=28)){GroundOwner=U;break;}
            BackgroundId=UnitBackground(Game,Enemy?*Initiator:*GroundOwner);PlatformId=UnitBackground(Game,Enemy?*GroundOwner:*Initiator);
            Transition=ETransition::FieldFadeOut;TransitionElapsed=0.;BodyStarted=false;EntryPending=true;EntryCopies=0;FieldFrame={};
            ++PaletteRevision;return true;
        }
    }
    double Remaining=FMath::Max(0.,Seconds);
    for(int32 Guard=0;Guard<8;++Guard)
    {
        if(Transition==ETransition::Idle)return AdvanceBody(Game,Assets,Context,Remaining);
        if(Transition==ETransition::Present)
        {
            const bool Changed=AdvanceBody(Game,Assets,Context,Remaining);
            BodyStarted|=ActiveId>=0||Spell.Active();
            bool MorePhysical=false;
            if(Game.HasPendingAction())
            {
                const auto Kind=Game.State().pending.steps[Game.State().pending.cursor].kind;
                MorePhysical=Kind==fd2::StepKind::Physical||Kind==fd2::StepKind::Counter;
            }
            if(BodyStarted && ActiveId<0 && !Spell.Active() && !MorePhysical)
            {
                Transition=SpellSession?ETransition::BattleFadeOut:ETransition::BattleHold;
                TransitionElapsed=0.;PartnerFrame=0;PartnerOffset=FIntPoint::ZeroValue;DrawTint=-1;
                ++PaletteRevision;
            }
            return Changed;
        }
        const double Duration=Transition==ETransition::BattleHold?6*BiosTickSeconds:
            Transition==ETransition::FieldFadeIn?65*.002:64*.002;
        const double Used=FMath::Min(Remaining,FMath::Max(0.,Duration-TransitionElapsed));
        TransitionElapsed+=Used;Remaining-=Used;
        if(TransitionElapsed+1.e-9<Duration)return true;
        TransitionElapsed=0.;
        if(Transition==ETransition::FieldFadeOut)Transition=ETransition::Present;
        else if(Transition==ETransition::BattleHold)Transition=ETransition::BattleFadeOut;
        else if(Transition==ETransition::BattleFadeOut)Transition=ETransition::FieldFadeIn;
        else
        {
            // Return to the action caller only after the original field fade.
            // Death cleanup and C/D dispatch are still owned by that caller.
            Transition=ETransition::Idle;BodyStarted=EntryPending=false;FieldFrame={};++PaletteRevision;return true;
        }
        ++PaletteRevision;
    }
    return true;
}
void FFd2DosBattle::EnterCinematicFrame(fd2::SourceRuntimeContext& Context)
{
    const auto* Sequence=Sequences.Find(ActiveId);if(!Sequence || !Sequence->Frames.IsValidIndex(FrameIndex))return;
    ++EnteredFrames;Elapsed=0.;LatencyTick=0;FrameTickStarted=false;
    if(Sequence->Frames[FrameIndex].HitFlag)
    {
        const auto Result=Context.AdvanceCinematicHit();
        if(!Result){LastError=UTF8_TO_TCHAR(Result.message.c_str());return;}
        HitCommitted=true;++HitCommits;ShakePhase=5;HitTint=0x21;
    }
    // 231DE/2328D return at their nonzero4133 guards, before looking up the
    // old sound-buffer pointer. Ending music remains owned by the Story VM.
}
bool FFd2DosBattle::AdvanceCinematic(fd2::Game& Game,fd2::SourceRuntimeContext* Context,double Seconds)
{
    if(!LastError.IsEmpty() || CinematicDone)return false;
    if(!Context || !Context->State().cinematicBattle)
    {LastError=TEXT("Ending presentation lost its original cinematic continuation");return false;}
    if(!CinematicSession)
    {
        const auto& State=*Context->State().cinematicBattle;
        Actor=State.actor;Partner=State.target;const auto* AUnit=Game.FindUnit(Actor);const auto* DUnit=Game.FindUnit(Partner);
        if(!AUnit||!DUnit){LastError=TEXT("Ending source actors disappeared");return false;}
        CinematicSession=true;CinematicDone=false;SpellSession=false;BodyStarted=false;
        BackgroundId=State.background;PlatformId=State.platform;
        ActorStandId=AUnit->form.value*3;PartnerStandId=DUnit->form.value*3;
        Transition=ETransition::FieldFadeOut;TransitionElapsed=0.;EntryPending=true;EntryCopies=0;FieldFrame={};
        ActiveId=-1;++PaletteRevision;return true;
    }
    double Remaining=FMath::Max(0.,Seconds);
    if(Transition==ETransition::FieldFadeOut)
    {
        const double Used=FMath::Min(Remaining,FMath::Max(0.,.128-TransitionElapsed));
        TransitionElapsed+=Used;Remaining-=Used;
        if(TransitionElapsed+1.e-9<.128)return true;
        Transition=ETransition::Present;TransitionElapsed=0.;++PaletteRevision;
    }
    for(int32 Guard=0;Guard<4096;++Guard)
    {
        const auto& State=*Context->State().cinematicBattle;
        if(ActiveId<0)
        {
            Actor=State.side?State.target:State.actor;Partner=State.side?State.actor:State.target;
            const auto* AUnit=Game.FindUnit(Actor);const auto* DUnit=Game.FindUnit(Partner);
            if(!AUnit||!DUnit){LastError=TEXT("Ending strike actors disappeared");return false;}
            const int32 Id=AUnit->form.value*3+1;const auto* Sequence=Sequences.Find(Id);
            if(!Sequence || Sequence->Frames.IsEmpty() || Sequence->HitCount<1 || Sequence->RemoteFrame>=0)
            {LastError=FString::Printf(TEXT("Ending FIGANI%d has no supported source melee marker sequence"),Id);return false;}
            const bool NewSide=!State.seriesPrepared;
            const auto Result=Context->PrepareCinematicStrike(Sequence->HitCount);
            if(!Result){LastError=UTF8_TO_TCHAR(Result.message.c_str());return false;}
            ActorStandId=AUnit->form.value*3;PartnerStandId=DUnit->form.value*3;
            ActiveId=Id;FrameIndex=0;HitCommitted=false;BodyStarted=true;
            if(NewSide){PartnerFrame=DrawPartnerFrame=PartnerTicks=ShakePhase=0;HitTint=DrawTint=-1;PartnerOffset=FIntPoint::ZeroValue;}
            EnterCinematicFrame(*Context);if(!LastError.IsEmpty())return false;
        }
        const auto* Sequence=Sequences.Find(ActiveId);
        if(LatencyTick<Sequence->Frames[FrameIndex].Latency)
        {
            if(!FrameTickStarted)BeginFrameTick(Game);
            const double Used=FMath::Min(Remaining,FMath::Max(0.,BiosTickSeconds-Elapsed));
            Elapsed+=Used;Remaining-=Used;
            if(Elapsed+1.e-9<BiosTickSeconds)return true;
            EndFrameTick();continue;
        }
        const bool FinalMarker=State.stopAfterLastHit && State.hitsApplied==State.hitCount;
        if(FinalMarker || FrameIndex+1==Sequence->Frames.Num())
        {
            const auto Result=Context->CompleteCinematicStrike();
            if(!Result){LastError=UTF8_TO_TCHAR(Result.message.c_str());return false;}
            if(Context->State().cinematicBattle->stage==fd2::SourceCinematicStage::Finished)
            {
                // Retain the last rendered marker frame for the original
                // 2F23E palette change/wait/credit overlay. Host copies it
                // before resetting this presenter and resuming Story2B9F8.
                CinematicDone=true;return true;
            }
            ActiveId=-1;continue;
        }
        ++FrameIndex;EnterCinematicFrame(*Context);if(!LastError.IsEmpty())return false;
    }
    LastError=TEXT("Ending presentation exceeded its bounded frame catchup");return false;
}
bool FFd2DosBattle::AdvanceBody(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext* Context,double Seconds)
{
    if(Spell.Active())
    { const bool Changed=Spell.Advance(Seconds);if(!Spell.Error().IsEmpty())LastError=Spell.Error();return Changed; }
    bool Changed=false;
    if(ActiveId>=0)
    {
        const auto* Sequence=Sequences.Find(ActiveId);
        if(!Sequence || !Sequence->Frames.IsValidIndex(FrameIndex)) { LastError=TEXT("Invalid animation cursor"); return false; }
        double Remaining=Seconds;
        while(Sequence->Frames.IsValidIndex(FrameIndex))
        {
            if(LatencyTick<Sequence->Frames[FrameIndex].Latency)
            {
                if(!FrameTickStarted) { BeginFrameTick(Game); Changed=true; }
                while(Flashes.IsValidIndex(FlashIndex))
                {
                    const double FlashTime=FMath::Min(Remaining,FMath::Max(0.,Flashes[FlashIndex].Duration-FlashElapsed));
                    FlashElapsed+=FlashTime; Remaining-=FlashTime;
                    PhysicalElapsedSeconds+=FlashTime;
                    if(FlashElapsed+1.e-9<Flashes[FlashIndex].Duration) return Changed;
                    ++FlashIndex; FlashElapsed=0.; Changed=true;
                }
                const double Used=FMath::Min(Remaining,FMath::Max(0.,BiosTickSeconds-Elapsed));
                Elapsed+=Used; Remaining-=Used;
                PhysicalElapsedSeconds+=Used;
                if(Elapsed+1.e-9<BiosTickSeconds) return Changed;
                EndFrameTick(); Changed=true; continue;
            }
            Elapsed=0.; ++FrameIndex; Changed=true;
            if(FrameIndex==Sequence->Frames.Num())
            {
                if(!HitCommitted) { LastError=FString::Printf(TEXT("Physical animation %d ended without a hit marker"),ActiveId); return true; }
                const auto R=Game.CompletePhysicalStep(); if(!R) { LastError=UTF8_TO_TCHAR(R.message.c_str()); return true; }
                ActiveId=-1; Elapsed=0; break;
            }
            EnterFrame(Game);
            if(!LastError.IsEmpty()) return true;
        }
        return Changed;
    }
    if(!Game.HasPendingAction()) return false;
    if(FFd2DosSpell::Accepts(Game.State().pending))
    {
        if(!Context){LastError=TEXT("Original spell caller needs source memory");return false;}
        const auto* Caster=Game.FindUnit(Game.State().pending.actor);const fd2::Unit* Representative=nullptr;
        for(const auto& S:Game.State().pending.steps)if(S.kind==fd2::StepKind::SpellTarget)if(const auto* U=Game.FindUnit(S.target))
        {
            if(!Representative)Representative=U;
            if(!((U->job==19||U->race==4||U->race==5)&&U->form.value!=28)){Representative=U;break;}
        }
        if(!Caster||!Representative){LastError=TEXT("Original spell background owner is absent");return false;}
        const bool EnemyCaster=Caster->camp==fd2::Camp::Enemy;
        BackgroundId=UnitBackground(Game,EnemyCaster?*Caster:*Representative);
        PlatformId=UnitBackground(Game,EnemyCaster?*Representative:*Caster);
        if(!Spell.Begin(Game,Assets,*Context,Sequences,BackgroundId,PlatformId)){LastError=Spell.Error();return false;}
        Spell.Advance(0.);if(!Spell.Error().IsEmpty())LastError=Spell.Error();return true;
    }
    const auto& Pending=Game.State().pending; const auto Step=Pending.steps[Pending.cursor];
    if(Step.kind==fd2::StepKind::Physical || Step.kind==fd2::StepKind::Counter)
    {
        const auto* Attacker=Game.FindUnit(Step.actor); const auto* Defender=Game.FindUnit(Step.target);
        if(!Attacker || !Defender || !Attacker->Alive() || !Defender->Alive()) { Game.AdvanceAction(); return true; }
        const int32 AnimationId=Attacker->form.value*3+1; const auto* Sequence=Sequences.Find(AnimationId);
        if(!Sequence || Sequence->Frames.IsEmpty()) { LastError=FString::Printf(TEXT("Missing physical animation %d"),AnimationId); return false; }
        const auto& Series=Game.State().pending.physicalSeries;
        const bool NewSeries=!Series.active || Series.actor!=Step.actor || Series.target!=Step.target || Series.kind!=Step.kind;
        const auto Prepared=Game.PreparePhysicalStep(FMath::Max(1,Sequence->HitCount));
        if(!Prepared) { LastError=UTF8_TO_TCHAR(Prepared.message.c_str()); return false; }
        ++PhysicalPresentationSerial;PhysicalElapsedSeconds=PhysicalDurationSeconds=0;PhysicalMarkerSeconds.Empty();
        int32 MarkerIndex=0;
        const auto& PhysicalResult=Game.State().pending.physical.result;
        for(const auto& Frame:Sequence->Frames)
        {
            if(Frame.HitFlag){PhysicalMarkerSeconds.Add(PhysicalDurationSeconds);++MarkerIndex;}
            double Subtick=BiosTickSeconds;
            if(Frame.HitFlag==1 && MarkerIndex==Sequence->HitCount)
            {if(PhysicalResult.poisonRounds>0)Subtick+=.020;if(PhysicalResult.critical)Subtick+=.060;}
            PhysicalDurationSeconds+=Frame.Latency*Subtick;
        }
        ActiveId=AnimationId; FrameIndex=0; Elapsed=0; HitCommitted=false; Actor=Step.actor; Partner=Step.target;
        Flashes.Empty(); FlashIndex=0; FlashElapsed=0.;
        PartnerStandId=Defender->form.value*3; ActorStandId=Attacker->form.value*3;
        if(NewSeries) { PartnerFrame=PartnerTicks=ShakePhase=0; HitTint=DrawTint=-1; }
        const bool EnemyAttacks=Attacker->camp==fd2::Camp::Enemy;
        BackgroundId=UnitBackground(Game,EnemyAttacks ? *Attacker : *Defender);
        PlatformId=UnitBackground(Game,EnemyAttacks ? *Defender : *Attacker);
        if(BackgroundId<0 || PlatformId<0) { LastError=TEXT("Missing original battle background binding");return false; }
        EnterFrame(Game); AdvanceBody(Game,Assets,Context,0.); return true;
    }
    // Nonphysical presentation is consumed by its dedicated effect layer; until
    // bound, preserve the same ordered core commits and expose this limitation.
    Game.AdvanceAction(); return true;
}
void FFd2DosBattle::Render(fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,
                         TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud)
{
    const auto* Master=Assets.Palette(TEXT("master"));if(Master)Canvas.SetPalette(*Master);
    const bool Field=Transition==ETransition::FieldFadeOut||Transition==ETransition::FieldFadeIn;
    if(Field)
    {
        if(FieldFrame.Indices.IsEmpty())
        {FieldFrame.Width=320;FieldFrame.Height=200;FieldFrame.Indices=Canvas.Pixels();}
        Canvas.Clear();Canvas.Blit(FieldFrame,0,0);
    }
    else
    {
        if(EntryPending){RenderEntry(Game,Assets,Canvas,DrawHud);EntryPending=false;}
        RenderBody(Game,Assets,Canvas,DrawHud);
    }
    if(Master && (Field||Transition==ETransition::BattleFadeOut))
    {
        // F488 subtracts from the original six-bit DAC, never from the last
        // already-faded palette. 1CFCA:0..63; 1CC6D:64..0, each with delay2.
        const int32 Step=static_cast<int32>(TransitionElapsed/.002);
        const int32 Level=Transition==ETransition::FieldFadeIn?FMath::Max(0,64-Step):FMath::Min(63,Step);
        TArray<FColor> Palette=*Master;
        for(auto& Color:Palette)
        {Color.R=FMath::Max(0,(Color.R>>2)-Level)<<2;Color.G=FMath::Max(0,(Color.G>>2)-Level)<<2;Color.B=FMath::Max(0,(Color.B>>2)-Level)<<2;}
        Canvas.SetPalette(Palette);
    }
}
void FFd2DosBattle::RenderEntry(fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,
                              TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud)
{
    const auto* Initiator=Game.FindUnit(Actor);const auto* Other=Game.FindUnit(Partner);if(!Initiator||!Other)return;
    const auto* Attack=Sequences.Find(Initiator->form.value*3+1);
    const bool Both=SpellSession || !Attack || Attack->RemoteFrame<0;
    const bool Enemy=Initiator->camp==fd2::Camp::Enemy;
    auto Draw=[&](int32 Id,int32 Offset)
    {
        const auto* Seq=Sequences.Find(Id);if(!Seq||Seq->Frames.IsEmpty())return;const auto& F=Seq->Frames[0];
        if(const auto* Im=Assets.Image(F.Image))Canvas.BlitLinear(*Im,F.X+Offset+F.Y*640,640);
    };
    // 2C0F0 writes nine viewport/palette pairs without a BIOS or millisecond
    // wait. Keep that zero-time behavior rather than inventing nine frames.
    for(int32 Step=8;Step>=0;--Step)
    {
        Canvas.Clear();
        if(const auto* Bg=Assets.Image(FString::Printf(TEXT("backgrounds/%d"),BackgroundId)))Canvas.Blit(*Bg,0,50);
        for(const auto* Unit:{Initiator,Other})if(!CinematicSession && (Both||Unit==Initiator))
            DrawHud(*Unit,Unit->camp==fd2::Camp::Enemy?FIntPoint(0,154):FIntPoint(171,4));
        if(const auto* Ground=Assets.Image(FString::Printf(TEXT("platforms/%d"),PlatformId)))
            Canvas.BlitLinear(*Ground,164+(Enemy?Step*10:0)+157*640,640);
        if(Enemy && Both)Draw(PartnerStandId,0);
        Draw(ActorStandId,(Enemy?1:-1)*Step*10);
        if(!Enemy && Both)Draw(PartnerStandId,0);
        if(const auto* Master=Assets.Palette(TEXT("master")))
        {
            TArray<FColor> P=*Master;for(auto& C:P){C.R=FMath::Max(0,(C.R>>2)-Step*6)<<2;C.G=FMath::Max(0,(C.G>>2)-Step*6)<<2;C.B=FMath::Max(0,(C.B>>2)-Step*6)<<2;}
            Canvas.SetPalette(P);
        }
        ++EntryCopies;
    }
}
void FFd2DosBattle::RenderBody(fd2::Game& Game,FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,
                             TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud) const
{
    if(SpellSession && BodyStarted){Spell.Render(Canvas,DrawHud);return;}
    Canvas.Clear();
    if(const auto* Im=Assets.Image(FString::Printf(TEXT("backgrounds/%d"),BackgroundId))) Canvas.Blit(*Im,0,50);
    if(const auto* Im=Assets.Image(FString::Printf(TEXT("platforms/%d"),PlatformId))) Canvas.Blit(*Im,164,157);
    // 2D215 composes both 163B5 panels into the backdrop before the FIGANI frames.
    for(const auto Slot:{Actor,Partner}) if(const auto* Unit=Game.FindUnit(Slot);Unit && !CinematicSession)
    {
        const bool Left=Unit->camp==fd2::Camp::Enemy || (Game.State().chapter.value==25 && Slot.value==17);
        DrawHud(*Unit,Left ? FIntPoint(0,154) : FIntPoint(171,4));
    }
    auto Draw=[&](int32 Id,int32 Frame,FIntPoint Offset,int32 Tint)
    {
        const auto* Sequence=Sequences.Find(Id); if(!Sequence || !Sequence->Frames.IsValidIndex(Frame)) return;
        const auto& F=Sequence->Frames[Frame]; if(const auto* Im=Assets.Image(F.Image)) Canvas.Blit(*Im,F.X+Offset.X,F.Y+Offset.Y,false,false,Tint);
    };
    const auto* Sequence=Sequences.Find(ActiveId);
    const auto* Attacker=Game.FindUnit(Actor);
    const bool ActorFirst=Sequence && Sequence->Frames.IsValidIndex(FrameIndex) && Attacker &&
        ((Attacker->camp==fd2::Camp::Enemy)!=((Sequence->Frames[FrameIndex].DrawFlags&1)!=0));
    const int32 DrawId=ActiveId>=0?ActiveId:ActorStandId,DrawFrame=ActiveId>=0?FrameIndex:0;
    if(ActorFirst) Draw(DrawId,DrawFrame,FIntPoint::ZeroValue,-1);
    Draw(PartnerStandId,ActiveId>=0?DrawPartnerFrame:PartnerFrame,PartnerOffset,DrawTint);
    if(!ActorFirst) Draw(DrawId,DrawFrame,FIntPoint::ZeroValue,-1);
    if(FrameTickStarted && Flashes.IsValidIndex(FlashIndex))
        Canvas.FlashPaletteEntry(0,Flashes[FlashIndex].Color);
}
TSharedRef<FJsonObject> FFd2DosBattle::Diagnostics() const
{
    auto O=MakeShared<FJsonObject>(); O->SetBoolField(TEXT("visible"),Visible()); O->SetNumberField(TEXT("animation_id"),ActiveId);
    O->SetNumberField(TEXT("actor_slot"),Actor.value);O->SetNumberField(TEXT("partner_slot"),Partner.value);
    O->SetNumberField(TEXT("physical_serial"),double(PhysicalPresentationSerial));
    O->SetNumberField(TEXT("physical_elapsed_seconds"),PhysicalElapsedSeconds);
    O->SetNumberField(TEXT("physical_duration_seconds"),PhysicalDurationSeconds);
    TArray<TSharedPtr<FJsonValue>> Markers;for(double Time:PhysicalMarkerSeconds)Markers.Add(MakeShared<FJsonValueNumber>(Time));
    O->SetArrayField(TEXT("physical_marker_seconds"),Markers);
    O->SetNumberField(TEXT("background_id"),BackgroundId);O->SetNumberField(TEXT("platform_id"),PlatformId);
    O->SetNumberField(TEXT("frame"),FrameIndex); O->SetNumberField(TEXT("entered_frames"),EnteredFrames);
    O->SetNumberField(TEXT("hit_commits"),HitCommits); O->SetStringField(TEXT("error"),LastError);
    O->SetNumberField(TEXT("latency_tick"),LatencyTick); O->SetNumberField(TEXT("target_idle_frame"),PartnerFrame);
    O->SetNumberField(TEXT("dac0_flash_step"),FlashIndex); O->SetBoolField(TEXT("dac0_flash_active"),Flashes.IsValidIndex(FlashIndex));
    TArray<TSharedPtr<FJsonValue>> Cues; for(int32 Cue:UnboundAudioCues) Cues.Add(MakeShared<FJsonValueNumber>(Cue)); O->SetArrayField(TEXT("audio_cues_awaiting_source_binding"),Cues);
    O->SetObjectField(TEXT("spell_presentation"),Spell.Diagnostics());
    O->SetNumberField(TEXT("transition_stage"),static_cast<int32>(Transition));O->SetNumberField(TEXT("transition_elapsed"),TransitionElapsed);
    O->SetNumberField(TEXT("entry_viewport_copies"),EntryCopies);O->SetNumberField(TEXT("palette_write_revision"),static_cast<double>(PaletteRevision));
    O->SetBoolField(TEXT("cinematic_session"),CinematicSession);O->SetBoolField(TEXT("cinematic_finished"),CinematicDone);
    O->SetStringField(TEXT("offensive_spell_effect_scope"),TEXT("Original0..8 caller with shared field fades; remaining nonphysical families still pending"));
    O->SetBoolField(TEXT("nonphysical_effects_bound"),false); return O;
}
TArray<FString> FFd2DosBattle::DrainAudio()
{ auto Cues=MoveTemp(PendingAudio); PendingAudio.Empty(); return Cues; }
