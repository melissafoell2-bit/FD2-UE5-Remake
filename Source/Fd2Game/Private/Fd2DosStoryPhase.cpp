#include "Fd2DosStory.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"

namespace {
bool PhaseTables(const TSharedPtr<FJsonObject>& Json,std::array<uint8,30>& Player,
                 std::array<uint8,30>& Enemy,FString& Error)
{
    const TSharedPtr<FJsonObject>* Music=nullptr;
    if(!Json || !Json->TryGetObjectField(TEXT("music_tables"),Music))
    {Error=TEXT("Original phase music tables are absent");return false;}
    const auto Read=[&](const TCHAR* Key,std::array<uint8,30>& Out)
    {
        const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
        if(!(*Music)->TryGetArrayField(Key,Values) || Values->Num()!=30)
        {Error=TEXT("Original phase music table must contain exactly30 source bytes");return false;}
        for(int32 I=0;I<30;++I){double Value=0.;
            if(!(*Values)[I]->TryGetNumber(Value) || !FMath::IsFinite(Value) || Value<0. || Value>255. || FMath::FloorToDouble(Value)!=Value)
            {Error=TEXT("Original phase music table has a nonbyte value");return false;}
            Out[I]=static_cast<uint8>(Value);
        }
        return true;
    };
    return Read(TEXT("track1"),Player) && Read(TEXT("track2"),Enemy);
}
bool PhaseResult(const fd2::CommandResult& Result,FString& Error)
{if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;}
}

bool FFd2DosStory::BeginSourcePhaseCaller(fd2::Camp Camp,int32 Turn,FString& Error)
{
    std::array<uint8,30> Player,Enemy;if(!PhaseTables(Database,Player,Enemy,Error))return false;
    SourceExecutionSeconds=SourceClockSeconds;
    return PhaseResult(Context.BeginPhaseCaller(Camp,Turn,{Player,Enemy},[&](const fd2::SourcePhaseMusicRequest& Request)
    {
        View.SourcePc=Request.sourcePc;
        const bool Ok=RequestSourceMusic(Request.track,Request.loopCount,Error,SourceExecutionSeconds);
        return fd2::CommandResult{Ok,Ok?std::string{}:std::string(TCHAR_TO_UTF8(*Error))};
    }),Error);
}

bool FFd2DosStory::ContinuePhaseEventsAfterPrelude(FString& Error)
{
    std::optional<fd2::SourceDispatchRequest> Request;
    if(!PhaseResult(Context.NextPhaseEvent(Request),Error))return false;
    PhaseEventQueue=Request.has_value();
    if(Request){
        RefreshActorsFromCore();if(!StartDispatch(*Request,Error))return false;
        // A coarse host frame can finish the card between frame endpoints.
        // Preserve that exact source RET time for the first D primitive.
        Pump(SourceExecutionSeconds);if(View.Faulted)Error=View.Error;
    }else {View.Active=false;View.Completed=true;View.Primitive=0;++View.Revision;}
    return Error.IsEmpty();
}

bool FFd2DosStory::BindPhaseRasterMemory(FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy || !RasterAssets)
    {Error=TEXT("Original phase presentation needs the current field surface callbacks");return false;}
    if(CommandRing.Active() || EndingRasterActive || PhaseRasterActive)
    {Error=TEXT("Original phase presentation overlaps another raw VGA caller");return false;}
    PullSourcePresentation();if(View.Faulted){Error=View.Error;return false;}
    SourceFieldRead(Frame);
    if(Frame.SourceSurfaceActive() || Frame.Pixels().Num()!=64000 || Frame.PaletteColors().Num()!=256 ||
       (!Frame.SourceKnownMask().IsEmpty() && Frame.SourceKnownMask().Num()!=64000))
    {Error=TEXT("Original phase entry requires the actual320x200 display and its complete known-byte plane");return false;}
    uint32 Pointer=0,Base=0;uint8 Archive=0;int32 Chunk=-1;
    const bool Bound=Context.ReadGlobal(0x3a81,4,Pointer).ok;
    if(Bound){
        if(!Pointer || !ResourceIdentity(Vm,Pointer,Archive,Chunk,Base) || Archive!='O' || Chunk!=5)
        {Error=TEXT("Original phase3A81 does not identify its live FDOTHER5 allocation");return false;}
    }else {
        if(HasSourceHeap()){Error=TEXT("Shared startup did not bind original3A81 before the phase caller");return false;}
        TArray<uint8> Bytes;
        if(!ReadSourceChunk('O',5,Bytes,Error) || !MapSourceAllocation(Vm,'O',5,Bytes,Pointer,Error) ||
           !PhaseResult(Context.BindGlobal(0x3a81,4,Pointer),Error))return false;
        PhaseResourcesHydrated=true; // explicitly legacy immutable payload, never a claimed E902 heap history
    }
    TArray<FColor> Palette;uint32 PalettePointer=0;
    if(!ReadSourcePalette(Context,Vm,Palette,PalettePointer,Error))return false;
    uint32 ActualField=0,SemanticField=0;
    if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,ActualField,Error) ||
       !Context.ReadGlobal(0x3a49,4,SemanticField).ok || SemanticField!=ActualField)
    {if(Error.IsEmpty())Error=TEXT("Original phase3A49 is not its current physical allocation");return false;}
    // A renderer frame is a real write producer. Transfer exactly its current
    // VGA bytes and provenance, rather than an old VM title/dialogue snapshot.
    std::vector<uint8> Pixels(Frame.Pixels().GetData(),Frame.Pixels().GetData()+64000),Known(64000,0);
    if(!Frame.SourceKnownMask().IsEmpty())Known.assign(Frame.SourceKnownMask().GetData(),Frame.SourceKnownMask().GetData()+64000);
    bool VgaMapped=false;
    for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000u){
        if(Region.bytes.size()!=64000 || !Region.writable)
        {Error=TEXT("Original phase VGA mapping has an incompatible physical extent");return false;}
        VgaMapped=true;break;
    }
    if(!PhaseResult(VgaMapped?Vm.WriteMemoryKnown(0xa0000u,Pixels,Known):Vm.MapMemoryKnown(0xa0000u,std::move(Pixels),std::move(Known),true),Error))return false;
    constexpr uint32 Scratch=FFd2DosSourceRaster::Object3Base+FFd2DosSourceRaster::ScratchOffset;
    bool HasScratch=false;
    for(const auto& Region:Vm.State().memory)if(Region.address==Scratch){
        if(Region.bytes.size()!=FFd2DosSourceRaster::ScratchLength || !Region.writable)
        {Error=TEXT("Original phase raster scratch has an incompatible source span");return false;}
        HasScratch=true;break;
    }
    // 13656/135B9 writes the dimensions at8027B4..7. The other admitted
    // scratch bytes remain unknown until an actual source write occurs.
    if(!HasScratch && !PhaseResult(Vm.MapUninitialized(Scratch,FFd2DosSourceRaster::ScratchLength,true),Error))return false;
    return true;
}

bool FFd2DosStory::BeginPhaseRaster(fd2::Camp Camp,const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!Context.State().phasePrelude || Camp==fd2::Camp::Npc)
    {Error=TEXT("Original phase raster has no suspended17A53 caller");return false;}
    PhaseRaster={};PhaseRasterActive=true;PhaseRasterFramePending=false;PhaseReturnSeconds=-1.;PhaseReturnUnusedSeconds=0.;
    PhaseStartedSeconds=SourceExecutionSeconds;PhaseLastEvent.Reset();PhaseLastEventValue=0;PhaseLastEventSeconds=SourceExecutionSeconds;
    View.Active=true;View.Completed=false;View.Primitive=0x17a53;
    View.DialogVisible=View.TextPrinting=View.AwaitingConfirmation=false;
    FFd2PhaseRasterHost Host;
    Host.ReadGlobal=[this](uint32 Address,unsigned Width,uint32& Value,FString& Why)
    {return ReadSourceMemory(Address,Width,Value,Why);};
    Host.WriteGlobal=[this](uint32 Address,unsigned Width,uint32 Value,FString& Why)
    {
        if(Width!=4 || (Address!=0x3a2c && Address!=0x1a83))
        {Why=TEXT("Phase raster requested a noncaller global write");return false;}
        return PhaseResult(Context.BindGlobal(Address,Width,Value),Why);
    };
    Host.ClearActedFlags=[this](FString& Why)
    {
        if(!PhaseResult(Context.ClearPhaseActedFlags(),Why))return false;
        RefreshActorsFromCore();return true;
    };
    Host.FlushKeys=[this](){FlushExternalTextKeys();};
    Host.PaletteWritten=[this](double Seconds,const TArray<FColor>&)
    {SourceExecutionSeconds=Seconds;NotePaletteWrite(Seconds);View.MoviePaletteActive=true;};
    Host.DrawField=[this](EFd2PhaseFieldPart Part,double Seconds,FFd2IndexedCanvas& Target,FString& Why)
    {
        SourceExecutionSeconds=Seconds;PullSourcePresentation();
        if(View.Faulted){Why=View.Error;return false;}
        const bool Full=Part==EFd2PhaseFieldPart::Full;
        if(Full)AdvanceIconClock(1,Seconds); // original100C5 exactly once
        if(View.Faulted){Why=View.Error;return false;}
        if(!ImportSourceFieldSurface(Target,0,Why))return false;
        const auto DrawPart=Full?EFd2FieldEffectDrawPart::Full:
            Part==EFd2PhaseFieldPart::Terrain?EFd2FieldEffectDrawPart::TerrainOnly:EFd2FieldEffectDrawPart::UnitsAndForeground;
        const bool Drawn=SourceFieldDraw(Target,DrawPart,Seconds,192,Full,Why) && ExportSourceFieldSurface(Target,Why);
        Target.EndSourceSurface();if(!Drawn)return false;
        PullSourcePresentation();View.MoviePaletteActive=true;
        if(View.Faulted){Why=View.Error;return false;}
        return true; // FFd2DosPhaseRaster alone performs the sourceF5F8
    };
    PhaseRaster.SetEventObserver([this](const TCHAR* Kind,double Seconds,int32 Value)
    {PhaseLastEvent=Kind;PhaseLastEventSeconds=Seconds;PhaseLastEventValue=Value;});
    PhaseRaster.SetFrameObserver([this](const TCHAR*,uint32 Pc,double Seconds,const FFd2IndexedCanvas& Target)
    {
        SourceExecutionSeconds=Seconds;View.SourcePc=Pc;
        // Target already reflects the actual VM VGA. This is GPU delivery,
        // not another F5F8, field copy, redraw, clock or palette computation.
        SourceFieldCopy(Target,static_cast<int32>(Pc));++View.Revision;
    });
    if(!PhaseRaster.Begin(Vm,Frame,Camp==fd2::Camp::Enemy?EFd2PhaseSide::Enemy:EFd2PhaseSide::Friend,
                          SourceExecutionSeconds,MoveTemp(Host),Error))return false;
    ++View.Revision;return true;
}

bool FFd2DosStory::AdvancePhaseRaster(double Seconds,FString& Error)
{
    if(!PhaseRasterActive){Error=TEXT("No source phase presentation is active");return false;}
    if(!PhaseRaster.Advance(Seconds,Error))return false;
    SourceExecutionSeconds=PhaseRaster.SourceSeconds();View.SourcePc=PhaseRaster.SourcePc();
    std::array<uint8,30> Player,Enemy;
    const auto Complete=[&]()
    {
        if(!PhaseTables(Database,Player,Enemy,Error))return false;
        return PhaseResult(Context.CompletePhasePrelude({Player,Enemy},[&](const fd2::SourcePhaseMusicRequest& Request)
        {
            View.SourcePc=Request.sourcePc;
            const bool Ok=RequestSourceMusic(Request.track,Request.loopCount,Error,SourceExecutionSeconds);
            return fd2::CommandResult{Ok,Ok?std::string{}:std::string(TCHAR_TO_UTF8(*Error))};
        }),Error);
    };
    if(PhaseRaster.NeedsFriendMusic()){
        const double Unused=PhaseRaster.UnusedSeconds();
        if(!Complete() || !PhaseRaster.ResumeFriendMusic(Error) || !PhaseRaster.Advance(Unused,Error))return false;
        SourceExecutionSeconds=PhaseRaster.SourceSeconds();View.SourcePc=PhaseRaster.SourcePc();
    }
    ++View.Revision;
    if(!PhaseRaster.Finished())return true;
    const double Unused=PhaseRaster.UnusedSeconds();
    if(!Complete())return false;
    PhaseRasterActive=false;View.MoviePaletteActive=false;
    View.Active=false;View.Completed=true;View.Primitive=0;
    PullSourcePresentation();if(View.Faulted){Error=View.Error;return false;}
    PhaseRasterFramePending=true; // a new D dispatch or actual redraw invalidates this completed VGA receipt
    if(!ContinuePhaseEventsAfterPrelude(Error))return false;
    // The first D caller starts at the exact card/TURN return, then consumes
    // only the remainder already belonging to this same host frame.
    if(Unused>0. && View.Active)Advance(Unused,SourceClockSeconds);
    if(View.Faulted){Error=View.Error;return false;}
    return true;
}

void FFd2DosStory::RecordPhaseContinuation()
{
    if(!PhaseContinuationTracking || View.Active || View.Faulted)return;
    PhaseReturnSeconds=SourceExecutionSeconds;
    PhaseReturnUnusedSeconds=FMath::Max(0.,SourceClockSeconds-SourceExecutionSeconds);
    PhaseContinuationReady=true;
}

bool FFd2DosStory::TakeSourcePhaseContinuation(double& Seconds,double& Unused)
{
    if(!PhaseContinuationReady || View.Active || View.Faulted)return false;
    Seconds=PhaseReturnSeconds;Unused=PhaseReturnUnusedSeconds;
    // The host retains its frame end; only this source caller clock moves to
    // RET so synchronous poison/C/countdown/17CCA occur at the correct time.
    SourceClockSeconds=SourceExecutionSeconds=Seconds;PhaseContinuationReady=false;
    return true;
}

bool FFd2DosStory::FinishPhaseCaller(FString& Error)
{
    if(!RequireIdleCampaign(Error))return false;
    std::array<uint8,30> Player,Enemy;if(!PhaseTables(Database,Player,Enemy,Error))return false;
    fd2::SourceDispatchCompletion Completion;
    const auto Result=Context.CompletePhaseCaller({Player,Enemy},[&](const fd2::SourcePhaseMusicRequest& Request)
    {
        View.SourcePc=Request.sourcePc;
        const bool Ok=RequestSourceMusic(Request.track,Request.loopCount,Error,SourceClockSeconds);
        return fd2::CommandResult{Ok,Ok?std::string{}:std::string(TCHAR_TO_UTF8(*Error))};
    },Completion);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    View.AwaitingCallerCompletion=false;PhaseContinuationTracking=PhaseContinuationReady=false;
    if(PlayerPhaseOuterActive && (Core->State().outcome!=fd2::BattleOutcome::Ongoing || Core->State().phase==fd2::Camp::Friend))
    {if(!FinishPlayerPhaseOuter(Core->State().outcome==fd2::BattleOutcome::Ongoing,Error))return false;}
    if(Completion.next){
        if(!StartDispatch(*Completion.next,Error))return false;
        Pump();if(View.Faulted)Error=View.Error;
    }else {if(!View.Active)View.Completed=true;++View.Revision;}
    return Error.IsEmpty();
}
