#include "Fd2DosStory.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosFieldEffects.h"
namespace {
bool CommandResult(const fd2::CommandResult& R,FString& Error)
{if(!R.ok)Error=UTF8_TO_TCHAR(R.message.c_str());return R.ok;}
}

void FFd2DosStory::SetSourceCommandDrawHosts(TFunction<bool(FFd2IndexedCanvas&,double,FString&)> Hud,
    TFunction<bool(FFd2IndexedCanvas&,int32,double,FString&)> Center)
{SourceCommandHud=MoveTemp(Hud);SourceCommandCenter=MoveTemp(Center);}

bool FFd2DosStory::RefreshCommandRingFrame(uint32 Pc,double Seconds,FString& Error)
{
    fd2::VmMemoryRegion Vga;if(!FFd2DosSourceRaster::CaptureMemory(Vm,0xa0000,64000,Vga,Error))return false;
    CommandRingPixels.Empty(64000);CommandRingPixels.Append(Vga.bytes.data(),64000);
    CommandRingKnown.Empty(64000);CommandRingKnown.Append(Vga.initialized.data(),64000);
    CommandRingPalette=ExternalUiPalette;CommandRingPc=Pc;
    SourceExecutionSeconds=SourceClockSeconds=Seconds;
    FFd2IndexedCanvas Frame;if(!DrawSourceCommandRing(Frame,Error))return false;
    SourceFieldCopy(Frame,static_cast<int32>(Pc));++CommandRingWrites;++View.Revision;return true;
}
bool FFd2DosStory::DrawSourceCommandRing(FFd2IndexedCanvas& Frame,FString& Error) const
{
    if(CommandRingPixels.Num()!=64000||CommandRingKnown.Num()!=64000||CommandRingPalette.Num()!=256)
    {Error=TEXT("Original command ring has no complete VGA receipt");return false;}
    Frame.SetPalette(CommandRingPalette);
    for(int32 I=0;I<64000;++I)Frame.SourcePixel(I%320,I/320,CommandRingPixels[I],CommandRingKnown[I]!=0);
    return true;
}
bool FFd2DosStory::CommandRingFieldLeaf(uint32 Pc,int32 Slot,double Seconds,FString& Error)
{
    SourceExecutionSeconds=Seconds;
    if(Pc==0x100c5){AdvanceIconClock(1,Seconds);if(View.Faulted)Error=View.Error;return !View.Faulted;}
    if(Pc!=0xf636&&Pc!=0xfef1&&Pc!=0x1843b&&Pc!=0xff28)
    {Error=TEXT("Unowned original command-ring field leaf");return false;}
    PullSourcePresentation();RefreshActorsFromCore();if(View.Faulted){Error=View.Error;return false;}
    FFd2IndexedCanvas Target;Target.SetPalette(CommandRingPalette);if(!ImportSourceFieldSurface(Target,0,Error))return false;
    bool Drawn=false;
    if(Pc==0x1843b)Drawn=SourceCommandHud(Target,Seconds,Error);
    else if(Pc==0xff28)Drawn=SourceCommandCenter(Target,Slot,Seconds,Error);
    else Drawn=SourceFieldDraw(Target,Pc==0xf636?EFd2FieldEffectDrawPart::TerrainOnly:EFd2FieldEffectDrawPart::UnitsAndForeground,Seconds,192,false,Error);
    Drawn=Drawn&&ExportSourceFieldSurface(Target,Error);
    CommandRingPalette=ExternalUiPalette=Target.PaletteColors();Target.EndSourceSurface();return Drawn;
}
bool FFd2DosStory::BeginSourceCommandRing(const std::array<uint32,4>& Ids,const std::array<uint32,4>& Disabled,
    int32 Selected,double Seconds,FString& Error)
{
    if(!RequireIdleCampaign(Error)||CommandRing.Active()||SourceEndPhaseMenuActive()||PlayerPhaseOuterActive)return false;
    if(!FMath::IsFinite(Seconds)||Seconds<0.||!SourceCommandHud||!SourceCommandCenter)
    {Error=TEXT("Original command entry requires source time,1843B and raw-slot FF28 hosts");return false;}
    FFd2IndexedCanvas Frame;if(!BindPhaseRasterMemory(Frame,Error)||!FlushSourceMemory(Error))return false;
    uint32 Pointer=0,Base=0;uint8 Archive=0;int32 Chunk=-1;
    if(Context.ReadGlobal(0x3a89,4,Pointer).ok){
        if(!ResourceIdentity(Vm,Pointer,Archive,Chunk,Base)||Archive!='O'||Chunk!=2)
        {Error=TEXT("Original command3A89 is not its live FDOTHER2 resource");return false;}
    }else{
        if(HasSourceHeap()){Error=TEXT("Original shared startup command resource is absent");return false;}
        TArray<uint8> Bytes;if(!ReadSourceChunk('O',2,Bytes,Error)||!MapSourceAllocation(Vm,'O',2,Bytes,Pointer,Error)||
            !CommandResult(Context.BindGlobal(0x3a89,4,Pointer),Error))return false;
    }
    if(!Context.ReadGlobal(0x3a71,4,Pointer).ok){
        if(HasSourceHeap()){Error=TEXT("Original233AB command background pointer is unbound");return false;}
        // Old no-heap checkpoints predate this consumer. The initialized LE
        // DWORD is exactly zero, not a reconstructed72x72 screen capture.
        if(!CommandResult(Context.BindGlobal(0x3a71,4,0),Error))return false;
    }
    CommandRing={};CommandRingPixels.Reset();CommandRingKnown.Reset();CommandRingWrites=0;
    CommandRingPalette=ExternalUiPalette=Frame.PaletteColors();CommandRingPc=0x14b64;
    RestMenuHeld=false;SourceExecutionSeconds=SourceClockSeconds=Seconds;
    FFd2CommandRingHost Host;
    Host.Read=[this](uint32 A,unsigned W,uint32& V,FString& Why){return ReadSourceMemory(A,W,V,Why);};
    Host.Write=[this](uint32 A,unsigned W,uint32 V,FString& Why){return CommandResult(Context.BindGlobal(A,W,V),Why)&&FlushSourceMemory(Why);};
    Host.Allocate=[this](uint32 N,uint32& A,FString& Why){return FlushSourceMemory(Why)&&FFd2DosSourceRaster::Allocate(Vm,N,A,Why);};
    Host.Release=[this](uint32 A,FString& Why){return FFd2DosSourceRaster::Release(Vm,A,Why);};
    Host.FieldLeaf=[this](uint32 Pc,int32 Slot,double At,FString& Why){return CommandRingFieldLeaf(Pc,Slot,At,Why);};
    Host.PalettePoll=[this](double At,FString& Why){if(!ObserveExternalTextPalette(At,Why))return false;CommandRingPalette=ExternalUiPalette;return true;};
    Host.Sound=[this](uint32 Handle,int32 Sub,int32 Loops,double At,FString& Why){SourceExecutionSeconds=At;return RequestSourceSample(Handle,Sub,Loops,0,Why);};
    Host.FlushKeys=[this](){TextSkipKeyPending=EndingKeyPending=false;};
    Host.CopyObserver=[this](uint32 Pc,double At,FString& Why){return RefreshCommandRingFrame(Pc,At,Why);};
    if(!CommandRing.Begin(Vm,Ids,Disabled,Selected,Seconds,MoveTemp(Host),Error))return false;
    CommandRingPc=CommandRing.SourcePc();return true;
}
bool FFd2DosStory::ObserveSourceCommandRing(double Seconds,int32 Scan,int32& Selected,int32& Result,FString& Error)
{
    SourceExecutionSeconds=SourceClockSeconds=Seconds;
    if(!CommandRing.Observe(Seconds,Scan,Selected,Result,Error))return false;
    CommandRingPc=CommandRing.SourcePc();return true;
}
bool FFd2DosStory::ReconfigureSourceCommandRing(const std::array<uint32,4>& Ids,const std::array<uint32,4>& Disabled,FString& Error)
{return CommandRing.Reconfigure(Ids,Disabled,Error);}
bool FFd2DosStory::CloseSourceCommandRing(double Seconds,FString& Error)
{
    SourceExecutionSeconds=SourceClockSeconds=Seconds;
    if(!CommandRing.Close(Seconds,Error))return false;
    CommandRingPc=0x14f3f;return true;
}
