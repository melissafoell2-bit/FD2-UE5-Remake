#include "Fd2DosRestWindow.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2SourceHeapVm.h"
#include "Fd2DosRestWindowPrograms.inl"
namespace {
fd2::VmCallResult WindowDone(){fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Completed;return R;}
fd2::VmCallResult WindowFault(const FString& E){auto R=WindowDone();R.disposition=fd2::VmCallDisposition::Fault;R.message=TCHAR_TO_UTF8(*E);return R;}
}
fd2::VmMemoryResult FFd2DosRestWindow::ReadMemory(uint32 A,unsigned W,uint32& V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    FString Error;
    if(A==0x46c&&W==2){V=uint16(FMath::FloorToInt64(Clock/(65536./1193182.)+1.e-9));return fd2::VmMemoryResult::Handled;}
    if(RestWindowStaticRead(A,W,V))return fd2::VmMemoryResult::Handled;
    if(A<0x56b0)return Host.ReadSource(A,W,V,Error)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
    return Memory->ReadMemory(A,W,V)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
fd2::VmMemoryResult FFd2DosRestWindow::WriteMemory(uint32 A,unsigned W,uint32 V)
{
    if(A>=Stack&&uint64(A)+W<=uint64(Stack)+StackSize)return fd2::VmMemoryResult::Unmapped;
    FString Error;
    if(A<0x56b0)return Host.WriteSource(A,W,V,Error)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
    return Memory->WriteMemory(A,W,V)?fd2::VmMemoryResult::Handled:fd2::VmMemoryResult::Fault;
}
bool FFd2DosRestWindow::Copy(uint32 D,uint32 S,uint32 N,FString& Error)
{
    fd2::VmMemoryRegion Bytes;if(!FFd2DosSourceRaster::CaptureMemory(*Memory,S,N,Bytes,Error))return false;
    const auto Written=Memory->WriteMemoryKnown(D,Bytes.bytes,Bytes.initialized);
    if(!Written.ok)Error=UTF8_TO_TCHAR(Written.message.c_str());return Written.ok;
}
bool FFd2DosRestWindow::OwnsCall(uint32 A) const
{return A==0x34777||A==0x347b6||A==0x34eb6||A==0xe902||A==0x34e64||A==0x35058||A==0x4c379||A==0x4c453||A==0xf3f4||A==0xf5f8||A==0x4c347||A==0xdd68||A==0x34838||A==0x4ba64||A==0x4c32b||A==0x100c5||A==0xf636||A==0xfef1;}
fd2::VmCallResult FFd2DosRestWindow::Call(fd2::ScriptVm& Machine,const fd2::VmCall& C)
{
    uint32 A[6]={};FString Error;auto Args=[&](int32 Count){for(int32 I=0;I<Count;++I)if(!Machine.ReadArgument(I,A[I]))return false;return true;};auto R=WindowDone();
    switch(C.address)
    {
        case 0xdd68:R.disposition=fd2::VmCallDisposition::Yielded;return R;
        case 0x34838:
            if(PendingScan<0||!Args(3)||A[0]!=0x16||A[1]!=0x3a8d||A[2]!=0x3a8d||
               !Host.WriteSource(0x3a8e,1,static_cast<uint8>(PendingScan),Error))break;
            PendingScan=-1;return R;
        case 0x4ba64:if(!Host.PalettePoll||!Host.PalettePoll(Clock,Error))break;return R;
        case 0x4c32b:if(!Host.Random||!Host.Random(R.eax,Error))break;R.writesEax=true;return R;
        case 0x100c5:case 0xfef1:
            if(!Host.FieldLeaf||!Host.FieldLeaf(C.address,Clock,Error))break;return R;
        case 0xf636:
        {uint32 Field=0,CX=0,CY=0;
            if(!Args(6)||!Host.ReadSource(0x3a49,4,Field,Error)||!Host.ReadSource(0x3aa9,4,CX,Error)||!Host.ReadSource(0x3aad,4,CY,Error)||
               A[0]!=Field+0x8088||A[1]!=456||A[2]!=13||A[3]!=8||A[4]!=CX||A[5]!=CY)
            {Error=TEXT("Original confirmation F636 arguments do not match its live field owner");break;}
            if(!Host.FieldLeaf||!Host.FieldLeaf(C.address,Clock,Error))break;return R;
        }
        case 0xf5f8:
            if(!Args(6)||A[1]!=320||A[3]!=456||A[4]>320||A[5]>200)
            {Error=TEXT("Original confirmation F5F8 shape is outside its source copy");break;}
            for(uint32 Y=0;Y<A[5];++Y)if(!Copy(A[0]+Y*A[1],A[2]+Y*A[3],A[4],Error))return WindowFault(Error);
            if(!Host.CopyObserver(C.returnAddress,Clock,Error))break;return R;
        case 0x34777:R.calleeStackCleanup=4;return R;
        case 0x347b6:if(!Args(1)||!Host.Allocate(A[0],R.eax,Error))break;R.writesEax=true;return R;
        case 0x34eb6:if(!Args(1)||!Host.Release(A[0],Error))break;return R;
        case 0xe902:
            if(!Args(3)||A[0]!=0x1a70||!Host.LoadPortrait(A[1],static_cast<int32>(A[2]),R.eax,Error))break;
            R.writesEax=true;return R;
        case 0x34e64:
            if(!Args(3)||!Copy(A[0],A[1],A[2],Error))break;
            if(A[0]==0xa0000&&A[2]==64000&&!Host.CopyObserver(C.returnAddress,Clock,Error))break;
            R.writesEax=true;R.eax=A[0];return R;
        case 0x35058:
        {
            if(!Args(3)||A[2]>153216){Error=TEXT("Original window fill length is outside its bounded allocation");break;}
            std::vector<uint8> Bytes(A[2],static_cast<uint8>(A[1]));const auto Wrote=Memory->WriteMemoryKnown(A[0],Bytes);
            if(!Wrote.ok){Error=UTF8_TO_TCHAR(Wrote.message.c_str());break;}return R;
        }
        case 0x4c347:case 0x4c379:if(!Args(3)||!FFd2DosSourceRaster::Pcx(*Memory,A[1],A[0],A[2],C.address==0x4c379,Error))break;return R;
        case 0x4c453:if(!Args(3)||!FFd2DosSourceRaster::Raw(*Memory,A[1],A[0],A[2],Error))break;return R;
        case 0xf3f4:if(!Args(1)||A[0]!=0||!Host.DrawFull(Clock,Error))break;return R;
        default:Error=TEXT("Unowned original system-window leaf");break;
    }
    return WindowFault(Error.IsEmpty()?TEXT("Original system-window leaf arguments are unavailable"):Error);
}
bool FFd2DosRestWindow::Run(uint32 Entry,const std::vector<uint32>& Args,FString& Error)
{
    const auto Start=Cpu.Start(Entry,{},Args,Stack,StackSize);if(!Start.ok){Error=UTF8_TO_TCHAR(Start.message.c_str());return false;}
    return ContinueCpu(Entry==0x1709b,Error);
}
bool FFd2DosRestWindow::Begin(fd2::ScriptVm& Vm,int32 Portrait,double Seconds,FFd2RestWindowHost Callbacks,FString& Error)
{
    if(Open||Portrait<0||!FMath::IsFinite(Seconds)||Seconds<0.||!Callbacks.ReadSource||!Callbacks.WriteSource||!Callbacks.Allocate||!Callbacks.Release||!Callbacks.LoadPortrait||!Callbacks.DrawFull||!Callbacks.CopyObserver)
    {Error=TEXT("Original16CB3 requires an idle exact source window caller");return false;}
    Memory=&Vm;Host=MoveTemp(Callbacks);Clock=Seconds;
    // Scratch is written by each source raster before use. Preserve any
    // existing slice and its mask; missing bytes are not a fabricated zero.
    for(uint32 A=0x8027a3;A<0x8027b8;++A){bool Present=false;for(const auto& Region:Vm.State().memory)
        if(A>=Region.address&&uint64(A)<uint64(Region.address)+Region.bytes.size()){Present=true;break;}
        if(!Present){const auto M=Vm.MapUninitialized(A,1,true);if(!M.ok){Error=UTF8_TO_TCHAR(M.message.c_str());return false;}}}
    const auto Load=Cpu.LoadPrograms(RestWindowPrograms(),"original-system-window16CB3/16E13");
    if(!Load.ok){Error=UTF8_TO_TCHAR(Load.message.c_str());return false;}
    Open=true;return Run(0x16cb3,{static_cast<uint32>(Portrait)},Error);
}
bool FFd2DosRestWindow::Close(double Seconds,FString& Error)
{
    if(!Open||!FMath::IsFinite(Seconds)||Seconds<Clock){Error=TEXT("Original16E13 has no live16CB3 window");return false;}
    Clock=Seconds;if(!Run(0x16e13,{},Error))return false;Open=false;return true;
}

bool FFd2DosRestWindow::ContinueCpu(bool AllowPoll,FString& Error)
{
    const auto Result=Cpu.Run(*this,1000000);
    if(Result.state==fd2::VmRunState::Halted){
        if(Choosing){ChoiceReturn=static_cast<int32>(Cpu.State().registers[0]);Choosing=false;}
        return true;
    }
    if(AllowPoll&&Result.state==fd2::VmRunState::Yielded&&Cpu.State().pendingCall.address==0xdd68)return true;
    Error=FString::Printf(TEXT("Original menu at0x%x: %s"),Result.pc,UTF8_TO_TCHAR(Result.message.c_str()));return false;
}
bool FFd2DosRestWindow::BeginChoice(double Seconds,FString& Error)
{
    if(!Open||Choosing||Seconds<Clock||!Host.FieldLeaf||!Host.Random||!Host.PalettePoll)
    {Error=FString::Printf(TEXT("Original1709B requires its open window and live source callbacks (open=%d choosing=%d at=%.9f window=%.9f field=%d random=%d palette=%d)"),Open,Choosing,Seconds,Clock,!!Host.FieldLeaf,!!Host.Random,!!Host.PalettePoll);return false;}
    Clock=Seconds;PendingScan=-1;ChoiceReturn=0;Choosing=true;return Run(0x1709b,{},Error);
}
bool FFd2DosRestWindow::ObserveChoice(double Seconds,int32 Scan,FString& Error)
{
    if(!Open||!Choosing||Seconds<Clock||!FMath::IsFinite(Seconds)||Scan< -1||Scan>255)
    {Error=TEXT("Original1709B polling observation has no suspended source caller");return false;}
    Clock=Seconds;PendingScan=Scan;auto R=WindowDone();R.writesEax=true;R.eax=Scan>=0;
    const auto Resumed=Cpu.ResumeHostCall(R);if(!Resumed.ok){Error=UTF8_TO_TCHAR(Resumed.message.c_str());return false;}
    return ContinueCpu(true,Error);
}
bool FFd2DosRestWindow::CloseChoice(double Seconds,FString& Error)
{
    if(!Open||Choosing||Seconds<Clock){Error=TEXT("Original16F2D requires1709B to have returned");return false;}
    Clock=Seconds;return Run(0x16f2d,{},Error);
}
