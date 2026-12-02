#include "Fd2SourceGroupEntry.h"
#include "Fd2SourceGroupEntryPrograms.inl"
#include <array>
#include <cmath>
#include <utility>

namespace fd2 {
namespace {
constexpr double BiosSeconds=65536./1193182.;
VmCallResult Done(){VmCallResult r;r.disposition=VmCallDisposition::Completed;return r;}
}
CommandResult SourceGroupEntry::Begin(std::int32_t group,double sourceSeconds,SourceGroupEntryHost host)
{
    if(running_ || !std::isfinite(sourceSeconds) || sourceSeconds<0. || !host.read || !host.write || !host.call)
        return {false,"Original300E1 requires an idle source CPU and complete byte/leaf owners"};
    static const auto Programs=SourceGroupEntryPrograms();
    auto result=cpu_.LoadPrograms(Programs,"original300E1/FD2-8f4fdf4a");if(!result.ok)return result;
    host_=std::move(host);clock_=wake_=sourceSeconds;instructions_=0;
    result=cpu_.Start(0x300e1,{}, {static_cast<std::uint32_t>(group)},Stack,StackSize);if(!result.ok)return result;
    running_=true;return Continue();
}
CommandResult SourceGroupEntry::Continue()
{
    const auto result=cpu_.Run(*this,2000000);instructions_+=result.instructions;
    if(result.state==VmRunState::Halted){running_=false;return {true,{}};}
    if(result.state==VmRunState::Yielded && cpu_.State().pendingCall.address==0x151f1)return {true,{}};
    return {false,"Original300E1 at"+std::to_string(result.pc)+": "+result.message};
}
CommandResult SourceGroupEntry::Advance(double sourceSeconds)
{
    if(!running_ || !std::isfinite(sourceSeconds) || sourceSeconds+1.e-9<clock_)
        return {false,"Original300E1 wait has no matching source continuation"};
    while(running_ && sourceSeconds+1.e-9>=wake_)
    {
        clock_=wake_;auto result=cpu_.ResumeHostCall(Done());if(!result.ok)return result;
        result=Continue();if(!result.ok)return result;
    }
    return {true,{}};
}
VmMemoryResult SourceGroupEntry::ReadMemory(std::uint32_t address,unsigned width,std::uint32_t& value)
{
    if(address>=Stack && std::uint64_t(address)+width<=std::uint64_t(Stack)+StackSize)return VmMemoryResult::Unmapped;
    if(address==0x46c && width==2){value=static_cast<std::uint16_t>(static_cast<std::uint64_t>(std::floor(clock_/BiosSeconds+1.e-9)));return VmMemoryResult::Handled;}
    return host_.read(address,width,value)?VmMemoryResult::Handled:VmMemoryResult::Fault;
}
VmMemoryResult SourceGroupEntry::WriteMemory(std::uint32_t address,unsigned width,std::uint32_t value)
{
    if(address>=Stack && std::uint64_t(address)+width<=std::uint64_t(Stack)+StackSize)return VmMemoryResult::Unmapped;
    return host_.write(address,width,value)?VmMemoryResult::Handled:VmMemoryResult::Fault;
}
bool SourceGroupEntry::OwnsCall(std::uint32_t address)const
{
    switch(address){case 0x34777:case 0xe902:case 0x347b6:case 0x34e64:case 0xe296:case 0xf5f8:
        case 0x231de:case 0xf636:case 0x151f1:case 0x34eb6:case 0x4bac9:return true;default:return false;}
}
VmCallResult SourceGroupEntry::Call(ScriptVm& machine,const VmCall& call)
{
    auto result=Done();unsigned count=0;
    switch(call.address){
        case 0x34777:result.calleeStackCleanup=4;return result;
        case 0xe902:case 0x34e64:case 0x231de:count=3;break;
        case 0x347b6:case 0xe296:case 0x151f1:case 0x34eb6:count=1;break;
        case 0xf5f8:case 0xf636:count=6;break;
        case 0x4bac9:break;
        default:result.disposition=VmCallDisposition::Fault;result.message="Unbound original300E1 external callee";return result;
    }
    std::array<std::uint32_t,6> args{};
    for(unsigned i=0;i<count;++i)if(!machine.ReadArgument(i,args[i])){
        result.disposition=VmCallDisposition::Fault;result.message="Original300E1 caller argument is unknown";return result;}
    if(call.address==0x151f1){
        if(args[0]!=1){result.disposition=VmCallDisposition::Fault;result.message="Original300E1 BIOS wait differs from its one-tick call";return result;}
        wake_=(std::floor(clock_/BiosSeconds+1.e-9)+1.)*BiosSeconds;
        result.disposition=VmCallDisposition::Yielded;return result;
    }
    std::uint32_t returned=0;const auto executed=host_.call(call,std::span<const std::uint32_t>(args.data(),count),clock_,returned);
    if(!executed.ok){result.disposition=VmCallDisposition::Fault;result.message=executed.message;return result;}
    if(call.address==0xe902 || call.address==0x347b6 || call.address==0x34e64){result.writesEax=true;result.eax=returned;}
    return result;
}
}
