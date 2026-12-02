#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2SourceHeapVm.h"

namespace {
bool EntryResult(const fd2::CommandResult& Result,FString& Error)
{if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;}
}

void FFd2DosStory::DrawSourceGroupEntry(FFd2IndexedCanvas& Canvas)
{
    if(Canvas.SourceSurfaceActive() || Canvas.Pixels().Num()!=64000)
    {Fail(TEXT("Original300E1 replay requires its VGA display domain"));return;}
    for(const auto& Region:Vm.State().memory)if(Region.address==0xa0000 && Region.bytes.size()==64000 && Region.initialized.size()==64000)
    {for(int32 I=0;I<64000;++I)Canvas.SourcePixel(I%320,I/320,Region.bytes[I],Region.initialized[I]!=0);return;}
    Fail(TEXT("Original300E1 has no retained VGA memory"));
}

bool FFd2DosStory::BeginSourceGroupEntry(int32 Group,FString& Error)
{
    if(!HasSourceHeap() || !SourceFieldRead || !SourceFieldDraw || !SourceFieldCopy || !RasterAssets)
    {Error=TEXT("Original300E1 requires its current physical field and resource owners");return false;}
    if(!FlushSourceMemory(Error))return false;
    SourceGroupEntryHeld=false;SourceGroupEntryCopies=0;
    fd2::SourceGroupEntryHost Host;
    Host.read=[this](uint32 Address,unsigned Width,uint32& Value)
    {
        if(Address<0x56b0){
            if(Context.ReadGlobal(Address,Width,Value).ok)return true;
            // Initialized LE1A97 is the same20-byte selection lookup used
            // by original1020E. Mutable DS never falls back to an EXE image.
            if(Address>=0x1a97 && uint64(Address)+Width<=0x1aab){
                static constexpr uint8 Lookup[]={0,1,2,3,4,5,6,7,8,9,10,9,8,7,6,5,4,3,2,1};
                Value=0;for(unsigned I=0;I<Width;++I)Value|=uint32(Lookup[Address-0x1a97+I])<<(I*8);return true;}
            return false;
        }
        FString Why;return ReadSourceMemory(Address,Width,Value,Why);
    };
    Host.write=[this](uint32 Address,unsigned Width,uint32 Value)
    {
        if(Address<0x56b0)return Context.BindGlobal(Address,Width,Value).ok;
        return Vm.WriteMemory(Address,Width,Value);
    };
    Host.call=[this](const fd2::VmCall& Call,std::span<const uint32> A,double Seconds,uint32& Returned)->fd2::CommandResult
    {
        SourceExecutionSeconds=Seconds;FString Why;
        const auto Copy=[&](uint32 Destination,uint32 Source,uint32 Length)
        {
            fd2::VmMemoryRegion Bytes;
            return FFd2DosSourceRaster::CaptureMemory(Vm,Source,Length,Bytes,Why) &&
                EntryResult(Vm.WriteMemoryKnown(Destination,Bytes.bytes,Bytes.initialized),Why);
        };
        switch(Call.address)
        {
            case 0xe902:
                if(A[0]!=0x1a4d || A[1]!=0 || (A[2]!=95 && A[2]!=9))
                {Why=TEXT("Original300E1 FDOTHER call differs from its95/9 resources");break;}
                if(!LoadSourceResource(A[0],A[1],static_cast<int32>(A[2]),Returned,Why))break;return {true,{}};
            case 0x347b6:
                if(A[0]!=0x25680){Why=TEXT("Original300E1 temporary is not456x336");break;}
                if(!FlushSourceMemory(Why) || !FFd2DosSourceRaster::Allocate(Vm,A[0],Returned,Why))break;return {true,{}};
            case 0x34eb6:if(!FreeSourceResource(A[0],Why))break;return {true,{}};
            case 0x34e64:if(!Copy(A[0],A[1],A[2]))break;Returned=A[0];return {true,{}};
            case 0xe296:
                if(!ActivateGroup(static_cast<int32>(A[0]),Why) || !FlushSourceMemory(Why))break;return {true,{}};
            case 0x231de:
                if(!RequestSourceSample(A[0],static_cast<int32>(A[1]),static_cast<int32>(A[2]),0,Why))break;return {true,{}};
            case 0xf636:
            {
                uint32 Field=0,X=0,Y=0;
                if(!Context.ReadGlobal(0x3a49,4,Field).ok || !Context.ReadGlobal(0x3aa9,4,X).ok || !Context.ReadGlobal(0x3aad,4,Y).ok ||
                   A[0]!=Field+0x8088 || A[1]!=456 || A[2]!=13 || A[3]!=8 || A[4]!=X || A[5]!=Y)
                {Why=TEXT("Original300E1 terrain call has lost its unshifted source backing");break;}
                PullSourcePresentation();if(View.Faulted){Why=View.Error;break;}
                FFd2IndexedCanvas Frame;SourceFieldRead(Frame);
                if(!ImportSourceFieldSurface(Frame,0,Why))break;
                const bool Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::TerrainOnly,Seconds,192,false,Why) && ExportSourceFieldSurface(Frame,Why);
                Frame.EndSourceSurface();if(!Drawn)break;return {true,{}};
            }
            case 0xf5f8:
            {
                uint32 Field=0;
                if(!Context.ReadGlobal(0x3a49,4,Field).ok || A[0]!=0xa0504 || A[1]!=320 || A[2]!=Field+0x8088 || A[3]!=456 || A[4]!=312 || A[5]!=192)
                {Why=TEXT("Original300E1 F5F8 viewport differs from its current field owner");break;}
                for(uint32 Y=0;Y<A[5];++Y)if(!Copy(A[0]+Y*A[1],A[2]+Y*A[3],A[4]))return {false,TCHAR_TO_UTF8(*Why)};
                SourceGroupEntryHeld=true;++SourceGroupEntryCopies;
                FFd2IndexedCanvas Frame;SourceFieldRead(Frame);DrawSourceGroupEntry(Frame);
                if(View.Faulted){Why=View.Error;break;}
                SourceFieldCopy(Frame,0x300e1);++SourceFieldCopies;++View.Revision;return {true,{}};
            }
            case 0x4bac9:TextSkipKeyPending=EndingKeyPending=false;return {true,{}};
            default:Why=TEXT("Original300E1 leaf is unbound");break;
        }
        return {false,TCHAR_TO_UTF8(*(Why.IsEmpty()?FString(TEXT("Original300E1 leaf returned without a result")):Why))};
    };
    if(!EntryResult(SourceGroupEntry.Begin(Group,SourceExecutionSeconds,MoveTemp(Host)),Error))return false;
    if(SourceGroupEntry.Running()){
        FTimedAction Wait;Wait.Duration=SourceGroupEntry.NextWaitSeconds()-SourceGroupEntry.SourceSeconds();Actions.Add(Wait);
    }
    return true;
}

bool FFd2DosStory::ContinueSourceGroupEntry(FString& Error)
{
    Actions.Reset();ActionCursor=0;ActionElapsed=0.;ActionStarted=false;
    if(!EntryResult(SourceGroupEntry.Advance(SourceExecutionSeconds),Error))return false;
    SourceExecutionSeconds=SourceGroupEntry.SourceSeconds();
    if(SourceGroupEntry.Running()){
        FTimedAction Wait;Wait.Duration=SourceGroupEntry.NextWaitSeconds()-SourceGroupEntry.SourceSeconds();Actions.Add(Wait);
    }
    PullSourcePresentation();return !View.Faulted;
}
