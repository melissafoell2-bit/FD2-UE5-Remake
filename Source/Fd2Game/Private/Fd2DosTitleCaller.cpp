#include "Fd2DosTitleCaller.h"
#include "Fd2DosStory.h"
#include "Fd2DosSourceRaster.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
constexpr double BiosSeconds=65536./1193182.;
int64 TickAt(double Seconds) { return FMath::FloorToInt64(Seconds/BiosSeconds+1.e-9); }
uint32 TickSnapshot(double Seconds) { return static_cast<uint32>(static_cast<int32>(static_cast<int16>(TickAt(Seconds)&65535))); }
void Nonzero(FFd2IndexedCanvas& Dest,const FFd2IndexedImage& Image,int32 X,int32 Y)
{
    //13656 calls4C2F3, whose decoded zero bytes leave the underlay untouched.
    for(int32 Dy=0;Dy<Image.Height;++Dy)for(int32 Dx=0;Dx<Image.Width;++Dx)
    {const uint8 Value=Image.Indices[Dy*Image.Width+Dx];if(Value)Dest.Pixel(X+Dx,Y+Dy,Value);}
}
}

void FFd2DosTitleCaller::Reset()
{
    // Reset is an idle controller reset. Live slot allocations are released
    // by original240DE/2380F before the checkpoint can replace the VM.
    Source=nullptr;Assets=nullptr;Host={};Stage=EStage::Idle;Visible=Waiting=BiosWait=false;
    SlotArchive=0;for(uint32& Address:SlotBuffers)Address=0;
    Cursor=0;Ops.Empty();Underlay.Empty();Base.Empty();Clock=Deadline=0.;Pc=0;
    // The observer is a persistent non-owning host dependency.
}

bool FFd2DosTitleCaller::Write(uint32 Address,unsigned Width,uint32 Value,FString& Error)
{
    const auto Result=Source->Context.BindGlobal(Address,Width,Value);
    if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;
}

bool FFd2DosTitleCaller::RequestMusic(int32 Span,int32 LoopCount,uint32 CallPc,FString& Error)
{
    Pc=CallPc;
    if(!Host.RequestMusic){Error=TEXT("Original230BF requires the shared source music owner");return false;}
    return Host.RequestMusic(Span,LoopCount,Clock,Error);
}

bool FFd2DosTitleCaller::Begin(FFd2DosStory& Story,FFd2DosAssets& InAssets,const FFd2IndexedCanvas& Screen,
    int32 Choice,double Seconds,FFd2TitleCallerHost InHost,FString& Error)
{
    if(Active() || Choice<0 || Choice>2 || !FMath::IsFinite(Seconds) || Seconds<0.)
    {Error=TEXT("Original23603 requires an idle caller, valid title return and source time");return false;}
    Reset();Source=&Story;Assets=&InAssets;Host=MoveTemp(InHost);Frame=Screen;Clock=Seconds;SelectedChoice=Choice;
    uint32 Pointer=0;if(!Source->ReadSourcePalette(Source->Context,Source->Vm,Base,Pointer,Error))return false;
    BaseChunk=Source->ResourceChunk(Pointer);if(BaseChunk<0){Error=TEXT("Original23603 has no live3A65 resource");return false;}
    if(Choice==1)
    {
        uint32 Old=0;
        // Source3F66 is initialized DWORD0 in Object2, before the first
        // E902 at2369D. Preserve every already-bound value on later entries.
        if(!Source->Context.ReadGlobal(0x3f66,4,Old).ok && !Write(0x3f66,4,0,Error))return false;
        if(!Source->LoadSourceResource(0x1a4d,Old,13,SlotArchive,Error) || !Write(0x3f66,4,SlotArchive,Error))return false;
    }
    if(Choice==2 && !RequestMusic(-1,0,0x23870,Error))return false; // before D758 fade/restore
    Fade(false);Add(EOp::ReturnChoice);Stage=EStage::Playing;Visible=true;
    return Advance(0.,Error);
}

void FFd2DosTitleCaller::Fade(bool In)
{
    for(int32 Level=In?64:0;In?Level>=0:Level<64;In?--Level:++Level)
    {Add(EOp::Palette,Level);Add(EOp::WaitMs,2);}
}
void FFd2DosTitleCaller::Observe(const TCHAR* Kind)
{if(FrameObserver)FrameObserver(Kind,Clock,Frame);}
void FFd2DosTitleCaller::Palette(int32 Level)
{
    TArray<FColor> Colors;Colors.Reserve(256);
    for(const auto& C:Base)Colors.Emplace(FMath::Max(0,(C.R>>2)-Level)<<2,FMath::Max(0,(C.G>>2)-Level)<<2,
                                         FMath::Max(0,(C.B>>2)-Level)<<2,255);
    Frame.SetPalette(Colors);Pc=0xf488;Observe(TEXT("palette"));
}
bool FFd2DosTitleCaller::SetMasterPalette(FString& Error)
{
    uint32 Old=0,New=0;
    if(!Source->Context.ReadGlobal(0x3a65,4,Old).ok || !Source->LoadSourceResource(0x1a4d,Old,0,New,Error) ||
       !Write(0x3a65,4,New,Error) || !Source->CaptureSourcePalette(Error))return false;
    Base=Source->SourcePaletteBase;BaseChunk=0;return true;
}
bool FFd2DosTitleCaller::StoreBuffer(uint32 Address,const FFd2IndexedCanvas& Canvas,FString& Error)
{
    const auto& Bytes=Canvas.Pixels();
    for(int32 I=0;I<Bytes.Num();I+=4)
    {
        const uint32 Value=Bytes[I]|uint32(Bytes[I+1])<<8|uint32(Bytes[I+2])<<16|uint32(Bytes[I+3])<<24;
        if(!Source->Vm.WriteMemory(Address+I,4,Value)){Error=TEXT("Original slot screen copy leaves its live buffer");return false;}
    }
    return true;
}
bool FFd2DosTitleCaller::SlideSlots(int32 Y,const TCHAR* Kind,FString& Error)
{
    Frame=SlotPrevious;const int32 Rows=FMath::Min(86,200-Y);
    for(int32 Dy=0;Dy<Rows;++Dy)for(int32 X=5;X<315;++X)
        Frame.Pixel(X,Y+Dy,SlotComposed.Pixels()[(112+Dy)*320+X]);
    if(!StoreBuffer(SlotBuffers[0],Frame,Error))return false;
    Pc=0x16e94;Observe(Kind);return true;
}
bool FFd2DosTitleCaller::OpenSlots(FString& Error)
{
    if(!Host.OpenSlots){Error=TEXT("Original27313 has no native slot-row owner");return false;}
    if(!SetMasterPalette(Error))return false;
    Frame.Clear();Pc=0x236d5;Observe(TEXT("clear"));Palette(0);SlotPrevious=Frame;SlotComposed=Frame;
    if(!Write(0x3c57,4,0,Error))return false;
    for(int32 I=0;I<3;++I)
        if(!FFd2DosSourceRaster::Allocate(Source->Vm,64000,SlotBuffers[I],Error) ||
           !Write(0x3c5b+I*4,4,SlotBuffers[I],Error))return false;
    if(!StoreBuffer(SlotBuffers[1],SlotPrevious,Error) || !Host.OpenSlots(Clock,SlotComposed,Error) ||
       !StoreBuffer(SlotBuffers[2],SlotComposed,Error))return false;
    for(int32 I=5;I>=0;--I)if(!SlideSlots(112+13*I,TEXT("slot_entry"),Error))return false;
    Stage=EStage::Slots;Pc=0x27411;return true;
}
bool FFd2DosTitleCaller::CloseSlots(int32 Selected,double Seconds,FString& Error)
{
    if(Stage!=EStage::Slots || Selected<0 || Selected>3 || !FMath::IsFinite(Seconds) || Seconds<Clock)
    {Error=TEXT("Original240DE requires the active27313 return boundary");return false;}
    Clock=Seconds;if(!Write(0x3c57,4,Selected,Error))return false;
    for(int32 I=1;I<6;++I)if(!SlideSlots(112+13*I,TEXT("slot_exit"),Error))return false;
    Frame=SlotPrevious;Pc=0x24121;Observe(TEXT("slot_restore"));
    for(uint32& Address:SlotBuffers)
    {if(!FFd2DosSourceRaster::Release(Source->Vm,Address,Error))return false;Address=0;}
    // The original240DE leaves3C5B/F/63 as stale freed pointers. It explicitly
    // clears only3F66 at23817 after releasing the bank13 allocation.
    if(!Source->FreeSourceResource(SlotArchive,Error) || !Write(0x3f66,4,0,Error))return false;
    Source->FlushExternalTextKeys(); //23861, after the original menu resource release
    SlotArchive=0;Stage=EStage::Finished;Pc=0x23861;return true;
}
void FFd2DosTitleCaller::CompleteNewGame()
{if(Stage==EStage::NewGame){Stage=EStage::Finished;Pc=0x23653;}}

bool FFd2DosTitleCaller::ResumeLoadedField(bool IsField,FString& Error)
{
    if(Stage!=EStage::Load){Error=TEXT("OriginalD758 is not awaiting its checkpoint transaction");return false;}
    if(!IsField){Stage=EStage::Finished;Pc=0x23894;return true;} // native Town checkpoint format has a separate owner
    if(!Host.RedrawField || !SetMasterPalette(Error)){if(Error.IsEmpty())Error=TEXT("OriginalD758 has no field compositor");return false;}
    uint32 Chapter=0,RawTurn=0;
    if(!Source->Context.ReadGlobal(0x3c03,4,Chapter).ok || !Source->Context.ReadGlobal(0x3bef,4,RawTurn).ok)
    {Error=TEXT("OriginalD758 lacks restored chapter/turn globals");return false;}
    const TSharedPtr<FJsonObject>* Tables=nullptr;const TArray<TSharedPtr<FJsonValue>>* Tracks=nullptr;
    if(!Assets->Data()->TryGetObjectField(TEXT("music_tables"),Tables) || !(*Tables)->TryGetArrayField(TEXT("track1"),Tracks) ||
       Chapter>=static_cast<uint32>(Tracks->Num())){Error=TEXT("OriginalD758 track1 source table is unavailable");return false;}
    Turn=static_cast<int32>(RawTurn);Track=static_cast<int32>((*Tracks)[Chapter]->AsNumber());
    for(int32 I=42;I<=52;++I)if(!Assets->Image(FString::Printf(TEXT("ui/005/%03d"),I)))
    {Error=TEXT("Original15F1E numeric image is absent");return false;}
    for(int32 I=83;I<=91;++I)if(!Assets->Image(FString::Printf(TEXT("ui/005/%03d"),I)))
    {Error=TEXT("OriginalD758 turn banner image is absent");return false;}
    if(!RequestMusic(Track,0,0xdbc3,Error) || !Write(0x1a83,4,0,Error))return false;
    const auto Refresh=Source->Context.RefreshOpenedTreasureCells();
    if(!Refresh.ok){Error=UTF8_TO_TCHAR(Refresh.message.c_str());return false;}
    Ops.Reset();Cursor=0;Add(EOp::FullField,1);Fade(true);
    for(int32 I=0;I<9;++I)
    {Add(EOp::Banner,I);if(I>6)Add(EOp::Number);Add(EOp::WaitMs,70);if(I==8)Add(EOp::WaitMs,500);Add(EOp::Restore);}
    for(int32 Offset:{4,9,16,81}){Add(EOp::Slide,Offset);Add(EOp::WaitBios,1);Add(EOp::RestoreField);}
    Add(EOp::FullField,0);Add(EOp::WaitMs,200);Add(EOp::FinishLoad);Stage=EStage::Playing;
    return Advance(0.,Error);
}

bool FFd2DosTitleCaller::Banner(int32 Image,int32 X,int32 Y,bool Field,FString& Error)
{
    const auto* Part=Assets->Image(FString::Printf(TEXT("ui/005/%03d"),Image));
    if(!Part || X<0 || Y<0 || X+Part->Width>320 || Y+Part->Height>200)
    {Error=TEXT("Original13656 turn banner leaves the supplied viewport");return false;}
    auto& Dest=Field?FieldFrame:Frame;SavedRect=FIntRect(X,Y,X+Part->Width,Y+Part->Height);Underlay.Reset();
    for(int32 Dy=Y;Dy<SavedRect.Max.Y;++Dy)for(int32 Dx=X;Dx<SavedRect.Max.X;++Dx)Underlay.Add(Dest.Pixels()[Dy*320+Dx]);
    Nonzero(Dest,*Part,X,Y);return true;
}
bool FFd2DosTitleCaller::Number(FFd2IndexedCanvas& Dest,int32 X,int32 Y,FString& Error)
{
    auto Draw=[&](int32 Id,int32 Offset)
    {const auto* Image=Assets->Image(FString::Printf(TEXT("ui/005/%03d"),Id));if(!Image)return false;Dest.Blit(*Image,X+Offset,Y);return true;};
    if(Turn>999)return Draw(52,0);
    const FString Digits=FString::Printf(TEXT("%03d"),FMath::Max(0,Turn));
    for(int32 I=0;I<3;++I)if(!Draw(42+Digits[I]-TEXT('0'),I*6)){Error=TEXT("Original15F1E digit allocation is absent");return false;}
    return true;
}
void FFd2DosTitleCaller::Restore(FFd2IndexedCanvas& Dest)
{
    int32 At=0;for(int32 Y=SavedRect.Min.Y;Y<SavedRect.Max.Y;++Y)for(int32 X=SavedRect.Min.X;X<SavedRect.Max.X;++X)
        Dest.Pixel(X,Y,Underlay[At++]);
    Underlay.Reset();
}
bool FFd2DosTitleCaller::Execute(const FOp& Op,FString& Error)
{
    switch(Op.Kind)
    {
    case EOp::Palette:Palette(Op.Value);break;
    case EOp::WaitMs:Waiting=true;BiosWait=false;Deadline=Clock+Op.Value/1000.;break;
    case EOp::WaitBios:
        if(!Write(0x3a2c,4,TickSnapshot(Clock),Error))return false;
        Waiting=BiosWait=true;Deadline=(TickAt(Clock)+Op.Value)*BiosSeconds;break;
    case EOp::ReturnChoice:
        Pc=SelectedChoice==0?0x2361e:SelectedChoice==1?0x236af:0xd857;
        if(SelectedChoice==1)return OpenSlots(Error);
        if(SelectedChoice==0)
        {
            // Original2361E -> E902(FDOTHER,old3A65,0) ->23642 ->2364C.
            // Loading the base does not undo1CFCA's completed black DAC.
            if(!Write(0x3c03,4,0,Error) || !SetMasterPalette(Error) ||
               !Write(0x3bfb,4,0,Error) || !Write(0x1aac,1,0,Error))return false;
        }
        Stage=SelectedChoice==0?EStage::NewGame:EStage::Load;break;
    case EOp::FullField:
        if(!Host.RedrawField(Op.Value,Clock,Frame,Error))return false;
        FieldFrame=Frame;Pc=0xf3f4;Observe(TEXT("field"));break;
    case EOp::Banner:
        if(!Banner(83+Op.Value,120,84,false,Error))return false;
        Pc=0x13656;Observe(TEXT("banner"));break;
    case EOp::Number:
        if(!Number(Frame,171,91,Error))return false;Pc=0x15f1e;Observe(TEXT("number"));break;
    case EOp::Restore:Restore(Frame);Pc=0x135b9;Observe(TEXT("restore"));break;
    case EOp::Slide:
        if(!Banner(91,120,88+Op.Value,true,Error) || !Number(FieldFrame,171,94+Op.Value,Error) ||
           !Source->ExportSourceFieldViewport(FieldFrame,192,Error))return false;
        for(int32 Y=4;Y<196;++Y)for(int32 X=4;X<316;++X)Frame.Pixel(X,Y,FieldFrame.Pixels()[Y*320+X]);
        Pc=0xf5f8;Observe(TEXT("field_copy"));break;
    case EOp::RestoreField:
        Restore(FieldFrame);if(!Source->ExportSourceFieldViewport(FieldFrame,192,Error))return false;break;
    case EOp::FinishLoad:
        if(!Write(0x3ae9,4,0,Error) || !Write(0x1a83,4,1,Error))return false;
        Source->FlushExternalTextKeys();
        // D758 has returned. The wrapper really calls230BF again; its
        // same-track early return belongs to the shared music owner.
        if(!RequestMusic(Track,0,0x2388c,Error))return false;
        Stage=EStage::Finished;Pc=0x23894;break;
    }
    return true;
}
bool FFd2DosTitleCaller::Advance(double Delta,FString& Error)
{
    if(!FMath::IsFinite(Delta) || Delta<0.){Error=TEXT("Invalid original title-caller delta");return false;}
    if(Stage!=EStage::Playing)return true;const double End=Clock+Delta;
    while(Stage==EStage::Playing)
    {
        if(Waiting)
        {
            if(Deadline>End+1.e-10){Clock=End;break;}
            Clock=Deadline;Waiting=false;if(BiosWait && !Write(0x3a2c,4,TickSnapshot(Clock),Error))return false;
        }
        if(!Ops.IsValidIndex(Cursor)){Error=TEXT("Original title caller exhausted its source continuation");return false;}
        if(!Execute(Ops[Cursor++],Error))return false;
    }
    return true;
}
void FFd2DosTitleCaller::Render(FFd2IndexedCanvas& Out) const { if(Visible)Out=Frame; }
FString FFd2DosTitleCaller::StateJson() const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),Active());O->SetBoolField(TEXT("slots"),SlotsActive());
    O->SetNumberField(TEXT("stage"),static_cast<int32>(Stage));O->SetNumberField(TEXT("source_pc"),Pc);
    O->SetNumberField(TEXT("source_seconds"),Clock);O->SetNumberField(TEXT("choice"),SelectedChoice);
    FString Out;FJsonSerializer::Serialize(O,TJsonWriterFactory<>::Create(&Out));return Out;
}
