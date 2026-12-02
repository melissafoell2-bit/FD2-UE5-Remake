#pragma once
#include "Fd2ScriptVm.h"
#include <array>
#include <functional>
#include <span>

namespace fd2 {
struct SourceDriverCommand {
    std::uint32_t driver=0,function=0;
    bool hasInput=false,hasOutput=false;
    std::array<std::uint16_t,6> input{};
};
struct SourceDriverReply {
    std::uint32_t eax=0;
    std::array<std::uint16_t,6> output{};
};
struct SourceDriverMemory {
    // Real flat addresses, including actual Object2 and physical heap.
    // No captured final state or second heap copy is owned here.
    std::function<bool(std::uint32_t,unsigned,std::uint32_t&)> read;
    std::function<bool(std::uint32_t,unsigned,std::uint32_t)> write;
    // Borrowed IRQ calls must discard knowledge of the unexecuted DPMI
    // private stack prefix. Preserve opaque bytes; never replace them with0.
    std::function<bool(std::uint32_t,std::uint32_t)> invalidate;
};
struct SourceDriverCallFrame {
    VmInitialRegisters registers;
    VmFlags flags;
    std::uint32_t stackBegin=0,stackLength=0;
};
using SourceDriverHardware=std::function<CommandResult(const SourceDriverCommand&,SourceDriverReply&)>;
class SourceDriverLibrary final : private VmHost {
public:
    CommandResult Initialize(std::vector<ScriptProgram> programs,SourceDriverMemory memory,SourceDriverHardware hardware);
    CommandResult CallOriginal(std::uint32_t flatEntry,std::span<const std::uint32_t> args,std::uint32_t& result,std::uint64_t& instructions);
    CommandResult CallOriginalFrame(std::uint32_t flatEntry,const SourceDriverCallFrame& frame,
        VmInitialRegisters& returned,std::uint64_t& instructions);
private:
    static constexpr std::uint32_t Stack=0x70b00000u,StackLength=65536u;
    static constexpr std::uint32_t HardwareEntry=0x19e8b8u+0x3c85bu;
    ScriptVm cpu_;SourceDriverMemory memory_;SourceDriverHardware hardware_;bool ready_=false;
    bool borrowed_=false;std::uint32_t borrowedStackBegin_=0,borrowedStackLength_=0;
    VmMemoryResult ReadMemory(std::uint32_t,unsigned,std::uint32_t&) override;
    VmMemoryResult WriteMemory(std::uint32_t,unsigned,std::uint32_t) override;
    bool OwnsCall(std::uint32_t address)const override{return address==HardwareEntry||address==0x19e8b8u+0x34e64u||address==0x19e8b8u+0x35058u;}
    VmCallResult Call(ScriptVm&,const VmCall&) override;
};
}
