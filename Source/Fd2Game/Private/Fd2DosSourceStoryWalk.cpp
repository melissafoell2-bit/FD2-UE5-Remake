#include "Fd2DosSourceStoryWalk.h"
#include "Fd2DosSourceStoryWalkPrograms.inl"
namespace {
constexpr double StoryWalkTick=65536./1193182.;
uint32 StoryWalkBios(double Clock){return static_cast<uint32>(static_cast<int16>(static_cast<uint16>(FMath::FloorToInt64(Clock/StoryWalkTick+1.e-9))));}
fd2::VmCallResult WalkDone(){fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Completed;return R;}
fd2::VmCallResult WalkFault(const FString& E){auto R=WalkDone();R.disposition=fd2::VmCallDisposition::Fault;R.message=TCHAR_TO_UTF8(*E);return R;}
}
fd2::VmMemoryResult FFd2DosSourceStoryWalk::ReadMemory(uint32 A,unsigned W,uint32& V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    if(SourceStoryWalkStaticRead(A,W,V))return fd2::VmMemoryResult::Handled;
    FString Why;return Host.Read(A,W,V,Why)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
fd2::VmMemoryResult FFd2DosSourceStoryWalk::WriteMemory(uint32 A,unsigned W,uint32 V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    FString Why;return Host.Write(A,W,V,Why)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
bool FFd2DosSourceStoryWalk::OwnsCall(uint32 A) const
{return A==0x34777||A==0xf636||A==0xfef1||A==0xf5f8||A==0x10ba8||A==0x4ba64||A==0x100c5||A==0x231de;}
fd2::VmCallResult FFd2DosSourceStoryWalk::Call(fd2::ScriptVm& M,const fd2::VmCall& C)
{
    auto R=WalkDone();FString Why;TArray<uint32> A;
    if(C.address==0x34777){R.calleeStackCleanup=4;return R;}
    if(C.address==0x10ba8)
    {
        uint32 Previous=0;if(!Host.Read(0x3a0c,4,Previous,Why))return WalkFault(Why);
        const uint32 Tick=StoryWalkBios(Clock);
        if(Previous!=Tick){if(!Host.Write(0x3a0c,4,Tick,Why))return WalkFault(Why);R.writesEax=true;R.eax=Tick;}
        else{WaitEnd=(FMath::FloorToInt64(Clock/StoryWalkTick+1.e-9)+1)*StoryWalkTick;R.disposition=fd2::VmCallDisposition::Yielded;}
        if(!Host.Leaf(C.address,A,Clock,Why))return WalkFault(Why);return R;
    }
    const int32 N=C.address==0xf636||C.address==0xf5f8?6:C.address==0x231de?3:0;
    for(int32 I=0;I<N;++I){uint32 V=0;if(!M.ReadArgument(I,V))return WalkFault(TEXT("Original108CD leaf argument is unbound"));A.Add(V);}
    if(!Host.Leaf(C.address,A,Clock,Why))return WalkFault(Why);return R;
}
bool FFd2DosSourceStoryWalk::Continue(FString& Error)
{
    const auto R=Cpu.Run(*this,1000000);
    if(R.state==fd2::VmRunState::Halted){Running=false;return true;}
    if(R.state==fd2::VmRunState::Yielded&&Cpu.State().pendingCall.address==0x10ba8)return true;
    Error=FString::Printf(TEXT("Original108CD at0x%x: %s"),R.pc,UTF8_TO_TCHAR(R.message.c_str()));return false;
}
bool FFd2DosSourceStoryWalk::Begin(int32 Index,double Seconds,FFd2SourceStoryWalkHost Callbacks,FString& Error)
{
    if(Running||Index<0||Index>=96||!FMath::IsFinite(Seconds)||Seconds<0.||!Callbacks.Read||!Callbacks.Write||!Callbacks.Leaf)
    {Error=TEXT("Original108CD requires its raw actor and live source owners");return false;}
    Reset();Host=MoveTemp(Callbacks);Slot=Index;Clock=Seconds;
    auto R=Cpu.LoadPrograms(SourceStoryWalkPrograms(),"original-story-walk108CD");
    if(R.ok)R=Cpu.Start(0x108cd,{}, {static_cast<uint32>(Index)},Stack,StackSize);
    if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    Running=true;return Continue(Error);
}
bool FFd2DosSourceStoryWalk::Advance(double Seconds,FString& Error)
{
    if(!FMath::IsFinite(Seconds)||Seconds+1.e-9<Clock){Error=TEXT("Original108CD clock moved backwards");return false;}
    for(int32 Budget=0;Running&&WaitEnd<=Seconds+1.e-9;++Budget)
    {
        if(Budget>=6){Error=TEXT("Original108CD exceeded its six source waits");return false;}
        Clock=WaitEnd;const uint32 Tick=StoryWalkBios(Clock);
        if(!Host.Write(0x3a0c,4,Tick,Error))return false;
        auto Return=WalkDone();Return.writesEax=true;Return.eax=Tick;
        const auto Resumed=Cpu.ResumeHostCall(Return);
        if(!Resumed.ok){Error=UTF8_TO_TCHAR(Resumed.message.c_str());return false;}
        if(!Continue(Error))return false;
    }
    return true;
}
