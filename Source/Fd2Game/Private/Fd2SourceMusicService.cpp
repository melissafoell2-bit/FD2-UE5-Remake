#include "Fd2SourceMusicService.h"
#include "Fd2SourceMusicServicePrograms.inl"

namespace fd2 {
CommandResult ExecuteSourceMusicService(const SourceDriverMemory& memory,const SourceDriverCallFrame& frame,
    const SourceMdi502Config& mdi,const SourceMdi502Ports& ports,SourceMusicServiceResult& result)
{
    result={};
    constexpr std::uint32_t Object2=0x1ec000u,Code=0x19e8b8u;
    if(!memory.read||!memory.write||!memory.invalidate)
        return {false,"Original409B8 requires its current physical memory and unknown-byte owner"};
    if(frame.registers.dsBase || frame.registers.esBase || frame.registers.ssBase || frame.flags.direction ||
       frame.stackBegin!=Object2+0x2bfcu || frame.stackLength!=0xa00u ||
       frame.registers.values[static_cast<unsigned>(VmRegister::Esp)]!=Object2+0x35f4u)
        return {false,"Original409B8 requires its actual flat IRQ caller frame after3C1ED CLD"};
    std::uint32_t returnAddress=0;
    if(!memory.read(Object2+0x35f4u,4,returnAddress)||returnAddress!=Code+0x3c28au)
        return {false,"Original409B8 has no current3C284 caller return"};
    auto owned=memory;
    owned.invalidate=[&](std::uint32_t address,std::uint32_t length)
    {
        if(!memory.invalidate(address,length))return false;
        result.unknownStackBytes+=length;return true;
    };
    const SourceDriverHardware hardware=[&](const SourceDriverCommand& command,SourceDriverReply& reply)->CommandResult
    {
        if(command.function!=0x502)return {false,"Original409B8 reaches an unbound non502 device command"};
        ++result.hardwareCalls;
        return ExecuteSourceMdi502(mdi,owned,ports,command,reply,result.mdi);
    };
    SourceDriverLibrary library;auto status=library.Initialize(SourceMusicServicePrograms(),owned,hardware);
    if(status.ok)status=library.CallOriginalFrame(Code+0x409b8u,frame,result.returned,result.instructions);
    return status;
}
}
