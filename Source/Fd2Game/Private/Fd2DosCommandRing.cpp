#include "Fd2DosCommandRing.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosCommandRingPrograms.inl"
namespace {
fd2::VmCallResult RingDone(){fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Completed;return R;}
fd2::VmCallResult RingFault(FString E){auto R=RingDone();R.disposition=fd2::VmCallDisposition::Fault;R.message=TCHAR_TO_UTF8(*E);return R;}
}
fd2::VmMemoryResult FFd2DosCommandRing::ReadMemory(uint32 A,unsigned W,uint32& V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    if(A==0x46c&&W==2){V=uint16(FMath::FloorToInt64(Clock/(65536./1193182.)+1.e-9));return fd2::VmMemoryResult::Handled;}
    return Host.Read(A,W,V,MemoryError)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
fd2::VmMemoryResult FFd2DosCommandRing::WriteMemory(uint32 A,unsigned W,uint32 V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    if(A<0x56b0)return Host.Write(A,W,V,MemoryError)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
    return Memory->WriteMemory(A,W,V)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
bool FFd2DosCommandRing::Copy(uint32 D,uint32 S,uint32 N,FString& Error)
{
    fd2::VmMemoryRegion B;if(!FFd2DosSourceRaster::CaptureMemory(*Memory,S,N,B,Error))return false;
    const auto W=Memory->WriteMemoryKnown(D,B.bytes,B.initialized);if(!W.ok)Error=UTF8_TO_TCHAR(W.message.c_str());return W.ok;
}
bool FFd2DosCommandRing::OwnsCall(uint32 A) const
{return A==0x34777||A==0x347b6||A==0x34eb6||A==0x34e64||A==0x100c5||A==0xf636||A==0xfef1||A==0x1843b||A==0xff28||A==0xf5f8||A==0x231de||A==0x4bac9||A==0x4ba64||A==0xdd68||A==0x34838;}
fd2::VmCallResult FFd2DosCommandRing::Call(fd2::ScriptVm& M,const fd2::VmCall& C)
{
    uint32 A[6]={};FString E;auto Args=[&](int32 N){for(int32 I=0;I<N;++I)if(!M.ReadArgument(I,A[I]))return false;return true;};auto R=RingDone();
    switch(C.address){
    case 0x34777:R.calleeStackCleanup=4;return R;
    case 0x347b6:if(!Args(1)||A[0]!=5184||!Host.Allocate(A[0],R.eax,E))break;R.writesEax=true;return R;
    case 0x34eb6:if(!Args(1)||!Host.Release(A[0],E))break;return R;
    case 0x34e64:if(!Args(3)||!Copy(A[0],A[1],A[2],E))break;R.writesEax=true;R.eax=A[0];return R;
    case 0x100c5:case 0xfef1:if(!Host.FieldLeaf(C.address,-1,Clock,E))break;return R;
    case 0x1843b:case 0xf636:{uint32 F=0,X=0,Y=0;const bool Hud=C.address==0x1843b;
        if(!Args(Hud?2:6)||!Host.Read(0x3a49,4,F,E)||A[0]!=F+0x8088||A[1]!=456)break;
        if(!Hud&&(!Host.Read(0x3aa9,4,X,E)||!Host.Read(0x3aad,4,Y,E)||A[2]!=13||A[3]!=8||A[4]!=X||A[5]!=Y))break;
        if(!Host.FieldLeaf(C.address,-1,Clock,E))break;return R;}
    case 0xff28:if(!Args(1)||!Host.FieldLeaf(C.address,static_cast<int32>(A[0]),Clock,E))break;return R;
    case 0xf5f8:
        if(!Args(6)||A[0]!=0xa0504||A[1]!=320||A[3]!=456||A[4]!=312||A[5]!=192)break;
        for(uint32 Y=0;Y<192;++Y)if(!Copy(A[0]+Y*320,A[2]+Y*456,312,E))return RingFault(E);
        if(!Host.CopyObserver(C.returnAddress,Clock,E))break;return R;
    case 0x231de:if(!Args(3)||!Host.Sound(A[0],A[1],A[2],Clock,E))break;return R;
    case 0x4bac9:Host.FlushKeys();return R;
    case 0x4ba64:if(!Host.PalettePoll(Clock,E))break;return R;
    case 0xdd68:R.disposition=fd2::VmCallDisposition::Yielded;return R;
    case 0x34838:if(PendingScan<0||!Args(3)||A[0]!=0x16||A[1]!=0x3a8d||A[2]!=0x3a8d||!Host.Write(0x3a8e,1,PendingScan,E))break;PendingScan=-1;return R;
    default:E=TEXT("Unowned original command-ring call");break;
    }
    return RingFault(E.IsEmpty()?FString::Printf(TEXT("Original command-ring0x%x arguments unavailable"),C.address):E);
}
bool FFd2DosCommandRing::Continue(bool Poll,FString& Error)
{
    const auto R=Cpu.Run(*this,1000000);
    if(R.state==fd2::VmRunState::Halted){if(Choosing){Choosing=false;ReturnValue=static_cast<int32>(Cpu.State().registers[0]);}return true;}
    if(Poll&&R.state==fd2::VmRunState::Yielded&&Cpu.State().pendingCall.address==0xdd68)return true;
    Error=FString::Printf(TEXT("Original command-ring at0x%x: %s %s"),R.pc,UTF8_TO_TCHAR(R.message.c_str()),*MemoryError);return false;
}
bool FFd2DosCommandRing::Run(uint32 Entry,bool Poll,FString& Error)
{
    const auto R=Cpu.Start(Entry,{},std::vector<uint32>{IdTable,DisabledTable},Stack,StackSize);
    if(!R.ok){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    for(int32 I=0;I<4;++I)if(!Cpu.WriteMemory(IdTable+I*4,4,Ids[I])||!Cpu.WriteMemory(DisabledTable+I*4,4,Disabled[I]))
    {Error=TEXT("Original command-ring argument stack is unavailable");return false;}
    return Continue(Poll,Error);
}
bool FFd2DosCommandRing::Begin(fd2::ScriptVm& Shared,const std::array<uint32,4>& Images,const std::array<uint32,4>& Flags,int32 Selection,double Seconds,FFd2CommandRingHost Callbacks,FString& Error)
{
    if(Open||Selection<0||Selection>3||!FMath::IsFinite(Seconds)||Seconds<0.||!Callbacks.Read||!Callbacks.Write||!Callbacks.Allocate||!Callbacks.Release||!Callbacks.FieldLeaf||!Callbacks.PalettePoll||!Callbacks.Sound||!Callbacks.FlushKeys||!Callbacks.CopyObserver)
    {Error=TEXT("Original command-ring requires a legal idle selection and source hosts");return false;}
    Ids=Images;Disabled=Flags;Memory=&Shared;Host=MoveTemp(Callbacks);Clock=Seconds;
    const auto Load=Cpu.LoadPrograms(CommandRingPrograms(),"original-command14B64/14F44/14DFC");if(!Load.ok){Error=UTF8_TO_TCHAR(Load.message.c_str());return false;}
    if(!Host.Write(0x3c57,4,Selection,Error))return false;
    Open=true;if(!Run(0x14b64,false,Error))return false;Choosing=true;return Run(0x14f44,true,Error);
}
bool FFd2DosCommandRing::Observe(double Seconds,int32 Scan,int32& Selection,int32& Result,FString& Error)
{
    if(!Open||!Choosing||!FMath::IsFinite(Seconds)||Seconds<Clock||Scan< -1||Scan>255){Error=TEXT("Original command input has no suspended14F44");return false;}
    Clock=Seconds;PendingScan=Scan;auto R=RingDone();R.writesEax=true;R.eax=Scan>=0;const auto Resume=Cpu.ResumeHostCall(R);
    if(!Resume.ok){Error=UTF8_TO_TCHAR(Resume.message.c_str());return false;}if(!Continue(true,Error))return false;
    Result=Choosing?0:ReturnValue;uint32 Current=0;if(!Host.Read(0x3c57,4,Current,Error))return false;Selection=Current;
    if(!Choosing&&Result==0){Choosing=true;return Run(0x14f44,true,Error);}return true;
}
bool FFd2DosCommandRing::Reconfigure(const std::array<uint32,4>& Images,const std::array<uint32,4>& Flags,FString& Error)
{
    if(!Open||Choosing){Error=TEXT("Original command update requires the selector return");return false;}
    Ids=Images;Disabled=Flags;Choosing=true;return Run(0x14f44,true,Error);
}
bool FFd2DosCommandRing::Close(double Seconds,FString& Error)
{
    if(!Open||!FMath::IsFinite(Seconds)||Seconds<Clock){Error=TEXT("Original command close has no open14B64");return false;}
    Clock=Seconds;Choosing=false;if(!Run(0x14dfc,false,Error))return false;Open=false;return true;
}
