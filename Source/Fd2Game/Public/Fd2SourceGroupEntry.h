#pragma once
#include "Fd2ScriptVm.h"
#include <functional>
#include <span>

namespace fd2 {
struct SourceGroupEntryHost {
    // Normalized Object2 globals and actual physical addresses. The caller
    // retains all bytes; this CPU owns only its registers and private stack.
    std::function<bool(std::uint32_t,unsigned,std::uint32_t&)> read;
    std::function<bool(std::uint32_t,unsigned,std::uint32_t)> write;
    std::function<CommandResult(const VmCall&,std::span<const std::uint32_t>,double,std::uint32_t&)> call;
};

class SourceGroupEntry final:private VmHost {
public:
    CommandResult Begin(std::int32_t group,double sourceSeconds,SourceGroupEntryHost host);
    CommandResult Advance(double sourceSeconds);
    bool Running()const{return running_;}
    double SourceSeconds()const{return clock_;}
    double NextWaitSeconds()const{return wake_;}
    std::uint64_t Instructions()const{return instructions_;}
private:
    static constexpr std::uint32_t Stack=0x706a0000u,StackSize=65536u;
    ScriptVm cpu_;SourceGroupEntryHost host_;
    double clock_=0.,wake_=0.;bool running_=false;std::uint64_t instructions_=0;
    CommandResult Continue();
    VmMemoryResult ReadMemory(std::uint32_t,unsigned,std::uint32_t&)override;
    VmMemoryResult WriteMemory(std::uint32_t,unsigned,std::uint32_t)override;
    bool OwnsCall(std::uint32_t)const override;
    VmCallResult Call(ScriptVm&,const VmCall&)override;
};
}
