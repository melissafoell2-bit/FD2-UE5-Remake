#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"

bool FFd2DosStory::SourceStoryWalkLeaf(uint32 Pc,const TArray<uint32>& A,double Seconds,FString& Error)
{
    SourceExecutionSeconds=Seconds;View.SourcePc=SourceStoryWalker.SourcePc();
    if(Pc==0x10ba8)return true;
    if(Pc==0x231de)return RequestSourceSample(A[0],static_cast<int32>(A[1]),static_cast<int32>(A[2]),0,Error);
    if(Pc==0x4ba64)
    {
        if(!ExternalUiPaletteObserver){Error=TEXT("Original108CD has no4BA64 DAC consumer");return false;}
        ExternalUiPaletteObserver(Seconds,StoryWalkPalette);
        if(StoryWalkPalette.Num()!=256){Error=TEXT("Original108CD DAC shape is invalid");return false;}return true;
    }
    if(Pc==0x100c5){AdvanceIconClock(1,Seconds);if(View.Faulted){Error=View.Error;return false;}return SyncSourceDramaActors(Error);}
    if(!SyncSourceDramaActors(Error))return false;
    uint32 Field=0;if(!ReadSourceMemory(0x3a49,4,Field,Error))return false;
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame);Frame.SetPalette(StoryWalkPalette);
    if(Pc==0xf5f8)
    {
        uint32 Offset=0;
        if(!ReadSourceMemory(0x3af5,4,Offset,Error)||A[0]!=0xa0504||A[1]!=320||A[2]!=Field+0x8088+Offset||A[3]!=456||A[4]!=312||A[5]!=192)
        {Error=TEXT("Original108CD F5F8 is outside its source offset/shape");return false;}
        if(!ReadSourceFieldViewport(Frame,static_cast<int32>(Offset),192,Error,true))return false;
        SourceFieldCopy(Frame,192);++SourceFieldCopies;
        if(HasSourceHeap()&&!CopyDialogueFieldToVga(Error))return false;
        return true;
    }
    if(!ImportSourceFieldSurface(Frame,0,Error))return false;
    bool Drawn=false;
    if(Pc==0xf636)
    {
        const int32 CameraY=View.CameraCell.Y;const uint32 Origin=CameraY?0x55c8:0x8088;
        if(A[0]!=Field+Origin||A[1]!=456||A[2]!=13||A[3]!=9||A[4]!=uint32(View.CameraCell.X)||A[5]!=uint32(CameraY?CameraY-1:0))
        {Error=TEXT("Original108CD nine-row F636 input does not match its exact callsite");return false;}
        StoryWalkTerrainCamera={static_cast<int32>(A[4]),static_cast<int32>(A[5])};
        Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::TerrainOnly,Seconds,193,false,Error);
    }
    else if(Pc==0xfef1)Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::UnitsAndForeground,Seconds,192,false,Error);
    else{Error=TEXT("Unowned original108CD graphics leaf");return false;}
    if(Drawn)Drawn=ExportSourceFieldSurface(Frame,Error);
    Frame.EndSourceSurface();return Drawn;
}

bool FFd2DosStory::BeginSourceStoryWalk(int32 Slot,FString& Error)
{
    if(!SourceFieldRead||!SourceFieldDraw||!SourceFieldCopy)
    {Error=TEXT("Original108CD requires its actual source field consumers");return false;}
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame);StoryWalkPalette=Frame.PaletteColors();
    FFd2SourceStoryWalkHost Host;
    Host.Read=[this](uint32 A,unsigned W,uint32& V,FString& Why){return ReadSourceMemory(A,W,V,Why);};
    Host.Write=[this](uint32 A,unsigned W,uint32 V,FString& Why){
        const auto R=WriteMemory(A,W,V);
        if(R==fd2::VmMemoryResult::Handled)return true;
        if(R==fd2::VmMemoryResult::Unmapped&&Vm.WriteMemory(A,W,V))return true;
        Why=FString::Printf(TEXT("Original108CD write has no source owner at0x%x width%u"),A,W);return false;};
    Host.Leaf=[this](uint32 Pc,const TArray<uint32>& Args,double At,FString& Why){return SourceStoryWalkLeaf(Pc,Args,At,Why);};
    return SourceStoryWalker.Begin(Slot,SourceExecutionSeconds,MoveTemp(Host),Error);
}

bool FFd2DosStory::AdvanceSourceStoryWalk(FString& Error)
{
    const double End=SourceClockSeconds;
    if(!SourceStoryWalker.Advance(End,Error))return false;
    SourceExecutionSeconds=SourceStoryWalker.SourceSeconds();++View.Revision;
    if(SourceStoryWalker.Active())return true;
    if(!SyncSourceDramaActors(Error))return false;
    const auto R=Vm.ResumeHostCall(fd2::VmCallResult{fd2::VmCallDisposition::Completed});
    if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    Pump(SourceExecutionSeconds);
    if(View.Faulted){Error=View.Error;return false;}
    const double Remaining=FMath::Max(0.,End-SourceExecutionSeconds);
    if(View.Active&&Remaining>0.)Advance(Remaining,End);
    return !View.Faulted;
}
