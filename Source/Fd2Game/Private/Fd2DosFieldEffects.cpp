#include "Fd2DosFieldEffects.h"
#include "Fd2SourceRuntime.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include <cmath>

namespace
{
constexpr double BiosTick=65536.0/1193182.0;
int32 N(const TSharedPtr<FJsonObject>& O,const TCHAR* Key,int32 Default=0)
{ double V=0.;return O && O->TryGetNumberField(Key,V)?static_cast<int32>(V):Default; }
FFd2SourceAudioCue ReadCue(const TSharedPtr<FJsonObject>& O)
{
    FFd2SourceAudioCue Cue;O->TryGetStringField(TEXT("audio_key"),Cue.Key);
    Cue.Chunk=N(O,TEXT("chunk"),-1);Cue.Sub=N(O,TEXT("sub"));Cue.Channel=N(O,TEXT("channel"),1);return Cue;
}
void Clip(FFd2IndexedCanvas& C)
{ C.Rect(0,0,320,4,0,true);C.Rect(0,196,320,4,0,true);C.Rect(0,4,4,192,0,true);C.Rect(316,4,4,192,0,true); }
}

bool FFd2DosFieldEffects::SourceRipple(fd2::ScriptVm& Vm,FFd2DosAssets& Assets,FIntPoint ActorCell,FIntPoint CameraCell,
                                      int32 Radius,int32 RadiusStep,FFd2IndexedCanvas& Frame,
                                      const FFd2SourceRippleHost& Host,FString& Error)
{
    if(!Host.DrawField || !Host.CopyViewport || Radius<=0 || RadiusStep<0 || static_cast<int64>(Radius)+9ll*RadiusStep>32767)
    {Error=TEXT("Original1EFE2 has no valid synchronous field consumer");return false;}
    if(!FFd2DosSourceRaster::EnsureFieldBacking(Vm,Error))return false;
    TArray<const FFd2IndexedImage*> Tables;
    for(int32 I=0;I<10;++I)
    {
        const auto* Table=Assets.Image(FString::Printf(TEXT("ui/003/%03d"),I));
        if(!Table || Table->Indices.Num()!=256){Error=TEXT("Original1EFE2 FDOTHER3 lookup table is missing");return false;}
        Tables.Add(Table);
    }
    // Original1F037 malloc retains its real old payload. F636 only writes
    // terrain coverage; untouched pixels, including row193, retain knownness.
    uint32 FieldBase=0,Temporary=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,FieldBase,Error))return false;
    fd2::VmMemoryRegion Terrain;Terrain.address=FieldBase;Terrain.writable=true;
    if(fd2::SourceHeapVm::Present(Vm))
    {
        if(!FFd2DosSourceRaster::Allocate(Vm,FFd2DosSourceRaster::FieldBackingLength,Temporary,Error))return false;
        fd2::SourceHeapRegion Original;const auto R=fd2::SourceHeapVm::Snapshot(Vm,Temporary,FFd2DosSourceRaster::FieldBackingLength,Original);
        if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
        Terrain.bytes=std::move(Original.bytes);Terrain.initialized=std::move(Original.known);
    }
    else
    {
        // Legacy checkpoints lack this malloc history. These bytes carry no
        // initialized provenance and are never promoted by a transparent skip.
        Terrain.bytes.assign(FFd2DosSourceRaster::FieldBackingLength,0);
        Terrain.initialized.assign(FFd2DosSourceRaster::FieldBackingLength,0);
    }
    TArray<uint8> TemporaryBytes,TemporaryKnown;
    TemporaryBytes.Append(Terrain.bytes.data(),Terrain.bytes.size());TemporaryKnown.Append(Terrain.initialized.data(),Terrain.initialized.size());
    if(!Frame.BeginSourceSurface(TemporaryBytes,TemporaryKnown,456,336,0x8088-4-4*456))
    {Error=TEXT("Original1EFE2 temporary field scope is already active");return false;}
    const bool TerrainDrawn=Host.DrawField(Frame,EFd2FieldEffectDrawPart::TerrainOnly,Error);
    if(TerrainDrawn){Terrain.bytes.assign(Frame.Pixels().GetData(),Frame.Pixels().GetData()+Frame.Pixels().Num());
        Terrain.initialized.assign(Frame.SourceKnownMask().GetData(),Frame.SourceKnownMask().GetData()+Frame.SourceKnownMask().Num());}
    Frame.EndSourceSurface();
    if(!TerrainDrawn)return false;
    if(Temporary){const auto R=Vm.WriteMemoryKnown(Temporary,Terrain.bytes,Terrain.initialized);if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}}
    const int32 Cx=(ActorCell.X-CameraCell.X)*24+12,Cy=(ActorCell.Y-CameraCell.Y)*24+18;
    for(int32 I=0;I<10;++I,Radius+=RadiusStep)
    {
        if(!FFd2DosSourceRaster::RestoreFieldBacking(Vm,Terrain,Error) ||
           !FFd2DosSourceRaster::FieldEllipse(Vm,Cx,Cy,Radius,12,0,192,Tables[I]->Indices,Error) ||
           !FFd2DosSourceRaster::ImportFieldSurface(Vm,Frame,0,Error))return false;
        const bool Drawn=Host.DrawField(Frame,EFd2FieldEffectDrawPart::UnitsAndForeground,Error) &&
            FFd2DosSourceRaster::ExportFieldSurface(Vm,Frame,Error);
        Frame.EndSourceSurface();
        if(!Drawn || !FFd2DosSourceRaster::ReadFieldViewport(Vm,Frame,0,192,true,Error))return false;
        Host.CopyViewport(Frame,I); // original1F0CE, ten immediate VGA copies
    }
    if(Temporary && !FFd2DosSourceRaster::Release(Vm,Temporary,Error))return false; //1F0E1 before1F0EB
    if(!FFd2DosSourceRaster::ImportFieldSurface(Vm,Frame,0,Error))return false;
    const bool Drawn=Host.DrawField(Frame,EFd2FieldEffectDrawPart::Full,Error) &&
        FFd2DosSourceRaster::ExportFieldSurface(Vm,Frame,Error);
    Frame.EndSourceSurface();
    if(!Drawn || !FFd2DosSourceRaster::ReadFieldViewport(Vm,Frame,0,192,true,Error))return false;
    Host.CopyViewport(Frame,10); // final1F0EB F3F4(0), after its actual backed writes
    return true;
}

bool FFd2DosFieldEffects::Initialize(const TSharedPtr<FJsonObject>& InData,FString& Error)
{
    Reset();Data=InData;Styles.Empty();Lookups.Empty();BobY.Empty();RampColors.Empty();PreflashColors.Empty();InitializationError.Empty();
    QuakeOffsetX.Empty();QuakeOffsetY.Empty();QuakeScale.Empty();
    const TSharedPtr<FJsonObject>* O=nullptr;
    if(!Data || !Data->TryGetObjectField(TEXT("field_effects"),O))
    { InitializationError=Error=TEXT("Missing original field_effects resource bindings.");return false; }
    Binding=*O;
    if(N(Binding,TEXT("entry_count"))!=28 || N(Binding,TEXT("adjacent_table_ds_offset"))!=0x1d71)
    { InitializationError=Error=TEXT("Original DS1D01 table boundary must end at B_intro DS1D71.");return false; }
    for(const auto& V:Binding->GetArrayField(TEXT("styles")))
    {
        auto S=V->AsObject();FStyle Style;
        for(const auto& I:S->GetArrayField(TEXT("frame_keys")))Style.Frames.Add(I->AsString());
        for(const auto& A:S->GetArrayField(TEXT("audio_cues")))Style.Audio.FindOrAdd(N(A->AsObject(),TEXT("frame"))).Add(ReadCue(A->AsObject()));
        Style.FlashColor=N(S,TEXT("flash_color"),-1);Styles.Add(N(S,TEXT("style_id")),MoveTemp(Style));
    }
    if(Styles.Num()!=33){InitializationError=Error=TEXT("Original field overlay table has33 source styles.");return false;}
    for(const auto& V:Data->GetObjectField(TEXT("field_compositor"))->GetArrayField(TEXT("lookup_tables")))
    {
        auto L=V->AsObject();const int32 Id=N(L,TEXT("id"));if(Id<0 || Id>22)continue;
        if(Lookups.Num()<=Id)Lookups.SetNum(Id+1);
        for(const auto& I:L->GetArrayField(TEXT("indices")))Lookups[Id].Add(static_cast<uint8>(I->AsNumber()));
    }
    for(const auto& V:Binding->GetObjectField(TEXT("floating_numbers"))->GetArrayField(TEXT("bob_y")))BobY.Add(V->AsNumber());
    for(const auto& V:Binding->GetObjectField(TEXT("target_color_cycle"))->GetArrayField(TEXT("base_colors")))RampColors.Add(V->AsNumber());
    const auto Q=Binding->GetObjectField(TEXT("earthquake"));
    for(const auto& V:Q->GetArrayField(TEXT("center_x_offsets")))QuakeOffsetX.Add(V->AsNumber());
    for(const auto& V:Q->GetArrayField(TEXT("center_y_offsets")))QuakeOffsetY.Add(V->AsNumber());
    for(const auto& V:Q->GetArrayField(TEXT("scales")))QuakeScale.Add(V->AsNumber());
    const auto Fx=Data->GetObjectField(TEXT("spell_fx"));
    const auto& R=Fx->GetArrayField(TEXT("dac_red"));const auto& G=Fx->GetArrayField(TEXT("dac_green"));const auto& B=Fx->GetArrayField(TEXT("dac_blue"));
    if(R.Num()!=36 || G.Num()!=36 || B.Num()!=36 || BobY.Num()!=25 || RampColors.Num()!=30 || QuakeOffsetX.Num()!=3 || QuakeOffsetY.Num()!=3 || QuakeScale.Num()!=3)
    {InitializationError=Error=TEXT("Original field animation constant extent mismatch.");return false;}
    for(int32 I=0;I<36;++I)PreflashColors.Emplace(static_cast<uint8>(R[I]->AsNumber())<<2,static_cast<uint8>(G[I]->AsNumber())<<2,static_cast<uint8>(B[I]->AsNumber())<<2,255);
    return true;
}
void FFd2DosFieldEffects::Reset()
{
    Stage=EStage::Idle;Core=nullptr;Source=nullptr;Assets=nullptr;Host={};LastError.Empty();Targets.Empty();Digits.Empty();Audio.Empty();ReceiptGroups.Empty();
    Saved={};Colored={};Terrain={};IceSecond={};Remaining=0.;Elapsed=0.;SourceTime=0.;StyleId=-1;SpellId=-1;
    FrameIndex=0;FrameCount=0;CostPaid=false;CostCommits=TargetCommits=TotalOverlayFrames=TotalFlashes=TotalNumberFrames=0;
    TotalBeamFrames=TotalCycleFrames=TotalIceFrames=TotalQuakeFrames=TotalQuakePreludeFrames=0;QuakeScenes.Empty();
    TeleportBeforeRows={};TeleportAfterRows={};TeleportIncoming=false;
    ExternalTeleport=TeleportDepartureReleased=TeleportArrivalReleased=TeleportCompleteReleased=false;
    TotalTeleportCircles=TotalTeleportOpenFrames=TotalTeleportRows=TotalTeleportCloseFrames=TeleportPositionCommits=0;
}
void FFd2DosFieldEffects::Fail(const FString& Message){LastError=Message;}

bool FFd2DosFieldEffects::Begin(fd2::Game& Game,FFd2DosAssets& InAssets,fd2::SourceRuntimeContext& Context,
    fd2::FieldEffectCaller InCaller,const FFd2IndexedCanvas& CurrentField,FFd2FieldEffectHost InHost)
{
    if(Active()){Fail(TEXT("Original field effect is already active."));return false;}
    Reset();if(!InitializationError.IsEmpty()){Fail(InitializationError);return false;}
    if(!Binding || !InHost.DrawField || !InHost.ReadSlowPhase){Fail(TEXT("Original field draw/phase callbacks are required."));return false;}
    Core=&Game;Source=&Context;Assets=&InAssets;Caller=InCaller;Host=MoveTemp(InHost);SourceTime=Host.SourceSeconds;Frame=CurrentField;
    // The caller route and single-target rules are decided by the same native
    // owner that already validated Cast/UseItem. Never build a second target set.
    const auto Started=Context.BeginFieldEffect(Caller);
    if(!Started){Fail(UTF8_TO_TCHAR(Started.message.c_str()));return false;}
    if(!ConfigureGroup())return false;
    Preflash=Caller==fd2::FieldEffectCaller::PlayerSpell;
    return Preflash?Enter(EStage::Preflash):BeginBody();
}

bool FFd2DosFieldEffects::ConfigureGroup()
{
    const auto& F=Core->State().pending.field;
    if(!F.active){Fail(TEXT("No prepared original field effect group."));return false;}
    StyleId=F.sourceStyle;SpellId=F.effectSpell;CostPaid=F.costCommitted;CostLate=F.costBoundary==fd2::FieldCostBoundary::AfterVisual;
    Targets.Empty();for(auto S:F.targets)Targets.Add(S);Digits.Empty();
    if(!Styles.Contains(StyleId)){Fail(FString::Printf(TEXT("Unbound original field style%d."),StyleId));return false;}
    if(SpellId==23)
    {
        if(!Host.SetSourceView || Targets.Num()!=1 || Host.CameraPixels.X%24 || Host.CameraPixels.Y%24)
        {Fail(TEXT("Original teleport requires one target and the source camera/cursor callback."));return false;}
        Body=EBody::Teleport;return true;
    }
    Body=(StyleId<=3 || StyleId==8)?EBody::ColorCycle:
        ((StyleId>=4&&StyleId<=7) || StyleId==32)?EBody::Ice:StyleId==9?EBody::Single:EBody::Support;
    // Item38 is a real source counterexample: kind21/amount1 uses overlay
    // style1 but still calls the ice consumer1A20F, not spell1's1A45F.
    if(F.itemEffectKind==21)Body=EBody::Ice;
    else if(F.itemEffectKind==20 || F.itemEffectKind==24)Body=EBody::ColorCycle;
    else if(StyleId>=10 && StyleId<=12)Body=EBody::Earthquake;
    BeamStart=BeamStep=0;
    if(Caller!=fd2::FieldEffectCaller::Item && Caller!=fd2::FieldEffectCaller::SummonTail && StyleId>=13 && StyleId<=16)
    {
        Body=EBody::Heal;
        for(const auto& V:Binding->GetObjectField(TEXT("healing_prelude"))->GetArrayField(TEXT("variants")))
        {const auto O=V->AsObject();if(N(O,TEXT("spell_id"))==StyleId){BeamStart=N(O,TEXT("initial_radius"));BeamStep=N(O,TEXT("radius_step"));}}
        if(BeamStart<=0 || BeamStep<=0){Fail(TEXT("Missing original healing beam variant."));return false;}
    }
    return true;
}
void FFd2DosFieldEffects::Draw(EFd2FieldEffectDrawPart Part,FFd2IndexedCanvas& Canvas)
{ Host.DrawField(Canvas,Part,SourceTime); }
void FFd2DosFieldEffects::Capture(FFd2IndexedImage& Image) const
{Image.Width=320;Image.Height=200;Image.Palette=TEXT("master");Image.Indices=Frame.Pixels();Image.Coverage.Empty();}
void FFd2DosFieldEffects::Restore(const FFd2IndexedImage& Image){Frame.Blit(Image,0,0);}
FIntPoint FFd2DosFieldEffects::UnitOrigin(const fd2::Unit& U) const
{return FIntPoint(4+U.cell.x*24-Host.CameraPixels.X,4+U.cell.y*24-Host.CameraPixels.Y-6);}
bool FFd2DosFieldEffects::VisibleTarget(const fd2::Unit& U,bool Number) const
{
    const int32 X=U.cell.x-Host.CameraPixels.X/24,Y=U.cell.y-Host.CameraPixels.Y/24;
    return Number? X>=0&&X<=12&&Y>=-1&&Y<=8 : X>=-1&&X<=13&&Y>=-1&&Y<=9;
}
bool FFd2DosFieldEffects::QueueSound(int32 Chunk,int32 Sub)
{
    if(Sub==-1){FFd2SourceAudioCue Cue;Cue.Chunk=Chunk;Cue.Sub=-1;Cue.Channel=1;Cue.Stop=true;Audio.Add(Cue);return true;}
    for(const auto& V:Data->GetArrayField(TEXT("sfx_refs")))
    {
        const auto O=V->AsObject();if(N(O,TEXT("chunk"))==Chunk && N(O,TEXT("sub"))==Sub)
        {FFd2SourceAudioCue Cue;Cue.Chunk=Chunk;Cue.Sub=Sub;Cue.Channel=1;O->TryGetStringField(TEXT("audio_key"),Cue.Key);Audio.Add(Cue);return true;}
    }
    Fail(FString::Printf(TEXT("Unbound original field audio%d/%d."),Chunk,Sub));return false;
}
bool FFd2DosFieldEffects::PayCost()
{
    if(CostPaid)return true;
    const auto& F=Core->State().pending.field;
    if(F.costBoundary==fd2::FieldCostBoundary::None){CostPaid=true;return true;}
    const auto R=Core->CommitFieldEffectCost();if(!R){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}
    CostPaid=true;++CostCommits;return true;
}
bool FFd2DosFieldEffects::BeginBody()
{
    if(Body==EBody::Teleport)
    {
        const auto* Target=Core->FindUnit(Targets[0]);
        if(!Target){Fail(TEXT("Original teleport target is absent."));return false;}
        TeleportIncoming=false;TeleportOrigin=Target->cell;TeleportDestination=Core->State().pending.destination;
        return BeginTeleportFocus(TeleportOrigin);
    }
    if(Body==EBody::Earthquake)
    {
        //11/12 call1EFE2 before entering shared1EC90 and its1A1D1 cost.
        if(StyleId!=10 && !DrawQuakePrelude())return false;
        return Enter(EStage::Earthquake);
    }
    if(!CostLate && !PayCost())return false;
    return Body==EBody::Heal?Enter(EStage::BeamOut):Enter(EStage::Overlay);
}

bool FFd2DosFieldEffects::Enter(EStage Next)
{
    Stage=Next;FrameIndex=0;FrameCount=0;
    switch(Next)
    {
    case EStage::Preflash:
        if(!PreflashColors.IsValidIndex(Core->State().pending.sourceId)){Fail(TEXT("Invalid original DAC flash spell."));return false;}
        Capture(Saved);if(!QueueSound(80,0))return false;Frame.FlashPaletteEntry(0,PreflashColors[Core->State().pending.sourceId]);FrameCount=8;Remaining=BiosTick;break;
    case EStage::BeamOut:
        if(!QueueSound(80,11))return false;Draw(EFd2FieldEffectDrawPart::TerrainOnly,Frame);Capture(Terrain);
        FrameCount=9;BeamRadius=BeamStart;if(!DrawBeam(BeamRadius,9))return false;Remaining=.005;break;
    case EStage::BeamHold:Remaining=.2;break;
    case EStage::BeamReturn:
        FrameCount=7;BeamRadius=BeamStart+8*BeamStep;if(!DrawBeam(BeamRadius,3))return false;Remaining=.005;break;
    case EStage::BeamFinish:Draw(EFd2FieldEffectDrawPart::Full,Frame);Remaining=.2;break;
    case EStage::Overlay:
        Draw(EFd2FieldEffectDrawPart::Full,Frame);Capture(Saved);FrameCount=Styles[StyleId].Frames.Num();
        if(FrameCount==0){Draw(EFd2FieldEffectDrawPart::Full,Frame);return Body==EBody::Single?CommitTargets():Enter(Body==EBody::ColorCycle?EStage::ColorCycle:Body==EBody::Ice?EStage::Ice:EStage::Flash);}
        if(!DrawOverlayFrame())return false;Remaining=BiosTick;break;
    case EStage::Flash:
        Capture(Saved);if(!QueueSound(80,1))return false;
        //4B86F ignores the caller's DS1F15 color and uses low8(stride).
        if(!DrawTargetIcons(N(Binding->GetObjectField(TEXT("target_flash")),TEXT("effective_constant_index"),-1)))return false;Capture(Colored);Restore(Saved);
        FrameCount=10;Remaining=BiosTick;break;
    case EStage::ColorCycle:
        Capture(Saved);FrameCount=10;if(!DrawTargetIcons(-1,7))return false;++TotalCycleFrames;Remaining=BiosTick;break;
    case EStage::Ice:
        if(!DrawIceScene(Saved,74)||!DrawIceScene(IceSecond,75))return false;Restore(Saved);++TotalIceFrames;FrameCount=8;Remaining=.09;break;
    case EStage::Earthquake:
        if(!PrepareQuakeScenes())return false;FrameCount=60;if(!DrawQuakeFrame())return false;Remaining=.01;break;
    case EStage::Numbers:
        Draw(EFd2FieldEffectDrawPart::Full,Frame);Capture(Saved);FrameCount=22;
        if(Digits.IsEmpty())return Complete();if(!DrawNumbers())return false;Remaining=.002;break;
    case EStage::NumberHold:Remaining=.5;break;
    case EStage::TeleportFocus:return AdvanceTeleportFocus();
    case EStage::TeleportCircle:
        FrameCount=11;Restore(Terrain);if(!DrawTeleportCircle(114))return false;
        Draw(EFd2FieldEffectDrawPart::UnitsAndForeground,Frame);Clip(Frame);++TotalTeleportCircles;Remaining=BiosTick;break;
    case EStage::TeleportOpen:
        //1FC8F first adds the final circle to its persistent terrain buffer.
        if(!QueueSound(81,TeleportIncoming?1:0))return false;
        Restore(Terrain);if(!DrawTeleportCircle(124))return false;Capture(Terrain);
        FrameCount=6;if(!DrawTeleportBeam(5,((Host.CursorCell.y*24-Host.CameraPixels.Y+15)/5)*5))return false;
        ++TotalTeleportOpenFrames;Remaining=.01;break;
    case EStage::TeleportHold:FrameCount=2;Remaining=BiosTick;break;
    case EStage::TeleportRows:
        if(!PrepareTeleportRows())return false;FrameCount=TeleportDrawCell.y==Host.CameraPixels.Y/24?18:24;
        if(!DrawTeleportRow())return false;Remaining=.01;break;
    case EStage::TeleportClose:
        FrameCount=10;if(!DrawTeleportBeam(0,0))return false;++TotalTeleportCloseFrames;Remaining=BiosTick;break;
    case EStage::Idle:Remaining=0.;break;
    }
    return true;
}

bool FFd2DosFieldEffects::DrawOverlayFrame()
{
    Restore(Saved);const auto& S=Styles[StyleId];
    if(!S.Frames.IsValidIndex(FrameIndex)){Fail(TEXT("Original overlay frame index out of range."));return false;}
    const auto* Im=Assets->Image(S.Frames[FrameIndex]);if(!Im){Fail(TEXT("Missing original overlay image: ")+S.Frames[FrameIndex]);return false;}
    for(auto Slot:Targets)if(const auto* U=Core->FindUnit(Slot))if(VisibleTarget(*U))
    {const auto P=UnitOrigin(*U);Frame.Blit(*Im,P.X,P.Y);}
    Clip(Frame);if(const auto* Cues=S.Audio.Find(FrameIndex))Audio.Append(*Cues);++TotalOverlayFrames;return true;
}
bool FFd2DosFieldEffects::DrawTargetIcons(int32 SolidColor,int32 RampPhase)
{
    if(RampPhase<0 && SolidColor<0){Fail(TEXT("No original target-flash color for this style."));return false;}
    const int32 Slow=Host.ReadSlowPhase();if(Slow<0 || Slow>3){Fail(TEXT("Original slow icon phase must be0..3."));return false;}
    const int32 IconPhase=Slow==3?2:Slow;
    TArray<uint8> Lookup;
    if(RampPhase>=0)
    {
        if(!RampColors.IsValidIndex(StyleId)){Fail(TEXT("Missing original target ramp base."));return false;}
        for(int32 I=0;I<256;++I)Lookup.Add(static_cast<uint8>(((I+RampPhase)&7)+RampColors[StyleId]));
    }
    for(auto Slot:Targets)if(const auto* U=Core->FindUnit(Slot))if(VisibleTarget(*U))
    {
        const int32 Resource=Host.SourceIconResource?Host.SourceIconResource(U->slot.value):U->form.value;
        if(Resource<0){Fail(TEXT("Unresolved source field icon cache slot."));return false;}
        const FString Key=FString::Printf(TEXT("icons/%04d"),Resource*12+IconPhase);
        const auto* Im=Assets->Image(Key);if(!Im){Fail(TEXT("Missing source field actor image: ")+Key);return false;}
        const auto P=UnitOrigin(*U);
        if(RampPhase>=0)Frame.BlitSource(*Im,P.X,P.Y,EFd2SourceBlit::FieldForeground,&Lookup);
        else Frame.Blit(*Im,P.X,P.Y,false,false,SolidColor);
    }
    Clip(Frame);return true;
}
bool FFd2DosFieldEffects::DrawIceScene(FFd2IndexedImage& Image,int32 OverlayFrame)
{
    Draw(EFd2FieldEffectDrawPart::TerrainOnly,Frame);
    const auto* Overlay=Assets->Image(FString::Printf(TEXT("ui/006/%03d"),OverlayFrame));
    if(!Overlay){Fail(TEXT("Missing source ice replacement frame."));return false;}
    const int32 Slow=Host.ReadSlowPhase();if(Slow<0 || Slow>3){Fail(TEXT("Invalid source slow phase."));return false;}
    TArray<const fd2::Unit*> Units;for(const auto& U:Core->State().units)if(!U.dead)Units.Add(&U);
    Units.Sort([](const fd2::Unit& A,const fd2::Unit& B){return A.slot.value<B.slot.value;});
    for(const auto* U:Units)if(VisibleTarget(*U))
    {
        const auto P=UnitOrigin(*U);
        if(Targets.Contains(U->slot))Frame.Blit(*Overlay,P.X,P.Y);
        else
        {
            const int32 Resource=Host.SourceIconResource?Host.SourceIconResource(U->slot.value):U->form.value;
            if(Resource<0){Fail(TEXT("Unresolved source field icon cache slot."));return false;}
            const FString Key=FString::Printf(TEXT("icons/%04d"),Resource*12+(Slow==3?2:Slow));
            const auto* Im=Assets->Image(Key);if(!Im){Fail(TEXT("Missing original ice bystander image: ")+Key);return false;}
            Frame.BlitSource(*Im,P.X,P.Y,EFd2SourceBlit::Ordinary);
        }
    }
    Clip(Frame);Capture(Image);return true;
}
void FFd2DosFieldEffects::LookupSpan(int32 Left,int32 Y,int32 Count,const TArray<uint8>& Lookup)
{
    // Source4B634 maps current destination bytes. The caller, not the leaf,
    // clips the ellipse/column against the original0..312 field X domain.
    if(Y<0 || Y>=192 || Count<=0)return;
    for(int32 X=FMath::Max(0,Left);X<FMath::Min(312,Left+Count);++X)
        Frame.Pixel(X+4,Y+4,Lookup[Frame.Pixels()[(Y+4)*320+X+4]]);
}
void FFd2DosFieldEffects::Ellipse(int32 Cx,int32 Cy,int32 Radius,int32 StartY,int32 EndY,const TArray<uint8>& Lookup,int32 WidthNumerator)
{
    for(int32 Y=StartY;Y<EndY;++Y)
    {
        if(Y<=Cy-Radius || Y>=Cy+Radius)continue;
        const int32 Dy=std::abs(Cy-Y);
        const int32 Half=static_cast<int32>(std::sqrt(static_cast<double>(Radius*Radius-Dy*Dy))*WidthNumerator/10.0);
        const int32 Left=FMath::Max(0,Cx-Half),LeftWidth=Cx-Half<0?Cx:Half;
        const int32 RightWidth=Cx+Half>=312?312-Cx:Half;
        LookupSpan(Left,Y,LeftWidth+RightWidth,Lookup);
    }
}
bool FFd2DosFieldEffects::DrawBeam(int32 Radius,int32 LookupId)
{
    if(!Lookups.IsValidIndex(LookupId)||Lookups[LookupId].Num()!=256){Fail(TEXT("Missing original healing lookup table."));return false;}
    const auto& Lookup=Lookups[LookupId];Restore(Terrain);
    const int32 Cx=Host.CursorCell.x*24-Host.CameraPixels.X+12,Cy=Host.CursorCell.y*24-Host.CameraPixels.Y+16;
    Ellipse(Cx,Cy,Radius,0,192,Lookup);
    Draw(EFd2FieldEffectDrawPart::UnitsAndForeground,Frame);
    Ellipse(Cx,Cy,Radius,Cy,192,Lookup);
    const int32 Half=static_cast<int32>(static_cast<double>(Radius)*1.6);
    const int32 Left=FMath::Max(0,Cx-Half),LeftWidth=Cx-Half<0?Cx:Half,RightWidth=Cx+Half>=312?312-Cx:Half;
    for(int32 Y=0;Y<Cy;++Y)LookupSpan(Left,Y,LeftWidth+RightWidth,Lookup);
    Clip(Frame);++TotalBeamFrames;return true;
}

bool FFd2DosFieldEffects::DrawQuakePrelude()
{
    const auto* Actor=Core->FindUnit(Core->State().pending.actor);
    if(!Actor){Fail(TEXT("Original quake prelude has no actor."));return false;}
    if(!QueueSound(80,2))return false;
    Draw(EFd2FieldEffectDrawPart::TerrainOnly,Frame);Capture(Terrain);
    const int32 Cx=Actor->cell.x*24-Host.CameraPixels.X+12,Cy=Actor->cell.y*24-Host.CameraPixels.Y+18;
    int32 Radius=StyleId==11?15:30;const int32 Step=StyleId==11?10:16;
    //1EFE2 contains ten VGA copies without any wait/RNG call. Preserve all
    //source draw calls without inventing a frame-duration for this prelude.
    for(int32 I=0;I<10;++I,Radius+=Step)
    {
        if(!Lookups.IsValidIndex(I)||Lookups[I].Num()!=256){Fail(TEXT("Missing source quake prelude lookup."));return false;}
        Restore(Terrain);Ellipse(Cx,Cy,Radius,0,192,Lookups[I],12);
        Draw(EFd2FieldEffectDrawPart::UnitsAndForeground,Frame);Clip(Frame);++TotalQuakePreludeFrames;
    }
    Draw(EFd2FieldEffectDrawPart::Full,Frame);return true;
}

bool FFd2DosFieldEffects::PrepareQuakeScenes()
{
    uint32 W=0,H=0;
    if(!Source->ReadGlobal(0x3ac1,4,W).ok||!Source->ReadGlobal(0x3ac5,4,H).ok||!W||!H||W>64||H>64)
    {Fail(TEXT("Original quake requires the mapped64x64 source pointer-table domain."));return false;}
    const auto& S=Source->State();
    if(!S.shapeResourceMap.Valid() || S.cells.size()<4+W*H*4 || Host.CameraPixels.X%24 || Host.CameraPixels.Y%24)
    {Fail(TEXT("Original quake requires source field cells, shape identity and whole-cell camera."));return false;}
    //110E4 clears every24x24 tile to zero before4B972. A skipped source
    //pixel becomes black in this raw sampler, not a transparent background.
    TMap<int32,TArray<uint8>> RawTiles;TArray<int32> CellTiles;CellTiles.Reserve(W*H);
    for(uint32 I=0;I<W*H;++I)
    {
        const int32 Tile=(S.cells[4+I*4] | S.cells[5+I*4]<<8)&1023;CellTiles.Add(Tile);
        if(RawTiles.Contains(Tile))continue;
        const FString Key=FString::Printf(TEXT("tiles/%02d/%03d"),S.shapeResourceMap.value,Tile);
        const auto* Image=Assets->Image(Key);
        if(!Image || Image->Width!=24 || Image->Height!=24 || Image->Indices.Num()!=576)
        {Fail(TEXT("Original quake raw shape is unavailable: ")+Key);return false;}
        TArray<uint8> Raw;Raw.SetNumZeroed(576);
        for(int32 P=0;P<576;++P)if(!Image->Coverage.Num()||Image->Coverage[P])Raw[P]=Image->Indices[P];
        RawTiles.Add(Tile,MoveTemp(Raw));
    }
    //Original1ECEA follows raw shape conversion and precedes scene sampling.
    if(!PayCost())return false;
    QuakeScenes.SetNum(3);
    for(int32 I=0;I<3;++I)
    {
        Frame.Clear(0);
        const int32 Scale=QuakeScale[I];
        const int32 X0=Host.CameraPixels.X/24*3072+13*1536+QuakeOffsetX[I]-156*Scale;
        const int32 Y0=Host.CameraPixels.Y/24*3072+8*1536+QuakeOffsetY[I]-96*Scale;
        //1CCA0 repairs negative IDIV remainders to floor division. After
        //the bounds test, each pixel reads the zero-based raw24x24 tile.
        for(int32 Y=0;Y<192;++Y)
        {
            const int32 Fy=Y0+Y*Scale;
            int32 Ty=Fy/3072,Ry=Fy%3072;if(Ry<0){Ry+=3072;--Ty;}
            if(Ty<0||Ty>=static_cast<int32>(H))continue;
            const int32 Py=Ry/128;
            for(int32 X=0;X<312;++X)
            {
                const int32 Fx=X0+X*Scale;
                int32 Tx=Fx/3072,Rx=Fx%3072;if(Rx<0){Rx+=3072;--Tx;}
                if(Tx<0||Tx>=static_cast<int32>(W))continue;
                const auto& Raw=RawTiles[CellTiles[Ty*W+Tx]];
                Frame.Pixel(X+4,Y+4,Raw[Py*24+Rx/128]);
            }
        }
        //1EE59 is a slot-order FF28 loop. It never calls10134 foreground.
        Draw(EFd2FieldEffectDrawPart::UnitsOnly,Frame);Clip(Frame);Capture(QuakeScenes[I]);
    }
    return true;
}

bool FFd2DosFieldEffects::DrawQuakeFrame()
{
    const int32 Scene=FrameIndex%4==3?1:FrameIndex%4;
    if(!QuakeScenes.IsValidIndex(Scene)){Fail(TEXT("Original quake scene index is absent."));return false;}
    //The original sound branch occurs before each selected VGA copy.
    if(FrameIndex<43 && FrameIndex%6==0 && !QueueSound(80,13))return false;
    Restore(QuakeScenes[Scene]);++TotalQuakeFrames;return true;
}

bool FFd2DosFieldEffects::BeginTeleportFocus(fd2::Cell Target)
{
    if(!Source->ReadGlobal(0x1a83,4,TeleportFocusMode).ok ||
       !Source->ReadGlobal(0x3ac1,4,TeleportMapWidth).ok || !Source->ReadGlobal(0x3ac5,4,TeleportMapHeight).ok ||
       Target.x<0 || Target.y<0 || Target.x>=static_cast<int32>(TeleportMapWidth) || Target.y>=static_cast<int32>(TeleportMapHeight))
    {Fail(TEXT("Original10432 source focus state is unavailable."));return false;}
    TeleportFocusTarget=Target;
    //10449 always performs one F3F4, including an already focused target.
    Draw(EFd2FieldEffectDrawPart::Full,Frame);return Enter(EStage::TeleportFocus);
}

bool FFd2DosFieldEffects::AdvanceTeleportFocus()
{
    //10432 finishes all X steps before Y. Each movement helper changes its
    //absolute/relative cursor and conditionally its whole-cell camera.
    while(Host.CursorCell!=TeleportFocusTarget)
    {
        int32 Cx=Host.CameraPixels.X/24,Cy=Host.CameraPixels.Y/24;
        const int32 Rx=Host.CursorCell.x-Cx,Ry=Host.CursorCell.y-Cy;
        if(Host.CursorCell.x<TeleportFocusTarget.x)
        {if(Rx>10 && Cx!=static_cast<int32>(TeleportMapWidth)-13)++Cx;++Host.CursorCell.x;}
        else if(Host.CursorCell.x>TeleportFocusTarget.x)
        {if(Rx<2 && Cx!=0)--Cx;--Host.CursorCell.x;}
        else if(Host.CursorCell.y<TeleportFocusTarget.y)
        {if(Ry>5 && Cy!=static_cast<int32>(TeleportMapHeight)-8)++Cy;++Host.CursorCell.y;}
        else
        {if(Ry<2 && Cy!=0)--Cy;--Host.CursorCell.y;}
        const FIntPoint NewCamera(Cx*24,Cy*24);
        const bool CameraChanged=NewCamera!=Host.CameraPixels;
        Host.CameraPixels=NewCamera;Host.SetSourceView(Host.CameraPixels,Host.CursorCell);
        //F2D6/F335/F394/F3E7 skipF3F4 for mode0 cursor-only steps.
        if(CameraChanged || TeleportFocusMode!=0)Draw(EFd2FieldEffectDrawPart::Full,Frame);
        if(TeleportFocusMode!=0 && TeleportFocusMode!=6){Remaining=BiosTick;return true;}
    }
    if(!TeleportIncoming)
    {
        //The wrapper focuses target[0] before1A1D1 and its XP receipt.
        if(!PayCost())return false;
        const auto R=Core->CommitFieldEffectTarget();if(!R){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}
        ++TargetCommits;
    }
    return BeginTeleportPhase();
}

bool FFd2DosFieldEffects::BeginTeleportPhase()
{
    TeleportDrawCell=TeleportIncoming?TeleportDestination:TeleportOrigin;
    Draw(EFd2FieldEffectDrawPart::TerrainOnly,Frame);Capture(Terrain);
    return Enter(EStage::TeleportCircle);
}

bool FFd2DosFieldEffects::DrawTeleportCircle(int32 ImageIndex)
{
    const FString Key=FString::Printf(TEXT("ui/006/%03d"),ImageIndex);
    const auto* Image=Assets->Image(Key);if(!Image){Fail(TEXT("Missing original teleport circle: ")+Key);return false;}
    //1FBB8/1FC8F use the PCX nonzero blitter4C2F3, one row below cell top.
    //PCX's decoded zero pixels are present in its coverage plane. The source
    //consumer skips color zero; changing shared image coverage would be wrong.
    const int32 X=4+TeleportDrawCell.x*24-Host.CameraPixels.X,Y=5+TeleportDrawCell.y*24-Host.CameraPixels.Y;
    for(int32 Sy=0;Sy<Image->Height;++Sy)for(int32 Sx=0;Sx<Image->Width;++Sx)
    {const int32 I=Sy*Image->Width+Sx;if(Image->Indices[I]&&(!Image->Coverage.Num()||Image->Coverage[I]))Frame.Pixel(X+Sx,Y+Sy,Image->Indices[I]);}
    return true;
}

bool FFd2DosFieldEffects::DrawTeleportBeam(int32 LookupId,int32 StartY)
{
    if(!Lookups.IsValidIndex(LookupId)||Lookups[LookupId].Num()!=256)
    {Fail(TEXT("Missing original teleport lookup table."));return false;}
    Restore(Terrain);const auto& Lookup=Lookups[LookupId];
    const int32 Cx=Host.CursorCell.x*24-Host.CameraPixels.X+12,Cy=Host.CursorCell.y*24-Host.CameraPixels.Y+15;
    Ellipse(Cx,Cy,11,StartY,192,Lookup);
    Draw(EFd2FieldEffectDrawPart::UnitsAndForeground,Frame);
    Ellipse(Cx,Cy,11,Cy,192,Lookup);
    constexpr int32 Half=17; //source x87 trunc(11*1.6)
    const int32 Left=FMath::Max(0,Cx-Half),LeftWidth=Cx-Half<0?Cx:Half,RightWidth=Cx+Half>=312?312-Cx:Half;
    for(int32 Y=StartY;Y<Cy;++Y)LookupSpan(Left,Y,LeftWidth+RightWidth,Lookup);
    Clip(Frame);return true;
}

bool FFd2DosFieldEffects::PrepareTeleportRows()
{
    //This cache is formed in the transition itself, independent of whether
    //the host rendered either earlier phase. Large Advance calls are safe.
    Capture(TeleportBeforeRows);
    const auto R=TeleportIncoming?Core->CommitFieldTeleportArrival():Core->CommitFieldTeleportDeparture();
    if(!R){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}++TeleportPositionCommits;
    if(!DrawTeleportBeam(0,0))return false;Capture(TeleportAfterRows);Restore(TeleportBeforeRows);return true;
}

bool FFd2DosFieldEffects::DrawTeleportRow()
{
    const int32 X=4+TeleportDrawCell.x*24-Host.CameraPixels.X;
    const int32 Y=4+TeleportDrawCell.y*24-Host.CameraPixels.Y+(FrameCount==18?0:-6)+FrameIndex;
    if(Y>=0&&Y<200)for(int32 I=0;I<24;++I)
        if(X+I>=0&&X+I<320)Frame.Pixel(X+I,Y,TeleportAfterRows.Indices[Y*320+X+I]);
    ++TotalTeleportRows;return true;
}

bool FFd2DosFieldEffects::FinishTeleportPhase()
{
    if(!TeleportIncoming)
    {
        if(Source->WriteMemory(0x1a83,4,0)!=fd2::VmMemoryResult::Handled){Fail(TEXT("Unable to apply original teleport focus mode."));return false;}
        TeleportIncoming=true;return BeginTeleportFocus(TeleportDestination);
    }
    if(Source->WriteMemory(0x1a83,4,1)!=fd2::VmMemoryResult::Handled){Fail(TEXT("Unable to restore original teleport caller mode."));return false;}
    const auto R=Core->CompleteFieldEffectTarget();if(!R){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}
    return Complete(); //23 has no1B6A0 number queue or invented final wait.
}

void FFd2DosFieldEffects::QueueNumber(fd2::RuntimeSlot Target,fd2::Number Value,bool Miss,int32 DigitBase)
{
    const auto* U=Core->FindUnit(Target);if(!U || !VisibleTarget(*U,true))return;
    const int32 X=4+U->cell.x*24-Host.CameraPixels.X,Y=4+U->cell.y*24-Host.CameraPixels.Y;
    const FString Text=FString::Printf(TEXT("%lld"),static_cast<long long>(Value));int32 Character=0;
    if(Core->IsEasy() && !Miss){
        const int32 Left=FMath::Clamp(X+2,0,FMath::Max(0,320-Text.Len()*5));
        for(int32 I=0;I<Text.Len();++I)if(Text[I]>=TEXT('0')&&Text[I]<=TEXT('9'))
            Digits.Add({FString::Printf(TEXT("ui/005/%03d"),DigitBase+Text[I]-TEXT('0')),Left+I*5,Y,I});
        return;
    }
    const int32 MissFrames[4]={116,117,118,118},MissX[4]={2,8,12,17};
    for(int32 I=0;I<4;++I)
    {
        int32 Image=-1;
        if(Miss)Image=MissFrames[I];
        else if(Text.Len()>3-I)
        {Image=static_cast<uint8>(DigitBase+static_cast<uint8>(Text[Character])-static_cast<uint8>('0'));++Character;}
        if(Image>0)Digits.Add({FString::Printf(TEXT("ui/005/%03d"),Image),X+(Miss?MissX[I]:I*5+2),Y,I});
    }
}
bool FFd2DosFieldEffects::DrawNumbers()
{
    Restore(Saved);
    for(const auto& D:Digits)
    {
        const auto* Im=Assets->Image(D.Image);if(!Im){Fail(TEXT("Missing original floating-number glyph: ")+D.Image);return false;}
        const int32 BobIndex=FrameIndex+D.QueueIndex%4;if(!BobY.IsValidIndex(BobIndex)){Fail(TEXT("Original number bob table overrun."));return false;}
        Frame.Blit(*Im,D.X,D.RelativeY+BobY[BobIndex]-3);
    }
    Clip(Frame);++TotalNumberFrames;return true;
}

bool FFd2DosFieldEffects::CommitTargets()
{
    if(!PayCost())return false;
    while(Core->State().pending.field.stage==fd2::FieldEffectStage::AwaitingTarget)
    {
        const auto R=Core->CommitFieldEffectTarget();if(!R){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}
        ++TargetCommits;
        const auto C=Core->CompleteFieldEffectTarget();if(!C){Fail(UTF8_TO_TCHAR(C.message.c_str()));return false;}
    }
    const auto& F=Core->State().pending.field;
    if(F.stage!=fd2::FieldEffectStage::AwaitingPresentationEnd){Fail(TEXT("Original field target group did not reach its presentation boundary."));return false;}
    CaptureCommittedGroup();
    Digits.Empty();
    for(const auto& Receipt:F.receipts)
        if(Receipt.numberKind!=fd2::FieldNumberKind::None)
            QueueNumber(Receipt.target,Receipt.amount,Receipt.numberKind==fd2::FieldNumberKind::Miss,Receipt.glyphBase);
    return Enter(EStage::Numbers);
}
void FFd2DosFieldEffects::CaptureCommittedGroup()
{
    const auto& F=Core->State().pending.field;
    auto Group=MakeShared<FJsonObject>();
    Group->SetNumberField(TEXT("spell"),F.effectSpell);
    Group->SetNumberField(TEXT("cast_spell"),Core->State().pending.sourceId);
    Group->SetNumberField(TEXT("group_begin"),double(F.groupBegin));
    Group->SetNumberField(TEXT("group_end"),double(F.groupEnd));
    Group->SetBoolField(TEXT("cost_committed"),F.costCommitted);
    Group->SetNumberField(TEXT("cost_mp_before"),double(F.costMpBefore));
    Group->SetNumberField(TEXT("cost_mp_after"),double(F.costMpAfter));
    TArray<TSharedPtr<FJsonValue>> Receipts;
    for(const auto& R:F.receipts)
    {
        auto Row=MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("target"),R.target.value);
        Row->SetNumberField(TEXT("target_ordinal"),Receipts.Num());
        Row->SetBoolField(TEXT("complete"),true);
        Row->SetBoolField(TEXT("miss"),R.numberKind==fd2::FieldNumberKind::Miss);
        Row->SetNumberField(TEXT("number_kind"),int32(R.numberKind));
        Row->SetNumberField(TEXT("display_amount"),double(R.amount));
        Row->SetNumberField(TEXT("glyph_base"),R.glyphBase);
        Row->SetNumberField(TEXT("hp_before"),double(R.hpBefore));
        Row->SetNumberField(TEXT("hp_after"),double(R.hpAfter));
        Row->SetNumberField(TEXT("mp_before"),double(R.mpBefore));
        Row->SetNumberField(TEXT("mp_after"),double(R.mpAfter));
        Row->SetNumberField(TEXT("status_index"),R.statusIndex);
        Row->SetNumberField(TEXT("status_before"),R.statusBefore);
        Row->SetNumberField(TEXT("status_after"),R.statusAfter);
        Row->SetNumberField(TEXT("experience_delta"),double(R.experienceDelta));
        // A field receipt has no battle hit ordinals. Do not invent one.
        Row->SetArrayField(TEXT("hits"),{});
        Receipts.Add(MakeShared<FJsonValueObject>(Row));
    }
    Group->SetArrayField(TEXT("target_receipts"),Receipts);
    ReceiptGroups.Add(MakeShared<FJsonValueObject>(Group));
}
bool FFd2DosFieldEffects::Complete()
{
    const auto R=Source->CompleteFieldEffect();if(!R){Fail(UTF8_TO_TCHAR(R.message.c_str()));return false;}
    if(Core->State().pending.field.active && Core->State().pending.field.stage!=fd2::FieldEffectStage::Finished)
    {if(!ConfigureGroup())return false;return BeginBody();}
    QueueSound(80,-1);Stage=EStage::Idle;Remaining=0.;return true;
}
bool FFd2DosFieldEffects::FinishFrame()
{
    ++FrameIndex;
    switch(Stage)
    {
    case EStage::Preflash:
        if(FrameIndex>=FrameCount){Frame.FlashPaletteEntry(0,FColor::Black);return BeginBody();}
        Frame.FlashPaletteEntry(0,(FrameIndex&1)?FColor::Black:PreflashColors[Core->State().pending.sourceId]);Remaining=BiosTick;return true;
    case EStage::BeamOut:
        if(FrameIndex>=FrameCount)return Enter(EStage::BeamHold);
        BeamRadius=BeamStart+FrameIndex*BeamStep;Remaining=.005;return DrawBeam(BeamRadius,9-FrameIndex);
    case EStage::BeamHold:return Enter(EStage::BeamReturn);
    case EStage::BeamReturn:
        if(FrameIndex>=FrameCount)return Enter(EStage::BeamFinish);
        Remaining=.005;return DrawBeam(BeamRadius,3+FrameIndex);
    case EStage::BeamFinish:return Enter(EStage::Overlay);
    case EStage::Overlay:
        if(FrameIndex>=FrameCount)
        {
            Draw(EFd2FieldEffectDrawPart::Full,Frame);
            return Body==EBody::Single?CommitTargets():Enter(Body==EBody::ColorCycle?EStage::ColorCycle:Body==EBody::Ice?EStage::Ice:EStage::Flash);
        }
        Remaining=BiosTick;return DrawOverlayFrame();
    case EStage::Flash:
        if(FrameIndex>=FrameCount){Restore(Saved);return CommitTargets();}
        Restore(FrameIndex&1?Colored:Saved);if(FrameIndex&1)++TotalFlashes;Remaining=BiosTick;return true;
    case EStage::ColorCycle:
        if(FrameIndex>=FrameCount){Restore(Saved);return CommitTargets();}
        Restore(Saved);Remaining=BiosTick;++TotalCycleFrames;return DrawTargetIcons(-1,7-FrameIndex%8);
    case EStage::Ice:
        if(FrameIndex>=FrameCount){Draw(EFd2FieldEffectDrawPart::Full,Frame);return CommitTargets();}
        Restore(FrameIndex&1?IceSecond:Saved);++TotalIceFrames;Remaining=.09;return true;
    case EStage::Earthquake:
        if(FrameIndex>=FrameCount){Draw(EFd2FieldEffectDrawPart::Full,Frame);return CommitTargets();}
        Remaining=.01;return DrawQuakeFrame();
    case EStage::Numbers:
        if(FrameIndex>=FrameCount)return Enter(EStage::NumberHold);
        Remaining=.002;return DrawNumbers();
    case EStage::NumberHold:return Complete();
    case EStage::TeleportFocus:return AdvanceTeleportFocus();
    case EStage::TeleportCircle:
        if(FrameIndex>=FrameCount)return Enter(EStage::TeleportOpen);
        Restore(Terrain);if(!DrawTeleportCircle(114+FrameIndex))return false;
        Draw(EFd2FieldEffectDrawPart::UnitsAndForeground,Frame);Clip(Frame);++TotalTeleportCircles;Remaining=BiosTick;return true;
    case EStage::TeleportOpen:
        if(FrameIndex>=FrameCount)return Enter(EStage::TeleportHold);
        if(!DrawTeleportBeam(5-FrameIndex,((Host.CursorCell.y*24-Host.CameraPixels.Y+15)/5)*(5-FrameIndex)))return false;
        ++TotalTeleportOpenFrames;Remaining=.01;return true;
    case EStage::TeleportHold:
        if(FrameIndex>=FrameCount)return Enter(EStage::TeleportRows);
        Remaining=BiosTick;return true;
    case EStage::TeleportRows:
        if(FrameIndex>=FrameCount)return Enter(EStage::TeleportClose);
        Remaining=.01;return DrawTeleportRow();
    case EStage::TeleportClose:
        if(FrameIndex>=FrameCount)return FinishTeleportPhase();
        if(!DrawTeleportBeam(FrameIndex,0))return false;++TotalTeleportCloseFrames;Remaining=BiosTick;return true;
    case EStage::Idle:return true;
    }
    Fail(TEXT("Unknown original field effect stage."));return false;
}
bool FFd2DosFieldEffects::EnableExternalTeleport()
{
    if(!TeleportActive()||TeleportPositionCommits!=0)return false;
    ExternalTeleport=true;return true;
}
bool FFd2DosFieldEffects::ReleaseExternalTeleport(bool Departure,bool Arrival,bool Done)
{
    if(!ExternalTeleport||!TeleportActive()||(Arrival&&!Departure)||(Done&&!Arrival))return false;
    // Monotonic releases: a repeated host tick cannot re-close a passed gate.
    TeleportDepartureReleased|=Departure;TeleportArrivalReleased|=Arrival;TeleportCompleteReleased|=Done;return true;
}
bool FFd2DosFieldEffects::TeleportBlocked()const
{
    if(!ExternalTeleport||!TeleportActive()||FrameIndex+1<FrameCount)return false;
    if(Stage==EStage::TeleportHold)return TeleportIncoming?!TeleportArrivalReleased:!TeleportDepartureReleased;
    return Stage==EStage::TeleportClose&&TeleportIncoming&&!TeleportCompleteReleased;
}
bool FFd2DosFieldEffects::Advance(double Seconds)
{
    if(!LastError.IsEmpty())return false;if(!Active())return true;
    if(!std::isfinite(Seconds)||Seconds<0.){Fail(TEXT("Invalid field-effect frame delta."));return false;}
    double Available=Seconds;
    while(Active() && LastError.IsEmpty())
    {
        if(Available+1e-12<Remaining)
        {Remaining-=Available;Elapsed+=Available;SourceTime+=Available;return true;}
        const double Used=Remaining;Available=FMath::Max(0.,Available-Used);Elapsed+=Used;SourceTime+=Used;Remaining=0.;
        // Discard wall-time surplus while held. Check before FinishFrame's
        // increment so retries cannot skip source rows or repeat a commit.
        if(TeleportBlocked())return true;
        if(!FinishFrame())return false;
        if(Available<=0. && Remaining>0.)break;
    }
    return LastError.IsEmpty();
}
void FFd2DosFieldEffects::Render(FFd2IndexedCanvas& Canvas) const
{
    if(!Active())return;
    Canvas.SetPalette(Frame.PaletteColors());
    FFd2IndexedImage Im;Im.Width=320;Im.Height=200;Im.Indices=Frame.Pixels();Canvas.Blit(Im,0,0);
}
TArray<FFd2SourceAudioCue> FFd2DosFieldEffects::DrainAudio(){TArray<FFd2SourceAudioCue> Out=MoveTemp(Audio);Audio.Empty();return Out;}
TSharedRef<FJsonObject> FFd2DosFieldEffects::Diagnostics() const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),Active());O->SetStringField(TEXT("error"),LastError);
    O->SetNumberField(TEXT("stage"),static_cast<int32>(Stage));O->SetNumberField(TEXT("frame"),FrameIndex);O->SetNumberField(TEXT("style"),StyleId);
    O->SetNumberField(TEXT("elapsed_seconds"),Elapsed);O->SetNumberField(TEXT("source_seconds"),SourceTime);
    O->SetNumberField(TEXT("overlay_frames"),TotalOverlayFrames);O->SetNumberField(TEXT("flash_pairs"),TotalFlashes);
    O->SetNumberField(TEXT("floating_frames"),TotalNumberFrames);O->SetNumberField(TEXT("cost_commits"),CostCommits);O->SetNumberField(TEXT("target_commits"),TargetCommits);
    O->SetNumberField(TEXT("beam_frames"),TotalBeamFrames);O->SetNumberField(TEXT("color_cycle_frames"),TotalCycleFrames);O->SetNumberField(TEXT("ice_frames"),TotalIceFrames);
    O->SetNumberField(TEXT("earthquake_frames"),TotalQuakeFrames);O->SetNumberField(TEXT("earthquake_prelude_frames"),TotalQuakePreludeFrames);
    O->SetNumberField(TEXT("teleport_circles"),TotalTeleportCircles);O->SetNumberField(TEXT("teleport_open_frames"),TotalTeleportOpenFrames);
    O->SetNumberField(TEXT("teleport_rows"),TotalTeleportRows);O->SetNumberField(TEXT("teleport_close_frames"),TotalTeleportCloseFrames);
    O->SetNumberField(TEXT("teleport_position_commits"),TeleportPositionCommits);
    O->SetNumberField(TEXT("spell"),SpellId);
    O->SetBoolField(TEXT("teleport_external"),ExternalTeleport);
    O->SetBoolField(TEXT("teleport_blocked"),TeleportBlocked()&&Remaining<=0.);
    O->SetBoolField(TEXT("teleport_incoming"),TeleportIncoming);
    O->SetBoolField(TEXT("teleport_item"),Caller==fd2::FieldEffectCaller::Item);
    O->SetNumberField(TEXT("teleport_target"),Targets.Num()==1?Targets[0].value:-1);
    fd2::Cell From=TeleportOrigin,To=TeleportDestination;
    if(TeleportActive()&&Core)
    {
        To=Core->State().pending.destination;
        if(Stage==EStage::Preflash&&Targets.Num()==1)if(const auto* U=Core->FindUnit(Targets[0]))From=U->cell;
    }
    auto Cell=[](fd2::Cell C){auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("x"),C.x);V->SetNumberField(TEXT("y"),C.y);return V;};
    O->SetObjectField(TEXT("teleport_origin"),Cell(From));O->SetObjectField(TEXT("teleport_destination"),Cell(To));
    O->SetArrayField(TEXT("receipt_groups"),ReceiptGroups);
    O->SetNumberField(TEXT("queued_glyphs"),Digits.Num());return O;
}
