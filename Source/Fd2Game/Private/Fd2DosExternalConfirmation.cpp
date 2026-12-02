#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosSourceRaster.h"

bool FFd2DosStory::BeginExternalConfirmation(const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!CheckExternalTextEntry(Error) || !CaptureExternalTextFrame(Frame,Error))return false;
    uint32 Mode=0;
    if(!ReadGlobal(0x3a51,Mode) || Mode>1)
    {Error=TEXT("Native Town1709B requires the source caller's explicit3A51 mode0 or1");return false;}
    if(!BindSourceFieldBacking(Context,Vm,Error))return false;
    //170EE saves the actual complete VGA before any button is drawn. These
    //native UI bytes represent3C63; the456-stride destination is the shared
    //original3A49 allocation, including its initialized-byte mask.
    ExternalConfirmationSavedPixels=ExternalUiPixels;
    ExternalUiConfirmationFinished=false;ExternalConfirmationReturn=0;
    ExternalConfirmationEntryCopies=ExternalConfirmationExitCopies=0;
    ExternalUiConfirmationActive=true;
    if(!BeginSourceChoice(1,-1,0,Error) || !CopyConfirmationVgaToBacking(Error))
    {ExternalUiConfirmationActive=false;Fail(Error);return false;}
    for(int32 Step=1;Step<=4;++Step)
    {
        if(!PaintExternalConfirmationFrame(-Step*4,Step*4,false,Error))
        {Fail(Error);return false;}
        ++ExternalConfirmationEntryCopies;
    }
    //Stop at the original firstDD68. A queued key returns without4BA64;
    //an explicit no-key Advance supplies that polling observation instead.
    return true;
}

bool FFd2DosStory::CopyConfirmationVgaToBacking(FString& Error)
{
    if(ExternalConfirmationSavedPixels.Num()!=64000)
    {Error=TEXT("Native1709B saved VGA is incomplete");return false;}
    uint32 Base=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,Base,Error))return false;
    for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;X+=4)
    {
        const int32 Input=Y*320+X;
        const uint32 Value=ExternalConfirmationSavedPixels[Input] |
            (uint32(ExternalConfirmationSavedPixels[Input+1])<<8) |
            (uint32(ExternalConfirmationSavedPixels[Input+2])<<16) |
            (uint32(ExternalConfirmationSavedPixels[Input+3])<<24);
        //1713D /17412: VGA row0 begins at backing(68,68). Its visible
        //viewport at(72,72) corresponds to screen(4,4), exactly asF5F8.
        if(!Vm.WriteMemory(Base+0x8084+(Y-4)*456+X,4,Value))
        {Error=TEXT("Native1709B cannot write its original field backing");return false;}
    }
    return true;
}

bool FFd2DosStory::PaintConfirmationButton(int32 Index,int32 Offset,bool Animated,FString& Error)
{
    uint32 Base=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,Base,Error))return false;
    const int32 ImageId=48+Index*3+(Animated && Index==ChoiceDisplaySelected?ChoicePhase:0);
    const auto* Image=RasterAssets?RasterAssets->Image(FString::Printf(TEXT("ui/002/%03d"),ImageId)):nullptr;
    if(!Image || Image->Indices.Num()!=Image->Width*Image->Height ||
       (Image->Coverage.Num() && Image->Coverage.Num()!=Image->Indices.Num()))
    {Error=TEXT("Native1709B original confirmation image is absent");return false;}
    for(int32 Y=0;Y<Image->Height;++Y)for(int32 X=0;X<Image->Width;++X)
    {
        const int32 At=Y*Image->Width+X;
        if(Image->Coverage.Num() && !Image->Coverage[At])continue;
        const uint32 Destination=Base+0x1a59c+Offset+Y*456+X;
        if(!Vm.WriteMemory(Destination,1,Image->Indices[At]))
        {Error=TEXT("Native4C47C confirmation write leaves original backing");return false;}
    }
    return true;
}

bool FFd2DosStory::CopyConfirmationViewport(FString& Error)
{
    FFd2IndexedCanvas Frame;Frame.SetPalette(ExternalUiPalette);
    for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Frame.Pixel(X,Y,ExternalUiPixels[Y*320+X]);
    if(!FFd2DosSourceRaster::ImportFieldViewport(Vm,Frame,192,true,Error))return false;
    ExternalUiPixels=Frame.Pixels();++ExternalUiFrameWrites;++View.Revision;
    if(ExternalConfirmationFrameObserver)ExternalConfirmationFrameObserver(SourceExecutionSeconds,Frame);
    return true;
}

bool FFd2DosStory::PaintExternalConfirmationFrame(int32 Left,int32 Right,bool Animated,FString& Error)
{
    uint32 Base=0;if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,Base,Error))return false;
    //17199 /173A0 restore the saved310x86 dialog for each entry step.
    //Town's eligible idle loop first restores the whole saved320x200 VGA.
    for(int32 Y=0;Y<86;++Y)for(int32 X=0;X<310;++X)
        if(!Vm.WriteMemory(Base+0x8089+(Y+108)*456+X,1,
            ExternalConfirmationSavedPixels[(112+Y)*320+5+X]))
        {Error=TEXT("Native1709B dialog copy leaves original backing");return false;}
    return PaintConfirmationButton(0,Left,Animated,Error) &&
           PaintConfirmationButton(1,Right,Animated,Error) && CopyConfirmationViewport(Error);
}

bool FFd2DosStory::SetSourceChoicePortrait(int32 Pose,FString& Error)
{
    if(!ExternalUiConfirmationActive)return SetPortraitFrame(Pose,Error);
    uint32 Mode=0,Position=0;
    if(!ReadGlobal(0x3a51,Mode) || Mode>1 || !ReadGlobal(0x3c67,Position) || View.SpeakerPortrait<0)
    {Error=TEXT("Native1709B portrait caller state is absent");return false;}
    //17307/17320 select mirror from3A51, unlike13CA1's3C67==9017 test.
    //Both branches modify saved3C63, which the next copy makes visible.
    Swap(ExternalUiPixels,ExternalConfirmationSavedPixels);
    const bool Ok=PaintExternalImage(FString::Printf(TEXT("portraits/%03d/%d"),View.SpeakerPortrait,Pose),
        {static_cast<int32>(Position%320)-(Mode?79:0),static_cast<int32>(Position/320)},Mode!=0,Error);
    Swap(ExternalUiPixels,ExternalConfirmationSavedPixels);
    if(Ok){View.PortraitFrame=Pose;View.PortraitMirrored=Mode!=0;++View.Revision;}
    return Ok;
}

void FFd2DosStory::AdvanceExternalConfirmation(double Seconds,double SourceEndSeconds)
{
    if(!ExternalUiConfirmationActive || View.Faulted)return;
    if(!FMath::IsFinite(Seconds) || Seconds<0. || !FMath::IsFinite(SourceEndSeconds) || SourceEndSeconds<0.)
    {Fail(TEXT("Native1709B polling time is invalid"));return;}
    SourceClockSeconds=SourceExecutionSeconds=SourceEndSeconds;AdvanceSourceChoice(Seconds);
}

bool FFd2DosStory::HandleExternalConfirmationKey(const FKey& Key,double SourceSeconds)
{
    if(!ExternalUiConfirmationActive || View.Faulted || !FMath::IsFinite(SourceSeconds) || SourceSeconds<0.)return false;
    SourceClockSeconds=SourceExecutionSeconds=SourceSeconds;return HandleKey(Key);
}

bool FFd2DosStory::CloseExternalConfirmation(FString& Error)
{
    if(ExternalUiConfirmationActive || !ExternalUiConfirmationFinished || !ExternalUiFrameValid)
    {Error=TEXT("Original16F2D requires its completed external1709B");return false;}
    uint32 Mode=0;
    if(!ReadGlobal(0x3a51,Mode) || Mode>1)
    {Error=TEXT("Native Town16F2D requires its source0/1 caller mode");return false;}
    for(int32 Step=3;Step>=0;--Step)
    {
        if(!PaintExternalConfirmationFrame(-Step*4,Step*4,false,Error))return false;
        ++ExternalConfirmationExitCopies;
    }
    //17088 copies the saved dialog directly to VGA after the fourF5F8s.
    for(int32 Y=112;Y<198;++Y)for(int32 X=5;X<315;++X)
        ExternalUiPixels[Y*320+X]=ExternalConfirmationSavedPixels[Y*320+X];
    ++ExternalUiFrameWrites;ChoiceButtonsVisible=false;ExternalUiConfirmationFinished=false;
    if(ExternalConfirmationFrameObserver)
    {
        FFd2IndexedCanvas Frame;DrawExternalText(*RasterAssets,Frame);
        ExternalConfirmationFrameObserver(SourceExecutionSeconds,Frame);
    }
    return true;
}
