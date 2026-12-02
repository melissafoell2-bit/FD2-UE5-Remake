#include "Fd2DosSourceDrama.h"
#include "Fd2DosSourceDramaPrograms.inl"
namespace {
constexpr double DramaTick=65536./1193182.;
fd2::VmCallResult DramaDone(){fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Completed;return R;}
fd2::VmCallResult DramaFault(const FString& E){auto R=DramaDone();R.disposition=fd2::VmCallDisposition::Fault;R.message=TCHAR_TO_UTF8(*E);return R;}
}
fd2::VmMemoryResult FFd2DosSourceDrama::ReadMemory(uint32 A,unsigned W,uint32& V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    if(SourceDramaStaticRead(A,W,V))return fd2::VmMemoryResult::Handled;
    FString Why;return Host.Read(A,W,V,Why)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
fd2::VmMemoryResult FFd2DosSourceDrama::WriteMemory(uint32 A,unsigned W,uint32 V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    FString Why;return Host.Write(A,W,V,Why)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
bool FFd2DosSourceDrama::OwnsCall(uint32 A) const
{return A==0x34777||A==0xf3f4||A==0xf636||A==0xff28||A==0x10134||A==0xf5f8||A==0x151f1||A==0x4bac9||A==0xf488||A==0x231de;}
fd2::VmCallResult FFd2DosSourceDrama::Call(fd2::ScriptVm& M,const fd2::VmCall& C)
{
    auto R=DramaDone();FString Why;TArray<uint32> A;
    if(C.address==0x34777){R.calleeStackCleanup=4;return R;}
    const int32 N=C.address==0xf636||C.address==0xf5f8?6:C.address==0xf488||C.address==0x231de?3:C.address==0xf3f4||C.address==0xff28||C.address==0x151f1?1:0;
    for(int32 I=0;I<N;++I){uint32 V=0;if(!M.ReadArgument(I,V))return DramaFault(TEXT("Original10DB2 leaf argument is unbound"));A.Add(V);}
    if(C.address==0x151f1)
    {
        if(A[0]>65535)return DramaFault(TEXT("Original drama151F1 tick count exceeds its source word"));
        const int64 Tick=FMath::FloorToInt64(Clock/DramaTick+1.e-9);
        if(!Host.Write(0x3a2c,4,static_cast<uint32>(static_cast<int16>(static_cast<uint16>(Tick))),Why))return DramaFault(Why);
        M.SetRegister(fd2::VmRegister::Edx,A[0]);
        WaitEnd=A[0]?(Tick+A[0])*DramaTick:Clock;
        if(!Host.Leaf(C.address,A,Clock,Why))return DramaFault(Why);
        if(A[0])R.disposition=fd2::VmCallDisposition::Yielded;return R;
    }
    if(!Host.Leaf(C.address,A,Clock,Why))return DramaFault(Why);return R;
}
bool FFd2DosSourceDrama::Continue(FString& Error)
{
    const auto R=Cpu.Run(*this,1000000);
    if(R.state==fd2::VmRunState::Halted){Running=false;return true;}
    if(R.state==fd2::VmRunState::Yielded&&Cpu.State().pendingCall.address==0x151f1)return true;
    Error=FString::Printf(TEXT("Original10DB2 at0x%x: %s"),R.pc,UTF8_TO_TCHAR(R.message.c_str()));return false;
}
bool FFd2DosSourceDrama::Begin(int32 Index,double Seconds,FFd2SourceDramaHost Callbacks,FString& Error)
{
    if(Running||Index<0||Index>=106||!FMath::IsFinite(Seconds)||Seconds<0.||!Callbacks.Read||!Callbacks.Write||!Callbacks.Leaf)
    {Error=TEXT("Original10DB2 requires its bounded record and live source owners");return false;}
    Reset();Host=MoveTemp(Callbacks);Record=Index;Clock=Seconds;
    auto R=Cpu.LoadPrograms(SourceDramaPrograms(),"original-drama10DB2");
    if(R.ok)R=Cpu.Start(0x10db2,{}, {static_cast<uint32>(Index)},Stack,StackSize);
    if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    Running=true;return Continue(Error);
}
bool FFd2DosSourceDrama::Advance(double Seconds,FString& Error)
{
    if(!FMath::IsFinite(Seconds)||Seconds+1.e-9<Clock){Error=TEXT("Original10DB2 clock moved backwards");return false;}
    for(int32 Budget=0;Running&&WaitEnd<=Seconds+1.e-9;++Budget)
    {
        if(Budget>=4096){Error=TEXT("Original10DB2 exceeded its bounded waits");return false;}
        Clock=WaitEnd;
        const uint32 Tick=static_cast<uint32>(static_cast<int16>(static_cast<uint16>(FMath::FloorToInt64(Clock/DramaTick+1.e-9))));
        if(!Host.Write(0x3a2c,4,Tick,Error))return false;
        auto Return=DramaDone();Return.writesEax=true;Return.eax=Tick;
        const auto Resumed=Cpu.ResumeHostCall(Return);
        if(!Resumed.ok){Error=UTF8_TO_TCHAR(Resumed.message.c_str());return false;}
        if(!Continue(Error))return false;
    }
    return true;
}
