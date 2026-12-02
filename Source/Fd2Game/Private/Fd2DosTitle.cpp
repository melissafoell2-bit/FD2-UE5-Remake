#include "Fd2DosTitle.h"
#include "Fd2DosStory.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2DosSourceStartup.h"
#include "InputCoreTypes.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
constexpr double Bios=65536./1193182.;
int64 TickAt(double Seconds){return FMath::FloorToInt64(Seconds/Bios+1.e-9);}
uint32 Snapshot(double Seconds){return static_cast<uint32>(static_cast<int32>(static_cast<int16>(TickAt(Seconds)&65535)));}
uint16 U16(const TArray<uint8>& B,int32 P){return B[P]|static_cast<uint16>(B[P+1])<<8;}
const TArray<TSharedPtr<FJsonValue>>& Array(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{static const TArray<TSharedPtr<FJsonValue>> Empty;const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;return O&&O->TryGetArrayField(Key,Values)?*Values:Empty;}
}

void FFd2DosTitle::HandoffSourceAllocation()
{
    // 2361E..23658 retains the title160B allocation. DFD5/E10E owns its
    // later free; the presenter drops only its non-owning reference here.
    // Explicit old snapshots have no shared heap and keep their old cleanup.
    if(Source && Source->HasSourceHeap())TitleUnits=0;
    Reset();
}
void FFd2DosTitle::Reset()
{
    // This presenter owns the160-byte title allocation until the next caller
    // replaces it. The source3A65 allocation remains the shared Story owner.
    if(Source && TitleUnits)
    {
        uint32 Current=0;
        if(Source->Context.ReadGlobal(0x3a45,4,Current).ok && Current==TitleUnits)
        {FString Ignored;FFd2DosSourceRaster::Release(Source->Vm,TitleUnits,Ignored);Source->Context.BindGlobal(0x3a45,4,0);}
    }
    if(Source && ScrollBuffer){FString Ignored;FFd2DosSourceRaster::Release(Source->Vm,ScrollBuffer,Ignored);}
    ScrollBuffer=0;AniFile={};WholeAni.Empty();
    Source=nullptr;Assets=nullptr;Ops.Reset();Keys.Reset();TallPixels.Empty();Base.Reset();
    RawOther.Reset();SingleImages.Reset();TitleImages.Reset();AniImages.Reset();
    for(uint32& Handle:Handles)Handle=0;
    TitleUnits=0;Cursor=Selected=0;AvailableCount=1;Scroll=Ani=AniIndex=BaseChunk=-1;Pc=0;
    Running=Complete=MenuWaiting=Waiting=BiosWaiting=Visible=false;Clock=Deadline=0.;Sounds.Reset();Availability=nullptr;
}

bool FFd2DosTitle::Preload(FString& Error)
{
    if(Source->HasSourceHeap() && !Source->ReadSourceArchive('N',WholeAni,Error))return false;
    for(int32 Chunk:{0,7,8,69,70,71,72,73,74,75,76,77,78,99,100,101,102})
    {
        TArray<uint8> Bytes;if(!Source->ReadSourceChunk('O',Chunk,Bytes,Error))return false;
        if(Chunk==0 || Chunk==8 || Chunk==76 || Chunk==99 || Chunk==101 || Chunk==102)
        {
            if(Bytes.Num()!=768){Error=TEXT("Original title palette is not768 bytes");return false;}
            for(uint8 Value:Bytes)if(Value>63){Error=TEXT("Original title palette exceeds DAC6");return false;}
        }
        RawOther.Add(Chunk,MoveTemp(Bytes));
    }
    for(int32 Chunk:{69,70,71,72,73,74,75,100})
    {
        const auto* Image=Assets->Image(FString::Printf(TEXT("ui/%03d"),Chunk));const auto& Raw=RawOther[Chunk];
        if(!Image || Raw.Num()<4 || Image->Width!=U16(Raw,0) || Image->Height!=U16(Raw,2) ||
           Image->Width!=320 || Image->Height!=(Chunk<=73?147:200))
        {Error=TEXT("Original title single image differs from its4C0D5 header");return false;}
        SingleImages.Add(Chunk,Image);
    }
    for(int32 Index=0;Index<7;++Index)
    {
        const auto* Image=Assets->Image(FString::Printf(TEXT("ui/007/%03d"),Index));
        if(!Image){Error=TEXT("Original title bank7 image is absent");return false;}TitleImages.Add(Image);
    }
    AniImages.SetNum(9);const auto& Animations=Array(Assets->Data(),TEXT("ani"));
    if(Animations.Num()!=9){Error=TEXT("Original title ANI archive must have9 source entries");return false;}
    for(int32 Chunk=0;Chunk<9;++Chunk)
    {
        const auto& Frames=Array(Animations[Chunk]->AsObject(),TEXT("frames"));
        if(Frames.IsEmpty()){Error=TEXT("Original title ANI entry has no frames");return false;}
        for(int32 Index=0;Index<Frames.Num();++Index)
        {
            const auto Row=Frames[Index]->AsObject();FString Key;double Written=0.;
            if(!Row || !Row->TryGetStringField(TEXT("image_key"),Key) || Key!=FString::Printf(TEXT("ani/%d/%03d"),Chunk,Index) ||
               !Row->TryGetNumberField(TEXT("written_pixels"),Written) || Written!=64000)
            {Error=TEXT("Original title ANI frame does not fully initialize VGA");return false;}
            const auto* Image=Assets->Image(Key);
            if(!Image || Image->Width!=320 || Image->Height!=200){Error=TEXT("Original title ANI image is absent");return false;}
            AniImages[Chunk].Add(Image);
        }
    }
    return true;
}

bool FFd2DosTitle::Begin(FFd2DosStory& Story,FFd2DosAssets& InAssets,const FFd2IndexedCanvas& CurrentScreen,
                         double Seconds,TFunction<int32()> InAvailability,FString& Error)
{
    if(Active() || !Story.Core || !Story.Database || Story.View.Active || Story.Core->State().pending.Active() ||
       Story.ExternalUiTextActive || Story.ExternalUiConfirmationActive || !FMath::IsFinite(Seconds) || Seconds<0.)
    {Error=TEXT("Original1CFDC needs an idle host and a valid source clock");return false;}
    // Reentering1CFDC preserves the previous title allocation until the real
    //1D1A4 free. A new/load caller instead usesReset to retire its own pointer.
    TitleUnits=0;Reset();Source=&Story;Assets=&InAssets;Clock=Seconds;Frame=CurrentScreen;Availability=MoveTemp(InAvailability);
    if(!Preload(Error))return false;
    uint32 Pointer=0;
    if(!Source->Context.ReadGlobal(0x3a65,4,Pointer).ok && !Write(0x3a65,4,0,Error))return false;
    if(!Source->Context.ReadGlobal(0x3a45,4,Pointer).ok && !Write(0x3a45,4,0,Error))return false;
    Build();Running=Visible=true;Pc=0x1cfdc;return Pump(Clock,Error);
}

void FFd2DosTitle::Add(EOp Kind,int32 A,int32 B,int32 C,int32 D,uint32 At)
{Ops.Add({Kind,A,B,C,D,At});}
void FFd2DosTitle::Fade(bool In)
{
    for(int32 Level=In?64:0;In?Level>=0:Level<=63;Level+=In?-1:1)
    {Add(EOp::Palette,Level,0,0,0,0xf488);Add(EOp::WaitMs,2);}
}
void FFd2DosTitle::Movie(int32 Chunk,int32 Delay,bool AllowSkip)
{
    //1DB87/1DC83 test ANI ID==1;1DCA9 separately tests the skip argument.
    //ANI3 permits input but never owns the bank78 start/stop allocation.
    const bool HasSound=Chunk==1;
    Add(EOp::Flush);if(HasSound)Add(EOp::Load,78,4);
    Add(EOp::StartAni,Chunk);TArray<int32> Polls;
    for(int32 Index=0;Index<AniImages[Chunk].Num();++Index)
    {
        Add(EOp::AniFrame,Index,0,0,0,0x3473c);
        if(HasSound && Index==0)Add(EOp::Sound,0,1); // first-frame231DE, not a decode palette write
        Add(EOp::WaitMs,Delay);
        if(AllowSkip){Polls.Add(Ops.Num());Add(EOp::Poll);}
        Add(EOp::Flush);
    }
    const int32 End=Ops.Num();for(int32 Index:Polls)Ops[Index].A=End;
    Add(EOp::ReleaseAni);
    if(HasSound){Add(EOp::Sound,-1,1);Add(EOp::Free,4);}
    Add(EOp::CloseAni);
}
void FFd2DosTitle::EmbeddedMovie(int32 Chunk,int32 Delay,int32 Palette)
{
    Add(EOp::Clear);Add(EOp::Load,Palette,0);Add(EOp::Palette,0);Movie(Chunk,Delay,false);Fade(false);
}
void FFd2DosTitle::Still(int32 Image,int32 Palette,int32 Row)
{
    Fade(false);Add(EOp::Clear);Add(EOp::Load,Palette,0);Add(EOp::Load,Image,5);
    Add(EOp::Image,Image);Fade(true);Add(EOp::WaitBios,1);Add(EOp::WaitBios,6);Fade(false);
    Add(EOp::Load,101,0);Add(EOp::ScrollCopy,Row);Fade(true);
}
void FFd2DosTitle::Build()
{
    Add(EOp::Load,77,1);Add(EOp::Clear);Add(EOp::Load,76,0);Add(EOp::Palette,64);
    Add(EOp::Load,74,2);Add(EOp::Image,74);Fade(true);Add(EOp::WaitBios,1);Add(EOp::WaitBios,30);Fade(false);
    Add(EOp::Load,99,0);Add(EOp::Clear);Add(EOp::Palette,0);Movie(3,90,true);Fade(false);
    Add(EOp::Clear);Add(EOp::Load,101,0);Add(EOp::Palette,64);Add(EOp::ScrollBuild,-1);
    for(int32 I=0;I<5;++I){Add(EOp::Load,69+I,2);Add(EOp::ScrollBuild,I);}
    Add(EOp::Flush);Add(EOp::ReplaceUnits);
    // Original fifteen signedDWORDs atObject2:204E. Final1000 is a sentinel.
    constexpr int32 FlashRows[]={520,430,410,340,310,300,240,180,150,130,110,87,64,22,1000};
    int32 FlashIndex=0,Counter=12;TArray<int32> Polls;
    for(int32 Row=535;Row>=0;--Row)
    {
        Add(EOp::ScrollCopy,Row);if(Row==535)Fade(true);
        if(Row==330 || Row==210 || Row==110)Fade(false);
        if(Row==330){EmbeddedMovie(4,90,99);EmbeddedMovie(5,50,0);}
        if(Row==210){EmbeddedMovie(6,90,99);EmbeddedMovie(7,50,0);}
        if(Row==110)EmbeddedMovie(8,90,99);
        if(Row==25)EmbeddedMovie(0,15,0);
        if(Row==330 || Row==210 || Row==110 || Row==25)
        {Add(EOp::ScrollCopy,Row);Add(EOp::Load,101,0);Fade(true);}
        if(Row==450)Still(100,99,Row);if(Row==10)Still(75,76,Row);
        if(Row==FlashRows[FlashIndex])
        {Counter=0;++FlashIndex;Add(EOp::Sound,0,0);Add(EOp::Load,102,0);Add(EOp::Palette,0);}
        if(Counter==11){Add(EOp::Load,101,0);Add(EOp::Palette,0);}
        ++Counter;Add(EOp::WaitMs,30);if(Row==0)Add(EOp::WaitMs,1000);
        Polls.Add(Ops.Num());Add(EOp::Poll);
    }
    const int32 End=Ops.Num();for(int32 Index:Polls)Ops[Index].A=End;
    for(int32 Step=40;Step>=0;--Step){Add(EOp::Blend,Step,63,0,0,0x2b649);Add(EOp::WaitMs,8);}
    Add(EOp::WaitMs,100);Add(EOp::Flush);Add(EOp::ScrollBuild,-2);Add(EOp::Free,2);
    Add(EOp::Load,7,3);Add(EOp::Load,8,0);Add(EOp::Clear);Add(EOp::Palette,0);Movie(1,15,true);
    Add(EOp::Sound,3,2);Add(EOp::Palette,64,1);Add(EOp::Image,-1);
    for(int32 Step=0;Step<=40;++Step){Add(EOp::Blend,Step,56,60,63,0x2b649);Add(EOp::WaitMs,8);}
    Add(EOp::Flush);Add(EOp::Menu,0,0,0,0,0x1d563);
}

bool FFd2DosTitle::Write(uint32 Address,unsigned Width,uint32 Value,FString& Error)
{
    const auto Result=Source->Context.BindGlobal(Address,Width,Value);
    if(!Result.ok){Error=UTF8_TO_TCHAR(Result.message.c_str());return false;}return true;
}
bool FFd2DosTitle::Load(int32 Chunk,int32 Slot,FString& Error)
{
    uint32 Previous=Handles[Slot];
    if(Slot==0 && !Source->Context.ReadGlobal(0x3a65,4,Previous).ok)
    {Error=TEXT("Original title3A65 allocation is unbound");return false;}
    if(Slot==5)Previous=0; //1CE87 does not free/store its returned image allocation
    if(!Source->LoadSourceResource(0x1a4d,Previous,Chunk,Handles[Slot],Error))return false;
    if(Slot==0)
    {
        if(!Write(0x3a65,4,Handles[0],Error) || !Source->CaptureSourcePalette(Error))return false;
        Base=Source->SourcePaletteBase;BaseChunk=Chunk;
    }
    return true;
}
bool FFd2DosTitle::Free(int32 Slot,FString& Error)
{if(!Source->FreeSourceResource(Handles[Slot],Error))return false;Handles[Slot]=0;return true;}
bool FFd2DosTitle::Sound(int32 Slot,int32 Sub,int32 Channel,FString& Error)
{
    const int32 Bank=Source->ResourceChunk(Handles[Slot]);
    if(Bank<0){Error=TEXT("Original title sound has no live source allocation");return false;}
    Sounds.Add({Bank,Sub,1,Channel,Clock});return true;
}
bool FFd2DosTitle::Observe(const TCHAR* Kind,FString& Error)
{
    // These are source instruction writes, before any host viewport
    // clipping. Palette-only observations never write VGA memory.
    if(Source->HasSourceHeap() && FCString::Strcmp(Kind,TEXT("palette"))!=0)
    {
        if(Frame.SourceSurfaceActive() || Frame.Pixels().Num()!=64000 || Frame.SourceKnownMask().Num()!=64000)
        {Error=TEXT("Original Title write has no complete VGA provenance");return false;}
        bool Present=false;for(const auto& Region:Source->Vm.State().memory)if(Region.address==0xa0000)Present=true;
        const std::vector<uint8> Pixels(Frame.Pixels().GetData(),Frame.Pixels().GetData()+64000);
        const std::vector<uint8> Known(Frame.SourceKnownMask().GetData(),Frame.SourceKnownMask().GetData()+64000);
        const auto Written=Present?Source->Vm.WriteMemoryKnown(0xa0000,Pixels,Known):Source->Vm.MapMemoryKnown(0xa0000,Pixels,Known,true);
        if(!Written.ok){Error=UTF8_TO_TCHAR(Written.message.c_str());return false;}
    }
    if(FrameObserver)FrameObserver(Kind,Clock,Frame);return true;
}
bool FFd2DosTitle::DrawOptions(int32 Highlight,FString& Error)
{
    if(AvailableCount<1 || AvailableCount>3){Error=TEXT("Original title availability is outside1..3");return false;}
    for(int32 Index=0;Index<AvailableCount;++Index)
    {Frame.BlitLinear(*TitleImages[Index*2+(Highlight==Index?2:1)],(164+Index*9)*320+129,320);if(!Observe(TEXT("image"),Error))return false;}
    return true;
}

bool FFd2DosTitle::Execute(const FOp& Op,FString& Error)
{
    Pc=Op.Pc?Op.Pc:0x1cfdc;
    switch(Op.Kind)
    {
    case EOp::Load:return Load(Op.A,Op.B,Error);
    case EOp::Free:return Free(Op.A,Error);
    case EOp::Clear:
        // Original35058(A0000,0,64000), including1D68A beforeSTART RET.
        // Generic Canvas.Clear intentionally carries no source proof.
        for(int32 I=0;I<64000;++I)Frame.SourcePixel(I%320,I/320,0,true);
        if(!Observe(TEXT("clear"),Error))return false;break;
    case EOp::Image:
        Frame.BlitLinear(Op.A==-1?*TitleImages[0]:*SingleImages[Op.A],0,320);if(!Observe(TEXT("image"),Error))return false;break;
    case EOp::ScrollBuild:
        if(Op.A==-1)
        {
            TallPixels.Init(0,320*735);
            if(Source->HasSourceHeap())
            {
                if(!FFd2DosSourceRaster::Allocate(Source->Vm,320*735,ScrollBuffer,Error))return false;
                const auto Cleared=Source->Vm.WriteMemoryKnown(ScrollBuffer,std::span<const uint8>(TallPixels.GetData(),TallPixels.Num()));
                if(!Cleared.ok){Error=UTF8_TO_TCHAR(Cleared.message.c_str());return false;}
            }
        }
        else if(Op.A==-2)
        {
            if(ScrollBuffer && !FFd2DosSourceRaster::Release(Source->Vm,ScrollBuffer,Error))return false;
            ScrollBuffer=0;TallPixels.Empty();
        }
        else if(ScrollBuffer)
        {
            if(!FFd2DosSourceRaster::FourMode(Source->Vm,Handles[2],0,Op.A*147,ScrollBuffer,320,-1,Error))return false;
        }
        else
        {
            const auto& Image=*SingleImages[69+Op.A];const int32 At=Op.A*147*320;
            for(int32 I=0;I<Image.Indices.Num();++I)if(Image.Coverage[I])TallPixels[At+I]=Image.Indices[I];
        }
        break;
    case EOp::ScrollCopy:
        if(Op.A<0 || Op.A>535 || TallPixels.Num()!=320*735){Error=TEXT("Original title scroll pointer leaves its local buffer");return false;}
        Scroll=Op.A;
        if(ScrollBuffer)
        {
            fd2::SourceHeapRegion Pixels;
            const auto Read=fd2::SourceHeapVm::Snapshot(Source->Vm,ScrollBuffer+Op.A*320,64000,Pixels);
            if(!Read.ok){Error=UTF8_TO_TCHAR(Read.message.c_str());return false;}
            for(int32 I=0;I<64000;++I)
            {
                if(!Pixels.known[I]){Error=TEXT("Original title scroll reads a byte not initialized by1D15A/4C0D5");return false;}
                Frame.SourcePixel(I%320,I/320,Pixels.bytes[I],true);
            }
        }
        else for(int32 I=0;I<64000;++I)Frame.Pixel(I%320,I/320,TallPixels[Op.A*320+I]);
        if(!Observe(TEXT("copy"),Error))return false;break;
    case EOp::Palette:
    {
        if(Base.Num()!=256){Error=TEXT("Original title palette has no live3A65 bytes");return false;}
        TArray<FColor> Colors;Colors.Reserve(256);
        for(const FColor& C:Base)
        {
            const int32 Change=Op.B?Op.A:-Op.A;
            Colors.Emplace(FMath::Clamp((C.R>>2)+Change,0,63)<<2,FMath::Clamp((C.G>>2)+Change,0,63)<<2,
                           FMath::Clamp((C.B>>2)+Change,0,63)<<2,255);
        }
        Frame.SetPalette(Colors);if(!Observe(TEXT("palette"),Error))return false;break;
    }
    case EOp::Blend:
    {
        if(Base.Num()!=256){Error=TEXT("Original2B649 needs its current3A65 palette");return false;}
        TArray<FColor> Colors=Frame.PaletteColors();
        for(int32 I=0;I<255;++I)
            Colors[I]=FColor((Op.B+((Base[I].R>>2)-Op.B)*Op.A/40)<<2,
                             (Op.C+((Base[I].G>>2)-Op.C)*Op.A/40)<<2,
                             (Op.D+((Base[I].B>>2)-Op.D)*Op.A/40)<<2,255);
        //2B649 tests index<end, whereasF488/F53A write the inclusive end.
        Frame.SetPalette(Colors);if(!Observe(TEXT("palette"),Error))return false;break;
    }
    case EOp::WaitMs:Deadline=Clock+Op.A/1000.;Waiting=true;BiosWaiting=false;break;
    case EOp::WaitBios:
        if(!Write(0x3a2c,4,Snapshot(Clock),Error))return false;
        Deadline=(TickAt(Clock)+Op.A)*Bios;Waiting=BiosWaiting=true;break;
    case EOp::Flush:Keys.RemoveAll([&](const FInput& Input){return Input.Seconds<=Clock+1.e-10;});break;
    case EOp::Poll:if(!Keys.IsEmpty() && Keys[0].Seconds<=Clock+1.e-10)Cursor=Op.A;break;
    case EOp::StartAni:
        Ani=Op.A;AniIndex=-1;
        if(Source->HasSourceHeap())
        {
            const auto Started=fd2::BeginSourceAniFile(Source->Vm,std::span<const uint8>(WholeAni.GetData(),WholeAni.Num()),
                Ani,AniFile,FFd2DosSourceStartup::ArenaProvider(Source->Vm));
            if(!Started.ok){Error=UTF8_TO_TCHAR(Started.message.c_str());return false;}
            if(AniFile.frameCount!=AniImages[Ani].Num())
            {Error=TEXT("Original ANI FILE count differs from the compiled frame sequence");return false;}
            if(!Write(0x2760,2,64000,Error) || !Write(0x2762,4,0xa0000,Error) ||
               !Write(0x2766,4,AniFile.palette,Error))return false;
        }
        break;
    case EOp::AniFrame:
        if(AniFile.open)
        {
            if(AniFile.nextFrame!=Op.A){Error=TEXT("Original ANI FILE cursor differs from its presentation caller");return false;}
            fd2::SourceAniFrameRead Receipt;
            const auto Read=fd2::ReadSourceAniFrame(Source->Vm,std::span<const uint8>(WholeAni.GetData(),WholeAni.Num()),
                AniFile,Receipt,FFd2DosSourceStartup::ArenaProvider(Source->Vm));
            if(!Read.ok){Error=UTF8_TO_TCHAR(Read.message.c_str());return false;}
        }
        AniIndex=Op.A;Frame.BlitLinear(*AniImages[Ani][AniIndex],0,320);if(!Observe(TEXT("ani"),Error))return false;break;
    case EOp::ReleaseAni:
        if(AniFile.open)
        {const auto Freed=fd2::ReleaseSourceAniBuffers(Source->Vm,AniFile);if(!Freed.ok){Error=UTF8_TO_TCHAR(Freed.message.c_str());return false;}}
        break;
    case EOp::CloseAni:
        if(AniFile.open)
        {const auto Closed=fd2::CloseSourceAniFile(Source->Vm,AniFile);if(!Closed.ok){Error=UTF8_TO_TCHAR(Closed.message.c_str());return false;}}
        break;
    case EOp::Sound:return Sound(Op.B==1?4:1,Op.A,Op.B==2?1:0,Error);
    case EOp::ReplaceUnits:
    {
        uint32 Old=0;
        if(!Source->Context.ReadGlobal(0x3a45,4,Old).ok){Error=TEXT("Original1D1A4 unit allocation is unbound");return false;}
        if(Old && Old!=fd2::SourceRuntimeContext::UnitBuffer && !Source->FreeSourceResource(Old,Error))return false;
        // Core's retained checkpoint representation is not the new title
        // allocation. No title consumer dereferences it;3A45 now points only
        // to these160 uninitialized original bytes in the existing VM.
        if(!FFd2DosSourceRaster::Allocate(Source->Vm,160,TitleUnits,Error) || !Write(0x3a45,4,TitleUnits,Error))return false;
        break;
    }
    case EOp::Menu:
        AvailableCount=Availability?Availability():1;Selected=0;
        if(!DrawOptions(0,Error) || !DrawOptions(0,Error))return false;
        MenuWaiting=true;Pc=0x1d5a3;break;
    case EOp::Options:return DrawOptions(Op.A==-2?Selected:Op.A,Error);
    case EOp::Finish:Complete=true;Pc=0x1d6bc;break;
    }
    return true;
}

bool FFd2DosTitle::ConsumeMenuKey(FString& Error)
{
    if(Keys.IsEmpty() || Keys[0].Seconds>Clock+1.e-10)return true;
    const auto Input=Keys[0];Keys.RemoveAt(0);
    if(!Write(0x3a8d,1,Input.Ascii,Error) || !Write(0x3a8e,1,Input.Scan,Error))return false;
    if(Input.Scan==0x48 || Input.Scan==0x50)
    {
        if(!Sound(1,2,0,Error))return false;
        Selected=(Selected+(Input.Scan==0x48?-1:1)+AvailableCount)%AvailableCount;
        return DrawOptions(Selected,Error);
    }
    if(Input.Ascii!=13 && Input.Ascii!=32 && Input.Scan!=0xe0 && Input.Scan!=0x52)return DrawOptions(Selected,Error);
    if(!Sound(1,1,0,Error))return false;
    MenuWaiting=false;
    for(int32 Cycle=0;Cycle<4;++Cycle)
    {Add(EOp::Options,-1);Add(EOp::WaitMs,80);Add(EOp::Options,-2);Add(EOp::WaitMs,80);}
    Fade(false);Add(EOp::Clear);Add(EOp::Free,3);Add(EOp::Sound,-1,0);Add(EOp::Free,1);Add(EOp::Finish);
    return true;
}
bool FFd2DosTitle::Pump(double End,FString& Error)
{
    while(Active())
    {
        if(Waiting)
        {
            if(Deadline>End+1.e-10){Clock=End;return true;}
            Clock=Deadline;Waiting=false;
            if(BiosWaiting && !Write(0x3a2c,4,Snapshot(Clock),Error))return false;
            BiosWaiting=false;
        }
        if(MenuWaiting)
        {
            if(Keys.IsEmpty() || Keys[0].Seconds>End+1.e-10){Clock=End;return true;}
            Clock=FMath::Max(Clock,Keys[0].Seconds);if(!ConsumeMenuKey(Error))return false;
            continue;
        }
        if(!Ops.IsValidIndex(Cursor)){Error=TEXT("Original title has no caller continuation");return false;}
        const FOp Op=Ops[Cursor++];if(!Execute(Op,Error))return false;
    }
    return true;
}
bool FFd2DosTitle::Advance(double Delta,FString& Error)
{if(!FMath::IsFinite(Delta)||Delta<0.){Error=TEXT("Invalid original title source delta");return false;}return !Active()||Pump(Clock+Delta,Error);}
bool FFd2DosTitle::HandleSourceKey(uint8 Ascii,uint8 Scan,double Seconds,FString& Error)
{
    if(!Active())return true;
    if(!FMath::IsFinite(Seconds)||Seconds<Clock-1.e-9){Error=TEXT("Original title key predates its current source clock");return false;}
    Keys.Add({Ascii,Scan,Seconds});Keys.StableSort([](const FInput& A,const FInput& B){return A.Seconds<B.Seconds;});
    return Pump(FMath::Max(Clock,Seconds),Error);
}
bool FFd2DosTitle::HandleKey(const FKey& Key,double Seconds,FString& Error)
{
    uint8 Ascii=0,Scan=0;
    if(Key==EKeys::Up)Scan=0x48;else if(Key==EKeys::Down)Scan=0x50;
    else if(Key==EKeys::Enter){Ascii=13;Scan=28;}else if(Key==EKeys::SpaceBar){Ascii=32;Scan=57;}
    else if(Key==EKeys::Escape){Ascii=27;Scan=1;}else if(Key==EKeys::Insert)Scan=0x52;
    else Scan=0xff;
    return HandleSourceKey(Ascii,Scan,Seconds,Error);
}
bool FFd2DosTitle::Select(int32 Index,bool Accept,double Seconds,FString& Error)
{
    if(!MenuWaiting || Index<0 || Index>=AvailableCount)return true;
    while(Selected!=Index)if(!HandleSourceKey(0,0x50,Seconds,Error))return false;
    return !Accept || HandleSourceKey(13,28,Seconds,Error);
}
void FFd2DosTitle::Render(FFd2IndexedCanvas& Out) const{if(Visible)Out=Frame;}
TArray<FFd2TitleSound> FFd2DosTitle::DrainSounds(){auto Result=MoveTemp(Sounds);Sounds.Reset();return Result;}
FString FFd2DosTitle::StateJson() const
{
    const auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),Active());O->SetBoolField(TEXT("awaiting_key"),MenuWaiting);
    O->SetBoolField(TEXT("finished"),Complete);O->SetNumberField(TEXT("source_pc"),Pc);O->SetNumberField(TEXT("source_seconds"),Clock);
    O->SetNumberField(TEXT("scroll_row"),Scroll);O->SetNumberField(TEXT("ani"),Ani);O->SetNumberField(TEXT("ani_frame"),AniIndex);
    O->SetNumberField(TEXT("palette_chunk"),BaseChunk);O->SetNumberField(TEXT("available"),AvailableCount);O->SetNumberField(TEXT("selected"),Selected);
    O->SetNumberField(TEXT("unit_allocation"),TitleUnits);O->SetNumberField(TEXT("operation"),Cursor);
    FString Text;FJsonSerializer::Serialize(O,TJsonWriterFactory<>::Create(&Text));return Text;
}
