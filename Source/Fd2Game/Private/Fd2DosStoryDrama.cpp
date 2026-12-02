#include "Fd2DosStory.h"
#include "Fd2DosAssets.h"
#include "Fd2DosFieldEffects.h"
#include "Fd2DosSourceRaster.h"

void FFd2DosStory::DeliverSourcePaletteWrite()
{
    if(!SourcePaletteWriteObserver)return;
    // Actual F488/F53A replace all256 DAC entries. Subtract/add0 is still a
    // write: a retained VGA frame must not keep its previous black/white DAC.
    // Delivery itself performs no4BA64 cycle, field copy or source clock step.
    TArray<FColor> Colors=SourcePaletteBase;
    const int32 Subtract=FMath::RoundToInt(FMath::Clamp(View.FadeToBlack,0.f,1.f)*64.f);
    for(auto& Color:Colors)
    {
        Color.R=FMath::Clamp((Color.R>>2)-Subtract+View.PaletteAddLevel,0,63)<<2;
        Color.G=FMath::Clamp((Color.G>>2)-Subtract+View.PaletteAddLevel,0,63)<<2;
        Color.B=FMath::Clamp((Color.B>>2)-Subtract+View.PaletteAddLevel,0,63)<<2;
    }
    SourcePaletteWriteObserver(Colors);
}


bool FFd2DosStory::SyncSourceDramaActors(FString& Error)
{
    PullSourcePresentation();if(View.Faulted){Error=View.Error;return false;}
    uint32 Units=0;if(!ReadSourceMemory(0x3a45,4,Units,Error))return false;
    for(auto& A:View.Actors)
    {
        if(A.Dead)continue;
        uint32 Facing=0,Phase=0;const uint32 Base=Units+static_cast<uint32>(A.RuntimeSlot)*80;
        if(!ReadSourceMemory(Base+3,1,Facing,Error)||!ReadSourceMemory(Base+4,1,Phase,Error))return false;
        A.Facing=Facing;A.WalkPhase=Phase;
        A.IconFrame=(Phase?FastPhase:SlowPhase)==3?1:(Phase?FastPhase:SlowPhase);
        // FF28 derives movement directly from raw+3/+4. Raw poses above3
        // remain valid cache indices and have no directional pixel motion.
        A.PixelOffset=FVector2D::ZeroVector;
        if(Facing<4){const FIntPoint D[]={ {0,1},{-1,0},{0,-1},{1,0} };A.PixelOffset=FVector2D(D[Facing])*static_cast<double>(4*Phase);}
    }
    return true;
}

bool FFd2DosStory::SourceDramaLeaf(uint32 Pc,const TArray<uint32>& A,double Seconds,FString& Error)
{
    SourceExecutionSeconds=Seconds;View.SourcePc=SourceDrama.SourcePc();
    if(Pc==0x151f1)return true;
    if(Pc==0x4bac9){TextSkipKeyPending=EndingKeyPending=false;return true;}
    if(Pc==0x231de)return RequestSourceSample(A[0],static_cast<int32>(A[1]),static_cast<int32>(A[2]),0,Error);
    if(Pc==0xf488)
    {
        if(A[0]!=0||A[1]!=255||A[2]>255){Error=TEXT("Original drama F488 palette arguments differ");return false;}
        if(!CaptureSourcePalette(Error))return false;
        View.FadeToBlack=FMath::Clamp(A[2]/64.f,0.f,1.f);View.PaletteAddLevel=0;Movie.PaletteMode=2;
        View.MoviePaletteActive=Movie.HoldFrame||DirectVgaActive;NotePaletteWrite(Seconds);
        DeliverSourcePaletteWrite(); // actualF488, including subtract0, precedesF3F4
        return true;
    }
    if(!SyncSourceDramaActors(Error))return false;
    if(Pc==0xf3f4)
    {
        if(A[0]>1){Error=TEXT("Original drama F3F4 mode differs");return false;}
        FFd2IndexedCanvas Frame;
        if(!RefreshSourceFieldSurface(192,A[0]==0,Frame,Error))return false;
        if(HasSourceHeap()&&!CopyDialogueFieldToVga(Error))return false;
        return true;
    }
    uint32 Field=0;if(!ReadSourceMemory(0x3a49,4,Field,Error))return false;
    if(Pc==0xf5f8)
    {
        if(A[0]!=0xa0504||A[1]!=320||A[2]!=Field+0x8088||A[3]!=456||A[4]!=312||A[5]!=192||Field!=DramaFieldBase)
        {Error=TEXT("Original drama F5F8 is outside its retained field owner");return false;}
        FFd2IndexedCanvas Frame;SourceFieldRead(Frame);
        if(!ReadSourceFieldViewport(Frame,0,192,Error,true))return false;
        SourceFieldCopy(Frame,192);++SourceFieldCopies;
        if(HasSourceHeap()&&!CopyDialogueFieldToVga(Error))return false;
        return true;
    }
    FFd2IndexedCanvas Frame;SourceFieldRead(Frame);
    if(!ImportSourceFieldSurface(Frame,0,Error))return false;
    bool Drawn=false;
    if(Pc==0xf636)
    {
        uint32 Actual=0;
        if(!FFd2DosSourceRaster::FieldBackingAddress(Vm,Actual,Error)||Field!=Actual||
           A[0]!=Field+0x8088||A[1]!=456||A[2]!=13||A[3]!=8||A[4]!=uint32(View.CameraCell.X)||A[5]!=uint32(View.CameraCell.Y))
        {Error=TEXT("Original lifted-pose F636 arguments do not match its live field");return false;}
        DramaFieldBase=Field;
        Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::TerrainOnly,Seconds,192,false,Error);
    }
    else if(Pc==0xff28)
    {
        auto* ActorView=Actor(A[0]);
        if(!ActorView||!SourceCommandCenter||(Field!=DramaFieldBase&&Field!=DramaFieldBase-0x1560))
        {Error=TEXT("Original lifted-pose FF28 has no exact actor or retained base");return false;}
        const FVector2D Previous=ActorView->PixelOffset;
        ActorView->PixelOffset.Y+=(static_cast<int64>(Field)-DramaFieldBase)/456;
        Drawn=SourceCommandCenter(Frame,A[0],Seconds,Error);ActorView->PixelOffset=Previous;
    }
    else if(Pc==0x10134)
    {
        if(Field!=DramaFieldBase){Error=TEXT("Original lifted-pose foreground did not restore3A49");return false;}
        Drawn=SourceFieldDraw(Frame,EFd2FieldEffectDrawPart::ForegroundOnly,Seconds,192,false,Error);
    }
    else {Error=TEXT("Unowned original10DB2 field leaf");return false;}
    if(Drawn)Drawn=ExportSourceFieldSurface(Frame,Error);
    Frame.EndSourceSurface();return Drawn;
}

bool FFd2DosStory::BeginSourceDrama(int32 Record,FString& Error)
{
    if(!SourceFieldRead||!SourceFieldDraw||!SourceFieldCopy)
    {Error=TEXT("Original10DB2 requires its field and raw-slot sprite consumers");return false;}
    FFd2SourceDramaHost Host;
    Host.Read=[this](uint32 A,unsigned W,uint32& V,FString& Why){return ReadSourceMemory(A,W,V,Why);};
    Host.Write=[this](uint32 A,unsigned W,uint32 V,FString& Why){
        const auto R=WriteMemory(A,W,V);
        if(R==fd2::VmMemoryResult::Handled)return true;
        if(R==fd2::VmMemoryResult::Unmapped&&Vm.WriteMemory(A,W,V))return true;
        Why=FString::Printf(TEXT("Original drama write has no source owner at0x%x width%u"),A,W);return false;};
    Host.Leaf=[this](uint32 Pc,const TArray<uint32>& Args,double At,FString& Why){return SourceDramaLeaf(Pc,Args,At,Why);};
    return SourceDrama.Begin(Record,SourceExecutionSeconds,MoveTemp(Host),Error);
}

bool FFd2DosStory::AdvanceSourceDrama(FString& Error)
{
    const double End=SourceClockSeconds;
    if(!SourceDrama.Advance(End,Error))return false;
    SourceExecutionSeconds=SourceDrama.SourceSeconds();++View.Revision;
    if(SourceDrama.Active())return true;
    if(!SyncSourceDramaActors(Error))return false;
    const auto R=Vm.ResumeHostCall(fd2::VmCallResult{fd2::VmCallDisposition::Completed});
    if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    Pump(SourceExecutionSeconds);
    if(View.Faulted){Error=View.Error;return false;}
    const double Remaining=FMath::Max(0.,End-SourceExecutionSeconds);
    if(View.Active&&Remaining>0.)Advance(Remaining,End);
    return !View.Faulted;
}
