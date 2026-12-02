#include "Fd2DosSourceWalk.h"

namespace {constexpr double WalkBiosTick=65536./1193182.;}

void FFd2DosSourceWalk::Reset(){Source=nullptr;Core=nullptr;Route.clear();WalkSoundGroups.Reset();Host={};Current={};RouteIndex=0;WaitEndSeconds=0.;}
int32 FFd2DosSourceWalk::BiosWord(double Seconds)
{return static_cast<int16>(static_cast<uint16>(FMath::FloorToInt64(Seconds/WalkBiosTick+1.e-9)));}
bool FFd2DosSourceWalk::Read(uint32 Address,uint32& Value,FString& Error) const
{
    const auto Result=Source->ReadGlobal(Address,4,Value);
    if(!Result.ok){Error=FString::Printf(TEXT("Source walking global0x%x is unavailable: %s"),Address,UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    return true;
}
void FFd2DosSourceWalk::Write(uint32 Address,uint32 Value){Source->BindGlobal(Address,4,Value);}

bool FFd2DosSourceWalk::Begin(fd2::SourceRuntimeContext& Context,fd2::Game& Game,int32 Slot,
    const std::vector<fd2::Cell>& SourcePath,const TArray<uint8>& SoundGroups,double Seconds,
    FFd2DosSourceWalkCallbacks Callbacks,FString& Error)
{
    Error.Reset();
    const auto* Unit=Game.FindUnit(fd2::RuntimeSlot(Slot));
    if(Current.Active || !Unit || !Unit->Alive() || !Context.State().usesCoreUnits ||
       Context.State().field!=Game.State().map || SourcePath.empty() || SourcePath.front()!=Unit->cell ||
       !FMath::IsFinite(Seconds) || Seconds<0. || SoundGroups.Num()!=29 || !Callbacks.CommitCell ||
       !Callbacks.AdvanceIconClock || !Callbacks.ObservePaletteCycle || !Callbacks.ObserveSpriteClock ||
       !Callbacks.PlaySourceSound || !Callbacks.PrepareFrame || !Callbacks.PresentFrame)
    {Error=TEXT("Source10BD0 requires its live actor, original route, sound table and caller callbacks");return false;}
    for(std::size_t Index=1;Index<SourcePath.size();++Index)
        if(fd2::Manhattan(SourcePath[Index-1],SourcePath[Index])!=1)
        {Error=TEXT("Source10BD0 route contains a nonadjacent direction");return false;}
    Reset();Source=&Context;Core=&Game;Route=SourcePath;WalkSoundGroups=SoundGroups;Host=MoveTemp(Callbacks);
    Current.RuntimeSlot=Slot;Current.ActorCell={Unit->cell.x,Unit->cell.y};Current.SourceSeconds=Seconds;
    uint32 X=0,Y=0,CursorX=0,CursorY=0,Last=0;
    if(!Read(0x3aa9,X,Error) || !Read(0x3aad,Y,Error) || !Read(0x3ab1,CursorX,Error) || !Read(0x3ab5,CursorY,Error) || !Read(0x3a0c,Last,Error))return false;
    if(CursorX!=static_cast<uint32>(Unit->cell.x) || CursorY!=static_cast<uint32>(Unit->cell.y))
    {Error=TEXT("Original104C3 actor focus must precede10BD0 walking");return false;}
    Current.CameraCell={static_cast<int32>(X),static_cast<int32>(Y)};
    if(Route.size()==1)return true;
    Current.Active=true;return BeginCell(Error) && Advance(Seconds,Error);
}

bool FFd2DosSourceWalk::BeginCell(FString& Error)
{
    const fd2::Cell From=Route[RouteIndex],To=Route[RouteIndex+1];
    const auto* Unit=Core->FindUnit(fd2::RuntimeSlot(Current.RuntimeSlot));
    if(!Unit || Unit->cell!=From){Error=TEXT("Source walking actor moved before its route cell began");return false;}
    Current.ActorCell={From.x,From.y};CellStep={To.x-From.x,To.y-From.y};CameraStep=FIntPoint::ZeroValue;
    Current.Direction=CellStep.Y>0?0:CellStep.X<0?1:CellStep.Y<0?2:3;
    uint32 Width=0,Height=0,VisibleWidth=0,VisibleHeight=0,RelativeX=0,RelativeY=0;
    if(!Read(0x3ac1,Width,Error) || !Read(0x3ac5,Height,Error) || !Read(0x1a87,VisibleWidth,Error) || !Read(0x1a8b,VisibleHeight,Error) ||
       !Read(0x3ab9,RelativeX,Error) || !Read(0x3abd,RelativeY,Error))return false;
    if(Current.Direction==0){Write(0x3b0b,0);
        if(From.y-Current.CameraCell.Y>5 && Current.CameraCell.Y!=static_cast<int32>(Height-VisibleHeight))CameraStep.Y=1;
        else Write(0x3abd,RelativeY+1);}
    if(Current.Direction==1){Write(0x3b07,6);
        if(From.x-Current.CameraCell.X<2 && Current.CameraCell.X!=0)CameraStep.X=-1;
        else Write(0x3ab9,RelativeX-1);}
    if(Current.Direction==2){Write(0x3b0b,Current.CameraCell.Y?6:0);
        if(From.y-Current.CameraCell.Y<2 && Current.CameraCell.Y!=0)CameraStep.Y=-1;
        else Write(0x3abd,RelativeY-1);}
    if(Current.Direction==3){Write(0x3b07,0);
        if(From.x-Current.CameraCell.X>10 && Current.CameraCell.X!=static_cast<int32>(Width-VisibleWidth))CameraStep.X=1;
        else Write(0x3ab9,RelativeX+1);}
    if(Source->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Current.RuntimeSlot*80+3,1,Current.Direction)!=fd2::VmMemoryResult::Handled)
    {Error=TEXT("Source walking facing byte is unavailable");return false;}
    Current.Phase=0;return DrawPhase(Error);
}

bool FFd2DosSourceWalk::PlayStepSound(FString& Error)
{
    uint32 Counter=0;
    if(Source->ReadMemory(0x4132,1,Counter)!=fd2::VmMemoryResult::Handled)
    {Error=TEXT("Original2F978 shared step sound counter4132 is unavailable");return false;}
    const auto* Unit=Core->FindUnit(fd2::RuntimeSlot(Current.RuntimeSlot));
    int32 Period=6,Sub=10;
    if(!fd2::IsFlying(*Unit))
    {
        uint32 Job=0;
        if(Source->ReadMemory(fd2::SourceRuntimeContext::UnitBuffer+Current.RuntimeSlot*80+0x20,1,Job)!=fd2::VmMemoryResult::Handled || Job<1 || Job>29)
        {Error=TEXT("Original2F978 job-minus-one sound table input is unavailable");return false;}
        const uint8 Group=WalkSoundGroups[Job-1];Sub=Group<2?9:11;Period=Group==0?6:Group==1?4:9;
    }
    if(Counter%Period==0)Host.PlaySourceSound(31,Sub);
    if(Source->WriteMemory(0x4132,1,(Counter+1)&255)!=fd2::VmMemoryResult::Handled)
    {Error=TEXT("Original2F978 shared counter write failed");return false;}
    return true;
}

bool FFd2DosSourceWalk::DrawPhase(FString& Error)
{
    if(!PlayStepSound(Error))return false;
    Host.ObservePaletteCycle(Current.SourceSeconds);++Current.Phase;
    if(Source->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Current.RuntimeSlot*80+4,1,Current.Phase)!=fd2::VmMemoryResult::Handled)
    {Error=TEXT("Source walking phase byte is unavailable");return false;}
    Host.AdvanceIconClock(Current.SourceSeconds);
    Current.ActorPixelOffset=CellStep*(4*Current.Phase);Current.CameraPixelOffset=CameraStep*(4*Current.Phase);
    Write(0x3af5,static_cast<uint32>(Current.CameraPixelOffset.X+Current.CameraPixelOffset.Y*456));
    uint32 Shift=0;const uint32 Axis=CellStep.X?0x3b07:0x3b0b;
    if(!Read(Axis,Shift,Error))return false;
    Write(Axis,Shift+CameraStep.X+CameraStep.Y);
    Host.PrepareFrame(Current);Host.ObserveSpriteClock(Current.SourceSeconds);Host.PresentFrame(Current);
    uint32 Last=0;if(!Read(0x3a0c,Last,Error))return false;
    //10BA8 waits for inequality with the retained shared BIOS word. A stale
    // cached word lets this first wait complete at the current source time.
    WaitEndSeconds=static_cast<uint32>(BiosWord(Current.SourceSeconds))==Last?
        (FMath::FloorToInt64(Current.SourceSeconds/WalkBiosTick+1.e-9)+1)*WalkBiosTick:Current.SourceSeconds;
    return true;
}

bool FFd2DosSourceWalk::CommitCell(FString& Error)
{
    const auto Target=Route[RouteIndex+1];
    Current.CameraCell+=CameraStep;Current.ActorCell={Target.x,Target.y};
    Write(0x3aa9,Current.CameraCell.X);Write(0x3aad,Current.CameraCell.Y);
    Write(0x3ab1,Target.x);Write(0x3ab5,Target.y);Write(0x3af5,0);Write(CellStep.X?0x3b07:0x3b0b,0);
    if(Source->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Current.RuntimeSlot*80+4,1,0)!=fd2::VmMemoryResult::Handled)
    {Error=TEXT("Source walking phase reset failed");return false;}
    if(!Host.CommitCell(Target,Error))return false;
    Current.ActorPixelOffset=Current.CameraPixelOffset=FIntPoint::ZeroValue;Current.Phase=0;++RouteIndex;
    if(RouteIndex+1==Route.size()){Current.Active=false;return true;}
    return BeginCell(Error);
}

bool FFd2DosSourceWalk::Advance(double Seconds,FString& Error)
{
    if(!FMath::IsFinite(Seconds) || Seconds<Current.SourceSeconds){Error=TEXT("Source walking clock moved backwards");return false;}
    for(int32 Budget=0;Current.Active && WaitEndSeconds<=Seconds+1.e-9;++Budget)
    {
        if(Budget>=4096){Error=TEXT("Source10BD0 exceeded its bounded route phase budget");return false;}
        Current.SourceSeconds=WaitEndSeconds;Write(0x3a0c,static_cast<uint32>(BiosWord(Current.SourceSeconds)));
        if(Current.Phase==6){if(!CommitCell(Error))return false;}
        else if(!DrawPhase(Error))return false;
    }
    return true;
}
