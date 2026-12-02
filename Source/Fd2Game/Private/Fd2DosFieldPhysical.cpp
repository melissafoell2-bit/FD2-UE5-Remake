#include "Fd2DosFieldPhysical.h"
#include "Fd2SourceRuntime.h"

bool FFd2DosFieldPhysical::Initialize(const TSharedPtr<FJsonObject>& Data,FString& Error)
{
    Reset();Styles.Empty();InitializationError.Empty();
    const TSharedPtr<FJsonObject>* Binding=nullptr;
    if(!Data||!Data->TryGetObjectField(TEXT("field_physical"),Binding))
    {InitializationError=Error=TEXT("Missing original4BFC5 physical field bindings");return false;}
    for(const auto& Value:(*Binding)->GetArrayField(TEXT("weapon_styles")))
    {
        const auto Row=Value->AsObject();TArray<FImpact> Frames;
        for(const auto& V:Row->GetArrayField(TEXT("frames")))
        {const auto F=V->AsObject();Frames.Add({F->GetStringField(TEXT("image_key")),F->GetIntegerField(TEXT("audio_sub"))});}
        Styles.Add(Row->GetIntegerField(TEXT("weapon_type")),MoveTemp(Frames));
    }
    if(Styles.IsEmpty()){InitializationError=Error=TEXT("Empty source weapon field effect table");return false;}
    return true;
}
void FFd2DosFieldPhysical::Reset()
{
    Core=nullptr;Source=nullptr;Assets=nullptr;Host={};Stage=EStage::Idle;Panels.Empty();Audio.Empty();LastError.Empty();
    Caller=Defender=LastSeriesActor=fd2::RuntimeSlot();CounterPanel=PoisonPalette=false;
    Index=BarLength=BarEnd=PanelFrames=ImpactFrames=BarFrames=Strikes=PaletteFlashes=0;Remaining=Elapsed=SourceTime=0.;
}
bool FFd2DosFieldPhysical::Check(fd2::CommandResult R)
{if(!R.ok)LastError=UTF8_TO_TCHAR(R.message.c_str());return R.ok;}
bool FFd2DosFieldPhysical::Image(const FString& Key,FIntPoint Position)
{
    const auto* Im=Assets->Image(Key);
    if(!Im){LastError=TEXT("Missing original physical field image: ")+Key;return false;}
    Frame.Blit(*Im,Position.X,Position.Y);return true;
}
FIntPoint FFd2DosFieldPhysical::PanelPosition(const fd2::Unit& U,FIntPoint Camera)
{
    // Literal1C372 arithmetic; asymmetrical86/88 adjustments are original.
    FIntPoint P(4+(U.cell.x-Camera.X/24)*24,(U.cell.y-Camera.Y/24)*24);
    if(U.facing<2)
    {P.Y=P.Y-18>=0?P.Y-18:P.Y+5;P.X+=P.X+108<=319?28:-86;}
    else
    {P.Y+=P.Y+37<=199?22:5;P.X+=P.X-86<0?28:-88;}
    return P;
}
bool FFd2DosFieldPhysical::DrawBar(FFd2IndexedCanvas& C,FFd2DosAssets& Catalog,FIntPoint P,int32 Length)
{
    // Original1BE81 accepts the caller's length unchanged, including zero.
    const auto Blit=[&](int32 Id,int32 X)
    {const auto* Im=Catalog.Image(FString::Printf(TEXT("ui/005/%03d"),Id));if(!Im)return false;C.Blit(*Im,P.X+X,P.Y);return true;};
    int32 X=0;
    if(Length>0)
    {
        if(!Blit(23,0))return false;
        for(X=1;X<Length;++X)if(!Blit(24,X))return false;
        if(!Blit(25,X))return false;
        if(Length>=70)return true;
        ++X;
    }
    const int32 End=Length>0?70:69;
    for(;X<End;++X)if(!Blit(29,X))return false;
    return Blit(30,X);
}
bool FFd2DosFieldPhysical::Begin(fd2::Game& G,FFd2DosAssets& A,fd2::SourceRuntimeContext& S,
    const FFd2IndexedCanvas& Current,FFd2FieldEffectHost H)
{
    if(Active()){LastError=TEXT("A physical field consumer is already active");return false;}
    Reset();if(!InitializationError.IsEmpty()){LastError=InitializationError;return false;}
    Core=&G;Assets=&A;Source=&S;Host=MoveTemp(H);Frame=Current;SourceTime=Host.SourceSeconds;
    if(!Host.DrawField||!Host.ReadSlowPhase){LastError=TEXT("Physical field requires original draw/clock owner");return false;}
    if(!Check(Source->BeginFieldPhysical()))return false;
    const auto& P=Core->State().pending;Caller=P.actor;Defender=P.steps[P.cursor].target;
    for(const auto& Step:P.steps)if(Step.kind==fd2::StepKind::Counter)CounterPanel=true;
    if(!Check(Source->FacePhysicalUnit(Caller,Defender))||!Check(Source->BindGlobal(0x1a83,4,0)))return false;
    Host.DrawField(Frame,EFd2FieldEffectDrawPart::Full,SourceTime); //12C58 before counter facing
    if(!Check(Source->BindGlobal(0x1a83,4,1)))return false;
    if(CounterPanel&&!Check(Source->FacePhysicalUnit(Defender,Caller)))return false;
    Panels.Add(Defender.value,PanelPosition(*Core->FindUnit(Defender),Host.CameraPixels));
    if(CounterPanel)Panels.Add(Caller.value,PanelPosition(*Core->FindUnit(Caller),Host.CameraPixels));
    PanelBackground=Frame;Stage=EStage::Panels;Index=0;Remaining=.025;return DrawPanelFrame();
}
bool FFd2DosFieldPhysical::DrawPanelFrame()
{
    Frame=PanelBackground;
    if(!Image(FString::Printf(TEXT("ui/006/%03d"),39+Index),Panels[Defender.value]))return false;
    if(CounterPanel&&!Image(FString::Printf(TEXT("ui/006/%03d"),39+Index),Panels[Caller.value]))return false;
    ++PanelFrames;return true;
}
bool FFd2DosFieldPhysical::DrawInitialBars()
{
    for(const auto Slot:{Defender,Caller})if(Panels.Contains(Slot.value))
    {
        const auto* U=Core->FindUnit(Slot);if(!U||U->maxHp<=0){LastError=TEXT("Invalid original physical HP denominator");return false;}
        if(U->hp>0&&!DrawBar(Frame,*Assets,Panels[Slot.value]+FIntPoint(7,6),U->hp*69/U->maxHp+1))
        {LastError=TEXT("Missing1BE81 original bar strip");return false;}
    }
    return true;
}
bool FFd2DosFieldPhysical::BeginNextStrike()
{
    const auto& P=Core->State().pending;
    if(P.fieldPhysical.stage==fd2::FieldPhysicalStage::Complete)
    {
        if(!Check(Source->ResetPhysicalFacings()))return false;
        Stage=EStage::FinalResetWait;Remaining=.020;return true;
    }
    const auto Actor=P.steps[P.cursor].actor;
    if(LastSeriesActor.Valid()&&Actor!=LastSeriesActor)
    {
        //12D24/12D33, followed by1BD59: pure F636/FEF1 and final panels.
        if(!Check(Source->FacePhysicalUnit(Caller,Defender))||!Check(Source->FacePhysicalUnit(Defender,Caller)))return false;
        Host.DrawField(Frame,EFd2FieldEffectDrawPart::TerrainOnly,SourceTime);
        Host.DrawField(Frame,EFd2FieldEffectDrawPart::UnitsAndForeground,SourceTime);
        if(!Image(TEXT("ui/006/048"),Panels[Defender.value])||!Image(TEXT("ui/006/048"),Panels[Caller.value])||!DrawInitialBars())return false;
    }
    LastSeriesActor=Actor;return AdvanceRule();
}
bool FFd2DosFieldPhysical::AdvanceRule()
{
    if(!Check(Source->AdvanceFieldPhysicalRule()))return false;
    const auto& F=Core->State().pending.fieldPhysical;
    if(F.stage==fd2::FieldPhysicalStage::PoisonFlash||F.stage==fd2::FieldPhysicalStage::CriticalFlash)
    {
        PoisonPalette=F.stage==fd2::FieldPhysicalStage::PoisonFlash;
        Stage=EStage::Palette;Index=0;Remaining=.020;SetFlash(true);return true;
    }
    if(F.stage!=fd2::FieldPhysicalStage::Impact){LastError=TEXT("Unexpected source physical presentation boundary");return false;}
    if(!Styles.Contains(F.weaponStyle)){LastError=FString::Printf(TEXT("Unbound original weapon type%d"),F.weaponStyle);return false;}
    ++Strikes;Index=0;Stage=EStage::Impact;
    if(Styles[F.weaponStyle].IsEmpty()){Remaining=0.;return true;}
    Remaining=.080;return DrawImpact();
}
void FFd2DosFieldPhysical::SetFlash(bool On)
{
    if(On)
    {
        TArray<FColor> Color;Color.Init(PoisonPalette?FColor(4,128,0,255):FColor(252,252,252,255),256);
        Frame.SetPalette(Color);++PaletteFlashes;
    }
    else if(const auto* Palette=Assets->Palette(TEXT("master")))Frame.SetPalette(*Palette);
}
bool FFd2DosFieldPhysical::DrawTargetIcon(bool Solid)
{
    const auto* U=Core->FindUnit(Core->State().pending.fieldPhysical.target);
    if(!U){LastError=TEXT("Original physical target disappeared");return false;}
    const int32 Cx=Host.CameraPixels.X/24,Cy=Host.CameraPixels.Y/24;
    if(U->cell.x<Cx-1||U->cell.x>Cx+13||U->cell.y<Cy-1||U->cell.y>Cy+9)return true;
    uint32 Move=0,Phase=0;
    const uint32 Base=fd2::SourceRuntimeContext::UnitBuffer+U->slot.value*80;
    if(Source->ReadMemory(Base+4,1,Move)!=fd2::VmMemoryResult::Handled)
    {LastError=TEXT("Original physical sprite step byte is unmapped");return false;}
    if(!Check(Source->ReadGlobal(Move?0x3c07:0x3c0b,4,Phase)))return false;
    if(Phase==3)Phase=1;
    const int32 Form=Host.SourceIconResource?Host.SourceIconResource(U->slot.value):U->form.value;
    const auto* Im=Form>=0?Assets->Image(FString::Printf(TEXT("icons/%04d"),Form*12+U->facing*3+Phase)):nullptr;
    if(!Im){LastError=TEXT("Original physical target icon cache is unresolved");return false;}
    FIntPoint P(4+(U->cell.x-Cx)*24,4+(U->cell.y-Cy)*24-6);
    if(U->facing==0)P.Y+=Move*4;else if(U->facing==1)P.X-=Move*4;else if(U->facing==2)P.Y-=Move*4;else P.X+=Move*4;
    //1B15E mode2 passes stride320 to4B86F; actual ABI consumes low byte64.
    Frame.Blit(*Im,P.X,P.Y,false,false,Solid?64:-1);return true;
}
bool FFd2DosFieldPhysical::DrawImpact()
{
    const auto& F=Core->State().pending.fieldPhysical;const auto& Impact=Styles[F.weaponStyle][Index];
    if(F.result.hit&&(Index==0||Index==1)&&!DrawTargetIcon(Index==0))return false;
    const auto* Target=Core->FindUnit(F.target);if(!Target){LastError=TEXT("Missing physical impact target");return false;}
    BeforeOverlay=Frame;
    if(!Image(Impact.Image,FIntPoint(4+(Target->cell.x-Host.CameraPixels.X/24)*24,(Target->cell.y-Host.CameraPixels.Y/24)*24)))return false;
    if(Impact.Sound!=255)Audio.Add({FString(),64,F.result.hit?Impact.Sound:4,0,1,false});
    ++ImpactFrames;return true;
}
bool FFd2DosFieldPhysical::FinishStage()
{
    switch(Stage)
    {
    case EStage::Panels:
        if(++Index<10){Remaining=.025;return DrawPanelFrame();}
        if(!DrawInitialBars()||!Check(Source->ResetPhysicalFacings()))return false;
        Stage=EStage::FaceResetWait;Remaining=.020;return true;
    case EStage::FaceResetWait:return BeginNextStrike();
    case EStage::Palette:
        if(++Index<3){SetFlash(Index==2);Remaining=Index==1?.040:.020;return true;}
        SetFlash(false);return AdvanceRule();
    case EStage::Impact:
    {
        const auto& F=Core->State().pending.fieldPhysical;const auto& Effect=Styles[F.weaponStyle];
        if(!Effect.IsEmpty())Frame=BeforeOverlay; //135B9 restores the exact overlay's saved background.
        if(++Index<Effect.Num()){Remaining=.080;return DrawImpact();}
        if(F.maxHp<=0){LastError=TEXT("Invalid source physical bar HP divisor");return false;}
        BarLength=F.initialHp*70/F.maxHp;BarEnd=F.finalHp*69/F.maxHp+1;Stage=EStage::Bar;
        if(BarLength<BarEnd){Remaining=0.;return true;}
        if(!DrawBar(Frame,*Assets,Panels[F.target.value]+FIntPoint(7,6),BarLength)){LastError=TEXT("Missing original bar image");return false;}
        ++BarFrames;Remaining=.008;return true;
    }
    case EStage::Bar:
    {
        const auto& F=Core->State().pending.fieldPhysical;
        if(--BarLength>=BarEnd)
        {
            if(!DrawBar(Frame,*Assets,Panels[F.target.value]+FIntPoint(7,6),BarLength)){LastError=TEXT("Missing original bar image");return false;}
            ++BarFrames;Remaining=.008;return true;
        }
        if(!Check(Source->CompleteFieldPhysicalStrike()))return false;
        return BeginNextStrike();
    }
    case EStage::FinalResetWait:Stage=EStage::Idle;return true;
    default:return true;
    }
}
bool FFd2DosFieldPhysical::Advance(double Seconds)
{
    if(!Active()||!LastError.IsEmpty())return false;
    double Left=FMath::Max(0.,Seconds);
    for(int32 Guard=0;Guard<4096&&Active();++Guard)
    {
        const double Used=FMath::Min(Left,Remaining);Left-=Used;Remaining-=Used;Elapsed+=Used;SourceTime+=Used;
        if(Remaining>1.e-9)return true;
        Remaining=0.;if(!FinishStage())return false;
    }
    return LastError.IsEmpty();
}
TArray<FFd2SourceAudioCue> FFd2DosFieldPhysical::DrainAudio(){auto Result=MoveTemp(Audio);Audio.Empty();return Result;}
TSharedRef<FJsonObject> FFd2DosFieldPhysical::Diagnostics() const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),Active());O->SetStringField(TEXT("error"),LastError);
    O->SetNumberField(TEXT("stage"),static_cast<int32>(Stage));O->SetNumberField(TEXT("elapsed_seconds"),Elapsed);
    O->SetNumberField(TEXT("panel_frames"),PanelFrames);O->SetNumberField(TEXT("impact_frames"),ImpactFrames);
    O->SetNumberField(TEXT("bar_frames"),BarFrames);O->SetNumberField(TEXT("strikes"),Strikes);O->SetNumberField(TEXT("palette_flashes"),PaletteFlashes);
    O->SetNumberField(TEXT("bar_length"),BarLength);O->SetNumberField(TEXT("bar_end"),BarEnd);return O;
}
