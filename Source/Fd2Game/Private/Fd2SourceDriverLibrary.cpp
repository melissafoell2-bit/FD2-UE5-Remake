#include "Fd2SourceDriverLibrary.h"
#include <utility>
namespace fd2 {
CommandResult SourceDriverLibrary::Initialize(std::vector<ScriptProgram> programs,SourceDriverMemory memory,SourceDriverHardware hardware)
{
    if(!memory.read||!memory.write)return {false,"Original driver memory owner is absent"};
    auto r=cpu_.LoadPrograms(std::move(programs),"original-driver43/flat-LE");if(!r.ok)return r;
    memory_=std::move(memory);hardware_=std::move(hardware);ready_=true;return {true,{}};
}
CommandResult SourceDriverLibrary::CallOriginal(std::uint32_t flatEntry,std::span<const std::uint32_t> args,std::uint32_t& result,std::uint64_t& instructions)
{
    if(!ready_)return {false,"Original driver program is not initialized"};
    borrowed_=false;
    VmInitialRegisters registers;auto r=cpu_.Start(flatEntry,registers,{args.begin(),args.end()},Stack,StackLength);if(!r.ok)return r;
    const auto ran=cpu_.Run(*this,1000000);instructions=ran.instructions;
    if(ran.state!=VmRunState::Halted)return {false,"Original driver at "+std::to_string(ran.pc)+": "+ran.message};
    result=cpu_.Register(VmRegister::Eax);return {true,{}};
}
CommandResult SourceDriverLibrary::CallOriginalFrame(std::uint32_t entry,const SourceDriverCallFrame& frame,
                                                    VmInitialRegisters& returned,std::uint64_t& instructions)
{
    if(!ready_||!memory_.invalidate)return {false,"Original IRQ callback has no physical stack owner"};
    const std::uint64_t sp=std::uint64_t(frame.registers.ssBase)+frame.registers.values[static_cast<unsigned>(VmRegister::Esp)];
    const auto end=std::uint64_t(frame.stackBegin)+frame.stackLength;
    if(!frame.stackLength||end>0x100000000ull||sp<frame.stackBegin||sp+4>end)
        return {false,"Original IRQ caller ESP is outside its physical stack"};
    std::uint32_t returnAddress=0;if(!memory_.read(static_cast<std::uint32_t>(sp),4,returnAddress))
        return {false,"Original IRQ caller return DWORD is unknown"};
    borrowed_=true;borrowedStackBegin_=frame.stackBegin;borrowedStackLength_=frame.stackLength;
    auto r=cpu_.StartBorrowedCall(entry,frame.registers,frame.flags,returnAddress);if(!r.ok)return r;
    const auto ran=cpu_.Run(*this,1000000);instructions=ran.instructions;
    if(ran.state!=VmRunState::Halted)return {false,"Original IRQ callback at "+std::to_string(ran.pc)+": "+ran.message};
    returned.values=cpu_.State().registers;returned.dsBase=cpu_.State().dsBase;
    returned.esBase=cpu_.State().esBase;returned.ssBase=cpu_.State().ssBase;return {true,{}};
}
VmMemoryResult SourceDriverLibrary::ReadMemory(std::uint32_t address,unsigned width,std::uint32_t& value)
{
    if(address>=Stack && std::uint64_t(address)+width<=std::uint64_t(Stack)+StackLength)return VmMemoryResult::Unmapped;
    return memory_.read(address,width,value)?VmMemoryResult::Handled:VmMemoryResult::Fault;
}
VmMemoryResult SourceDriverLibrary::WriteMemory(std::uint32_t address,unsigned width,std::uint32_t value)
{
    if(address>=Stack && std::uint64_t(address)+width<=std::uint64_t(Stack)+StackLength)return VmMemoryResult::Unmapped;
    return memory_.write(address,width,value)?VmMemoryResult::Handled:VmMemoryResult::Fault;
}
VmCallResult SourceDriverLibrary::Call(ScriptVm& machine,const VmCall& call)
{
    VmCallResult out;out.disposition=VmCallDisposition::Fault;
    if(call.address==0x19e8b8u+0x34e64u||call.address==0x19e8b8u+0x35058u)
    {
        std::uint32_t a[3]={};for(unsigned i=0;i<3;++i)if(!machine.ReadArgument(i,a[i])){out.message="Original CRT arguments are unreadable";return out;}
        if(call.address==0x19e8b8u+0x34e64u)
        {
            // Original34E64 chooses backward word copies only for overlapping
            // source<destination; otherwise forward DWORDs and trailing bytes.
            if(a[0]!=a[1])
            {
                if(a[1]<a[0] && a[1]+a[2]>a[0])
                {
                    std::uint32_t left=a[2];while(left>=2){left-=2;std::uint32_t v=0;
                        if(!machine.ReadMemory(a[1]+left,2,v)||!machine.WriteMemory(a[0]+left,2,v)){out.message="Original CRT backward copy read/write failed";return out;}}
                    if(left){std::uint32_t v=0;if(!machine.ReadMemory(a[1],1,v)||!machine.WriteMemory(a[0],1,v)){out.message="Original CRT trailing copy failed";return out;}}
                }
                else
                {
                    std::uint32_t at=0;while(a[2]-at>=4){std::uint32_t v=0;
                        if(!machine.ReadMemory(a[1]+at,4,v)||!machine.WriteMemory(a[0]+at,4,v)){out.message="Original CRT forward copy read/write failed";return out;}at+=4;}
                    while(at<a[2]){std::uint32_t v=0;if(!machine.ReadMemory(a[1]+at,1,v)||!machine.WriteMemory(a[0]+at,1,v)){out.message="Original CRT trailing copy failed";return out;}++at;}
                }
            }
        }
        else for(std::uint32_t i=0;i<a[2];++i)if(!machine.WriteMemory(a[0]+i,1,a[1]&255u)){out.message="Original CRT fill destination is unmapped";return out;}
        out.disposition=VmCallDisposition::Completed;out.writesEax=true;out.eax=a[0];return out;
    }
    if(call.address!=HardwareEntry){out.message="Unbound original driver callee "+std::to_string(call.address);return out;}
    //3C85B calls357B2 ->3C1BC before constructing its DPMI frame. The
    //matching357B7 ->3C1C9 runs after all six output stores.35A31 itself is
    //executed above by the VM, including the separate4178 nesting counter.
    constexpr std::uint32_t DpmiDepth=0x1ec000u+0x2beau;
    std::uint32_t depth=0;
    if(!machine.ReadMemory(DpmiDepth,4,depth)||!machine.WriteMemory(DpmiDepth,4,depth+1))
    {out.message="Original3C85B DPMI depth is unbound";return out;}
    std::uint32_t args[4]={};for(unsigned i=0;i<4;++i)if(!machine.ReadArgument(i,args[i])){out.message="Original driver hardware arguments are unreadable";return out;}
    SourceDriverCommand command;command.driver=args[0];command.function=args[1];command.hasInput=args[2]!=0;command.hasOutput=args[3]!=0;
    // Original3C85B supplies AX=function and BX=the MDI descriptor ID.
    // Only CX,DX,SI,DI are read from the caller input at offsets4,6,8,A;
    // the first four bytes need not have a physical memory owner.
    if(command.hasInput)for(unsigned i=2;i<6;++i){std::uint32_t v=0;if(!machine.ReadMemory(args[2]+i*2,2,v)){out.message="Original driver hardware input word is unknown";return out;}command.input[i]=static_cast<std::uint16_t>(v);}
    if(!hardware_){out.message="Original driver hardware reply is absent";return out;}
    if(borrowed_)
    {
        //3C85B and its DPMI kernel own stack bytes below their entry ESP.
        //Their physical frame writes are not represented by this software
        //device bridge: make the whole private prefix unknown, without
        //changing byte values or borrowing a captured return-state image.
        const auto sp=std::uint64_t(machine.State().ssBase)+machine.Register(VmRegister::Esp);
        if(sp<borrowedStackBegin_ || sp>std::uint64_t(borrowedStackBegin_)+borrowedStackLength_ ||
           !memory_.invalidate(borrowedStackBegin_,static_cast<std::uint32_t>(sp-borrowedStackBegin_)))
        {out.message="Original DPMI private stack boundary has no byte owner";return out;}
    }
    SourceDriverReply reply;const auto result=hardware_(command,reply);if(!result.ok){out.message=result.message;return out;}
    if(command.hasOutput)for(unsigned i=0;i<6;++i)if(!machine.WriteMemory(args[3]+i*2,2,reply.output[i])){out.message="Original driver hardware output word is unmapped";return out;}
    if(!machine.ReadMemory(DpmiDepth,4,depth)||!machine.WriteMemory(DpmiDepth,4,depth-1))
    {out.message="Original3C85B DPMI depth return is unbound";return out;}
    // Original3C8E2 clears ECX before INT31. The DPMI service preserves the
    // protected-mode input registers;3C8AE/3C8FC change only the low DX word.
    //3C8F8 reads returned CX only when a six-word output pointer was supplied.
    machine.SetRegister(VmRegister::Ecx,command.hasOutput?reply.output[2]:0u);
    std::uint32_t dx=machine.Register(VmRegister::Edx);
    if(command.hasInput)dx=(dx&0xffff0000u)|command.input[3];
    if(command.hasOutput)dx=(dx&0xffff0000u)|reply.output[3];
    machine.SetRegister(VmRegister::Edx,dx);
    out.disposition=VmCallDisposition::Completed;out.writesEax=true;out.eax=reply.eax;return out;
}
}
