#include "Fd2DosPhaseRaster.h"
#include "Fd2DosSourceRaster.h"

namespace
{
constexpr uint32 Vga=0xa0000u,ScreenBytes=64000u,FieldOffset=0x8088u,Scratch=0x8027b4u;
constexpr double BiosSeconds=65536./1193182.;
int64 TickAt(double Seconds) { return FMath::FloorToInt64(Seconds/BiosSeconds+1.e-9); }
uint32 TickSnapshot(double Seconds) { return static_cast<uint32>(static_cast<int32>(static_cast<int16>(TickAt(Seconds)&65535))); }
}

bool FFd2DosPhaseRaster::Read(uint32 Address,unsigned Width,uint32& Value,FString& Error) const
{
    if(Vm->ReadMemory(Address,Width,Value))return true;
    Error=FString::Printf(TEXT("Original phase raster reads unknown memory at0x%x width%u"),Address,Width);return false;
}
bool FFd2DosPhaseRaster::Write(uint32 Address,unsigned Width,uint32 Value,FString& Error)
{
    if(Vm->WriteMemory(Address,Width,Value))return true;
    Error=FString::Printf(TEXT("Original phase raster writes outside its allocation at0x%x width%u"),Address,Width);return false;
}
bool FFd2DosPhaseRaster::Snapshot(uint32 Address,uint32 Length,std::vector<uint8>& Bytes,std::vector<uint8>& Known,FString& Error) const
{
    const uint64 End=uint64(Address)+Length;
    if(End<=uint64(MAX_uint32)+1)for(const auto& Region:Vm->State().memory)
        if(Address>=Region.address && End<=uint64(Region.address)+Region.bytes.size() && Region.bytes.size()==Region.initialized.size())
        {
            const uint32 Offset=Address-Region.address;
            Bytes.assign(Region.bytes.begin()+Offset,Region.bytes.begin()+Offset+Length);
            Known.assign(Region.initialized.begin()+Offset,Region.initialized.begin()+Offset+Length);return true;
        }
    Error=FString::Printf(TEXT("Original phase copy has no complete source span0x%x+0x%x"),Address,Length);return false;
}
bool FFd2DosPhaseRaster::Copy(uint32 Destination,uint32 Source,uint32 Length,FString& Error)
{
    std::vector<uint8> Bytes,Known;if(!Snapshot(Source,Length,Bytes,Known,Error))return false;
    // Original34E64 is memmove: opaque bytes and knownness travel together.
    const auto Result=Vm->WriteMemoryKnown(Destination,Bytes,Known);
    if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
}
bool FFd2DosPhaseRaster::Fill(uint32 Destination,uint32 Length,uint8 Value,FString& Error)
{
    std::vector<uint8> Bytes(Length,Value),Known(Length,1);const auto R=Vm->WriteMemoryKnown(Destination,Bytes,Known);
    if(!R.ok)Error=UTF8_TO_TCHAR(R.message.c_str());return R.ok;
}
bool FFd2DosPhaseRaster::Allocate(uint32 Length,uint32& Address,FString& Error)
{
    if(!FFd2DosSourceRaster::Allocate(*Vm,Length,Address,Error))return false;
    Live.Add(Address,Length);Event(TEXT("allocate"),Length);return true;
}
bool FFd2DosPhaseRaster::Release(uint32& Address,FString& Error)
{
    const auto* Length=Live.Find(Address);if(!Length){Error=TEXT("Original phase free has no matching live allocation");return false;}
    const uint32 Bytes=*Length;if(!FFd2DosSourceRaster::Release(*Vm,Address,Error))return false;
    Live.Remove(Address);Address=0;Event(TEXT("free"),Bytes);return true;
}
bool FFd2DosPhaseRaster::Image(int32 Index,uint32& Picture,int32& Width,int32& Height,FString& Error)
{
    uint32 Bank=0,Offset=0,W=0,H=0;
    if(Index<0 || !Host.ReadGlobal(0x3a81,4,Bank,Error) || !Read(Bank+6+4*Index,4,Offset,Error) ||
       uint64(Bank)+Offset>MAX_uint32 || !Read(Bank+Offset,2,W,Error) || !Read(Bank+Offset+2,2,H,Error))return false;
    Width=static_cast<int16>(W);Height=static_cast<int16>(H);Picture=Bank+Offset;
    if(Width<=0 || Height<=0 || Width>320 || Height>200){Error=TEXT("Original phase image dimensions leave the source screen domain");return false;}
    return true;
}
bool FFd2DosPhaseRaster::NonzeroImage(uint32 Picture,uint32 Destination,int32 Stride,FString& Error)
{
    uint32 Width=0,Height=0;if(!Read(Picture,2,Width,Error) || !Read(Picture+2,2,Height,Error))return false;
    uint32 At=Picture+4,Remaining=0,Value=0;
    for(uint32 Y=0;Y<Height;++Y)for(uint32 X=0;X<Width;++X)
    {
        if(Remaining)--Remaining;
        else
        {
            if(!Read(At++,1,Value,Error))return false;
            // Original4C3AE: C0 is literal, C1..FF are repeat commands.
            if(Value>0xc0){Remaining=Value-0xc1;if(!Read(At++,1,Value,Error))return false;}
        }
        if(Value && !Write(Destination+Y*Stride+X,1,Value,Error))return false;
    }
    return true;
}
bool FFd2DosPhaseRaster::CaptureImage(int32 Index,uint32 Destination,int32 Stride,int32 X,int32 Y,uint32& SavedAddress,FString& Error)
{
    uint32 Picture=0;int32 Width=0,Height=0;
    if(!Image(Index,Picture,Width,Height,Error))return false;
    const int64 Offset=int64(Y)*Stride+X,Start=int64(Destination)+Offset;
    if(Start<0 || Start+int64(Height-1)*Stride+Width>uint64(MAX_uint32)+1 || SavedAddress)
    {Error=TEXT("Original13656 target or saved-buffer lifetime is invalid");return false;}
    if(!Allocate(Width*Height+8,SavedAddress,Error) || !Write(SavedAddress,2,Width,Error) ||
       !Write(SavedAddress+2,2,Height,Error) || !Write(SavedAddress+4,4,static_cast<uint32>(Offset),Error) ||
       !Write(Scratch,2,Width,Error) || !Write(Scratch+2,2,Height,Error))return false;
    for(int32 Row=0;Row<Height;++Row)
        if(!Copy(SavedAddress+8+Row*Width,static_cast<uint32>(Start+Row*Stride),Width,Error))return false;
    if(!NonzeroImage(Picture,static_cast<uint32>(Start),Stride,Error))return false;
    return Observe(TEXT("image"),0x13656,Error);
}
bool FFd2DosPhaseRaster::RestoreImage(uint32& SavedAddress,uint32 Destination,int32 Stride,FString& Error)
{
    uint32 Width=0,Height=0,Offset=0;
    if(!Read(SavedAddress,2,Width,Error) || !Read(SavedAddress+2,2,Height,Error) || !Read(SavedAddress+4,4,Offset,Error) ||
       !Write(Scratch,2,Width,Error) || !Write(Scratch+2,2,Height,Error))return false;
    const int64 Start=int64(Destination)+static_cast<int32>(Offset);
    if(Start<0 || Start+int64(Height-1)*Stride+Width>uint64(MAX_uint32)+1)
    {Error=TEXT("Original135B9 destination leaves the32-bit allocation domain");return false;}
    for(uint32 Y=0;Y<Height;++Y)if(!Copy(static_cast<uint32>(Start+Y*Stride),SavedAddress+8+Y*Width,Width,Error))return false;
    return Release(SavedAddress,Error) && Observe(TEXT("restore"),0x135b9,Error);
}
bool FFd2DosPhaseRaster::DrawNumber(uint32 Destination,int32 Stride,FString& Error)
{
    uint32 RawTurn=0;if(!Host.ReadGlobal(0x3bef,4,RawTurn,Error))return false;
    const int32 Turn=FMath::Max(0,static_cast<int32>(RawTurn));
    auto Digit=[&](int32 Index,int32 X)
    {
        uint32 Picture=0;int32 Width=0,Height=0;
        return Image(Index,Picture,Width,Height,Error) && FFd2DosSourceRaster::FourMode(*Vm,Picture,X,0,Destination,Stride,-1,Error);
    };
    if(Turn>999){if(!Digit(52,0))return false;}
    else
    {
        // The original caller fixes format precision3, bank42 and spacing6.
        const int32 Digits[3]={Turn/100,(Turn/10)%10,Turn%10};
        for(int32 I=0;I<3;++I)if(!Digit(42+Digits[I],6*I))return false;
    }
    return Observe(TEXT("number"),0x15f1e,Error);
}
bool FFd2DosPhaseRaster::DrawMosaic(int32 BlockSize,int32 Level,FString& Error)
{
    std::vector<uint8> Source,SourceKnown,Bytes(ScreenBytes),Known(ScreenBytes);
    if(!Snapshot(Field,ScreenBytes,Source,SourceKnown,Error) || !Snapshot(Temp,ScreenBytes,Bytes,Known,Error))return false;
    // Raw4C2A1 only overwrites(4,4)..(315,195); the explicit35058 owns borders.
    for(int32 Y=0;Y<192;++Y)for(int32 X=0;X<312;++X)
    {
        const int32 From=0x504+(Y/BlockSize)*BlockSize*320+(X/BlockSize)*BlockSize,To=0x504+Y*320+X;
        Bytes[To]=Source[From];Known[To]=SourceKnown[From];
    }
    const auto R=Vm->WriteMemoryKnown(Temp,Bytes,Known);if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    uint32 A=0,B=0;
    if(!CaptureImage(Card,Temp,320,89,86,A,Error) || !Release(A,Error) ||
       !CaptureImage(81,Temp,320,169,86,B,Error) || !Release(B,Error) || !SetPalette(Level,Error) ||
       !Copy(Vga,Temp,ScreenBytes,Error))return false;
    return Observe(TEXT("vga_copy"),0x34e64,Error);
}
bool FFd2DosPhaseRaster::SetPalette(int32 Level,FString& Error)
{
    uint32 Base=0;if(!Host.ReadGlobal(0x3a65,4,Base,Error))return false;
    TArray<FColor> Colors=Frame.PaletteColors();if(Colors.Num()!=256){Error=TEXT("Original phase DAC has no256-color input");return false;}
    for(int32 I=16;I<256;++I)
    {
        uint32 R=0,G=0,B=0;if(!Read(Base+3*I,1,R,Error) || !Read(Base+3*I+1,1,G,Error) || !Read(Base+3*I+2,1,B,Error))return false;
        Colors[I]=FColor(FMath::Max(0,int32(R)-Level)<<2,FMath::Max(0,int32(G)-Level)<<2,FMath::Max(0,int32(B)-Level)<<2,255);
    }
    Frame.SetPalette(Colors);if(Host.PaletteWritten)Host.PaletteWritten(Clock,Colors);
    return Observe(TEXT("palette"),0xf488,Error);
}
bool FFd2DosPhaseRaster::CopyViewport(FString& Error)
{
    for(int32 Y=0;Y<192;++Y)if(!Copy(Vga+0x504+Y*320,Field+FieldOffset+Y*456,312,Error))return false;
    return true;
}
bool FFd2DosPhaseRaster::SyncFrame(FString& Error)
{
    std::vector<uint8> Bytes,Known;if(!Snapshot(Vga,ScreenBytes,Bytes,Known,Error))return false;
    Frame.BeginSourceTracking();for(int32 Y=0;Y<200;++Y)for(int32 X=0;X<320;++X)Frame.SourcePixel(X,Y,Bytes[Y*320+X],Known[Y*320+X]!=0);
    return true;
}
bool FFd2DosPhaseRaster::Observe(const TCHAR* Kind,uint32 SourcePc,FString& Error)
{
    Pc=SourcePc;if(!SyncFrame(Error))return false;if(FrameObserver)FrameObserver(Kind,Pc,Clock,Frame);return true;
}
bool FFd2DosPhaseRaster::Draw(EFd2PhaseFieldPart Part,FString& Error)
{
    if(!Host.DrawField(Part,Clock,Frame,Error))return false;
    if(Part==EFd2PhaseFieldPart::Full && !CopyViewport(Error))return false;
    const TCHAR* Kind=Part==EFd2PhaseFieldPart::Terrain?TEXT("terrain"):Part==EFd2PhaseFieldPart::Actors?TEXT("actors"):TEXT("full");
    Event(Kind);return Observe(Kind,Part==EFd2PhaseFieldPart::Terrain?0xf636:Part==EFd2PhaseFieldPart::Actors?0xfef1:0xf3f4,Error);
}
void FFd2DosPhaseRaster::QueueCard(bool Opening)
{
    if(Opening)
    {
        Add(EOp::OpenAllocate);
        for(const int32 Offset:{100,75,50,25,0,1,0})
        {Add(EOp::Pair,Offset);Add(EOp::CopyField);Add(EOp::WaitBios,1,0x151f1);Add(EOp::RestorePair);}
        Add(EOp::SaveVga);Add(EOp::ClearTemp);
        for(int32 I=0;I<16;++I){Add(EOp::Mosaic,I);Add(EOp::WaitBios,1,0x151f1);}
        Add(EOp::FreeTemp);Add(EOp::Flush);
    }
    else
    {
        Add(EOp::CloseAllocate);Add(EOp::ClearTemp);
        for(int32 I=16;I>=0;--I){Add(EOp::Mosaic,I);Add(EOp::WaitBios,1,0x151f1);}
        Add(EOp::FreeTemp);Add(EOp::Terrain);Add(EOp::Actors);
        for(int32 I=0;I<5;++I){Add(EOp::Pair,25*I);Add(EOp::CopyField);Add(EOp::WaitBios,1,0x151f1);Add(EOp::RestorePair);}
    }
}
void FFd2DosPhaseRaster::QueueTurn()
{
    for(int32 I=0;I<9;++I)
    {
        Add(EOp::Banner,I);if(I>6)Add(EOp::Number);Add(EOp::WaitMs,70,0x35052);
        if(I==8)Add(EOp::WaitMs,500,0x35052);Add(EOp::RestoreBanner);
    }
    for(const int32 Offset:{4,9,16,81})
    {Add(EOp::Slide,Offset);Add(EOp::WaitBios,1,0x151f1);Add(EOp::RestoreSlide);}
    Add(EOp::FullField);Add(EOp::WaitMs,200,0x35052);Add(EOp::Boundary,0,0x17ec9);
}
bool FFd2DosPhaseRaster::Begin(fd2::ScriptVm& InVm,const FFd2IndexedCanvas& Screen,EFd2PhaseSide InSide,
    double Seconds,FFd2PhaseRasterHost InHost,FString& Error)
{
    if(Active() || !Live.IsEmpty() || !FMath::IsFinite(Seconds) || Seconds<0. || Screen.SourceSurfaceActive() || Screen.PaletteColors().Num()!=256 ||
       !InHost.DrawField || !InHost.ClearActedFlags || !InHost.FlushKeys || !InHost.ReadGlobal || !InHost.WriteGlobal)
    {Error=TEXT("Original17A53 presentation needs idle buffers, current DAC/time and complete source callbacks");return false;}
    Vm=&InVm;Host=MoveTemp(InHost);Frame=Screen;Side=InSide;Card=Side==EFd2PhaseSide::Enemy?82:80;
    Clock=Seconds;Unused=Deadline=0.;Waiting=BiosWait=false;Temp=Saved[0]=Saved[1]=BannerSaved=0;Cursor=0;Ops.Reset();Stage=EStage::Idle;
    uint32 ActualField=0;if(!Host.ReadGlobal(0x3a49,4,ActualField,Error) || !FFd2DosSourceRaster::FieldBackingAddress(*Vm,Field,Error) || ActualField!=Field)
    {if(Error.IsEmpty())Error=TEXT("Original17A53 3A49 does not identify its live field allocation");return false;}
    if(!SyncFrame(Error))return false; // VGA input must already be bound; no inferred black/known screen.
    QueueCard(true);Add(EOp::WaitMs,Side==EFd2PhaseSide::Enemy?20:150,0x35052);QueueCard(false);
    if(Side==EFd2PhaseSide::Friend)Add(EOp::SetCursor);
    Add(EOp::ClearActedFlags);Add(EOp::FullField);Add(EOp::Boundary,Side==EFd2PhaseSide::Friend?1:0,Side==EFd2PhaseSide::Friend?0x17d51:0x17c9a);
    if(Side==EFd2PhaseSide::Friend)QueueTurn();Stage=EStage::Playing;return Advance(0.,Error);
}
bool FFd2DosPhaseRaster::Execute(const FOp& Op,FString& Error)
{
    switch(Op.Kind)
    {
    case EOp::OpenAllocate:return Allocate(ScreenBytes,Temp,Error) && Copy(Temp,Vga,ScreenBytes,Error);
    case EOp::CloseAllocate:return Allocate(ScreenBytes,Temp,Error);
    case EOp::Pair:return CaptureImage(Card,Field+FieldOffset,456,85-Op.Value,82,Saved[0],Error) && CaptureImage(81,Field+FieldOffset,456,165+Op.Value,82,Saved[1],Error);
    case EOp::CopyField:return CopyViewport(Error) && Observe(TEXT("copy"),0xf5f8,Error);
    case EOp::RestorePair:return RestoreImage(Saved[0],Field+FieldOffset,456,Error) && RestoreImage(Saved[1],Field+FieldOffset,456,Error);
    case EOp::SaveVga:return Copy(Field,Temp,ScreenBytes,Error) && Observe(TEXT("save_vga_to_field_base"),0x34e64,Error);
    case EOp::ClearTemp:return Fill(Temp,ScreenBytes,0,Error) && Observe(TEXT("clear_temp"),0x35058,Error);
    case EOp::Mosaic:return DrawMosaic(Op.Value+1,Op.Value,Error);
    case EOp::FreeTemp:return Release(Temp,Error);
    case EOp::Flush:Host.FlushKeys();Event(TEXT("flush"));break;
    case EOp::WaitBios:
        if(!Host.WriteGlobal(0x3a2c,4,TickSnapshot(Clock),Error))return false;
        Pc=Op.Pc;Waiting=BiosWait=true;Deadline=(TickAt(Clock)+Op.Value)*BiosSeconds;Event(TEXT("bios"),Op.Value);break;
    case EOp::WaitMs:Pc=Op.Pc;Waiting=true;BiosWait=false;Deadline=Clock+Op.Value/1000.;Event(TEXT("ms"),Op.Value);break;
    case EOp::Terrain:return Draw(EFd2PhaseFieldPart::Terrain,Error);
    case EOp::Actors:return Draw(EFd2PhaseFieldPart::Actors,Error);
    case EOp::FullField:return Draw(EFd2PhaseFieldPart::Full,Error);
    case EOp::SetCursor:return Host.WriteGlobal(0x1a83,4,0,Error);
    case EOp::ClearActedFlags:if(!Host.ClearActedFlags(Error))return false;Event(TEXT("clear_acted_flags"));break;
    case EOp::Boundary:
        if(!Live.IsEmpty()){Error=TEXT("Original phase return has unreleased temporary buffers");return false;}
        Stage=Op.Value?EStage::FriendMusic:EStage::Finished;return Observe(TEXT("boundary"),Op.Pc,Error);
    case EOp::Banner:return CaptureImage(83+Op.Value,Vga,320,120,84,BannerSaved,Error);
    case EOp::Number:return DrawNumber(Vga+91*320+171,320,Error);
    case EOp::RestoreBanner:return RestoreImage(BannerSaved,Vga,320,Error);
    case EOp::Slide:
        return CaptureImage(91,Field+FieldOffset,456,116,84+Op.Value,BannerSaved,Error) &&
            DrawNumber(Field+0x812f+(90+Op.Value)*456,456,Error) && CopyViewport(Error) && Observe(TEXT("copy"),0xf5f8,Error);
    case EOp::RestoreSlide:return RestoreImage(BannerSaved,Field+FieldOffset,456,Error);
    }
    return true;
}
bool FFd2DosPhaseRaster::Advance(double Delta,FString& Error)
{
    if(!FMath::IsFinite(Delta) || Delta<0.){Error=TEXT("Invalid source phase delta");return false;}
    Unused=Delta;if(Stage!=EStage::Playing)return true;const double End=Clock+Delta;
    while(Stage==EStage::Playing)
    {
        if(Waiting)
        {
            if(Deadline>End+1.e-10){Clock=End;Unused=0.;return true;}
            Clock=Deadline;Waiting=false;if(BiosWait && !Host.WriteGlobal(0x3a2c,4,TickSnapshot(Clock),Error))return false;
        }
        if(!Ops.IsValidIndex(Cursor)){Error=TEXT("Original phase presentation exhausted its continuation");return false;}
        if(!Execute(Ops[Cursor++],Error))return false;
    }
    Unused=FMath::Max(0.,End-Clock);return true;
}
bool FFd2DosPhaseRaster::ResumeFriendMusic(FString& Error)
{
    if(Stage!=EStage::FriendMusic){Error=TEXT("Original phase is not awaiting17D60 music");return false;}
    Event(TEXT("friend_music_handoff"));Stage=EStage::Playing;return Advance(0.,Error);
}
void FFd2DosPhaseRaster::Render(FFd2IndexedCanvas& Out) const { if(Stage!=EStage::Idle)Out=Frame; }
