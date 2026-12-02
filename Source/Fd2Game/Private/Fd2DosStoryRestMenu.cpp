#include "Fd2DosStory.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2SourceHeapVm.h"
#include "InputCoreTypes.h"
#include "Misc/ScopeExit.h"
namespace {
bool MenuCommand(const fd2::CommandResult& R,FString& Error){if(!R.ok)Error=UTF8_TO_TCHAR(R.message.c_str());return R.ok;}
}

bool FFd2DosStory::RefreshRestMenuFrame(uint32 Pc,double Seconds,bool Deliver,FString& Error)
{
    fd2::VmMemoryRegion Vga;if(!FFd2DosSourceRaster::CaptureMemory(Vm,0xa0000,64000,Vga,Error))return false;
    RestMenuPixels.Empty(64000);RestMenuPixels.Append(Vga.bytes.data(),64000);
    RestMenuKnown.Empty(64000);RestMenuKnown.Append(Vga.initialized.data(),64000);
    if(ExternalUiPalette.Num()==256)RestMenuPalette=ExternalUiPalette;
    ExternalUiPixels=RestMenuPixels;ExternalUiFrameValid=true;
    RestMenuClock=SourceExecutionSeconds=Seconds;RestMenuPc=Pc;RestMenuHeld=true;
    if(Deliver){
        if(!SourceFieldCopy){Error=TEXT("Original menu has no VGA delivery callback");return false;}
        FFd2IndexedCanvas Frame;DrawSourceEndPhaseMenu(Frame);SourceFieldCopy(Frame,static_cast<int32>(Pc));++RestMenuWrites;++View.Revision;
    }
    return true;
}
void FFd2DosStory::DrawSourceEndPhaseMenu(FFd2IndexedCanvas& Canvas)
{
    if(RestMenuPixels.Num()!=64000||RestMenuKnown.Num()!=64000||RestMenuPalette.Num()!=256)
    {Fail(TEXT("Original menu VGA receipt is incomplete"));return;}
    Canvas.SetPalette(RestMenuPalette);
    for(int32 I=0;I<64000;++I)Canvas.SourcePixel(I%320,I/320,RestMenuPixels[I],RestMenuKnown[I]!=0);
}

bool FFd2DosStory::RestMenuFieldLeaf(uint32 Pc,double Seconds,FString& Error)
{
    SourceExecutionSeconds=Seconds;
    if(Pc==0x100c5){AdvanceIconClock(1,Seconds);if(View.Faulted)Error=View.Error;return !View.Faulted;}
    const bool Full=Pc==0xf3f4;
    if(!Full&&Pc!=0xf636&&Pc!=0xfef1){Error=TEXT("Unowned source menu field leaf");return false;}
    if(Full)AdvanceIconClock(1,Seconds);
    PullSourcePresentation();RefreshActorsFromCore();if(View.Faulted){Error=View.Error;return false;}
    FFd2IndexedCanvas Target;Target.SetPalette(ExternalUiPalette);if(!ImportSourceFieldSurface(Target,0,Error))return false;
    const auto Part=Full?EFd2FieldEffectDrawPart::Full:Pc==0xf636?EFd2FieldEffectDrawPart::TerrainOnly:EFd2FieldEffectDrawPart::UnitsAndForeground;
    const bool Drawn=SourceFieldDraw(Target,Part,Seconds,192,Full,Error)&&ExportSourceFieldSurface(Target,Error);
    Target.EndSourceSurface();if(!Drawn)return false;ExternalUiPalette=RestMenuPalette=Target.PaletteColors();
    if(Full){
        uint32 Field=0;if(!ReadSourceMemory(0x3a49,4,Field,Error))return false;
        for(int32 Y=0;Y<192;++Y){fd2::VmMemoryRegion Row;
            if(!FFd2DosSourceRaster::CaptureMemory(Vm,Field+0x8088+Y*456,312,Row,Error)||
               !MenuCommand(Vm.WriteMemoryKnown(0xa0504+Y*320,Row.bytes,Row.initialized),Error))return false;}
        // Only F3F4 owns its final F5F8. Confirmation F636/FEF1 do not.
        if(!RefreshRestMenuFrame(0xf3f4,Seconds,true,Error))return false;
    }
    return true;
}

bool FFd2DosStory::StartRestMenuText(int32 Entry,uint32 Destination,FString& Error)
{
    TGuardValue<bool> Inside(RestMenuInternalEntry,true);
    SourceExecutionSeconds=SourceClockSeconds=RestMenuClock;
    FlushExternalTextKeys();
    FFd2IndexedCanvas Frame;DrawSourceEndPhaseMenu(Frame);
    FFd2DosExternalTextRequest Request;Request.Entry=Entry;Request.Destination=Destination;
    if(!BeginExternalText(Request,Frame,Error))return false;
    View.Active=true;View.Completed=false;View.Primitive=0x136cc;RestMenuPc=0x136cc;
    return true;
}

bool FFd2DosStory::BeginSourceEndPhaseMenu(FString& Error,double Seconds)
{
    if(!RequireIdleCampaign(Error)||SourceEndPhaseMenuActive()||PlayerPhaseOuterActive)return false;
    if(Core->State().phase!=fd2::Camp::Friend||Core->State().sourcePhaseStage!=fd2::SourcePhaseStage::None||Core->State().movePreview.active||
       Core->State().outcome!=fd2::BattleOutcome::Ongoing)
    {Error=TEXT("Original Request4 requires the idle player field command return");return false;}
    if(Seconds<0.)Seconds=SourceClockSeconds;
    if(!FMath::IsFinite(Seconds)||Seconds<0.){Error=TEXT("Original Request4 source time is invalid");return false;}
    FFd2IndexedCanvas Frame;if(!BindPhaseRasterMemory(Frame,Error)||!FlushSourceMemory(Error))return false;
    // Three immutable source archives: original startup O4 font/O5 box/O2 commands.
    // A legacy idle save may explicitly hydrate their raw payload, not a claimed allocation history.
    for(const auto Pair:{TPair<uint32,int32>(0x3a75,4),TPair<uint32,int32>(0x3a89,2)}){
        uint32 Pointer=0,Base=0;uint8 Archive=0;int32 Chunk=-1;
        if(Context.ReadGlobal(Pair.Key,4,Pointer).ok){
            if(!ResourceIdentity(Vm,Pointer,Archive,Chunk,Base)||Archive!='O'||Chunk!=Pair.Value)
            {Error=TEXT("Original menu startup archive is not its live resource");return false;}
        }else{
            if(HasSourceHeap()){Error=TEXT("Original shared startup menu resource is absent");return false;}
            TArray<uint8> Bytes;if(!ReadSourceChunk('O',Pair.Value,Bytes,Error)||!MapSourceAllocation(Vm,'O',Pair.Value,Bytes,Pointer,Error)||
               !MenuCommand(Context.BindGlobal(Pair.Key,4,Pointer),Error))return false;
        }
    }
    uint32 Previous=0;if(!Context.ReadGlobal(0x3a85,4,Previous).ok){
        if(HasSourceHeap()){Error=TEXT("Original startup DATO previous handle is unbound");return false;}
        // Object2 initialized DWORD3A85 is zero, used only for old no-heap snapshots.
        if(!MenuCommand(Context.BindGlobal(0x3a85,4,0),Error))return false;
    }
    SourceClockSeconds=SourceExecutionSeconds=RestMenuClock=RestMenuStarted=Seconds;
    RestWindow={};RestMenuStage=ERestMenuStage::Prompt;RestMenuHeld=false;RestMenuAccepted=false;
    // Preserve the first entry failure. A partial window cannot proceed to
    // text/1709B on the next Tick and replace the real error with a second one.
    ON_SCOPE_EXIT { if(!Error.IsEmpty())Fail(Error); };
    RestMenuWrites=0;RestMenuTextReturn=RestMenuHoldUntil=0.;RestMenuPalette=ExternalUiPalette=Frame.PaletteColors();
    ExternalUiSourceVga=true;View.Active=true;View.Completed=false;View.Primitive=0x16cb3;
    //14713 is a real unconditional F3F4 after the command-ring return.
    // Do not use a stale engine-rendered ring as16CB3's captured original screen.
    if(!RestMenuFieldLeaf(0xf3f4,Seconds,Error))return false;
    FFd2RestWindowHost Host;
    Host.ReadSource=[this](uint32 A,unsigned W,uint32& V,FString& Why){return ReadSourceMemory(A,W,V,Why);};
    Host.WriteSource=[this](uint32 A,unsigned W,uint32 V,FString& Why){return MenuCommand(Context.BindGlobal(A,W,V),Why)&&FlushSourceMemory(Why);};
    Host.Allocate=[this](uint32 Length,uint32& Pointer,FString& Why){return FlushSourceMemory(Why)&&FFd2DosSourceRaster::Allocate(Vm,Length,Pointer,Why);};
    Host.Release=[this](uint32 Pointer,FString& Why){return FFd2DosSourceRaster::Release(Vm,Pointer,Why);};
    Host.LoadPortrait=[this](uint32 PreviousHandle,int32 Portrait,uint32& Pointer,FString& Why){return LoadSourceResource(0x1a70,PreviousHandle,Portrait,Pointer,Why);};
    Host.FieldLeaf=[this](uint32 Pc,double At,FString& Why){return RestMenuFieldLeaf(Pc,At,Why);};
    Host.DrawFull=[this](double At,FString& Why){return RestMenuFieldLeaf(0xf3f4,At,Why);};
    Host.CopyObserver=[this](uint32 Pc,double At,FString& Why){return RefreshRestMenuFrame(Pc,At,true,Why);};
    Host.PalettePoll=[this](double At,FString& Why){if(!ObserveExternalTextPalette(At,Why))return false;RestMenuPalette=ExternalUiPalette;return true;};
    Host.Random=[this](uint32& Value,FString& Why){
        const auto Result=Context.Call(Vm,{0x4c32b,0x170c4,0});
        if(Result.disposition!=fd2::VmCallDisposition::Completed||!Result.writesEax){Why=UTF8_TO_TCHAR(Result.message.c_str());return false;}
        Value=Result.eax;return FlushSourceMemory(Why);};
    if(!RestWindow.Begin(Vm,75,Seconds,MoveTemp(Host),Error))return false;
    View.SpeakerPortrait=75;View.PortraitFrame=0;View.DialogVisible=true;View.DialogTop=View.PortraitRight=false;
    View.PortraitMirrored=true;View.PortraitPosition={8,115};TextOwnsBox=false;
    return StartRestMenuText(419,0xa9f23,Error);
}

bool FFd2DosStory::RestMenuAfterChoice(FString& Error)
{
    uint32 Selection=0;if(!ReadSourceMemory(0x3c57,4,Selection,Error))return false;
    RestMenuAccepted=RestWindow.ChoiceResult()==1&&Selection==0;
    if(!RestWindow.CloseChoice(RestMenuClock,Error))return false;
    RestMenuStage=ERestMenuStage::Reply;
    return StartRestMenuText(RestMenuAccepted?420:412,0xab6e3,Error);
}
bool FFd2DosStory::AdvanceRestMenu(FString& Error)
{
    const double End=SourceClockSeconds;
    for(int32 Boundary=0;Boundary<8;++Boundary){
        if(RestMenuStage==ERestMenuStage::Prompt||RestMenuStage==ERestMenuStage::Reply){
            const double Budget=FMath::Max(0.,End-RestMenuClock);
            {TGuardValue<bool> Inside(RestMenuInternalEntry,true);AdvanceExternalText(Budget,End);}
            if(View.Faulted){Error=View.Error;return false;}
            if(ExternalTextActive()){RestMenuClock=End;return true;}
            RestMenuClock=SourceExecutionSeconds=RestMenuTextReturn=ExternalTextContinuationSeconds();
            if(RestMenuStage==ERestMenuStage::Prompt){
                if(!PaintExternalPortrait(0,Error))return false;View.PortraitFrame=0;
                RestMenuStage=ERestMenuStage::Choice;View.Primitive=0x1709b;
                if(!RestWindow.BeginChoice(RestMenuClock,Error))return false;
            }else{RestMenuStage=ERestMenuStage::Hold;RestMenuHoldUntil=RestMenuClock+.2;View.Primitive=0x35052;}
            continue;
        }
        if(RestMenuStage==ERestMenuStage::Choice){
            RestMenuClock=SourceExecutionSeconds=End;
            if(!RestWindow.ObserveChoice(End,-1,Error))return false;
            RestMenuPc=RestWindow.SourcePc();return true;
        }
        if(RestMenuStage==ERestMenuStage::Hold){
            RestMenuClock=FMath::Min(End,RestMenuHoldUntil);RestMenuPc=0x149a6;
            if(End+1.e-10<RestMenuHoldUntil)return true;
            SourceExecutionSeconds=RestMenuClock=RestMenuHoldUntil;
            if(!RestWindow.Close(RestMenuClock,Error))return false;
            ExternalUiSourceVga=ExternalUiFrameValid=false;RestMenuStage=ERestMenuStage::None;
            View.Active=false;View.Completed=true;View.DialogVisible=false;View.Primitive=0;
            if(RestMenuAccepted){RestMenuHeld=false;if(!BeginSourcePlayerPhase(Error,RestMenuClock))return false;
                // This caller reached Rest midway through the same Tick.
                // Rest uses its own absolute source clock and sees only this remainder.
                SourceClockSeconds=End;if(!AdvanceSourceRest(Error))return false;
            }
            SourceClockSeconds=End;return true;
        }
        return true;
    }
    Error=TEXT("Original Request4 exceeded its finite continuation boundaries");return false;
}

bool FFd2DosStory::HandleSourceEndPhaseKey(const FKey& Key,double Seconds)
{
    if(!SourceEndPhaseMenuActive()||View.Faulted)return false;
    if(!FMath::IsFinite(Seconds)||Seconds<RestMenuClock)return true;
    SourceClockSeconds=SourceExecutionSeconds=Seconds;
    if(RestMenuStage==ERestMenuStage::Hold)return true; //35052 does not poll keys
    FString Error;
    if(RestMenuStage==ERestMenuStage::Choice){
        RestMenuClock=Seconds;
        int32 Scan=-1;
        if(Key==EKeys::Left)Scan=0x4b;else if(Key==EKeys::Right)Scan=0x4d;
        else if(Key==EKeys::Enter)Scan=0x1c;else if(Key==EKeys::SpaceBar)Scan=0x39;
        else if(Key==EKeys::Insert)Scan=0x52;else if(Key==EKeys::Escape)Scan=1;else if(Key==EKeys::Delete)Scan=0x53;
        else return true;
        if(!RestWindow.ObserveChoice(Seconds,Scan,Error))Fail(Error);
        else if(!RestWindow.ChoiceActive()&&!RestMenuAfterChoice(Error))Fail(Error);
        return true;
    }
    // The existing136CC peeks a key during timed glyphs, and1439F consumes it.
    // Do not run or ResumeHostCall on the chapter VM.
    TextSkipKeyPending=true;
    if(View.AwaitingConfirmation){TGuardValue<bool> Inside(RestMenuInternalEntry,true);ConfirmExternalText();}
    return true;
}
bool FFd2DosStory::HandleSourceEndPhasePointer(FIntPoint Pixel,bool Click,bool Cancel,double Seconds)
{
    if(!SourceEndPhaseMenuActive())return false;
    if(Cancel)return HandleSourceEndPhaseKey(EKeys::Escape,Seconds);
    if(RestMenuStage!=ERestMenuStage::Choice)return Click?HandleSourceEndPhaseKey(EKeys::Enter,Seconds):true;
    int32 Choice=-1;
    if(Pixel.Y>=168&&Pixel.Y<184){if(Pixel.X>=232&&Pixel.X<256)Choice=0;else if(Pixel.X>=264&&Pixel.X<288)Choice=1;}
    if(Choice>=0){uint32 Current=0;FString Error;if(!ReadSourceMemory(0x3c57,4,Current,Error)){Fail(Error);return true;}
        if(Current!=static_cast<uint32>(Choice))HandleSourceEndPhaseKey(Choice?EKeys::Right:EKeys::Left,Seconds);
        if(Click&&!View.Faulted)HandleSourceEndPhaseKey(EKeys::Enter,Seconds);}
    return true;
}

bool FFd2DosStory::BeginSourcePlayerPhase(FString& Error,double Seconds)
{
    if(PlayerPhaseOuterActive){Error=TEXT("Original17A53 is already active");return false;}
    if(Seconds<0.)Seconds=SourceClockSeconds;
    if(!RequireIdleCampaign(Error))return false;
    if(!MenuCommand(Context.BindGlobal(0x1aac,1,0),Error))return false; //149B3
    PlayerPhaseOuterActive=true;PlayerPhaseFinalFocus=false;PlayerPhaseReturn=-1.;
    if(!BeginSourceRest(Error,Seconds))return false;
    return true;
}
bool FFd2DosStory::FinishPlayerPhaseOuter(bool Focus,FString& Error)
{
    if(!PlayerPhaseOuterActive)return true;
    if(!Focus)return CompletePlayerPhaseOuter(Error); // source E28E outcome return
    if(!MenuCommand(Context.BindGlobal(0x1a83,4,1),Error))return false; //17EE7, after friend D/status
    SourceClockSeconds=SourceExecutionSeconds;PlayerPhaseFinalFocus=true;PhaseContinuationTracking=true;PhaseContinuationReady=false;
    if(!BeginSourceFocus(0,Error))return false; //17EF3, includes every original10432 redraw and wait
    if(!ExternalFocusActive)return CompletePlayerPhaseOuter(Error);
    return true;
}
bool FFd2DosStory::CompletePlayerPhaseOuter(FString& Error)
{
    if(!PlayerPhaseOuterActive)return true;
    if(PlayerPhaseFinalFocus)FlushExternalTextKeys(); //17EFB, only normal friend tail
    if(!MenuCommand(Context.BindGlobal(0x1aac,1,1),Error)||!FlushSourceMemory(Error))return false; //149BF after17A53 RET
    PlayerPhaseReturn=SourceExecutionSeconds;PlayerPhaseOuterActive=PlayerPhaseFinalFocus=false;
    PhaseContinuationTracking=true;RecordPhaseContinuation();PhaseContinuationTracking=false;
    return true;
}
