#include "Fd2DosSpell.h"
#include "Fd2DosBattle.h"

namespace
{
constexpr double Bios=65536.0/1193182.0;
const TArray<TSharedPtr<FJsonValue>>& Array(const TSharedPtr<FJsonObject>& J,const TCHAR* Key)
{static const TArray<TSharedPtr<FJsonValue>> Empty;const TArray<TSharedPtr<FJsonValue>>* V=nullptr;return J&&J->TryGetArrayField(Key,V)?*V:Empty;}
int32 Num(const TSharedPtr<FJsonObject>& J,const TCHAR* Key,int32 Default=0)
{double V=0.;return J&&J->TryGetNumberField(Key,V)?static_cast<int32>(V):Default;}
}
void FFd2DosSpell::Initialize(const TSharedPtr<FJsonObject>& Json)
{Data=Json;Reset();InitializationError.Empty();Ready=Fx.Initialize(Json,InitializationError);}
void FFd2DosSpell::Reset()
{
    Stage=EStage::Idle;Core=nullptr;Assets=nullptr;Sequences=nullptr;Targets.Empty();Behind.Empty();Front.Empty();Audio.Empty();
    Backgrounds.Empty();Platforms.Empty();LastError.Empty();Paid=TickPrepared=FlashActive=CastEntered=false;
    CastFrame=CastSubtick=TargetIndex=HudTargetIndex=PhaseTick=PhaseCount=IdleFrame=IdleTicks=DrawIdleFrame=FlashTicks=0;
    Shade=-1;ShakePhase=3;ShakeSign=-1;ColorCycle=8;DrawTint=-1;BackgroundJitter=MainBackgroundJitter=0;TickElapsed=0.;
    TotalModeCalls=TotalMarkers=SourceDepartureCopies=SourceReturnCopies=0;DrawTargetHp=-1;
    TargetReceipts.Empty();CurrentReceipt.Reset();
}
bool FFd2DosSpell::Accepts(const fd2::PendingAction& P)
{return P.Active()&&P.command==fd2::CommandKind::Cast&&P.sourceId>=0&&P.sourceId<=9&&P.steps[P.cursor].kind==fd2::StepKind::Begin;}
const FFd2DosSequence* FFd2DosSpell::Sequence(int32 Id) const {return Sequences?Sequences->Find(Id):nullptr;}
const fd2::Unit* FFd2DosSpell::Target() const {return Core&&Targets.IsValidIndex(TargetIndex)?Core->FindUnit(Targets[TargetIndex]):nullptr;}
bool FFd2DosSpell::PrepareBackdrops(int32 Background,int32 Platform)
{
    const auto* Bg=Assets->Image(FString::Printf(TEXT("backgrounds/%d"),Background));
    const auto* Ground=Assets->Image(FString::Printf(TEXT("platforms/%d"),Platform));
    if(!Bg||!Ground){LastError=TEXT("Original spell backdrop is absent");return false;}
    Backgrounds.Add(*Bg);Platforms.Add(*Ground);
    const int32 Base=SpellId==8?19:SpellId>3?15:11;
    const auto& Tables=Array(Data->GetObjectField(TEXT("field_compositor")),TEXT("lookup_tables"));
    for(int32 StageId=0;StageId<4;++StageId)
    {
        if(!Tables.IsValidIndex(Base+StageId)){LastError=TEXT("Original spell color lookup is absent");return false;}
        const auto& Lut=Array(Tables[Base+StageId]->AsObject(),TEXT("indices"));
        if(Lut.Num()!=256){LastError=TEXT("Original spell lookup has an invalid length");return false;}
        FFd2IndexedImage B=*Bg,P=*Ground;
        for(auto& Index:B.Indices)Index=static_cast<uint8>(Lut[Index]->AsNumber());
        for(auto& Index:P.Indices)Index=static_cast<uint8>(Lut[Index]->AsNumber());
        Backgrounds.Add(MoveTemp(B));Platforms.Add(MoveTemp(P));
    }
    return true;
}
bool FFd2DosSpell::Begin(fd2::Game& Game,FFd2DosAssets& Catalog,fd2::SourceRuntimeContext& Context,
                        const TMap<int32,FFd2DosSequence>& AnimationTable,int32 Background,int32 Platform)
{
    Reset();if(!Ready){LastError=InitializationError;return false;}
    if(!Accepts(Game.State().pending)){LastError=TEXT("Not an original offensive spell caller");return false;}
    Core=&Game;Assets=&Catalog;Sequences=&AnimationTable;const auto& Pending=Game.State().pending;
    Caster=Pending.actor;SpellId=Pending.sourceId;
    for(const auto& Step:Pending.steps)if(Step.kind==fd2::StepKind::SpellTarget)Targets.Add(Step.target);
    const auto* Actor=Game.FindUnit(Caster);if(!Actor||Targets.IsEmpty()){LastError=TEXT("Original spell participants are missing");return false;}
    CastId=Actor->form.value*3+2;const auto* Cast=Sequence(CastId);
    if(!Cast||Cast->Frames.IsEmpty()){--CastId;Cast=Sequence(CastId);}
    CastCount=-1;
    for(const auto& V:Array(Data,TEXT("animations")))if(Num(V->AsObject(),TEXT("id"),-1)==CastId)CastCount=Num(V->AsObject(),TEXT("cast_frame_count"),-1);
    if(!Cast||CastCount<=0||CastCount>Cast->Frames.Num()){LastError=FString::Printf(TEXT("Invalid original cast frame extent for animation%d"),CastId);return false;}
    int32 Markers=0;for(int32 I=0;I<CastCount;++I)Markers+=Cast->Frames[I].HitFlag==1;
    if(Markers!=1){LastError=FString::Printf(TEXT("Original cast%d has%d effective MP markers; caller requires source binding"),CastId,Markers);return false;}
    const auto Config=Data->GetObjectField(TEXT("spell_fx"));
    const auto& Images=Array(Config,Actor->camp==fd2::Camp::Enemy?TEXT("enemy_image_chunks"):TEXT("friend_image_chunks"));
    AudioChunk=Array(Config,TEXT("audio_chunks"))[SpellId]->AsNumber();HitCount=Array(Config,TEXT("hit_counts"))[SpellId]->AsNumber();
    FlashColor=FColor(static_cast<uint8>(Array(Config,TEXT("dac_red"))[SpellId]->AsNumber())<<2,
        static_cast<uint8>(Array(Config,TEXT("dac_green"))[SpellId]->AsNumber())<<2,static_cast<uint8>(Array(Config,TEXT("dac_blue"))[SpellId]->AsNumber())<<2,255);
    if(!Images.IsValidIndex(SpellId)||!Fx.Begin(Catalog,Context,Caster.value,SpellId,Images[SpellId]->AsNumber(),AudioChunk,LastError)||!PrepareBackdrops(Background,Platform))return false;
    DrawCasterId=CastId;DrawCasterFrame=0;Stage=EStage::Cast;return true;
}
bool FFd2DosSpell::Mode(int32 ModeId,int32& Result,TArray<FFd2FxDraw>* Commands)
{
    if(!Fx.RunMode(ModeId,Result,LastError))return false;
    ++TotalModeCalls;if(Commands)*Commands=Fx.Draws();Audio.Append(Fx.DrainAudio());return true;
}
bool FFd2DosSpell::BeginPhase(EStage Next)
{
    Stage=Next;PhaseTick=0;TickElapsed=0.;TickPrepared=false;Behind.Empty();Front.Empty();TargetOffset=FIntPoint::ZeroValue;DrawTint=-1;
    if(Next==EStage::Pre||Next==EStage::Target||Next==EStage::Outro)
    {
        const int32 Init=Next==EStage::Pre?0:Next==EStage::Target?3:6;
        if(!Mode(Init,PhaseCount))return false;
        if(PhaseCount<0||PhaseCount>4096){LastError=TEXT("Invalid source spell phase length");return false;}
        if(Next!=EStage::Outro)IdleFrame=IdleTicks=0;
        if(Next==EStage::Target)
        {
            HudTargetIndex=TargetIndex; // 2E007 replaces the HUD after both slide halves return.
            // 2E9AE has its own stack-local blink byte. Returning from its
            // nine transition frames does not change 2D649's running phase.
            BackgroundJitter=MainBackgroundJitter;
            const auto Prepared=Core->PrepareSpellTarget(HitCount);
            if(!Prepared){LastError=UTF8_TO_TCHAR(Prepared.message.c_str());return false;}
            const auto& Result=Core->State().pending.spell;
            CurrentReceipt=MakeShared<FJsonObject>();
            CurrentReceipt->SetNumberField(TEXT("target"),Result.target.value);
            CurrentReceipt->SetNumberField(TEXT("target_ordinal"),TargetIndex);
            CurrentReceipt->SetNumberField(TEXT("step_cursor"),double(Result.stepCursor));
            CurrentReceipt->SetNumberField(TEXT("hp_before"),Target()->hp);
            CurrentReceipt->SetNumberField(TEXT("hp_after"),Target()->hp);
            CurrentReceipt->SetBoolField(TEXT("miss"),Result.miss);
            CurrentReceipt->SetBoolField(TEXT("complete"),false);
            CurrentReceipt->SetArrayField(TEXT("hits"),{});
            TargetReceipts.Add(MakeShared<FJsonValueObject>(CurrentReceipt));
        }
    }
    else if(Next==EStage::Outgoing){PhaseCount=4;BackgroundJitter=0;}
    else if(Next==EStage::Incoming){++TargetIndex;PhaseCount=5;}
    else if(Next==EStage::Restore){PhaseCount=3;BackgroundJitter=0;DrawCasterId=Core->FindUnit(Caster)->form.value*3;DrawCasterFrame=0;}
    else if(Next==EStage::DeathHold)
    {PhaseCount=1;DrawIdleFrame=IdleFrame=IdleTicks=0;DrawCasterId=Core->FindUnit(Caster)->form.value*3;DrawCasterFrame=0;}
    else if(Next==EStage::Hold)
    {PhaseCount=8;Shade=-1;Audio.Add({FString(),AudioChunk,-1,0,1,true});}
    return true;
}
void FFd2DosSpell::StepIdle(bool CastTiming)
{
    const auto* Unit=Target();const auto* Idle=Unit?Sequence(Unit->form.value*3):nullptr;
    if(!Idle||!Idle->Frames.IsValidIndex(IdleFrame))return;
    IdleTicks=(IdleTicks+1)&255;
    if(CastTiming?IdleTicks==Idle->Frames[IdleFrame].Latency:IdleTicks>=Idle->Frames[IdleFrame].Latency)
    {IdleTicks=0;IdleFrame=(IdleFrame+1)%Idle->Frames.Num();}
}
bool FFd2DosSpell::PrepareTick()
{
    TickPrepared=true;TickElapsed=0.;DrawIdleFrame=IdleFrame;FlashActive=false;
    if(Targets.IsValidIndex(HudTargetIndex))if(const auto* Shown=Core->FindUnit(Targets[HudTargetIndex]))DrawTargetHp=Shown->hp;
    Behind.Empty();Front.Empty();DrawTint=-1;TargetOffset=FIntPoint::ZeroValue;
    if(Stage==EStage::Cast)
    {
        const auto& Frame=Sequence(CastId)->Frames[CastFrame];
        if(!CastEntered)
        {
            CastEntered=true;
            if(Frame.HitFlag==1)
            {
                if(Paid||!Core->AdvanceAction()){LastError=TEXT("Original spell MP boundary cannot advance");return false;}
                Paid=true;FlashTicks=6;Shade=0;Audio.Add({FString(),AudioChunk,0,0,1,false});
            }
        }
        DrawCasterFrame=CastFrame;FlashActive=FlashTicks>0;return true;
    }
    if(Stage==EStage::Restore){Shade=PhaseTick+1;StepIdle(false);return true;}
    if(Stage==EStage::Hold||Stage==EStage::DeathHold)return true;
    int32 Value=0;const int32 First=Stage==EStage::Pre?1:Stage==EStage::Outro?7:4;
    if((Stage==EStage::Target||Stage==EStage::Outgoing||Stage==EStage::Incoming)&&(SpellId==3||SpellId==7||(SpellId==9&&Stage==EStage::Target)))
    {BackgroundJitter^=1;if(Stage==EStage::Target)MainBackgroundJitter=BackgroundJitter;}
    if(!Mode(First,Value,&Behind))return false;
    if(Stage==EStage::Target)
    {
        const auto& Prepared=Core->State().pending.spell;
        if(!Prepared.miss)
        {
            static const int32 ShakeX[4]={6,4,2,0},ShakeY[4]={-3,-2,-1,0};
            TargetOffset={ShakeSign*ShakeX[ShakePhase],ShakeY[ShakePhase]};
            DrawTint=(ColorCycle<<8)+(SpellId<=3?0x20:0xb0);
            if(--ColorCycle==1)ColorCycle=8;ShakePhase=FMath::Min(3,ShakePhase+1);
        }
        StepIdle(false);
        if(!Mode(5,Value,&Front))return false;
        if(!Prepared.miss&&Value==1)
        {
            const auto Hit=Core->AdvanceSpellHit();if(!Hit){LastError=UTF8_TO_TCHAR(Hit.message.c_str());return false;}
            ++TotalMarkers;ShakePhase=0;ShakeSign=Core->State().pending.spell.lastShakeX;
            auto Observed=MakeShared<FJsonObject>();
            Observed->SetNumberField(TEXT("ordinal"),Core->State().pending.spell.hitMarkers);
            Observed->SetNumberField(TEXT("applied"),Core->State().pending.spell.hitsApplied);
            Observed->SetNumberField(TEXT("hp"),Target()->hp);
            auto Hits=CurrentReceipt->GetArrayField(TEXT("hits"));Hits.Add(MakeShared<FJsonValueObject>(Observed));
            CurrentReceipt->SetArrayField(TEXT("hits"),Hits);
            CurrentReceipt->SetNumberField(TEXT("hp_after"),Target()->hp);
        }
    }
    else
    {
        if(Stage==EStage::Outgoing||Stage==EStage::Incoming)
        {
            DrawIdleFrame=0;const int32 Distance=Stage==EStage::Outgoing?PhaseTick+1:4-PhaseTick;
            TargetOffset.X=(Core->FindUnit(Caster)->camp==fd2::Camp::Enemy?1:-1)*35*Distance;
        }
        else StepIdle(false);
        // Transition callers run modes4/5 too, but ignore returned hit marks.
        if(!Mode(First+1,Value,&Front))return false;
    }
    return true;
}
bool FFd2DosSpell::FinishTick()
{
    TickPrepared=false;TickElapsed=0.;
    if(Stage==EStage::Cast)
    {
        const auto* Cast=Sequence(CastId);
        if(Cast->Frames[CastFrame].Latency>0){if(FlashTicks>0)--FlashTicks;StepIdle(true);}
        ++CastSubtick;
        if(CastSubtick>=Cast->Frames[CastFrame].Latency){CastSubtick=0;++CastFrame;CastEntered=false;}
        if(CastFrame>=CastCount)
        {
            if(!Paid){LastError=TEXT("Original cast ended before its MP marker");return false;}
            DrawCasterFrame=Cast->Frames.Num()-1;
            if(SpellId==9)
            {
                // 2DAD7..2DB7F performs eleven unpaced scratch/VGA copies.
                // They overwrite one another before the only timed wait;
                // the final copy has target frame0 and no caster.
                SourceDepartureCopies=11;return BeginPhase(EStage::DeathHold);
            }
            return BeginPhase(EStage::Pre);
        }
        return true;
    }
    if(++PhaseTick<PhaseCount)return true;
    switch(Stage)
    {
    case EStage::DeathHold:return BeginPhase(EStage::Pre);
    case EStage::Pre:return BeginPhase(EStage::Target);
    case EStage::Target:
    {
        const auto Done=Core->CompleteSpellTarget();if(!Done){LastError=UTF8_TO_TCHAR(Done.message.c_str());return false;}
        CurrentReceipt->SetNumberField(TEXT("hp_after"),Target()->hp);
        CurrentReceipt->SetBoolField(TEXT("complete"),true);CurrentReceipt.Reset();
        return BeginPhase(TargetIndex+1<Targets.Num()?EStage::Outgoing:EStage::Outro);
    }
    case EStage::Outgoing:return BeginPhase(EStage::Incoming);
    case EStage::Incoming:return BeginPhase(EStage::Target);
    case EStage::Outro:
        // 2E1FD..2E295 copies offsets-70..0 with no intervening wait.
        // The visible restored state retains standing frame0 at offset0.
        if(SpellId==9)SourceReturnCopies=8;
        return BeginPhase(EStage::Restore);
    case EStage::Restore:return BeginPhase(EStage::Hold);
    case EStage::Hold:Stage=EStage::Idle;return true;
    default:return true;
    }
}
bool FFd2DosSpell::Advance(double Seconds)
{
    if(!Active()||!LastError.IsEmpty())return false;
    bool Changed=false;double Remaining=Seconds;
    for(int32 Guard=0;Guard<512&&Active();++Guard)
    {
        if(Stage!=EStage::Cast&&PhaseTick>=PhaseCount){if(!FinishTick())return true;Changed=true;continue;}
        if(!TickPrepared){if(!PrepareTick())return true;Changed=true;}
        const bool ZeroCast=Stage==EStage::Cast&&Sequence(CastId)->Frames[CastFrame].Latency==0;
        const double Duration=Stage==EStage::DeathHold?.500:ZeroCast?0.:Bios+(Stage==EStage::Cast&&FlashTicks>0?.030:0.);
        const double Used=FMath::Min(Remaining,FMath::Max(0.,Duration-TickElapsed));TickElapsed+=Used;Remaining-=Used;
        if(FlashActive&&TickElapsed>=.030){FlashActive=false;Changed=true;}
        if(TickElapsed+1.e-9<Duration)return Changed;
        if(!FinishTick())return true;Changed=true;
    }
    return Changed;
}
void FFd2DosSpell::Render(FFd2IndexedCanvas& Canvas,TFunctionRef<void(const fd2::Unit&,FIntPoint)> DrawHud) const
{
    if(!Core||!Assets||Targets.IsEmpty())return;Canvas.Clear();const int32 Variant=Shade<0?0:Shade+1;
    if(Backgrounds.IsValidIndex(Variant))Canvas.Blit(Backgrounds[Variant],0,50);
    if(Platforms.IsValidIndex(Variant))Canvas.Blit(Platforms[Variant],164,157);
    const auto* Actor=Core->FindUnit(Caster);const auto* Defender=Target();if(!Actor||!Defender)return;
    const auto* HudTarget=Core->FindUnit(Targets[HudTargetIndex]);if(!HudTarget)return;
    for(const auto* Unit:{Actor,HudTarget})
    {
        fd2::Unit Shown=*Unit;
        // 2DE95 updates HP and the reusable HUD backdrop only after the
        // current scratch frame was copied. That VGA frame still shows the
        // preceding HP; the next BIOS frame presents the newly written HUD.
        if(Unit==HudTarget && DrawTargetHp>=0)Shown.hp=DrawTargetHp;
        DrawHud(Shown,Unit->camp==fd2::Camp::Enemy?FIntPoint(0,154):FIntPoint(171,4));
    }
    if(BackgroundJitter)
    {FFd2IndexedImage Backdrop;Backdrop.Width=320;Backdrop.Height=200;Backdrop.Indices=Canvas.Pixels();Canvas.Clear();Canvas.BlitLinear(Backdrop,-320,320);}
    Fx.Draw(*Assets,Canvas,Behind);
    auto Draw=[&](int32 Id,int32 Frame,FIntPoint Offset,int32 Tint)
    {
        const auto* Seq=Sequence(Id);if(!Seq||!Seq->Frames.IsValidIndex(Frame))return;const auto& F=Seq->Frames[Frame];
        if(const auto* Image=Assets->Image(F.Image))Canvas.BlitLinear(*Image,F.X+Offset.X+(F.Y+Offset.Y)*640,640,Tint);
    };
    const bool ShowCaster=SpellId!=9||Stage==EStage::Cast||Stage==EStage::Restore||Stage==EStage::Hold||Stage==EStage::Idle;
    const bool ActorFirst=Stage!=EStage::Cast||Actor->camp!=fd2::Camp::Enemy;
    if(ShowCaster&&ActorFirst)Draw(DrawCasterId,DrawCasterFrame,FIntPoint::ZeroValue,-1);
    Draw(Defender->form.value*3,DrawIdleFrame,TargetOffset,DrawTint);
    if(ShowCaster&&!ActorFirst)Draw(DrawCasterId,DrawCasterFrame,FIntPoint::ZeroValue,-1);
    Fx.Draw(*Assets,Canvas,Front);if(FlashActive)Canvas.FlashPaletteEntry(0,FlashColor);
}
TArray<FFd2SourceAudioCue> FFd2DosSpell::DrainAudio(){auto Cues=MoveTemp(Audio);Audio.Empty();return Cues;}
TSharedRef<FJsonObject> FFd2DosSpell::Diagnostics() const
{
    auto O=Fx.Diagnostics();O->SetBoolField(TEXT("active"),Active());O->SetNumberField(TEXT("stage"),static_cast<int32>(Stage));
    O->SetNumberField(TEXT("spell_id"),SpellId);O->SetNumberField(TEXT("cast_frame"),CastFrame);O->SetNumberField(TEXT("cast_frame_count"),CastCount);
    O->SetNumberField(TEXT("target_index"),TargetIndex);O->SetNumberField(TEXT("phase_tick"),PhaseTick);O->SetNumberField(TEXT("phase_count"),PhaseCount);
    O->SetNumberField(TEXT("hit_markers"),TotalMarkers);O->SetNumberField(TEXT("mode_calls"),TotalModeCalls);
    O->SetArrayField(TEXT("target_receipts"),TargetReceipts);
    O->SetNumberField(TEXT("background_jitter"),BackgroundJitter);O->SetNumberField(TEXT("main_background_jitter"),MainBackgroundJitter);
    O->SetNumberField(TEXT("drawn_target_hp"),DrawTargetHp);
    O->SetNumberField(TEXT("source_departure_copy_count"),SourceDepartureCopies);
    O->SetNumberField(TEXT("source_return_copy_count"),SourceReturnCopies);
    O->SetNumberField(TEXT("phase_elapsed"),TickElapsed);
    O->SetBoolField(TEXT("draws_caster"),SpellId!=9||Stage==EStage::Cast||Stage==EStage::Restore||Stage==EStage::Hold||Stage==EStage::Idle);
    O->SetBoolField(TEXT("mp_committed"),Paid);O->SetStringField(TEXT("error"),LastError);return O;
}
