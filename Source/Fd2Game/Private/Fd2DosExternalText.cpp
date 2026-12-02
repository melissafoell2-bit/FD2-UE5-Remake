#include "Fd2DosExternalText.h"
#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosEasyItems.h"

namespace
{
constexpr double TextBiosTick=65536./1193182.;
uint32 TextBiosWord(double Seconds)
{
    const double Ticks=Seconds/TextBiosTick;
    const uint64 Tick=static_cast<uint64>(FMath::FloorToDouble(Ticks+1.e-9));
    return static_cast<uint32>(static_cast<int32>(static_cast<int16>(static_cast<uint16>(Tick))));
}
}

void FFd2DosStory::BindExternalTextAssets(FFd2DosAssets& Assets)
{ RasterAssets=&Assets; }

void FFd2DosStory::SetExternalTextPaletteObserver(TFunction<void(double,TArray<FColor>&)> Observer)
{ ExternalUiPaletteObserver=std::move(Observer); }

bool FFd2DosStory::ObserveExternalTextPalette(double Seconds,FString& Error)
{
    if(ExternalUiPaletteObserver)ExternalUiPaletteObserver(Seconds,ExternalUiPalette);
    if(ExternalUiPalette.Num()!=256){Error=TEXT("Native1439F palette observer changed the DAC shape");return false;}
    return true;
}

bool FFd2DosStory::CheckExternalTextEntry(FString& Error) const
{
    Error.Reset();
    if(!Core || !CampaignBound || !RasterAssets || CommandRing.Active() || (View.Active && !RestMenuInternalEntry) || View.Faulted || ExternalUiTextActive || ExternalUiConfirmationActive ||
       !Vm.State().halted || Vm.State().yielded || Vm.State().faulted || Context.State().active || Core->HasPendingAction())
    {Error=TEXT("Native text requires a bound idle Story VM, live assets and no battlefield action; prepared party transactions remain owned by their caller");return false;}
    return true;
}

bool FFd2DosStory::SetExternalTextSourceSeconds(double Seconds,FString& Error)
{
    if(!CheckExternalTextEntry(Error))return false;
    if(!FMath::IsFinite(Seconds) || Seconds<0.){Error=TEXT("Native text source start time is invalid");return false;}
    SourceClockSeconds=SourceExecutionSeconds=ExternalUiTextReturnSeconds=Seconds;return true;
}

bool FFd2DosStory::CaptureExternalTextFrame(const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(Frame.Pixels().Num()!=64000 || Frame.PaletteColors().Num()!=256)
    {Error=TEXT("Native text requires the caller's complete current indexed framebuffer and DAC");return false;}
    ExternalUiPixels=Frame.Pixels();ExternalUiPalette=Frame.PaletteColors();ExternalUiFrameValid=true;
    if(ExternalUiSourceVga)return RefreshRestMenuFrame(RestMenuPc,SourceExecutionSeconds,false,Error);
    return true;
}

bool FFd2DosStory::PaintExternalImage(const FString& Key,FIntPoint Position,bool Mirror,FString& Error)
{
    const auto* Image=RasterAssets?RasterAssets->Image(Key):nullptr;
    if(!ExternalUiFrameValid || !Image || Image->Indices.Num()!=Image->Width*Image->Height ||
       (Image->Coverage.Num() && Image->Coverage.Num()!=Image->Indices.Num()))
    {Error=FString::Printf(TEXT("Native source image %s is missing or malformed"),*Key);return false;}
    for(int32 Y=0;Y<Image->Height;++Y)for(int32 X=0;X<Image->Width;++X)
    {
        const int32 At=Y*Image->Width+(Mirror?Image->Width-1-X:X);
        if(Image->Coverage.Num() && !Image->Coverage[At])continue;
        // These native UI PCX/four-mode destinations are entirely within the
        // screen. Retain the source linear write, including glyph shadow edges.
        const int64 Out=static_cast<int64>(Position.Y+Y)*320+Position.X+X;
        if(Out<0 || Out>=ExternalUiPixels.Num())
        {Error=TEXT("Native source image write leaves its framebuffer");return false;}
        ExternalUiPixels[Out]=Image->Indices[At];
    }
    ++ExternalUiFrameWrites;return true;
}

bool FFd2DosStory::PaintExternalGlyph(int32 Token,uint32 Destination,FString& Error)
{
    if(ExternalUiSourceVga){uint32 Font=0;
        if(!ReadSourceMemory(0x3a75,4,Font,Error) || !FFd2DosSourceRaster::Glyph(Vm,Font,Token,Destination,320,
            View.TextForeground,View.TextShadow,View.TextBackground,Error))return false;
        ++ExternalUiFrameWrites;return RefreshRestMenuFrame(0x4c4c2,SourceExecutionSeconds,true,Error);
    }
    const uint16* Extension=Fd2DosEasyItems::GlyphRows(Token);
    const auto* Atlas=RasterAssets?RasterAssets->Image(TEXT("glyphs/atlas")):nullptr;
    if(!ExternalUiFrameValid || !Atlas || Token<0 || (Token>=1824 && !Extension) || Atlas->Width%16 ||
       Atlas->Indices.Num()!=Atlas->Width*Atlas->Height)
    {Error=TEXT("Native136CC glyph input is unavailable");return false;}
    const int32 Columns=Atlas->Width/16,SX=(Token%Columns)*16,SY=(Token/Columns)*16;
    if(!Extension && SY+16>Atlas->Height){Error=TEXT("Native136CC glyph leaves the original font");return false;}
    auto Write=[&](int64 At,uint8 Color)
    {
        At-=0xa0000;
        if(At<0 || At>=ExternalUiPixels.Num()){Error=TEXT("Native4C4C2 write leaves the caller framebuffer");return false;}
        ExternalUiPixels[At]=Color;return true;
    };
    // Original4C508 fills16x16 iff background!=0. Token10 is the source
    // space: its background fill occurs but its zero glyph is not visited.
    if(View.TextBackground)for(int32 Y=0;Y<16;++Y)for(int32 X=0;X<16;++X)
        if(!Write(static_cast<int64>(Destination)+Y*320+X,View.TextBackground))return false;
    if(Token!=10)for(int32 Y=0;Y<16;++Y)for(int32 X=0;X<16;++X)
        if(Extension ? (Extension[Y] & (1u<<(15-X)))!=0 : Atlas->Indices[(SY+Y)*Atlas->Width+SX+X]!=0)
        {
            const int64 At=static_cast<int64>(Destination)+Y*320+X;
            if(!Write(At,View.TextForeground) || !Write(At+319,View.TextShadow) || !Write(At+320,View.TextShadow))return false;
        }
    ++ExternalUiFrameWrites;return true;
}

bool FFd2DosStory::PaintExternalPortrait(int32 Pose,FString& Error)
{
    if(ExternalUiSourceVga){uint32 Handle=0,Offset=0,Position=0;
        if(Pose<0 || Pose>3 || !ReadSourceMemory(0x3c67,4,Position,Error) || !ReadSourceMemory(0x3a85,4,Handle,Error) ||
           !Vm.ReadMemory(Handle+Pose*4,4,Offset) || !FFd2DosSourceRaster::Pcx(Vm,Handle+Offset,0xa0000+Position,320,Position==0x9017,Error))return false;
        ++ExternalUiFrameWrites;return RefreshRestMenuFrame(0x13ca1,SourceExecutionSeconds,true,Error);
    }
    uint32 Position=0;
    if(Pose<0 || Pose>3 || !ReadGlobal(0x3c67,Position))
    {Error=TEXT("Native13CA1 portrait resource or position is unavailable");return false;}
    if(View.SpeakerPortrait<0){Error=TEXT("Native13CA1 has a position but no source portrait resource");return false;}
    const bool Mirror=Position==0x9017;
    return PaintExternalImage(FString::Printf(TEXT("portraits/%03d/%d"),View.SpeakerPortrait,Pose),
        {static_cast<int32>(Position%320)-(Mirror?79:0),static_cast<int32>(Position/320)},Mirror,Error);
}

bool FFd2DosStory::PaintExternalWaitArrow(bool Clear,FString& Error)
{
    if(!View.WaitArrow)return true;
    if(ExternalUiSourceVga){uint32 Handle=0,Offset=0;const int32 Index=Clear?13:18+View.WaitArrowFrame;
        const FIntPoint At=View.WaitArrowPosition+(Clear?FIntPoint(0,-5):FIntPoint::ZeroValue);
        if(!ReadSourceMemory(0x3a81,4,Handle,Error) || !Vm.ReadMemory(Handle+6+Index*4,4,Offset) ||
           !FFd2DosSourceRaster::Raw(Vm,Handle+Offset,0xa0000+At.Y*320+At.X,320,Error))return false;
        ++ExternalUiFrameWrites;return RefreshRestMenuFrame(0x1439f,SourceExecutionSeconds,true,Error);
    }
    const FIntPoint Position=View.WaitArrowPosition+(Clear?FIntPoint(0,-5):FIntPoint::ZeroValue);
    return PaintExternalImage(FString::Printf(TEXT("ui/005/%03d"),Clear?13:18+View.WaitArrowFrame),Position,false,Error);
}

bool FFd2DosStory::ScrollExternalPixels(FString& Error)
{
    uint32 Position=0;
    if(!ExternalUiFrameValid || !ReadGlobal(0x3c67,Position))
    {Error=TEXT("Native1456C needs the caller's existing framebuffer and portrait position");return false;}
    if(Position!=0x728 && Position!=0x9017)return true;
    const int32 Base=Position==0x728?9*320+15:119*320+95;
    // Original1456C: five separate +3 row copies then one +4, each72 rows
    // of208 bytes at x-1. Each pass fills only the final row from x (notx-1).
    for(int32 Pass=0;Pass<6;++Pass)
    {
        const int32 Shift=Pass==5?4:3;
        for(int32 Row=0;Row<72;++Row)
        {
            const int32 At=Base+Row*320-1,From=At+Shift*320;
            for(int32 X=0;X<208;++X)ExternalUiPixels[At+X]=ExternalUiPixels[From+X];
        }
        for(int32 X=0;X<208;++X)ExternalUiPixels[Base+72*320+X]=74;
        ++ExternalUiFrameWrites;
    }
    return true;
}

bool FFd2DosStory::BeginExternalPortrait(int32 Portrait,const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!CheckExternalTextEntry(Error) || !CaptureExternalTextFrame(Frame,Error))return false;
    const auto* Picture=RasterAssets->Image(FString::Printf(TEXT("portraits/%03d/0"),Portrait));
    if(!Picture || Picture->Width!=80){Error=TEXT("Native16CB3 portrait resource is absent");return false;}
    const auto Baseline=ExternalUiPixels;
    uint32 Position=0x9017;
    switch(Portrait){case 128:Position=0x10bb;break;case 129:Position=0x6ab;break;case 130:Position=0xf63;break;case 131:Position=0x576;break;case 132:Position=0xe3c;break;}
    SetGlobal(0x3c67,Position);View.SpeakerPortrait=Portrait;View.PortraitFrame=0;
    View.DialogVisible=true;View.DialogTop=View.PortraitRight=false;View.CurrentTextTokens.Reset();TextOwnsBox=false;
    View.PortraitMirrored=Position==0x9017;
    View.PortraitPosition={static_cast<int32>(Position%320)-(View.PortraitMirrored?79:0),static_cast<int32>(Position/320)};
    if(!PaintExternalImage(TEXT("dialog/box"),{5,112},false,Error) ||
       !PaintExternalImage(FString::Printf(TEXT("portraits/%03d/0"),Portrait),
           {static_cast<int32>(Position%320)-79,static_cast<int32>(Position/320)},true,Error))return false;
    const auto Prepared=ExternalUiPixels;
    for(int32 Step=5;Step>=0;--Step)
    {
        ExternalUiPixels=Baseline;
        const int32 Top=112+Step*13,Height=FMath::Min(86,200-Top);
        for(int32 Y=0;Y<Height;++Y)for(int32 X=5;X<315;++X)
            ExternalUiPixels[(Top+Y)*320+X]=Prepared[(112+Y)*320+X];
        ++ExternalUiEntranceCopies;++ExternalUiFrameWrites;
    }
    ExternalUiTextFinished=true;ExternalUiTextReturnSeconds=SourceExecutionSeconds;
    ++View.Revision;return true;
}

bool FFd2DosStory::SetExternalPortraitPose(int32 Pose,const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!CheckExternalTextEntry(Error) || !CaptureExternalTextFrame(Frame,Error) ||
       !SetPortraitFrame(Pose,Error) || !PaintExternalPortrait(Pose,Error))return false;
    return true;
}

bool FFd2DosStory::BeginExternalText(const FFd2DosExternalTextRequest& Request,const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!CheckExternalTextEntry(Error) || !CaptureExternalTextFrame(Frame,Error))return false;
    if(Request.FlushKeysBefore)FlushExternalTextKeys();
    ExternalUiTextActive=true;ExternalUiTextFinished=false;ExternalTextWait=false;
    if(!OpenText(Request.Chunk,Request.Entry,Request.Destination,Request.Foreground,Request.Shadow,
                 Request.Background,Request.LineAdvance,Request.Timed,Error))
    {ExternalUiTextActive=false;Fail(Error);return false;}
    if(!View.TextPrinting && !View.AwaitingConfirmation)return CompleteExternalText();
    return true;
}

bool FFd2DosStory::BeginExternalTextWait(bool Arrow,const FFd2IndexedCanvas& Frame,FString& Error)
{
    if(!CheckExternalTextEntry(Error) || !CaptureExternalTextFrame(Frame,Error))return false;
    ExternalUiTextActive=ExternalTextWait=true;ExternalUiTextFinished=false;
    if(!BeginTextWait(Arrow,Error)){ExternalUiTextActive=false;Fail(Error);return false;}
    return true;
}

bool FFd2DosStory::CompleteExternalText()
{
    TextActive=ExternalTextWait=false;View.TextPrinting=View.AwaitingConfirmation=View.WaitArrow=false;
    ExternalUiTextActive=false;ExternalUiTextFinished=true;
    ExternalUiTextReturnSeconds=SourceClockSeconds=SourceExecutionSeconds;
    ++View.Revision;return true;
}

bool FFd2DosStory::CompleteTextConsumer()
{
    if(ExternalUiTextActive)return CompleteExternalText();
    const auto Result=Vm.ResumeHostCall(TextReturn());
    if(!Result.ok){Fail(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    Pump(SourceExecutionSeconds);return !View.Faulted;
}

bool FFd2DosStory::AdvanceTextConsumer(double Seconds)
{
    if(View.AwaitingConfirmation)
    {
        SourceExecutionSeconds=SourceClockSeconds;
        if(TextSkipKeyPending || EndingKeyPending){TextSkipKeyPending=EndingKeyPending=false;Confirm();return true;}
        FString Error;
        // Original1439F checks the key before4BA64 on each live polling
        // observation. Field owns that source palette clock; this native UI
        // receives only the resulting DAC, retaining its own written pixels.
        if(ExternalUiTextActive && !ObserveExternalTextPalette(SourceClockSeconds,Error)){Fail(Error);return true;}
        const uint16 Now=static_cast<uint16>(FMath::FloorToInt64(SourceClockSeconds/TextBiosTick+1.e-9));
        if(static_cast<int32>(static_cast<int16>(Now))-static_cast<int32>(static_cast<int16>(LastArrowTick))>=2)
        {
            if(View.WaitArrow && ++ArrowClockObservations==3)
            {
                ArrowClockObservations=0;View.WaitArrowFrame^=1;++View.Revision;
                if(DialogueOwnsVga && !PaintSourceDialogueArrow(false,Error)){Fail(Error);return true;}
                if(ExternalUiTextActive && !PaintExternalWaitArrow(false,Error)){Fail(Error);return true;}
            }
            if(WaitPortraitClosed)
            {
                if(!SetPortraitFrame(0,Error) || !ReadWaitRandom(Error)){Fail(Error);return true;}
                WaitPortraitClosed=false;
            }
            else if(WaitBlinkCountdown--==0)
            {if(!SetPortraitFrame(3,Error)){Fail(Error);return true;}WaitPortraitClosed=true;}
            LastArrowTick=Now;
        }
        return true;
    }
    if(!View.TextPrinting)return false;
    TextDelayRemaining-=Seconds;
    while(TextDelayRemaining<=1.e-10 && View.TextPrinting && !View.Faulted)
    {
        const double Carry=FMath::Min(0.,TextDelayRemaining);FString Error;
        SourceExecutionSeconds=SourceClockSeconds+Carry;
        if(ExternalUiTextActive || DialogueOwnsVga)SetGlobal(0x3a2c,TextBiosWord(SourceExecutionSeconds));
        if(TextSkipKeyPending)TextTimed=false;
        if(!NextTextPage(Error)){Fail(Error);return true;}
        if(View.TextPrinting)TextDelayRemaining+=Carry;
    }
    if(View.AwaitingConfirmation && TextSkipKeyPending){TextSkipKeyPending=false;Confirm();return true;}
    if(ExternalUiTextActive && View.AwaitingConfirmation && SourceClockSeconds>SourceExecutionSeconds+1.e-10)
        return AdvanceTextConsumer(0.); // one live wait observation at this host frame's end, without catch-up
    if(!View.TextPrinting && !View.AwaitingConfirmation && !View.Faulted && !SourceDialogueRunning())CompleteTextConsumer();
    return true;
}

double FFd2DosStory::AdvanceExternalText(double Seconds,double SourceEndSeconds)
{
    if(!FMath::IsFinite(Seconds) || Seconds<0. || !FMath::IsFinite(SourceEndSeconds) || SourceEndSeconds<0.)
    {Fail(TEXT("Native text time input is invalid"));return 0.;}
    if(View.Faulted)return 0.;
    if(ExternalUiTextFinished && !ExternalUiTextActive)return Seconds;
    if(!ExternalUiTextActive){Fail(TEXT("Native text has no active caller continuation"));return 0.;}
    SourceClockSeconds=SourceEndSeconds;
    if(!AdvanceTextConsumer(Seconds) && !View.Faulted)CompleteExternalText();
    if(View.Faulted || ExternalUiTextActive)return 0.;
    return FMath::Clamp(SourceEndSeconds-ExternalUiTextReturnSeconds,0.,Seconds);
}

bool FFd2DosStory::ConfirmExternalText()
{
    if(!ExternalUiTextActive || View.Faulted)return false;
    SourceExecutionSeconds=SourceClockSeconds;
    return Confirm();
}

void FFd2DosStory::FlushExternalTextKeys()
{ TextSkipKeyPending=EndingKeyPending=false; }

void FFd2DosStory::DrawExternalText(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas)
{
    RasterAssets=&Assets;
    if(!ExternalUiFrameValid)return;
    if(ExternalUiSourceVga){DrawSourceEndPhaseMenu(Canvas);return;}
    Canvas.SetPalette(ExternalUiPalette);
    for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Canvas.Pixel(X,Y,ExternalUiPixels[Y*320+X]);
}

bool FFd2DosStory::ScrollExternalText(FFd2IndexedCanvas& Canvas,FString& Error)
{
    if(!CheckExternalTextEntry(Error) || !CaptureExternalTextFrame(Canvas,Error) || !ScrollExternalPixels(Error))return false;
    DrawExternalText(*RasterAssets,Canvas);return true;
}
