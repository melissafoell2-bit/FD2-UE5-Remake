#include "Fd2DosSpecial.h"
#include "Fd2SourceRuntime.h"

namespace
{
constexpr double Bios=65536.0/1193182.0;
const TArray<TSharedPtr<FJsonValue>>& Arr(const TSharedPtr<FJsonObject>& J,const TCHAR* Key)
{static const TArray<TSharedPtr<FJsonValue>> Empty;const TArray<TSharedPtr<FJsonValue>>* V=nullptr;return J&&J->TryGetArrayField(Key,V)?*V:Empty;}
int32 Number(const TSharedPtr<FJsonObject>& J,const TCHAR* Key,int32 Fallback=0)
{double V=0.;return J&&J->TryGetNumberField(Key,V)?static_cast<int32>(V):Fallback;}
}
bool FFd2DosSpecial::Initialize(const TSharedPtr<FJsonObject>& Json,FString& Error)
{
    Data=Json;Reset();Sequences.Empty();UiSequences.Empty();InitializationError.Empty();
    for(const auto* Table:{TEXT("animations"),TEXT("ui_animations")})for(const auto& V:Arr(Json,Table))
    {
        const auto R=V->AsObject();FSequence S;S.Prefix=Number(R,TEXT("cast_frame_count"));S.AudioChunk=47+Number(R,TEXT("audio_group"));
        for(const auto& FV:Arr(R,TEXT("frames")))
        {const auto F=FV->AsObject();S.Frames.Add({F->GetStringField(TEXT("image_key")),Number(F,TEXT("x")),Number(F,TEXT("y")),Number(F,TEXT("latency")),Number(F,TEXT("hit_flag_raw")),Number(F,TEXT("audio_id"))});}
        if(FCString::Strcmp(Table,TEXT("animations"))==0)Sequences.Add(Number(R,TEXT("id"),-1),MoveTemp(S));
        else UiSequences.Add(Number(R,TEXT("chunk"),-1),MoveTemp(S));
    }
    if(!Tail.Initialize(Json,Error)){InitializationError=Error;return false;}return true;
}
void FFd2DosSpecial::Reset()
{
    Stage=EStage::Idle;Core=nullptr;Source=nullptr;Assets=nullptr;Host={};Caster={};Tail.Reset();
    Audio.Empty();BackgroundVariants.Empty();PlatformVariants.Empty();BasePalette.Empty();Palette.Empty();LastError.Empty();
    TargetReceipts.Empty();CostReceipts.Empty();CurrentReceipt.Reset();bBladeResultsReady=false;bSummonResultsReady=false;
    Spell=CastId=IdleId=AudioChunk=CasterBackground=TargetBackground=Platform=LastTarget=-1;
    Index=Subtick=IdleFrame=IdleTicks=Shake=FlashTicks=EntryCopies=TargetPanCopies=PrefixFrames=SuffixFrames=HitMarkers=PaletteWrites=0;
    Tint=Shade=-1;Summon=FrameEntered=FlashActive=FlashRestored=false;SourceTime=Elapsed=Remaining=TickElapsed=SummonExitElapsed=0.;
}
bool FFd2DosSpecial::Accepts(const fd2::PendingAction& P)
{return P.Active()&&P.command==fd2::CommandKind::Cast&&(P.sourceId==24||(P.sourceId>=28&&P.sourceId<=35))&&P.steps[P.cursor].kind==fd2::StepKind::Begin;}
bool FFd2DosSpecial::Fail(const FString& Why){LastError=Why;return false;}
bool FFd2DosSpecial::Check(fd2::CommandResult R){return R.ok?true:Fail(UTF8_TO_TCHAR(R.message.c_str()));}
double FFd2DosSpecial::BiosWait(int32 Ticks) const
{return FMath::Max(0.,(FMath::FloorToDouble(SourceTime/Bios+1.e-9)+Ticks)*Bios-SourceTime);}
int32 FFd2DosSpecial::CellBackground(fd2::Cell Cell) const
{
    const auto& S=Source->State();if(S.cells.size()<4)return -1;
    const int32 Width=S.cells[0]+(S.cells[1]<<8),Height=S.cells[2]+(S.cells[3]<<8);
    if(Cell.x<0||Cell.y<0||Cell.x>=Width||Cell.y>=Height)return -1;
    const int32 P=4+(Cell.y*Width+Cell.x)*4;
    if(P+1>=static_cast<int32>(S.cells.size()))return -1;
    const int32 Control=(S.cells[P]+((S.cells[P+1]&3)<<8))*4+2;
    return Control<static_cast<int32>(S.shapeControls.size())?S.shapeControls[Control]:-1;
}
const fd2::Unit* FFd2DosSpecial::Target() const
{
    if(!Core)return nullptr;const auto& S=Core->State().pending.special;
    return S.targetIndex<S.targets.size()?Core->FindUnit(S.targets[S.targetIndex]):nullptr;
}
bool FFd2DosSpecial::DrawImage(const FString& Key,int32 X,int32 Y,int32 Stride,int32 Color)
{
    const auto* Image=Assets->Image(Key);if(!Image)return Fail(TEXT("Missing original special-caller image: ")+Key);
    Frame.BlitLinear(*Image,X+Y*Stride,Stride,Color);return true;
}
bool FFd2DosSpecial::DrawSequence(int32 Id,int32 FrameIndex,int32 Offset,int32 Color,int32 Stride)
{
    const auto* S=Sequences.Find(Id);if(!S||!S->Frames.IsValidIndex(FrameIndex))return Fail(FString::Printf(TEXT("Invalid original FIGANI%d frame%d"),Id,FrameIndex));
    const auto& F=S->Frames[FrameIndex];return DrawImage(F.Image,F.X+Offset,F.Y,Stride,Color);
}
bool FFd2DosSpecial::BuildBackdrop(bool WithTarget,bool UseTargetBackground)
{
    Frame.Clear();Frame.SetPalette(Palette);
    const int32 Bg=UseTargetBackground?TargetBackground:CasterBackground;
    if(!DrawImage(FString::Printf(TEXT("backgrounds/%d"),Bg),0,50))return false;
    //2CC1C clears the old caster HUD and platform when changing to a target.
    const bool CasterSide=Stage!=EStage::Blade||Spell==28;
    if(CasterSide&&!DrawImage(FString::Printf(TEXT("platforms/%d"),Platform),164,157))return false;
    if(Summon&&Shade>=0)
    {
        const int32 Variant=FMath::Clamp(Shade,0,3);
        Frame.Blit(BackgroundVariants[Variant],0,50);Frame.Blit(PlatformVariants[Variant],164,157);
    }
    const auto* Actor=Core->FindUnit(Caster);if(!Actor)return Fail(TEXT("Original special caster is absent"));
    if(CasterSide)Host.DrawHud(Frame,*Actor,{171,4});
    if(WithTarget)if(const auto* T=Target())Host.DrawHud(Frame,*T,{0,154});
    Backdrop=Frame;return true;
}
void FFd2DosSpecial::Sound(int32 Chunk,int32 Sub,int32 Channel)
{Audio.Add({FString(),Chunk,Sub,Channel,1,false});}
bool FFd2DosSpecial::Begin(fd2::Game& G,FFd2DosAssets& A,fd2::SourceRuntimeContext& S,const FFd2IndexedCanvas& Current,FFd2SpecialHost H)
{
    Reset();if(!InitializationError.IsEmpty())return Fail(InitializationError);
    if(!Accepts(G.State().pending))return Fail(TEXT("Not an original2A678/2AF55 caller"));
    Core=&G;Assets=&A;Source=&S;Host=MoveTemp(H);SourceTime=Host.Field.SourceSeconds;
    if(!Host.DrawHud||!Host.Field.DrawField||Host.SourcePaletteBase.Num()!=256)return Fail(TEXT("Special caller needs source HUD/field/base-palette owners"));
    BasePalette=Host.SourcePaletteBase;Palette=Current.PaletteColors();Frame=FieldStart=Current;
    Caster=G.State().pending.actor;Spell=G.State().pending.sourceId;Summon=Spell>=32;
    const auto* Actor=G.FindUnit(Caster);if(!Actor)return Fail(TEXT("Missing special caster"));
    IdleId=Actor->form.value*3;CastId=IdleId+(Summon?1:2);
    const auto* Cast=Sequences.Find(CastId);const auto* Idle=Sequences.Find(IdleId);
    if(!Cast||!Idle||Idle->Frames.IsEmpty()||Cast->Prefix<=0||Cast->Prefix>Cast->Frames.Num())return Fail(TEXT("Original special FIGANI prefix is unavailable"));
    CasterBackground=Platform=CellBackground(Actor->cell);
    if(!Check(Source->BeginSpecialCast()))return false;
    Host.Field.DrawField(Frame,EFd2FieldEffectDrawPart::Full,SourceTime);
    FieldStart=Frame;Palette=Frame.PaletteColors();
    uint32 Chapter=0;if(!Check(Source->ReadGlobal(0x3c03,4,Chapter)))return false;
    const auto& Defaults=Arr(Data->GetObjectField(TEXT("battle_layout")),TEXT("chapter_default_backgrounds"));
    if(Chapter>=static_cast<uint32>(Defaults.Num()))return Fail(TEXT("Original2E56D chapter background is unbound"));
    TargetBackground=static_cast<int32>(Defaults[Chapter]->AsNumber());
    const auto& Targets=G.State().pending.special.targets;
    for(auto It=Targets.rbegin();It!=Targets.rend();++It)if(const auto* T=G.FindUnit(*It))
        if(!fd2::IsFlying(*T)||TargetBackground==0)TargetBackground=CellBackground(T->cell);
    if(CasterBackground<0||TargetBackground<0)return Fail(TEXT("Special caller source tile background is unbound"));
    AudioChunk=Summon?91+Spell-32:Cast->AudioChunk;
    if(Summon)
    {
        if(!UiSequences.Contains(Spell+33)||UiSequences[Spell+33].Frames.Num()<2)return Fail(TEXT("Original summon animation is unavailable"));
        static const FColor Colors[4]={FColor(252,252,252),FColor(204,228,252),FColor(212,0,0),FColor(212,232,36)};
        SummonColor=Colors[Spell-32];
        const auto Config=Data->GetObjectField(TEXT("spell_fx"));
        FlashColor=FColor(static_cast<uint8>(Arr(Config,TEXT("dac_red"))[Spell]->AsNumber())<<2,
            static_cast<uint8>(Arr(Config,TEXT("dac_green"))[Spell]->AsNumber())<<2,static_cast<uint8>(Arr(Config,TEXT("dac_blue"))[Spell]->AsNumber())<<2,255);
        const auto* Bg=Assets->Image(FString::Printf(TEXT("backgrounds/%d"),CasterBackground));const auto* P=Assets->Image(FString::Printf(TEXT("platforms/%d"),Platform));
        if(!Bg||!P)return Fail(TEXT("Missing summon BG/TAI"));
        const int32 Base=Spell==32||Spell==33?19:15;const auto& Tables=Arr(Data->GetObjectField(TEXT("field_compositor")),TEXT("lookup_tables"));
        for(int32 I=0;I<4;++I)
        {
            if(!Tables.IsValidIndex(Base+I))return Fail(TEXT("Missing summon prefix color table"));
            const auto& Lut=Arr(Tables[Base+I]->AsObject(),TEXT("indices"));if(Lut.Num()!=256)return Fail(TEXT("Invalid summon prefix color table"));
            auto B=*Bg,Ground=*P;for(auto& C:B.Indices)C=static_cast<uint8>(Lut[C]->AsNumber());for(auto& C:Ground.Indices)C=static_cast<uint8>(Lut[C]->AsNumber());
            BackgroundVariants.Add(MoveTemp(B));PlatformVariants.Add(MoveTemp(Ground));
        }
    }
    return SetStage(EStage::EntryFade);
}
void FFd2DosSpecial::SetFade(int32 Level)
{
    Palette=BasePalette;for(auto& C:Palette)
    {C.R=FMath::Max(0,(C.R>>2)-Level)<<2;C.G=FMath::Max(0,(C.G>>2)-Level)<<2;C.B=FMath::Max(0,(C.B>>2)-Level)<<2;}
    Frame.SetPalette(Palette);++PaletteWrites;
}
void FFd2DosSpecial::SetSummonPalette(int32 Factor)
{
    for(int32 I=0;I<255;++I)
    {
        auto& C=Palette[I];const auto& B=BasePalette[I];
        C.R=((SummonColor.R>>2)+(((B.R>>2)-(SummonColor.R>>2))*Factor)/40)<<2;
        C.G=((SummonColor.G>>2)+(((B.G>>2)-(SummonColor.G>>2))*Factor)/40)<<2;
        C.B=((SummonColor.B>>2)+(((B.B>>2)-(SummonColor.B>>2))*Factor)/40)<<2;
    }
    Frame.SetPalette(Palette);++PaletteWrites;
}
bool FFd2DosSpecial::DrawEntry()
{
    //2C0F0 argument0 includes otherIdle; it does not mean Enemy. These
    // player callers enter from positive X, with TAI moving with caster.
    for(int32 Step=8;Step>=0;--Step)
    {
        Frame.Clear();Frame.SetPalette(Palette);
        if(!DrawImage(FString::Printf(TEXT("backgrounds/%d"),Spell==28?TargetBackground:CasterBackground),0,50))return false;
        Host.DrawHud(Frame,*Core->FindUnit(Caster),{171,4});
        if(Spell==28&&Target())Host.DrawHud(Frame,*Target(),{0,154});
        if(Spell==28&&Target()&&!DrawSequence(Target()->form.value*3,0))return false;
        if(!DrawImage(FString::Printf(TEXT("platforms/%d"),Platform),164+10*Step,157,640)||!DrawSequence(IdleId,0,10*Step))return false;
        SetFade(Step*6);++EntryCopies;
    }
    return true;
}
void FFd2DosSpecial::StepIdle(bool CastTiming)
{
    const auto* T=Target();const auto* S=T?Sequences.Find(T->form.value*3):nullptr;
    if(!S||!S->Frames.IsValidIndex(IdleFrame))return;
    IdleTicks=(IdleTicks+1)&255;
    if(CastTiming?IdleTicks==S->Frames[IdleFrame].Latency:IdleTicks>=S->Frames[IdleFrame].Latency)
    {IdleTicks=0;IdleFrame=(IdleFrame+1)%S->Frames.Num();}
}
bool FFd2DosSpecial::EnterCastFrame()
{
    FrameEntered=true;Subtick=0;++PrefixFrames;const auto& F=Sequences[CastId].Frames[Index];
    if(!Summon&&Spell!=31&&F.Sound)Sound(AudioChunk,F.Sound);
    if(F.Hit==1)
    {
        if(!Check(Core->CommitSpecialCastCost()))return false;
        const auto& Paid=Core->State().pending.special;auto Cost=MakeShared<FJsonObject>();
        Cost->SetNumberField(TEXT("ordinal"),Paid.costMarkers);
        Cost->SetNumberField(TEXT("mp_before"),Paid.costMpBefore);Cost->SetNumberField(TEXT("mp_after"),Paid.costMpAfter);
        CostReceipts.Add(MakeShared<FJsonValueObject>(Cost));
        if(Summon){FlashTicks=6;Shade=0;Sound(AudioChunk,0);}
    }
    return DrawCastTick();
}
bool FFd2DosSpecial::DrawCastTick()
{
    const auto& F=Sequences[CastId].Frames[Index];TickElapsed=0.;FlashRestored=false;
    if(F.Latency==0){Remaining=0.;return true;}
    if(!BuildBackdrop(Spell==28,Spell==28))return false;
    //2E8EB player order is caster, then other idle; prefix scratch is320.
    if(!DrawSequence(CastId,Index,0,-1,320))return false;
    if(Spell==28&&Target()&&!DrawSequence(Target()->form.value*3,IdleFrame,0,-1,320))return false;
    FlashActive=Summon&&FlashTicks>0;
    if(FlashActive){Palette[0]=FlashColor;Frame.SetPalette(Palette);++PaletteWrites;}
    Remaining=FlashActive?(FMath::FloorToDouble((SourceTime+.030)/Bios+1.e-9)+1)*Bios-SourceTime:BiosWait(1);
    return true;
}
bool FFd2DosSpecial::BeginBladeTarget()
{
    const auto* T=Target();if(!T)return Fail(TEXT("Original blade target list ended early"));LastTarget=T->slot.value;
    if(Spell!=28)TargetPanCopies+=20; //2CC1C folds20 unpaced copies into its final target backdrop.
    IdleFrame=IdleTicks=0;
    if(!Check(Core->PrepareBladeTarget()))return false;
    const auto& Prepared=Core->State().pending.special;
    CurrentReceipt=MakeShared<FJsonObject>();
    CurrentReceipt->SetNumberField(TEXT("target"),T->slot.value);
    CurrentReceipt->SetNumberField(TEXT("target_ordinal"),Prepared.targetIndex);
    CurrentReceipt->SetNumberField(TEXT("hp_before"),T->hp);CurrentReceipt->SetNumberField(TEXT("hp_after"),T->hp);
    CurrentReceipt->SetBoolField(TEXT("miss"),false); // Original blade callers do not make a hit/miss roll.
    CurrentReceipt->SetBoolField(TEXT("complete"),false);CurrentReceipt->SetArrayField(TEXT("hits"),{});
    TargetReceipts.Add(MakeShared<FJsonValueObject>(CurrentReceipt));
    Index=Sequences[CastId].Prefix;FrameEntered=false;Stage=EStage::Blade;
    if(Index>=Sequences[CastId].Frames.Num())
    {
        if(!FinishBladeTarget())return false;
        return Core->State().pending.special.stage==fd2::SpecialCastStage::AwaitingReturn?SetStage(EStage::BladeHold):BeginBladeTarget();
    }
    return EnterBladeFrame();
}
bool FFd2DosSpecial::FinishBladeTarget()
{
    const auto* T=Target();
    if(!T||!CurrentReceipt)return Fail(TEXT("Original blade result has no target receipt"));
    const auto Hp=T->hp;
    if(!Check(Core->CompleteBladeTarget()))return false;
    CurrentReceipt->SetNumberField(TEXT("hp_after"),Hp);CurrentReceipt->SetBoolField(TEXT("complete"),true);
    CurrentReceipt.Reset();
    bBladeResultsReady=Core->State().pending.special.stage==fd2::SpecialCastStage::AwaitingReturn;
    return true;
}
bool FFd2DosSpecial::EnterBladeFrame()
{
    FrameEntered=true;Subtick=0;Tint=-1;++SuffixFrames;const auto& F=Sequences[CastId].Frames[Index];
    if(F.Sound)Sound(AudioChunk,F.Sound);
    if(F.Hit==1)
    {
        if(!Check(Core->AdvanceBladeHit()))return false;++HitMarkers;Shake=5;Tint=0x21;
        if(!CurrentReceipt||!Target())return Fail(TEXT("Original blade hit has no target receipt"));
        const auto& Blade=Core->State().pending.special.blade;auto Hit=MakeShared<FJsonObject>();
        Hit->SetNumberField(TEXT("ordinal"),Blade.hitOrdinal);Hit->SetNumberField(TEXT("hp"),Target()->hp);
        Hit->SetNumberField(TEXT("raw_damage"),Blade.rawDamage);Hit->SetNumberField(TEXT("display_damage"),Blade.displayDamage);
        auto Hits=CurrentReceipt->GetArrayField(TEXT("hits"));Hits.Add(MakeShared<FJsonValueObject>(Hit));
        CurrentReceipt->SetArrayField(TEXT("hits"),Hits);CurrentReceipt->SetNumberField(TEXT("hp_after"),Target()->hp);
    }
    return DrawBladeTick();
}
bool FFd2DosSpecial::DrawBladeTick()
{
    const auto& F=Sequences[CastId].Frames[Index];if(F.Latency==0){Remaining=0.;return true;}
    if(!BuildBackdrop(true,true))return false;
    static const int32 ShakeX[6]={0,4,9,14,18,14};
    const auto* T=Target();if(!T||!DrawSequence(T->form.value*3,IdleFrame,-ShakeX[Shake],Tint)||!DrawSequence(CastId,Index))return false;
    Remaining=BiosWait(1);return true;
}
bool FFd2DosSpecial::DrawSummon(int32 FrameIndex,int32 Offset,int32 Stride)
{
    const auto& S=UiSequences[Spell+33];if(!S.Frames.IsValidIndex(FrameIndex))return Fail(TEXT("Invalid original summon frame"));
    const auto& F=S.Frames[FrameIndex];return DrawImage(F.Image,F.X+Offset,F.Y,Stride);
}
bool FFd2DosSpecial::ReturnField(bool Summoned)
{
    Frame.Clear();Frame.SetPalette(Palette);Host.Field.DrawField(Frame,EFd2FieldEffectDrawPart::Full,SourceTime);Palette=Frame.PaletteColors();
    if(Summoned)return SetStage(EStage::SummonReturn);
    return SetStage(EStage::FieldFade);
}
bool FFd2DosSpecial::SetStage(EStage Next)
{
    Stage=Next;Index=0;TickElapsed=0.;FrameEntered=false;FlashActive=false;
    switch(Stage)
    {
    case EStage::EntryFade:Frame=FieldStart;SetFade(0);Remaining=.002;break;
    case EStage::Cast:return EnterCastFrame();
    case EStage::BladeHold:Audio.Add({FString(),AudioChunk,-1,0,1,true});Remaining=BiosWait(6);break;
    case EStage::ExitFade:SetFade(0);Remaining=.002;break;
    case EStage::FieldFade:SetFade(64);Remaining=.002;break;
    case EStage::SummonHold:Remaining=BiosWait(6);break;
    case EStage::CasterOut:
        Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSequence(IdleId,0))return false;Remaining=BiosWait(1);break;
    case EStage::SummonIn:
        Index=8;Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSummon(0,Index*30,640))return false;Remaining=BiosWait(1);break;
    case EStage::SummonFrames:
        if(Spell==33||Spell==34){Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSummon(0))return false;Backdrop=Frame;}
        Index=1;Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSummon(Index))return false;
        if(Spell==32||Spell==35)Sound(AudioChunk,2,1);Remaining=BiosWait(2);break;
    case EStage::SummonCycle:
        Frame=Backdrop;Frame.SetPalette(Palette);Sound(AudioChunk,1);if(!DrawSummon(UiSequences[Spell+33].Frames.Num()-2))return false;Remaining=BiosWait(2);break;
    case EStage::SummonReturn:SetSummonPalette(0);Remaining=.006;break;
    case EStage::Tail:
        Audio.Add({FString(),AudioChunk,-1,0,1,true});Host.Field.SourceSeconds=SourceTime;
        if(!Tail.Begin(*Core,*Assets,*Source,fd2::FieldEffectCaller::SummonTail,Frame,Host.Field))return Fail(Tail.Error());
        Tail.Render(Frame);Remaining=0.;break;
    default:break;
    }
    return true;
}
bool FFd2DosSpecial::FinishWait()
{
    switch(Stage)
    {
    case EStage::EntryFade:
        if(++Index<64){SetFade(Index);Remaining=.002;return true;}
        if(!DrawEntry())return false;return SetStage(EStage::Cast);
    case EStage::Cast:
    {
        const auto& Cast=Sequences[CastId];const auto& F=Cast.Frames[Index];
        if(F.Latency>0){if(FlashTicks>0)--FlashTicks;if(Spell==28)StepIdle(true);}
        if(++Subtick<F.Latency)return DrawCastTick();
        if(++Index<Cast.Prefix)return EnterCastFrame();
        if(!Check(Core->CompleteSpecialCastCasting()))return false;
        if(Summon)return SetStage(EStage::SummonHold);
        return BeginBladeTarget();
    }
    case EStage::Blade:
    {
        const auto& S=Sequences[CastId];const auto& F=S.Frames[Index];
        if(F.Latency>0){Shake=FMath::Max(0,Shake-1);Tint=-1;StepIdle(false);}
        if(++Subtick<F.Latency)return DrawBladeTick();
        if(++Index<S.Frames.Num())return EnterBladeFrame();
        if(!FinishBladeTarget())return false;
        return Core->State().pending.special.stage==fd2::SpecialCastStage::AwaitingReturn?SetStage(EStage::BladeHold):BeginBladeTarget();
    }
    case EStage::BladeHold:return SetStage(EStage::ExitFade);
    case EStage::ExitFade:
        if(++Index<64){SetFade(Index);Remaining=.002;return true;}return ReturnField(false);
    case EStage::FieldFade:
        if(++Index<65){SetFade(64-Index);Remaining=.002;return true;}
        if(!Check(Source->CompleteSpecialCast()))return false;Stage=EStage::Idle;return true;
    case EStage::SummonHold:return SetStage(EStage::CasterOut);
    case EStage::CasterOut:
        if(++Index>=8)return SetStage(EStage::SummonIn);
        Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSequence(IdleId,0,Index*20))return false;Remaining=BiosWait(1);return true;
    case EStage::SummonIn:
        if(--Index<0)return SetStage(EStage::SummonFrames);
        Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSummon(0,Index*30,640))return false;Remaining=BiosWait(1);return true;
    case EStage::SummonFrames:
        if(++Index>=UiSequences[Spell+33].Frames.Num())
        {if(Spell==32||Spell==35)return SetStage(EStage::SummonCycle);SetSummonPalette(0);return ReturnField(true);}
        Frame=Backdrop;Frame.SetPalette(Palette);if(!DrawSummon(Index))return false;
        if((Spell==33&&Index==6)||(Spell==34&&Index==2))Sound(AudioChunk,1);Remaining=BiosWait(2);return true;
    case EStage::SummonCycle:
        SetSummonPalette(40-4*Index);
        if(++Index>=11){SetSummonPalette(0);return ReturnField(true);}
        Frame=Backdrop;Frame.SetPalette(Palette);if(!(Index&1))Sound(AudioChunk,1);
        if(!DrawSummon(UiSequences[Spell+33].Frames.Num()-2+(Index&1)))return false;Remaining=BiosWait(2);return true;
    case EStage::SummonReturn:
        if(++Index<=40){SetSummonPalette(Index);Remaining=.006;return true;}return SetStage(EStage::Tail);
    default:return true;
    }
}
bool FFd2DosSpecial::Advance(double Seconds)
{
    if(!Active()||!LastError.IsEmpty())return false;double Budget=FMath::Max(0.,Seconds);
    for(int32 Guard=0;Guard<8192&&Active();++Guard)
    {
        if(Stage==EStage::Tail)
        {
            if(!bSummonResultsReady)
            {
                Tail.Advance(Budget);const double TailTime=Tail.Diagnostics()->GetNumberField(TEXT("source_seconds"));
                Elapsed+=FMath::Max(0.,TailTime-SourceTime);SourceTime=TailTime;Tail.Render(Frame);Audio.Append(Tail.DrainAudio());
                if(!Tail.Error().IsEmpty())return Fail(Tail.Error());
                if(!Tail.Active())
                {
                    if(Host.bYieldAtSummonResults){bSummonResultsReady=true;SummonExitElapsed=0.;return true;}
                    if(!Check(Source->CompleteSpecialCast()))return false;
                    Stage=EStage::Idle;
                }
                return true;
            }
            if(Budget<=1.e-9)return true;
            SummonExitElapsed+=Budget;
            if(SummonExitElapsed>=.128)
            {
                if(!Check(Source->CompleteSpecialCast()))return false;
                bSummonResultsReady=false;SummonExitElapsed=0.;Stage=EStage::Idle;
            }
            return true;
        }
        const double Used=FMath::Min(Budget,FMath::Max(0.,Remaining));Remaining-=Used;Budget-=Used;SourceTime+=Used;Elapsed+=Used;TickElapsed+=Used;
        if(FlashActive&&!FlashRestored&&TickElapsed>=.030-1.e-9)
        {FlashRestored=true;FlashActive=false;Palette[0]=FColor::Black;Frame.SetPalette(Palette);++PaletteWrites;}
        if(Remaining>1.e-9)return true;
        if(!FinishWait())return false;
        // Yield only at the original boundary. No recast, target preparation,
        // cost payment or hit marker is added by the presentation consumer.
        if(Host.bYieldAtBladeResults&&Stage==EStage::BladeHold)return true;
        if(Budget<=1.e-9&&Remaining>1.e-9)return true;
    }
    return true;
}
TArray<FFd2SourceAudioCue> FFd2DosSpecial::DrainAudio(){auto Out=MoveTemp(Audio);Audio.Empty();return Out;}
TSharedRef<FJsonObject> FFd2DosSpecial::BattlePresentation() const
{
    // The external director consumes the same shape as an ordinary spell,
    // while all special-caller execution remains owned by this interpreter.
    auto O=MakeShared<FJsonObject>();const bool Visible=BladeVisible()||SummonVisible();
    const bool ResultsReady=Summon?bSummonResultsReady:bBladeResultsReady;
    const int32 Transition=!Visible?0:Stage==EStage::EntryFade?1:ResultsReady?4:2;
    const double FadeElapsed=Stage==EStage::EntryFade||Stage==EStage::ExitFade?Index*.002:
        Stage==EStage::FieldFade?.128:Summon&&bSummonResultsReady?SummonExitElapsed:0.;
    O->SetBoolField(TEXT("visible"),Visible);
    O->SetStringField(TEXT("source_consumer"),Summon?TEXT("original_summon"):TEXT("original_blade"));
    O->SetNumberField(TEXT("transition_stage"),Transition);O->SetNumberField(TEXT("transition_elapsed"),FadeElapsed);
    O->SetNumberField(TEXT("actor_slot"),Caster.value);
    O->SetNumberField(TEXT("partner_slot"),Core&&!Core->State().pending.special.targets.empty()?Core->State().pending.special.targets.front().value:-1);
    O->SetNumberField(TEXT("physical_serial"),-1);O->SetNumberField(TEXT("hit_commits"),HitMarkers);
    O->SetObjectField(TEXT("spell_presentation"),Diagnostics());return O;
}
TSharedRef<FJsonObject> FFd2DosSpecial::Diagnostics() const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),Active());O->SetStringField(TEXT("error"),LastError);
    O->SetNumberField(TEXT("spell_id"),Spell);O->SetNumberField(TEXT("stage"),static_cast<int32>(Stage));O->SetNumberField(TEXT("frame"),Index);
    O->SetNumberField(TEXT("source_seconds"),SourceTime);O->SetNumberField(TEXT("elapsed_seconds"),Elapsed);
    O->SetNumberField(TEXT("prefix_frames"),PrefixFrames);O->SetNumberField(TEXT("suffix_frames"),SuffixFrames);O->SetNumberField(TEXT("hit_markers"),HitMarkers);
    O->SetBoolField(TEXT("blade_results_ready"),bBladeResultsReady);
    O->SetBoolField(TEXT("summon_results_ready"),bSummonResultsReady);
    O->SetNumberField(TEXT("actor_slot"),Caster.value);
    O->SetArrayField(TEXT("target_receipts"),TargetReceipts);O->SetArrayField(TEXT("cost_receipts"),CostReceipts);
    O->SetNumberField(TEXT("entry_copies"),EntryCopies);O->SetNumberField(TEXT("target_pan_copies"),TargetPanCopies);O->SetNumberField(TEXT("palette_writes"),PaletteWrites);
    O->SetNumberField(TEXT("last_target"),LastTarget);O->SetObjectField(TEXT("summon_tail"),Tail.Diagnostics());return O;
}
