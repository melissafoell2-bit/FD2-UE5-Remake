#include "Fd2DosStory.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosFieldEffects.h"

bool FFd2DosStory::ReadRestIconByte(uint32 FrameIndex,uint32 Offset,uint8& Value,FString& Error)
{
    const uint32 Slot=FrameIndex/12,FrameNumber=FrameIndex%12;uint32 Count=0;
    if(!ReadSourceMemory(0x3bdf,4,Count,Error)||Slot>=Count)
    {if(Error.IsEmpty())Error=TEXT("Original rest3A61 cache slot is not bound");return false;}
    if(HasSourceHeap()){
        uint32 Base=0,Relative=0,Byte=0;
        if(!ReadSourceMemory(0x3a61,4,Base,Error)||!Vm.ReadMemory(Base+FrameIndex*4,4,Relative)||
           uint64(Base)+Relative+Offset>MAX_uint32||!Vm.ReadMemory(Base+Relative+Offset,1,Byte))
        {if(Error.IsEmpty())Error=TEXT("Original rest icon reads an unknown live cache byte");return false;}
        Value=Byte;return true;
    }
    // Old idle snapshots saved the semantic E761 slot/form table but not its
    // compressed cache allocation. Resolve the immutable original stream,
    // without claiming a new source allocation or changing raw+2.
    uint32 Form=0;if(!ReadSourceMemory(0x3b17+Slot*4,4,Form,Error))return false;
    if(Form>=140){Error=TEXT("Legacy rest icon form is outside pinned FDICON.B24");return false;}
    if(RestIconArchive.IsEmpty()&&!ReadSourceArchive('I',RestIconArchive,Error))return false;
    const uint32 Entry=6+(Form*12+FrameNumber)*4;
    if(uint64(Entry)+8>uint64(RestIconArchive.Num())){Error=TEXT("Legacy original icon offset table is truncated");return false;}
    const auto U32=[this](uint32 At){return uint32(RestIconArchive[At])|(uint32(RestIconArchive[At+1])<<8)|(uint32(RestIconArchive[At+2])<<16)|(uint32(RestIconArchive[At+3])<<24);};
    const uint32 Begin=U32(Entry),End=U32(Entry+4);
    if(End<Begin||End>uint32(RestIconArchive.Num())||uint64(Begin)+Offset>=End)
    {Error=TEXT("Legacy original24x24 icon stream is truncated");return false;}
    RestIconsHydrated=true;Value=RestIconArchive[Begin+Offset];return true;
}

bool FFd2DosStory::BeginSourceRest(FString& Error,double Seconds)
{
    if(!RequireIdleCampaign(Error))return false;
    const auto& State=Core->State();
    if(State.phase!=fd2::Camp::Friend||State.sourcePhaseStage!=fd2::SourcePhaseStage::None||
       State.pending.deferAiCompletion||State.movePreview.active||State.outcome!=fd2::BattleOutcome::Ongoing||
       Context.State().active||Context.State().pendingGateCaller||!Vm.State().halted||Vm.State().yielded)
    {Error=TEXT("Original player rest requires an idle player EndPhase boundary");return false;}
    if(!FMath::IsFinite(Seconds)){Error=TEXT("Original rest source time is invalid");return false;}
    if(Seconds<0.)Seconds=SourceClockSeconds;
    if(!SourceFieldRead||!SourceFieldDraw||!SourceFieldCopy||!RasterAssets)
    {Error=TEXT("Original rest prefix requires the live field surface callbacks");return false;}
    if(!FlushSourceMemory(Error))return false;
    FFd2IndexedCanvas Screen;SourceFieldRead(Screen);
    if(Screen.SourceSurfaceActive()||Screen.Pixels().Num()!=64000||Screen.PaletteColors().Num()!=256||
       (!Screen.SourceKnownMask().IsEmpty()&&Screen.SourceKnownMask().Num()!=64000))
    {Error=TEXT("Original rest entry requires actual320x200 display bytes and known mask");return false;}
    uint32 Field=0,ActualField=0;
    if(!ReadSourceMemory(0x3a49,4,Field,Error)||!FFd2DosSourceRaster::FieldBackingAddress(Vm,ActualField,Error)||Field!=ActualField)
    {if(Error.IsEmpty())Error=TEXT("Original rest3A49 is not the current field allocation");return false;}
    std::vector<uint8> Pixels(Screen.Pixels().GetData(),Screen.Pixels().GetData()+64000),Known(64000,0);
    if(!Screen.SourceKnownMask().IsEmpty())Known.assign(Screen.SourceKnownMask().GetData(),Screen.SourceKnownMask().GetData()+64000);
    const bool Mapped=std::any_of(Vm.State().memory.begin(),Vm.State().memory.end(),[](const auto& R){return R.address==0xa0000u;});
    const auto VgaWrite=Mapped?Vm.WriteMemoryKnown(0xa0000,Pixels,Known):Vm.MapMemoryKnown(0xa0000,MoveTemp(Pixels),MoveTemp(Known),true);
    if(!VgaWrite.ok){Error=UTF8_TO_TCHAR(VgaWrite.message.c_str());return false;}
    RestRaster={};RestRasterFramePending=false;RestIconsHydrated=false;RestIconArchive.Reset();
    PhaseRasterFramePending=false;PhaseContinuationTracking=true;PhaseContinuationReady=false;
    SourceExecutionSeconds=SourceClockSeconds=Seconds;RestStartedSeconds=Seconds;
    FFd2RestRasterHost Host;
    Host.ReadSource=[this](uint32 Address,unsigned Width,uint32& V,FString& Why){return ReadSourceMemory(Address,Width,V,Why);};
    Host.WriteSource=[this](uint32 Address,unsigned Width,uint32 V,FString& Why){
        if(Context.WriteMemory(Address,Width,V)!=fd2::VmMemoryResult::Handled)
        {Why=TEXT("Original rest write is not owned by the source context");return false;}
        return FlushSourceMemory(Why);
    };
    Host.ReadIconByte=[this](uint32 FrameIndex,uint32 Offset,uint8& V,FString& Why){return ReadRestIconByte(FrameIndex,Offset,V,Why);};
    Host.Sound=[this](uint32 Handle,int32 Sub,int32 Loops,double At,FString& Why){SourceExecutionSeconds=At;return RequestSourceSample(Handle,Sub,Loops,0,Why);};
    Host.DrawFull=[this](double At,FFd2IndexedCanvas& Target,FString& Why){
        SourceExecutionSeconds=At;RefreshActorsFromCore();PullSourcePresentation();AdvanceIconClock(1,At);
        if(View.Faulted){Why=View.Error;return false;}
        if(!ImportSourceFieldSurface(Target,0,Why))return false;
        const bool Ok=SourceFieldDraw(Target,EFd2FieldEffectDrawPart::Full,At,192,true,Why)&&ExportSourceFieldSurface(Target,Why);
        Target.EndSourceSurface();if(!Ok)return false;PullSourcePresentation();
        if(View.Faulted){Why=View.Error;return false;}return true; // RestRaster alone performs finalF5F8.
    };
    RestRaster.SetFrameObserver([this](const TCHAR*,uint32 Pc,double At,const FFd2IndexedCanvas& Target){
        SourceExecutionSeconds=At;View.SourcePc=Pc;SourceFieldCopy(Target,static_cast<int32>(Pc));++View.Revision;
    });
    RestRaster.SetEventObserver([this](const TCHAR* Kind,uint32 Pc,double At,int32 Value){
        SourceExecutionSeconds=At;View.SourcePc=Pc;RestLastEvent=Kind;RestLastEventValue=Value;RestLastEventSeconds=At;
    });
    RestRasterActive=true;View.Active=true;View.Completed=false;View.Primitive=0x17a53;
    View.DialogVisible=View.TextPrinting=View.AwaitingConfirmation=false;
    if(!RestRaster.Begin(Vm,Screen,Seconds,MoveTemp(Host),Error)){Fail(Error);return false;}
    ++View.Revision;return true;
}

bool FFd2DosStory::AdvanceSourceRest(FString& Error)
{
    // Entry can occur at the end of this Tick while consuming a menu result.
    // Use only time since the actual source entry; never add the full Tick again.
    if(!RestRaster.Advance(FMath::Max(0.,SourceClockSeconds-RestRaster.SourceSeconds()),Error))return false;
    SourceExecutionSeconds=RestRaster.SourceSeconds();View.SourcePc=RestRaster.SourcePc();
    if(!RestRaster.Finished())return true;
    RestRasterActive=false;RestRasterFramePending=true;
    View.Active=false;View.Completed=true;View.Primitive=0;
    // The exact second pass already wrote HP and raw acted through Context.
    // Game.EndPhase now only advances the existing source-managed NPC boundary.
    const auto Result=Core->EndPhase();
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}
    RefreshActorsFromCore();PullSourcePresentation();if(View.Faulted){Error=View.Error;return false;}
    RecordPhaseContinuation();++View.Revision;return true;
}
