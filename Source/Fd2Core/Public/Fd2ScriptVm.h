#pragma once

#include "Fd2Core.h"
#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fd2 {

enum class VmRegister : std::uint8_t { Eax, Ecx, Edx, Ebx, Esp, Ebp, Esi, Edi };
struct ScriptInstruction {
    std::uint32_t pc=0, size=0;
    std::string mnemonic;
    std::string operands; // original CFG op_str, not a friendly rewrite
};
struct ScriptProgram {
    std::string id;
    std::uint32_t entry=0;
    std::vector<ScriptInstruction> instructions;
};

enum class VmMemoryResult : std::uint8_t { Unmapped, Handled, Fault };
enum class VmCallDisposition : std::uint8_t { Completed, Yielded, Unhandled, Fault };
struct VmCall {
    std::uint32_t address=0, callSite=0, returnAddress=0;
};
struct VmCallResult {
    VmCallDisposition disposition=VmCallDisposition::Unhandled;
    bool writesEax=false;
    std::uint32_t eax=0;
    std::string message;
    std::uint32_t calleeStackCleanup=0;
};

class ScriptVm;
class FD2CORE_API VmHost {
public:
    virtual ~VmHost() = default;
    // Only explicit host memory maps may satisfy an otherwise unmapped access.
    virtual VmMemoryResult ReadMemory(std::uint32_t, unsigned, std::uint32_t&) { return VmMemoryResult::Unmapped; }
    virtual VmMemoryResult WriteMemory(std::uint32_t, unsigned, std::uint32_t) { return VmMemoryResult::Unmapped; }
    virtual bool ReadProgressionNumber(std::uint32_t,unsigned,Number&) { return false; }
    virtual bool WriteProgressionNumber(std::uint32_t,unsigned,Number) { return false; }
    // Explicit primitive ownership takes precedence even when another CFG's
    // shared tail also contains the helper's source entry point.
    virtual bool OwnsCall(std::uint32_t) const { return false; }
    // At this callback ESP addresses the pushed return address. Arg0 is ESP+4.
    virtual VmCallResult Call(ScriptVm& vm, const VmCall& call) = 0;
};

struct VmMemoryRegion {
    std::uint32_t address=0;
    std::vector<std::uint8_t> bytes;
    std::vector<std::uint8_t> initialized;
    bool writable=false;
};
struct VmFlags {
    bool carry=false, parity=false, zero=false, sign=false, overflow=false, direction=false;
    std::uint8_t validMask=0; // bit0 C, bit1 P, bit2 Z, bit3 S, bit4 O
};
struct VmFpuState {
    // Original438EC loads127F (53-bit, nearest) then four FLDZs. This bounded
    // finite-double model covers the source effect6 path; it is not an80-bit emulator.
    std::array<bool,8> progression{};
    std::array<double,8> values{}; // logical ST(0) first
    std::uint8_t depth=4;
    std::uint16_t controlWord=0x127f;
};
struct VmState {
    std::array<std::uint32_t,8> registers{};
    std::uint32_t pc=0;
    VmFlags flags;
    std::vector<VmMemoryRegion> memory;
    std::vector<std::uint32_t> returnAddresses;
    std::uint32_t stackBase=0, stackSize=0;
    std::uint32_t dsBase=0, esBase=0, ssBase=0;
    bool halted=true, yielded=false, faulted=false;
    VmCall pendingCall;
    std::uint32_t faultPc=0;
    std::string fault;
    std::uint64_t executed=0;
    VmFpuState fpu;
    struct WideCell { unsigned width=4;Number value=0; };
    std::map<unsigned,Number> wideRegisters;
    std::map<std::uint32_t,WideCell> wideMemory;
};
struct VmInitialRegisters {
    // Explicit caller register image. Defaults are a synthetic caller, not DOS evidence.
    std::array<std::uint32_t,8> values{};
    std::uint32_t dsBase=0, esBase=0, ssBase=0;
};
enum class VmRunState : std::uint8_t { Halted, Yielded, BudgetExhausted, Fault };
struct VmRunResult {
    VmRunState state=VmRunState::Halted;
    std::uint32_t pc=0;
    std::uint64_t instructions=0;
    std::string message;
};

class FD2CORE_API ScriptVm {
public:
    CommandResult LoadPrograms(std::vector<ScriptProgram> programs, std::string sourceVariant);
    CommandResult ExtendPrograms(std::vector<ScriptProgram> programs, std::string sourceVariant); // halted only; preserve every existing instruction exactly
    CommandResult MapMemory(std::uint32_t address, std::vector<std::uint8_t> bytes, bool writable=false);
    CommandResult UnmapMemory(std::uint32_t base); // complete mapped region only; active VM stack cannot be freed
    CommandResult MapUninitialized(std::uint32_t address, std::uint32_t length, bool writable=true);
    // Source byte-owner handoff: keep opaque values under unknown flags. These
    // target mapped VM storage, not a semantic VmHost/Context memory alias.
    CommandResult MapMemoryKnown(std::uint32_t address,std::vector<std::uint8_t> bytes,
        std::vector<std::uint8_t> initialized,bool writable=true);
    CommandResult WriteMemoryKnown(std::uint32_t address,std::span<const std::uint8_t> bytes,
        std::span<const std::uint8_t> initialized={});
    CommandResult Start(std::uint32_t entry, const VmInitialRegisters& registers,
        const std::vector<std::uint32_t>& arguments={}, std::uint32_t stackBase=0x70000000u,
        std::uint32_t stackSize=65536u);
    // Existing physical caller: no stack allocation, input writes or return
    // sentinel. Its VmHost owns every stack byte; the real root RET ends Run.
    CommandResult StartBorrowedCall(std::uint32_t entry,const VmInitialRegisters& registers,
        const VmFlags& flags,std::uint32_t returnAddress);
    VmRunResult Run(VmHost& host, std::uint64_t instructionBudget=10000);
    CommandResult ResumeHostCall(const VmCallResult& result);
    const VmState& State() const { return state_; }
    std::uint32_t Register(VmRegister reg) const { return state_.registers[static_cast<std::size_t>(reg)]; }
    void SetRegister(VmRegister reg,std::uint32_t value) { state_.registers[static_cast<std::size_t>(reg)]=value;state_.wideRegisters.erase(static_cast<unsigned>(reg)); }
    bool ReadProgressionNumber(std::uint32_t address,unsigned width,Number& value);
    bool WriteProgressionNumber(std::uint32_t address,unsigned width,Number value);
    bool ReadMemory(std::uint32_t address,unsigned width,std::uint32_t& value);
    bool WriteMemory(std::uint32_t address,unsigned width,std::uint32_t value);
    bool ReadArgument(unsigned index,std::uint32_t& value);
    CommandResult RoundFpuToInteger(unsigned roundingMode); // source3523C uses3(toward zero), preserves control word
    std::string Serialize() const;
    CommandResult Deserialize(std::string_view bytes);

private:
    std::map<std::uint32_t,ScriptInstruction> code_;
    std::string variant_;
    std::uint64_t programDigest_=0;
    VmState state_;
    VmHost* activeHost_=nullptr; // only valid for the duration of Run/Call callback
    bool Step(VmHost& host);
    bool StepProgression(VmHost& host,bool& handled);
    bool Push(std::uint32_t value,unsigned width=4);
    bool Pop(std::uint32_t& value,unsigned width=4);
    bool Fault(std::string message);
    bool FinishCall(const VmCallResult& result);
};

} // namespace fd2
