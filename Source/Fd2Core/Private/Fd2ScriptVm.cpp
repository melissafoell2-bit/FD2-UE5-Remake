#include "Fd2ScriptVm.h"

#include <algorithm>
#include <bit>
#include <cfenv>
#include <cctype>
#include <cmath>
#include <limits>
#include <sstream>

namespace fd2 {
namespace {
constexpr std::uint8_t FlagC=1,FlagP=2,FlagZ=4,FlagS=8,FlagO=16,AllFlags=31;
constexpr std::uint32_t ReturnSentinel=0xffffffffu;
constexpr std::uint64_t FnvOffset=14695981039346656037ull;
std::uint64_t Hash(std::string_view value,std::uint64_t hash=FnvOffset) {
    for (const auto byte:value) {hash^=static_cast<unsigned char>(byte);hash*=1099511628211ull;}return hash;
}
std::string Hex(std::uint32_t value) {std::ostringstream text;text<<"0x"<<std::hex<<value;return text.str();}
std::string Trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return std::string(text);
}
std::string Lower(std::string text) {for(auto& c:text)c=static_cast<char>(std::tolower(static_cast<unsigned char>(c)));return text;}
std::vector<std::string> Split(std::string_view text) {
    std::vector<std::string> result;std::size_t first=0;int bracket=0;
    for(std::size_t i=0;i<text.size();++i) {
        if(text[i]=='[')++bracket;else if(text[i]==']')--bracket;
        else if(text[i]==',' && bracket==0) {result.push_back(Trim(text.substr(first,i-first)));first=i+1;}
    }
    if(first<text.size())result.push_back(Trim(text.substr(first)));
    return result;
}
bool ParseNumber(std::string_view text,std::uint32_t& result) {
    auto clean=Trim(text);text=clean;bool negative=false;
    if(!text.empty() && (text.front()=='-' || text.front()=='+')) {negative=text.front()=='-';text.remove_prefix(1);}
    int base=10;if(text.size()>2 && text[0]=='0' && (text[1]=='x' || text[1]=='X')) {base=16;text.remove_prefix(2);}
    if(text.empty())return false;
    std::uint64_t value=0;
    for(const auto c:text) {
        const int digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
        if(digit<0 || digit>=base)return false;
        value=value*static_cast<unsigned>(base)+static_cast<unsigned>(digit);
        if(value>0xffffffffull)return false;
    }
    result=negative?0u-static_cast<std::uint32_t>(value):static_cast<std::uint32_t>(value);return true;
}
std::uint32_t Mask(unsigned width) {return width==1?0xffu:width==2?0xffffu:0xffffffffu;}
std::int64_t Signed(std::uint32_t value,unsigned width) {
    const std::uint64_t modulus=std::uint64_t{1}<<(width*8);
    value&=Mask(width);
    return value&(std::uint32_t{1}<<(width*8-1))?static_cast<std::int64_t>(value)-static_cast<std::int64_t>(modulus):value;
}
struct RegRef {int index=-1;unsigned width=4,shift=0;};
RegRef RegisterRef(std::string_view text) {
    static constexpr std::array<std::string_view,8> regs32{"eax","ecx","edx","ebx","esp","ebp","esi","edi"};
    static constexpr std::array<std::string_view,8> regs16{"ax","cx","dx","bx","sp","bp","si","di"};
    static constexpr std::array<std::string_view,4> regs8{"al","cl","dl","bl"};
    static constexpr std::array<std::string_view,4> regsHigh{"ah","ch","dh","bh"};
    for(int i=0;i<8;++i) {if(text==regs32[i])return {i,4,0};if(text==regs16[i])return {i,2,0};}
    for(int i=0;i<4;++i) {if(text==regs8[i])return {i,1,0};if(text==regsHigh[i])return {i,1,8};}
    return {};
}
std::uint32_t ReadReg(const VmState& state,RegRef reg) {return (state.registers[reg.index]>>reg.shift)&Mask(reg.width);}
void WriteReg(VmState& state,RegRef reg,std::uint32_t value) {
    state.wideRegisters.erase(static_cast<unsigned>(reg.index));
    const auto mask=Mask(reg.width)<<reg.shift;
    state.registers[reg.index]=(state.registers[reg.index]&~mask)|((value<<reg.shift)&mask);
}
bool Address(std::string_view text,const VmState& state,std::uint32_t& result) {
    std::string expression;for(const auto c:text)if(!std::isspace(static_cast<unsigned char>(c)))expression.push_back(c);
    if(expression.empty())return false;
    result=0;std::size_t index=0;bool negative=false;
    while(index<expression.size()) {
        if(expression[index]=='+' || expression[index]=='-') {negative=expression[index]=='-';++index;}
        const auto start=index;
        while(index<expression.size() && expression[index]!='+' && expression[index]!='-')++index;
        if(start==index)return false;
        auto term=std::string_view(expression).substr(start,index-start);
        const auto multiply=term.find('*');
        const auto left=multiply==std::string_view::npos?term:term.substr(0,multiply);
        std::uint32_t value=0;
        const auto reg=RegisterRef(left);
        if(reg.index>=0)value=ReadReg(state,reg);else if(!ParseNumber(left,value))return false;
        if(multiply!=std::string_view::npos) {
            std::uint32_t scale=0;if(!ParseNumber(term.substr(multiply+1),scale))return false;value*=scale;
        }
        result=negative?result-value:result+value;negative=false;
    }
    return true;
}
struct Operand {
    enum class Kind{Register,Memory,Immediate};Kind kind=Kind::Immediate;
    RegRef reg;unsigned width=4;std::uint32_t value=0,address=0,offset=0;
};
bool ParseOperand(std::string text,const VmState& state,unsigned hint,Operand& output) {
    text=Lower(Trim(text));
    const auto reg=RegisterRef(text);
    if(reg.index>=0) {output.kind=Operand::Kind::Register;output.reg=reg;output.width=reg.width;return true;}
    const auto open=text.find('[');
    if(open!=std::string::npos) {
        const auto close=text.find(']',open);
        if(close==std::string::npos || !Trim(std::string_view(text).substr(close+1)).empty())return false;
        output.kind=Operand::Kind::Memory;
        output.width=text.starts_with("byte ")?1:text.starts_with("word ")?2:text.starts_with("dword ")?4:text.starts_with("qword ")?8:hint;
        const auto expression=std::string_view(text).substr(open+1,close-open-1);
        if(!Address(expression,state,output.offset))return false;
        const auto prefix=std::string_view(text).substr(0,open);
        std::uint32_t segment=state.dsBase;
        if(prefix.find("es:")!=std::string_view::npos)segment=state.esBase;
        else if(prefix.find("ss:")!=std::string_view::npos || expression.find("esp")!=std::string_view::npos || expression.find("ebp")!=std::string_view::npos)segment=state.ssBase;
        else if(prefix.find("fs:")!=std::string_view::npos || prefix.find("gs:")!=std::string_view::npos || prefix.find("cs:")!=std::string_view::npos)return false;
        output.address=output.offset+segment;return output.width==1 || output.width==2 || output.width==4 || output.width==8;
    }
    output.kind=Operand::Kind::Immediate;output.width=hint;
    return ParseNumber(text,output.value);
}
void ResultFlags(VmFlags& flags,std::uint32_t result,unsigned width) {
    result&=Mask(width);flags.zero=result==0;flags.sign=(result&(std::uint32_t{1}<<(width*8-1)))!=0;
    unsigned parity=result&0xffu;parity^=parity>>4;parity^=parity>>2;parity^=parity>>1;flags.parity=(parity&1)==0;
    flags.validMask|=FlagZ|FlagS|FlagP;
}
void AddFlags(VmFlags& f,std::uint32_t a,std::uint32_t b,std::uint32_t result,unsigned width,bool subtraction) {
    const auto mask=Mask(width),sign=std::uint32_t{1}<<(width*8-1);a&=mask;b&=mask;result&=mask;
    f.carry=subtraction?a<b:static_cast<std::uint64_t>(a)+b>mask;
    f.overflow=subtraction?((a^b)&(a^result)&sign)!=0:((~(a^b))&(a^result)&sign)!=0;
    ResultFlags(f,result,width);f.validMask=AllFlags;
}
int FpuIndex(std::string text){
    text=Lower(Trim(text));if(text=="st" || text=="st(0)")return 0;
    if(text.size()==5 && text.starts_with("st(") && text[3]>='0' && text[3]<='7' && text[4]==')')return text[3]-'0';
    return -1;
}
double RoundInteger(double value,unsigned mode){
    if(mode==1)return std::floor(value);if(mode==2)return std::ceil(value);if(mode==3)return std::trunc(value);
    const double floor=std::floor(value),fraction=value-floor;
    if(fraction<0.5)return floor;if(fraction>0.5)return floor+1.;return std::fmod(floor,2.)==0.?floor:floor+1.;
}
bool Condition(std::string_view mnemonic,const VmFlags& f,bool& taken) {
    auto need=[&](int flags){return (f.validMask&flags)==flags;};
    if(mnemonic=="je" || mnemonic=="jz") {taken=f.zero;return need(FlagZ);}
    if(mnemonic=="jne" || mnemonic=="jnz") {taken=!f.zero;return need(FlagZ);}
    if(mnemonic=="jl" || mnemonic=="jnge") {taken=f.sign!=f.overflow;return need(FlagS|FlagO);}
    if(mnemonic=="jge" || mnemonic=="jnl") {taken=f.sign==f.overflow;return need(FlagS|FlagO);}
    if(mnemonic=="jle" || mnemonic=="jng") {taken=f.zero || f.sign!=f.overflow;return need(FlagZ|FlagS|FlagO);}
    if(mnemonic=="jg" || mnemonic=="jnle") {taken=!f.zero && f.sign==f.overflow;return need(FlagZ|FlagS|FlagO);}
    if(mnemonic=="jb" || mnemonic=="jc" || mnemonic=="jnae") {taken=f.carry;return need(FlagC);}
    if(mnemonic=="jae" || mnemonic=="jnc" || mnemonic=="jnb") {taken=!f.carry;return need(FlagC);}
    if(mnemonic=="jbe" || mnemonic=="jna") {taken=f.carry || f.zero;return need(FlagC|FlagZ);}
    if(mnemonic=="ja" || mnemonic=="jnbe") {taken=!f.carry && !f.zero;return need(FlagC|FlagZ);}
    if(mnemonic=="js" || mnemonic=="jns") {taken=mnemonic=="js"?f.sign:!f.sign;return need(FlagS);}
    if(mnemonic=="jo" || mnemonic=="jno") {taken=mnemonic=="jo"?f.overflow:!f.overflow;return need(FlagO);}
    if(mnemonic=="jp" || mnemonic=="jpe" || mnemonic=="jnp" || mnemonic=="jpo") {taken=mnemonic=="jp" || mnemonic=="jpe"?f.parity:!f.parity;return need(FlagP);}
    return false;
}
} // namespace

CommandResult ScriptVm::LoadPrograms(std::vector<ScriptProgram> programs,std::string sourceVariant) {
    if(sourceVariant.empty())return {false,"VM source variant is required"};
    std::map<std::uint32_t,ScriptInstruction> candidate;
    for(auto& program:programs) {
        bool entry=false;
        for(auto& instruction:program.instructions) {
            if(instruction.size==0 || instruction.size>15 || instruction.pc>0xffffffffu-instruction.size)return {false,"Invalid CFG instruction address or size"};
            entry=entry || instruction.pc==program.entry;
            const auto old=candidate.find(instruction.pc);
            if(old!=candidate.end()) {
                if(old->second.size!=instruction.size || old->second.mnemonic!=instruction.mnemonic || old->second.operands!=instruction.operands)
                    return {false,"Conflicting CFG instructions at "+Hex(instruction.pc)};
            } else candidate.emplace(instruction.pc,std::move(instruction));
        }
        if(!entry)return {false,"Program entry absent from CFG: "+program.id};
    }
    if(candidate.empty())return {false,"No CFG instructions supplied"};
    std::uint64_t digest=Hash(sourceVariant);
    for(const auto& [pc,instruction]:candidate) {
        digest=Hash(std::to_string(pc)+":"+std::to_string(instruction.size)+":"+instruction.mnemonic+":"+instruction.operands,digest);
    }
    code_=std::move(candidate);variant_=std::move(sourceVariant);programDigest_=digest;state_={};return {true,{}};
}
CommandResult ScriptVm::ExtendPrograms(std::vector<ScriptProgram> programs,std::string sourceVariant){
    if(code_.empty() || !state_.halted || state_.yielded || state_.faulted || activeHost_)
        return {false,"VM programs can extend only after a normal halted return"};
    if(sourceVariant!=variant_)return {false,"VM program extension changes source variant"};
    ScriptVm candidate;if(auto loaded=candidate.LoadPrograms(std::move(programs),std::move(sourceVariant));!loaded.ok)return loaded;
    for(const auto& [pc,instruction]:code_){const auto found=candidate.code_.find(pc);
        if(found==candidate.code_.end() || found->second.size!=instruction.size || found->second.mnemonic!=instruction.mnemonic || found->second.operands!=instruction.operands)
            return {false,"VM program extension removes or changes source instruction at "+Hex(pc)};}
    code_=std::move(candidate.code_);programDigest_=candidate.programDigest_;return {true,{}};
}
CommandResult ScriptVm::MapMemory(std::uint32_t address,std::vector<std::uint8_t> bytes,bool writable) {
    if(bytes.empty() || bytes.size()>16*1024*1024 || static_cast<std::uint64_t>(address)+bytes.size()>0x100000000ull)
        return {false,"Invalid VM memory region"};
    const auto end=static_cast<std::uint64_t>(address)+bytes.size();
    for(const auto& region:state_.memory) if(address<static_cast<std::uint64_t>(region.address)+region.bytes.size() && region.address<end)
        return {false,"VM memory regions overlap"};
    VmMemoryRegion region;region.address=address;region.initialized.assign(bytes.size(),1);region.bytes=std::move(bytes);region.writable=writable;
    state_.memory.push_back(std::move(region));return {true,{}};
}
CommandResult ScriptVm::UnmapMemory(std::uint32_t base){
    if(state_.stackSize && base==state_.stackBase)return {false,"VM stack cannot be unmapped"};
    const auto region=std::find_if(state_.memory.begin(),state_.memory.end(),[&](const VmMemoryRegion& value){return value.address==base;});
    if(region==state_.memory.end())return {false,"VM free requires a complete mapped-region base"};
    for(auto i=state_.wideMemory.begin();i!=state_.wideMemory.end();) {
        if(i->first>=region->address && std::uint64_t(i->first)<std::uint64_t(region->address)+region->bytes.size())i=state_.wideMemory.erase(i);else ++i;
    }
    state_.memory.erase(region);return {true,{}};
}
CommandResult ScriptVm::MapUninitialized(std::uint32_t address,std::uint32_t length,bool writable) {
    if(length==0 || length>16*1024*1024 || static_cast<std::uint64_t>(address)+length>0x100000000ull)
        return {false,"Invalid uninitialized VM memory region"};
    auto result=MapMemory(address,std::vector<std::uint8_t>(length,0),writable);
    if(result.ok)state_.memory.back().initialized.assign(length,0);return result;
}
CommandResult ScriptVm::MapMemoryKnown(std::uint32_t address,std::vector<std::uint8_t> bytes,
                                      std::vector<std::uint8_t> initialized,bool writable) {
    if(bytes.size()!=initialized.size() || std::any_of(initialized.begin(),initialized.end(),[](auto x){return x>1;}))
        return {false,"Invalid VM byte/known mask"};
    const auto result=MapMemory(address,std::move(bytes),writable);
    if(result.ok)state_.memory.back().initialized=std::move(initialized);
    return result;
}
CommandResult ScriptVm::WriteMemoryKnown(std::uint32_t address,std::span<const std::uint8_t> bytes,
                                        std::span<const std::uint8_t> initialized) {
    if(bytes.size()>16*1024*1024 || std::uint64_t(address)+bytes.size()>0x100000000ull ||
       (!initialized.empty() && (bytes.size()!=initialized.size() ||
       std::any_of(initialized.begin(),initialized.end(),[](auto x){return x>1;}))))
        return {false,"Invalid VM masked write"};
    struct Part{std::size_t region,offset,input,length;};std::vector<Part> parts;
    for(std::size_t input=0;input<bytes.size();){
        const auto at=std::uint64_t(address)+input;bool found=false;
        for(std::size_t i=0;i<state_.memory.size();++i){
            const auto& region=state_.memory[i];
            if(at<region.address || at>=std::uint64_t(region.address)+region.bytes.size())continue;
            if(!region.writable)return {false,"Read-only masked memory write at "+Hex(static_cast<std::uint32_t>(at))};
            const auto offset=static_cast<std::size_t>(at-region.address);
            const auto length=Min(bytes.size()-input,region.bytes.size()-offset);
            parts.push_back({i,offset,input,length});input+=length;found=true;break;
        }
        if(!found)return {false,"Unmapped masked memory write at "+Hex(static_cast<std::uint32_t>(at))};
    }
    // All extents are checked before the first write, including a read-only
    // neighbor. Input is allowed to alias existing VM bytes/masks.
    const std::vector<std::uint8_t> copy(bytes.begin(),bytes.end());
    const std::vector<std::uint8_t> known(initialized.begin(),initialized.end());
    for(auto i=state_.wideMemory.begin();i!=state_.wideMemory.end();) {
        if(std::uint64_t(address)<std::uint64_t(i->first)+i->second.width && std::uint64_t(i->first)<std::uint64_t(address)+bytes.size())i=state_.wideMemory.erase(i);else ++i;
    }
    for(const auto& part:parts){auto& region=state_.memory[part.region];
        std::copy_n(copy.begin()+part.input,part.length,region.bytes.begin()+part.offset);
        if(known.empty())std::fill_n(region.initialized.begin()+part.offset,part.length,1);
        else std::copy_n(known.begin()+part.input,part.length,region.initialized.begin()+part.offset);
    }
    return {true,{}};
}
bool ScriptVm::Fault(std::string message) {
    state_.faulted=true;state_.faultPc=state_.pc;state_.fault=std::move(message);return false;
}
bool ScriptVm::ReadMemory(std::uint32_t address,unsigned width,std::uint32_t& value) {
    if(width!=1 && width!=2 && width!=4)return Fault("Unsupported memory access width");
    if(static_cast<std::uint64_t>(address)+width>0x100000000ull)return Fault("Memory read wraps address space");
    const bool stack=state_.stackSize && address>=state_.stackBase && static_cast<std::uint64_t>(address)+width<=static_cast<std::uint64_t>(state_.stackBase)+state_.stackSize;
    if(activeHost_ && !stack) {
        const auto result=activeHost_->ReadMemory(address,width,value);
        if(result==VmMemoryResult::Handled) {value&=Mask(width);return true;}
        if(result==VmMemoryResult::Fault)return Fault("Host rejected memory read at "+Hex(address));
    }
    for(const auto& region:state_.memory) if(address>=region.address && static_cast<std::uint64_t>(address)+width<=static_cast<std::uint64_t>(region.address)+region.bytes.size()) {
        const auto offset=address-region.address;value=0;
        for(unsigned i=0;i<width;++i) {
            if(!region.initialized[offset+i])return Fault("Uninitialized memory read at "+Hex(address+i));
            value|=static_cast<std::uint32_t>(region.bytes[offset+i])<<(i*8);
        }
        return true;
    }
    return Fault("Unmapped memory read at "+Hex(address));
}
bool ScriptVm::WriteMemory(std::uint32_t address,unsigned width,std::uint32_t value) {
    for(auto i=state_.wideMemory.begin();i!=state_.wideMemory.end();) {
        if(std::uint64_t(address)<std::uint64_t(i->first)+i->second.width && std::uint64_t(i->first)<std::uint64_t(address)+width)i=state_.wideMemory.erase(i);else ++i;
    }
    if(width!=1 && width!=2 && width!=4)return Fault("Unsupported memory access width");
    if(static_cast<std::uint64_t>(address)+width>0x100000000ull)return Fault("Memory write wraps address space");
    const bool stack=state_.stackSize && address>=state_.stackBase && static_cast<std::uint64_t>(address)+width<=static_cast<std::uint64_t>(state_.stackBase)+state_.stackSize;
    if(activeHost_ && !stack) {
        const auto result=activeHost_->WriteMemory(address,width,value&Mask(width));
        if(result==VmMemoryResult::Handled)return true;
        if(result==VmMemoryResult::Fault)return Fault("Host rejected memory write at "+Hex(address));
    }
    for(auto& region:state_.memory) if(address>=region.address && static_cast<std::uint64_t>(address)+width<=static_cast<std::uint64_t>(region.address)+region.bytes.size()) {
        if(!region.writable)return Fault("Read-only memory write at "+Hex(address));
        const auto offset=address-region.address;
        for(unsigned i=0;i<width;++i) {region.bytes[offset+i]=static_cast<std::uint8_t>(value>>(i*8));region.initialized[offset+i]=1;}
        return true;
    }
    return Fault("Unmapped memory write at "+Hex(address));
}
bool ScriptVm::Push(std::uint32_t value,unsigned width) {
    auto& esp=state_.registers[static_cast<int>(VmRegister::Esp)];
    const auto address=esp-width+state_.ssBase;
    if(!WriteMemory(address,width,value))return false;esp-=width;return true;
}
bool ScriptVm::Pop(std::uint32_t& value,unsigned width) {
    auto& esp=state_.registers[static_cast<int>(VmRegister::Esp)];
    if(!ReadMemory(esp+state_.ssBase,width,value))return false;esp+=width;return true;
}
bool ScriptVm::ReadArgument(unsigned index,std::uint32_t& value) {
    if(index>16384)return Fault("Host argument index exceeds stack bound");
    return ReadMemory(Register(VmRegister::Esp)+state_.ssBase+4+index*4,4,value);
}
CommandResult ScriptVm::RoundFpuToInteger(unsigned roundingMode){
    if(roundingMode>3 || !state_.fpu.depth || !std::isfinite(state_.fpu.values[0]))
        return {false,"Source FPU rounding requires a finite ST(0) and valid rounding mode"};
    state_.fpu.values[0]=RoundInteger(state_.fpu.values[0],roundingMode);return {true,{}};
}

CommandResult ScriptVm::Start(std::uint32_t entry,const VmInitialRegisters& initial,const std::vector<std::uint32_t>& arguments,std::uint32_t stackBase,std::uint32_t stackSize) {
    if(!code_.contains(entry))return {false,"VM entry is not mapped in source CFG"};
    if(stackSize<1024 || stackSize>1024*1024 || arguments.size()>128 || static_cast<std::uint64_t>(stackBase)+stackSize+initial.ssBase>0xffffffffull)
        return {false,"Invalid VM stack configuration"};
    if(state_.stackSize) state_.memory.erase(std::remove_if(state_.memory.begin(),state_.memory.end(),[&](const VmMemoryRegion& r){return r.address==state_.stackBase && r.bytes.size()==state_.stackSize;}),state_.memory.end());
    const auto mapped=MapUninitialized(stackBase+initial.ssBase,stackSize,true);if(!mapped.ok)return mapped;
    state_.registers=initial.values;state_.registers[static_cast<int>(VmRegister::Esp)]=stackBase+stackSize;
    state_.dsBase=initial.dsBase;state_.esBase=initial.esBase;state_.ssBase=initial.ssBase;
    state_.pc=entry;state_.flags={};state_.stackBase=stackBase+initial.ssBase;state_.stackSize=stackSize;
    state_.returnAddresses={ReturnSentinel};state_.halted=false;state_.yielded=false;state_.faulted=false;
    state_.fault.clear();state_.faultPc=0;state_.pendingCall={};state_.executed=0;
    for(auto i=arguments.rbegin();i!=arguments.rend();++i)if(!Push(*i))return {false,state_.fault};
    if(!Push(ReturnSentinel))return {false,state_.fault};
    return {true,{}};
}

CommandResult ScriptVm::StartBorrowedCall(std::uint32_t entry,const VmInitialRegisters& initial,
                                       const VmFlags& flags,std::uint32_t returnAddress) {
    if(!code_.contains(entry))return {false,"Borrowed source call entry is not mapped"};
    if(flags.validMask>31)return {false,"Borrowed source caller flags are invalid"};
    if(state_.stackSize)state_.memory.erase(std::remove_if(state_.memory.begin(),state_.memory.end(),
        [&](const VmMemoryRegion& r){return r.address==state_.stackBase && r.bytes.size()==state_.stackSize;}),state_.memory.end());
    state_.registers=initial.values;state_.dsBase=initial.dsBase;state_.esBase=initial.esBase;state_.ssBase=initial.ssBase;
    state_.stackBase=0;state_.stackSize=0; // no VM-owned stack; every access goes to the host
    state_.pc=entry;state_.flags=flags;state_.returnAddresses={returnAddress};
    state_.halted=false;state_.yielded=false;state_.faulted=false;state_.pendingCall={};
    state_.fault.clear();state_.faultPc=0;state_.executed=0;return {true,{}};
}

bool ScriptVm::FinishCall(const VmCallResult& result) {
    if(result.disposition!=VmCallDisposition::Completed)return Fault(result.message.empty()?"Host call did not complete":result.message);
    if(result.writesEax)SetRegister(VmRegister::Eax,result.eax);
    std::uint32_t address=0;if(!Pop(address))return false;
    if(address!=state_.pendingCall.returnAddress)return Fault("Host call corrupted its source return address");
    if(result.calleeStackCleanup>state_.stackSize)return Fault("Host callee stack cleanup exceeds mapped stack");
    SetRegister(VmRegister::Esp,Register(VmRegister::Esp)+result.calleeStackCleanup);
    if(!state_.returnAddresses.empty())state_.returnAddresses.pop_back();
    if(address==ReturnSentinel && state_.returnAddresses.empty()){
        const auto site=code_.find(state_.pendingCall.callSite);state_.halted=true;
        state_.pc=site==code_.end()?state_.pendingCall.callSite:site->second.pc+site->second.size;
    }else state_.pc=address;
    state_.yielded=false;state_.pendingCall={};return true;
}
CommandResult ScriptVm::ResumeHostCall(const VmCallResult& result) {
    if(!state_.yielded || state_.faulted)return {false,"VM is not waiting for a host call"};
    return FinishCall(result)?CommandResult{true,{}}:CommandResult{false,state_.fault};
}

VmRunResult ScriptVm::Run(VmHost& host,std::uint64_t instructionBudget) {
    const auto first=state_.executed;activeHost_=&host;
    for(std::uint64_t i=0;i<instructionBudget && !state_.halted && !state_.yielded && !state_.faulted;++i) {
        ++state_.executed;if(!Step(host))break;
    }
    activeHost_=nullptr;
    VmRunResult result;result.pc=state_.pc;result.instructions=state_.executed-first;
    result.state=state_.faulted?VmRunState::Fault:state_.yielded?VmRunState::Yielded:state_.halted?VmRunState::Halted:VmRunState::BudgetExhausted;
    result.message=state_.fault;return result;
}

#include "Fd2VmProgression.inl"

bool ScriptVm::Step(VmHost& host) {
    bool wideHandled=false;if(!StepProgression(host,wideHandled))return false;if(wideHandled)return true;
    const auto found=code_.find(state_.pc);
    if(found==code_.end())return Fault("Unmapped source instruction at "+Hex(state_.pc));
    const auto& instruction=found->second;
    auto mnemonic=Lower(Trim(instruction.mnemonic));
    const auto arguments=Split(instruction.operands);
    const auto next=instruction.pc+instruction.size;
    auto parse=[&](std::size_t index,unsigned hint,Operand& operand) {
        if(index>=arguments.size() || !ParseOperand(arguments[index],state_,hint,operand))return Fault("Invalid operand for "+mnemonic+" at "+Hex(state_.pc));return true;
    };
    auto read=[&](const Operand& operand,std::uint32_t& value) {
        if(operand.kind==Operand::Kind::Immediate) {value=operand.value&Mask(operand.width);return true;}
        if(operand.kind==Operand::Kind::Register) {value=ReadReg(state_,operand.reg);return true;}
        return ReadMemory(operand.address,operand.width,value);
    };
    auto write=[&](const Operand& operand,std::uint32_t value) {
        if(operand.kind==Operand::Kind::Immediate)return Fault("Instruction writes an immediate operand");
        if(operand.kind==Operand::Kind::Register) {WriteReg(state_,operand.reg,value);return true;}
        return WriteMemory(operand.address,operand.width,value);
    };
    auto branch=[&](std::uint32_t address) {if(!code_.contains(address))return Fault("Unmapped source branch target "+Hex(address));state_.pc=address;return true;};
    if(mnemonic=="wait" || mnemonic=="fwait"){state_.pc=next;return true;} // all unsupported/exceptional FP cases fault immediately
    if(mnemonic.starts_with('f')){
        auto& fpu=state_.fpu;
        auto require=[&](unsigned count){return fpu.depth>=count || Fault("Source FPU stack underflow at "+Hex(state_.pc));};
        auto finite=[&](double value){return std::isfinite(value) || Fault("Non-finite source FPU value is outside the bounded effect model");};
        bool operandProgression=false;
        auto push=[&](double value){if(fpu.depth>=8)return Fault("Source FPU stack overflow");if(!finite(value))return false;
            for(unsigned n=fpu.depth;n>0;--n){fpu.values[n]=fpu.values[n-1];fpu.progression[n]=fpu.progression[n-1];}fpu.values[0]=value;fpu.progression[0]=operandProgression;++fpu.depth;return true;};
        auto pop=[&](){for(unsigned n=1;n<fpu.depth;++n){fpu.values[n-1]=fpu.values[n];fpu.progression[n-1]=fpu.progression[n];}if(fpu.depth){--fpu.depth;fpu.values[fpu.depth]=0.;fpu.progression[fpu.depth]=false;}};
        auto memoryValue=[&](const Operand& operand,bool integer,double& value){
            if(operand.kind!=Operand::Kind::Memory)return Fault("Source FPU load requires memory or ST register");
            Number wide=0;if(integer && ReadProgressionNumber(operand.address,operand.width,wide)){value=static_cast<double>(wide);operandProgression=true;return finite(value);}
            std::uint32_t low=0,high=0;
            if(operand.width==8){if(std::uint64_t(operand.address)+8>0x100000000ull)return Fault("FPU read wraps address space");
                if(!ReadMemory(operand.address,4,low) || !ReadMemory(operand.address+4,4,high))return false;
                const auto bits=std::uint64_t(low)|(std::uint64_t(high)<<32);
                if(integer){const auto signedValue=std::bit_cast<std::int64_t>(bits);
                    if(signedValue<-(std::int64_t{1}<<53) || signedValue>(std::int64_t{1}<<53))return Fault("FILD64 exceeds exact finite-double integer range");
                    value=static_cast<double>(signedValue);
                }else value=std::bit_cast<double>(bits);
            }else{
                if(!ReadMemory(operand.address,operand.width,low))return false;
                if(integer && (operand.width==2 || operand.width==4))value=static_cast<double>(Signed(low,operand.width));
                else if(!integer && operand.width==4)value=static_cast<double>(std::bit_cast<float>(low));
                else return Fault("Unsupported source FPU scalar width");
            }return finite(value);
        };
        auto argumentValue=[&](std::size_t n,bool integer,double& value){
            if(n>=arguments.size())return Fault("Source FPU operand is missing");
            if(const int reg=FpuIndex(arguments[n]);reg>=0){if(integer)return Fault("FILD cannot read ST register");if(!require(reg+1))return false;value=fpu.values[reg];operandProgression|=fpu.progression[reg];return true;}
            Operand operand;return parse(n,4,operand) && memoryValue(operand,integer,value);
        };
        if(mnemonic=="fninit" || mnemonic=="finit"){fpu={};fpu.depth=0;fpu.controlWord=0x037f;}
        else if(mnemonic=="fnstcw" || mnemonic=="fstcw" || mnemonic=="fldcw"){
            Operand operand;if(!parse(0,2,operand) || operand.kind!=Operand::Kind::Memory || operand.width!=2)return Fault("FPU control word requires word memory");
            if(mnemonic=="fldcw"){std::uint32_t value=0;if(!ReadMemory(operand.address,2,value))return false;
                if((value&0x3f)!=0x3f)return Fault("Unmasked source FPU exceptions are unsupported");fpu.controlWord=static_cast<std::uint16_t>(value);
            }else if(!WriteMemory(operand.address,2,fpu.controlWord))return false;
        }else if(mnemonic=="fldz" || mnemonic=="fld1"){if(!push(mnemonic=="fldz"?0.:1.))return false;}
        else if(mnemonic=="fld" || mnemonic=="fild"){double value=0.;if(!argumentValue(0,mnemonic=="fild",value) || !push(value))return false;}
        else if(mnemonic=="frndint"){
            if(auto rounded=RoundFpuToInteger((fpu.controlWord>>10)&3u);!rounded.ok)return Fault(rounded.message);
        }else if(mnemonic=="fcos" || mnemonic=="fsin"){
            if(!require(1))return false;
            // Only the original five-point effect angles are currently audited.
            if(std::fabs(fpu.values[0])>8.)return Fault("Source trigonometric argument is outside the audited effect range");
            fpu.values[0]=mnemonic=="fcos"?std::cos(fpu.values[0]):std::sin(fpu.values[0]);
        }else if(mnemonic=="fadd" || mnemonic=="fmul" || mnemonic=="fdiv" || mnemonic=="faddp" || mnemonic=="fmulp"){
            if(!require(1))return false;
            if(((fpu.controlWord>>8)&3u)!=2 || ((fpu.controlWord>>10)&3u)!=0 || std::fegetround()!=FE_TONEAREST)
                return Fault("Source FPU arithmetic requires original53-bit nearest mode");
            const bool pops=mnemonic.ends_with('p');int destination=0;double other=0.;
            if(pops){destination=arguments.empty()?1:FpuIndex(arguments[0]);
                if(destination<1 || !require(destination+1) || (arguments.size()>1 && FpuIndex(arguments[1])!=0))return Fault("Invalid source FPU pop arithmetic operands");
                other=fpu.values[0];operandProgression|=fpu.progression[0];
            }else if(arguments.size()==2){destination=FpuIndex(arguments[0]);if(destination<0 || !require(destination+1) || !argumentValue(1,false,other))return Fault("Invalid source FPU arithmetic operands");}
            else if(!argumentValue(0,false,other))return false;
            const double before=fpu.values[destination];
            if(mnemonic=="fdiv" && other==0.)return Fault("Source FPU zero divisor is outside the finite effect model");
            // An instruction boundary rounds each operation; never combine multiply/add into FMA.
            volatile double rounded=mnemonic=="fdiv"?before/other:mnemonic.starts_with("fmul")?before*other:before+other;
            if(!finite(rounded) || std::fpclassify(rounded)==FP_SUBNORMAL || ((mnemonic.starts_with("fmul") || mnemonic=="fdiv") && rounded==0. && before!=0. && other!=0.))
                return Fault("Source FPU extended exponent range is outside the bounded effect model");
            fpu.values[destination]=rounded;fpu.progression[destination]|=operandProgression;if(pops)pop();
        }else if(mnemonic=="fst" || mnemonic=="fstp" || mnemonic=="fist" || mnemonic=="fistp"){
            if(!require(1) || arguments.empty())return Fault("Source FPU store requires ST(0) and destination");
            const bool integer=mnemonic.starts_with("fist"),pops=mnemonic.ends_with('p');
            if(const int reg=FpuIndex(arguments[0]);reg>=0){if(integer || !require(reg+1))return Fault("Invalid FPU integer/ST store");fpu.values[reg]=fpu.values[0];fpu.progression[reg]=fpu.progression[0];}
            else{Operand operand;if(!parse(0,4,operand) || operand.kind!=Operand::Kind::Memory)return Fault("Source FPU store requires memory");
                if(integer){const auto value=RoundInteger(fpu.values[0],(fpu.controlWord>>10)&3u);
                    if(fpu.progression[0]){
                        if((operand.width!=2&&operand.width!=4)||value<-9223372036854775808. || value>=9223372036854775808.)return Fault("Extended FIST storage overflow");
                        if(!WriteProgressionNumber(operand.address,operand.width,static_cast<Number>(value)))return false;
                    }else{
                    if((operand.width!=2 && operand.width!=4) || value<(operand.width==2?-32768.:-2147483648.) || value>(operand.width==2?32767.:2147483647.))return Fault("Source FIST integer overflow or unsupported width");
                    if(!WriteMemory(operand.address,operand.width,static_cast<std::uint32_t>(static_cast<std::int64_t>(value))))return false;
                    }
                }else if(operand.width==8){if(std::uint64_t(operand.address)+8>0x100000000ull)return Fault("FPU write wraps address space");
                    const auto bits=std::bit_cast<std::uint64_t>(fpu.values[0]);if(!WriteMemory(operand.address,4,static_cast<std::uint32_t>(bits)) || !WriteMemory(operand.address+4,4,static_cast<std::uint32_t>(bits>>32)))return false;
                }else if(operand.width==4){if(((fpu.controlWord>>10)&3u)!=0 || std::fegetround()!=FE_TONEAREST)return Fault("Single-precision FST requires nearest mode");
                    const float value=static_cast<float>(fpu.values[0]);if(!std::isfinite(value))return Fault("Source single-precision store overflow");
                    if(!WriteMemory(operand.address,4,std::bit_cast<std::uint32_t>(value)))return false;
                }else return Fault("Unsupported source FPU store width");
            }if(pops)pop();
        }else return Fault("Unsupported source FPU opcode "+mnemonic+" at "+Hex(state_.pc));
        state_.pc=next;return true;
    }
    if(mnemonic=="nop" || mnemonic=="cld" || mnemonic=="std") {
        if(mnemonic=="cld")state_.flags.direction=false;else if(mnemonic=="std")state_.flags.direction=true;
        state_.pc=next;return true;
    }
    if(mnemonic=="mov" || mnemonic=="movzx" || mnemonic=="movsx" || mnemonic=="lea") {
        Operand dst,src;if(!parse(0,4,dst) || !parse(1,dst.width,src))return false;
        std::uint32_t value=0;
        if(mnemonic=="lea") {if(src.kind!=Operand::Kind::Memory)return Fault("LEA requires memory expression");value=src.offset;}
        else {if(!read(src,value))return false;if(mnemonic=="movsx")value=static_cast<std::uint32_t>(Signed(value,src.width));}
        if(!write(dst,value))return false;state_.pc=next;return true;
    }
    if(mnemonic=="pushal" || mnemonic=="pushad" || mnemonic=="popal" || mnemonic=="popad") {
        if(!arguments.empty())return Fault("Source PUSHAD/POPAD takes no explicit operand");
        if(mnemonic=="pushal" || mnemonic=="pushad") {
            const auto original=state_.registers; // saved ESP is the value before any of the eight pushes
            for(const auto reg:{VmRegister::Eax,VmRegister::Ecx,VmRegister::Edx,VmRegister::Ebx,
                VmRegister::Esp,VmRegister::Ebp,VmRegister::Esi,VmRegister::Edi})
                if(!Push(original[static_cast<std::size_t>(reg)]))return false;
        }else {
            for(const auto reg:{VmRegister::Edi,VmRegister::Esi,VmRegister::Ebp,VmRegister::Esp,
                VmRegister::Ebx,VmRegister::Edx,VmRegister::Ecx,VmRegister::Eax}) {
                // Intel POPAD skips the saved-ESP slot without reading or restoring it.
                if(reg==VmRegister::Esp){SetRegister(reg,Register(reg)+4);continue;}
                std::uint32_t value=0;if(!Pop(value))return false;SetRegister(reg,value);
            }
        }
        state_.pc=next;return true;
    }
    if(mnemonic=="push" || mnemonic=="pop") {
        Operand operand;if(!parse(0,4,operand))return false;
        const unsigned width=operand.kind!=Operand::Kind::Immediate && operand.width==2?2:4;
        std::uint32_t value=0;
        if(mnemonic=="push") {if(!read(operand,value) || !Push(value,width))return false;}
        else {
            if(!Pop(value,width))return false;
            if(operand.kind==Operand::Kind::Memory && !parse(0,width,operand))return false;
            if(!write(operand,value))return false;
        }
        state_.pc=next;return true;
    }
    if(mnemonic=="call") {
        Operand operand;std::uint32_t address=0;if(!parse(0,4,operand) || !read(operand,address) || !Push(next))return false;
        state_.returnAddresses.push_back(next);
        if(code_.contains(address) && !host.OwnsCall(address)) {state_.pc=address;return true;}
        state_.pendingCall={address,instruction.pc,next};
        const auto result=host.Call(*this,state_.pendingCall);
        if(state_.faulted)return false;
        if(result.disposition==VmCallDisposition::Yielded) {state_.yielded=true;return true;}
        if(result.disposition==VmCallDisposition::Unhandled)return Fault("Unhandled source primitive "+Hex(address)+" at "+Hex(instruction.pc));
        return FinishCall(result);
    }
    if(mnemonic=="ret" || mnemonic=="retn") {
        std::uint32_t address=0;if(!Pop(address))return false;
        if(!arguments.empty()) {std::uint32_t cleanup=0;if(!ParseNumber(arguments[0],cleanup))return Fault("Invalid RET stack cleanup");SetRegister(VmRegister::Esp,Register(VmRegister::Esp)+cleanup);}
        const bool rootReturn=state_.returnAddresses.size()==1 && address==state_.returnAddresses.back();
        if(!state_.returnAddresses.empty())state_.returnAddresses.pop_back();
        if(rootReturn) {state_.halted=true;state_.pc=address==ReturnSentinel?next:address;return true;}
        return branch(address);
    }
    if(mnemonic=="leave") {
        SetRegister(VmRegister::Esp,Register(VmRegister::Ebp));std::uint32_t ebp=0;if(!Pop(ebp))return false;
        SetRegister(VmRegister::Ebp,ebp);state_.pc=next;return true;
    }
    if(mnemonic=="loop") {
        Operand target;if(arguments.size()!=1 || !parse(0,4,target) || target.kind!=Operand::Kind::Immediate)
            return Fault("Source LOOP requires one immediate CFG target");
        const auto count=Register(VmRegister::Ecx)-1u;SetRegister(VmRegister::Ecx,count);
        // The original unprefixed32-bit E2 instruction wraps ECX and preserves every flag.
        if(count)return branch(target.value);
        state_.pc=next;return true;
    }
    if(mnemonic=="jmp" || (!mnemonic.empty() && mnemonic.front()=='j')) {
        bool taken=true;
        if(mnemonic=="jecxz")taken=Register(VmRegister::Ecx)==0;
        else if(mnemonic=="jcxz")taken=(Register(VmRegister::Ecx)&0xffffu)==0;
        else if(mnemonic!="jmp" && !Condition(mnemonic,state_.flags,taken))return Fault("Unsupported branch or undefined condition flags: "+mnemonic);
        if(!taken) {state_.pc=next;return true;}
        Operand operand;std::uint32_t address=0;if(!parse(0,4,operand) || !read(operand,address))return false;
        if(mnemonic=="jmp" && host.OwnsCall(address)){
            // Watcom tail calls (D75:337A1 ->16E13) reuse the current caller
            // frame. Only an explicitly owned complete primitive is eligible.
            std::uint32_t callerReturn=0;
            if(!ReadMemory(state_.ssBase+Register(VmRegister::Esp),4,callerReturn) || state_.returnAddresses.empty() || callerReturn!=state_.returnAddresses.back())
                return Fault("Source primitive tail call has no matching return frame at "+Hex(instruction.pc));
            state_.pendingCall={address,instruction.pc,callerReturn};const auto result=host.Call(*this,state_.pendingCall);
            if(state_.faulted)return false;
            if(result.disposition==VmCallDisposition::Yielded){state_.yielded=true;return true;}
            if(result.disposition==VmCallDisposition::Unhandled)return Fault("Unhandled source tail primitive "+Hex(address)+" at "+Hex(instruction.pc));
            return FinishCall(result);
        }
        return branch(address);
    }
    if(mnemonic=="add" || mnemonic=="sub" || mnemonic=="cmp" || mnemonic=="xor" || mnemonic=="and" || mnemonic=="or" || mnemonic=="test" || mnemonic=="inc" || mnemonic=="dec" || mnemonic=="neg" || mnemonic=="not") {
        Operand dst,src;if(!parse(0,4,dst))return false;
        std::uint32_t a=0,b=1,result=0;if(!read(dst,a))return false;
        const bool unary=mnemonic=="inc" || mnemonic=="dec" || mnemonic=="neg" || mnemonic=="not";
        if(!unary && (!parse(1,dst.width,src) || !read(src,b)))return false;
        const bool oldCarry=state_.flags.carry;const auto oldCarryValid=state_.flags.validMask&FlagC;
        if(mnemonic=="add" || mnemonic=="inc") {result=a+b;AddFlags(state_.flags,a,b,result,dst.width,false);}
        else if(mnemonic=="sub" || mnemonic=="cmp" || mnemonic=="dec") {result=a-b;AddFlags(state_.flags,a,b,result,dst.width,true);}
        else if(mnemonic=="neg") {result=0u-a;AddFlags(state_.flags,0,a,result,dst.width,true);}
        else if(mnemonic=="not")result=~a;
        else {
            result=mnemonic=="xor"?a^b:mnemonic=="or"?a|b:a&b;
            state_.flags.carry=false;state_.flags.overflow=false;ResultFlags(state_.flags,result,dst.width);state_.flags.validMask=AllFlags;
        }
        if(mnemonic=="inc" || mnemonic=="dec") {state_.flags.carry=oldCarry;state_.flags.validMask=static_cast<std::uint8_t>((state_.flags.validMask&~FlagC)|oldCarryValid);}
        if(mnemonic!="cmp" && mnemonic!="test" && !write(dst,result))return false;
        state_.pc=next;return true;
    }
    if(mnemonic=="shl" || mnemonic=="sal" || mnemonic=="shr" || mnemonic=="sar") {
        Operand dst,count;std::uint32_t value=0,amount=0;
        if(!parse(0,4,dst) || !parse(1,1,count) || !read(dst,value) || !read(count,amount))return false;
        amount&=31u;
        if(amount) {
            const unsigned bits=dst.width*8;
            const auto original=value;
            for(unsigned i=0;i<amount;++i) {
                if(mnemonic=="shl" || mnemonic=="sal") {state_.flags.carry=(value&(std::uint32_t{1}<<(bits-1)))!=0;value=(value<<1)&Mask(dst.width);}
                else {state_.flags.carry=(value&1)!=0;const auto sign=value&(std::uint32_t{1}<<(bits-1));value>>=1;if(mnemonic=="sar")value|=sign;}
            }
            ResultFlags(state_.flags,value,dst.width);state_.flags.validMask|=FlagC;
            if(amount==1) {
                state_.flags.overflow=mnemonic=="sar"?false:mnemonic=="shr"?(original&(std::uint32_t{1}<<(bits-1)))!=0:state_.flags.sign!=state_.flags.carry;
                state_.flags.validMask|=FlagO;
            } else state_.flags.validMask&=static_cast<std::uint8_t>(~FlagO);
            if(!write(dst,value))return false;
        }
        state_.pc=next;return true;
    }
    if(mnemonic=="cdq" || mnemonic=="cwd" || mnemonic=="cwde" || mnemonic=="cbw") {
        const auto eax=Register(VmRegister::Eax);
        if(mnemonic=="cdq")SetRegister(VmRegister::Edx,eax&0x80000000u?0xffffffffu:0);
        else if(mnemonic=="cwd")WriteReg(state_,{2,2,0},eax&0x8000u?0xffffu:0);
        else if(mnemonic=="cwde")SetRegister(VmRegister::Eax,static_cast<std::uint32_t>(Signed(eax,2)));
        else WriteReg(state_,{0,2,0},static_cast<std::uint32_t>(Signed(eax,1)));
        state_.pc=next;return true;
    }
    if(mnemonic=="mul" || mnemonic=="imul") {
        Operand dst,src,third;std::uint32_t a=0,b=0;
        if(!parse(0,4,dst))return false;
        unsigned width=dst.width;
        if(arguments.size()==1) {a=Register(VmRegister::Eax)&Mask(width);if(!read(dst,b))return false;}
        else if(arguments.size()==2) {if(!read(dst,a) || !parse(1,width,src) || !read(src,b))return false;}
        else if(arguments.size()==3) {if(!parse(1,width,src) || !parse(2,width,third) || !read(src,a) || !read(third,b))return false;}
        else return Fault("Invalid multiplication operand count");
        std::uint64_t product=0;bool overflow=false;
        if(mnemonic=="imul") {
            const auto signedProduct=Signed(a,width)*Signed(b,width);product=static_cast<std::uint64_t>(signedProduct);
            overflow=signedProduct!=Signed(static_cast<std::uint32_t>(product),width);
        } else {product=static_cast<std::uint64_t>(a&Mask(width))*(b&Mask(width));overflow=(product>>(width*8))!=0;}
        if(arguments.size()==1) {
            if(width==1)WriteReg(state_,{0,2,0},static_cast<std::uint32_t>(product));
            else {WriteReg(state_,{0,width,0},static_cast<std::uint32_t>(product));WriteReg(state_,{2,width,0},static_cast<std::uint32_t>(product>>(width*8)));}
        } else if(!write(dst,static_cast<std::uint32_t>(product)))return false;
        state_.flags.carry=overflow;state_.flags.overflow=overflow;state_.flags.validMask=FlagC|FlagO;
        state_.pc=next;return true;
    }
    if(mnemonic=="idiv" || mnemonic=="div") {
        Operand divisor;std::uint32_t rawDivisor=0;if(!parse(0,4,divisor) || !read(divisor,rawDivisor))return false;
        const auto width=divisor.width;std::uint64_t dividend=0;
        if(width==1)dividend=Register(VmRegister::Eax)&0xffffu;
        else dividend=(static_cast<std::uint64_t>(Register(VmRegister::Edx)&Mask(width))<<(width*8))|(Register(VmRegister::Eax)&Mask(width));
        std::uint64_t quotient=0,remainder=0;
        if(mnemonic=="idiv") {
            const auto denominator=Signed(rawDivisor,width);
            if(denominator==0)return Fault("Source IDIV divide by zero");
            const auto numerator=width==4?(dividend<=0x7fffffffffffffffull?static_cast<std::int64_t>(dividend):-1-static_cast<std::int64_t>(~dividend)):
                Signed(static_cast<std::uint32_t>(dividend),width*2);
            if(numerator==std::numeric_limits<std::int64_t>::min() && denominator==-1)return Fault("Source IDIV quotient overflow");
            const auto q=numerator/denominator,r=numerator%denominator;
            const auto minimum=-(std::int64_t{1}<<(width*8-1)),maximum=(std::int64_t{1}<<(width*8-1))-1;
            if(q<minimum || q>maximum)return Fault("Source IDIV quotient overflow");
            quotient=static_cast<std::uint64_t>(q);remainder=static_cast<std::uint64_t>(r);
        } else {
            const auto denominator=rawDivisor&Mask(width);if(!denominator)return Fault("Source DIV divide by zero");
            quotient=dividend/denominator;remainder=dividend%denominator;if(quotient>Mask(width))return Fault("Source DIV quotient overflow");
        }
        WriteReg(state_,{0,width,0},static_cast<std::uint32_t>(quotient));
        WriteReg(state_,{width==1?0:2,width,width==1?8u:0u},static_cast<std::uint32_t>(remainder));
        state_.flags.validMask=0;state_.pc=next;return true;
    }
    if(mnemonic=="xchg") {
        Operand first,second;std::uint32_t a=0,b=0;
        if(!parse(0,4,first) || !parse(1,first.width,second) || !read(first,a) || !read(second,b) || !write(first,b) || !write(second,a))return false;
        state_.pc=next;return true;
    }
    bool repeated=false;
    if(mnemonic.starts_with("rep ")) {repeated=true;mnemonic=Trim(std::string_view(mnemonic).substr(4));}
    if(mnemonic=="movsb" || mnemonic=="movsw" || mnemonic=="movsd" || mnemonic=="stosb" || mnemonic=="stosw" || mnemonic=="stosd" || mnemonic=="lodsb" || mnemonic=="lodsw" || mnemonic=="lodsd") {
        const unsigned width=mnemonic.back()=='b'?1:mnemonic.back()=='w'?2:4;
        if(repeated && Register(VmRegister::Ecx)==0) {state_.pc=next;return true;}
        const bool load=mnemonic.starts_with("lods"),store=mnemonic.starts_with("stos");
        std::uint32_t value=Register(VmRegister::Eax)&Mask(width);
        if(!store && !ReadMemory(Register(VmRegister::Esi)+state_.dsBase,width,value))return false;
        if(load)WriteReg(state_,{0,width,0},value);
        else if(!WriteMemory(Register(VmRegister::Edi)+state_.esBase,width,value))return false;
        const auto step=state_.flags.direction?0u-width:width;
        if(!store)SetRegister(VmRegister::Esi,Register(VmRegister::Esi)+step);
        if(!load)SetRegister(VmRegister::Edi,Register(VmRegister::Edi)+step);
        if(repeated)SetRegister(VmRegister::Ecx,Register(VmRegister::Ecx)-1);
        state_.pc=repeated && Register(VmRegister::Ecx)>0?instruction.pc:next;return true;
    }
    return Fault("Unsupported source opcode '"+instruction.mnemonic+"' at "+Hex(instruction.pc));
}

namespace {
struct VmSaveWriter {
    std::string bytes="F2VM";
    void U8(std::uint8_t value){bytes.push_back(static_cast<char>(value));}
    void U32(std::uint32_t value){for(int i=0;i<4;++i)U8(static_cast<std::uint8_t>(value>>(i*8)));}
    void U64(std::uint64_t value){for(int i=0;i<8;++i)U8(static_cast<std::uint8_t>(value>>(i*8)));}
    void Text(const std::string& value){U32(static_cast<std::uint32_t>(value.size()));bytes.append(value);}
    void Blob(const std::vector<std::uint8_t>& value){U32(static_cast<std::uint32_t>(value.size()));bytes.append(reinterpret_cast<const char*>(value.data()),value.size());}
};
struct VmSaveReader {
    std::string_view bytes;std::size_t cursor=0;bool valid=true;
    std::uint8_t U8(){if(cursor>=bytes.size()){valid=false;return 0;}return static_cast<std::uint8_t>(bytes[cursor++]);}
    bool Bool(){const auto value=U8();if(value>1)valid=false;return value!=0;}
    std::uint32_t U32(){std::uint32_t value=0;for(int i=0;i<4;++i)value|=static_cast<std::uint32_t>(U8())<<(i*8);return value;}
    std::uint64_t U64(){std::uint64_t value=0;for(int i=0;i<8;++i)value|=static_cast<std::uint64_t>(U8())<<(i*8);return value;}
    std::string Text(){const auto count=U32();if(!valid || count>1024*1024 || cursor+count>bytes.size()){valid=false;return {};}
        auto value=std::string(bytes.substr(cursor,count));cursor+=count;return value;}
    std::vector<std::uint8_t> Blob(){const auto count=U32();if(!valid || count>16*1024*1024 || cursor+count>bytes.size()){valid=false;return {};}
        const auto* first=reinterpret_cast<const std::uint8_t*>(bytes.data()+cursor);std::vector<std::uint8_t> value(first,first+count);cursor+=count;return value;}
};
}

std::string ScriptVm::Serialize() const {
    if(code_.empty())return {};
    const bool extended=!state_.wideRegisters.empty() || !state_.wideMemory.empty() || std::any_of(state_.fpu.progression.begin(),state_.fpu.progression.end(),[](bool value){return value;});
    VmSaveWriter writer;writer.U32(extended?3:2);writer.U64(programDigest_);writer.Text(variant_);
    for(const auto value:state_.registers)writer.U32(value);
    writer.U32(state_.pc);
    writer.U8(state_.flags.carry);writer.U8(state_.flags.parity);writer.U8(state_.flags.zero);
    writer.U8(state_.flags.sign);writer.U8(state_.flags.overflow);writer.U8(state_.flags.direction);writer.U8(state_.flags.validMask);
    writer.U32(static_cast<std::uint32_t>(state_.memory.size()));
    for(const auto& region:state_.memory){writer.U32(region.address);writer.Blob(region.bytes);writer.Blob(region.initialized);writer.U8(region.writable);}
    writer.U32(static_cast<std::uint32_t>(state_.returnAddresses.size()));for(const auto address:state_.returnAddresses)writer.U32(address);
    writer.U32(state_.stackBase);writer.U32(state_.stackSize);writer.U32(state_.dsBase);writer.U32(state_.esBase);writer.U32(state_.ssBase);
    writer.U8(state_.halted);writer.U8(state_.yielded);writer.U8(state_.faulted);
    writer.U32(state_.pendingCall.address);writer.U32(state_.pendingCall.callSite);writer.U32(state_.pendingCall.returnAddress);
    writer.U32(state_.faultPc);writer.Text(state_.fault);writer.U64(state_.executed);
    writer.U8(state_.fpu.depth);writer.U32(state_.fpu.controlWord);for(const auto value:state_.fpu.values)writer.U64(std::bit_cast<std::uint64_t>(value));
    if(extended){writer.U32(static_cast<std::uint32_t>(state_.wideRegisters.size()));
    for(const auto& [index,value]:state_.wideRegisters){writer.U32(index);writer.U64(static_cast<std::uint64_t>(value));}
    writer.U32(static_cast<std::uint32_t>(state_.wideMemory.size()));
    for(const auto& [address,cell]:state_.wideMemory){writer.U32(address);writer.U32(cell.width);writer.U64(static_cast<std::uint64_t>(cell.value));}
    for(bool value:state_.fpu.progression)writer.U8(value);}
    writer.U64(Hash(writer.bytes));return writer.bytes;
}
CommandResult ScriptVm::Deserialize(std::string_view bytes) {
    if(code_.empty())return {false,"Load source programs before restoring VM"};
    if(bytes.size()<24 || bytes.size()>40*1024*1024 || bytes.substr(0,4)!="F2VM")return {false,"Not an FD2 source VM snapshot"};
    VmSaveReader checksum{bytes.substr(bytes.size()-8)};const auto expected=checksum.U64();
    if(Hash(bytes.substr(0,bytes.size()-8))!=expected)return {false,"VM snapshot checksum mismatch"};
    VmSaveReader reader{bytes.substr(4,bytes.size()-12)};
    const auto version=reader.U32();if((version<1 || version>3) || reader.U64()!=programDigest_)return {false,"VM snapshot schema or program digest mismatch"};
    if(reader.Text()!=variant_)return {false,"VM snapshot source variant mismatch"};
    VmState candidate;
    for(auto& value:candidate.registers)value=reader.U32();candidate.pc=reader.U32();
    candidate.flags.carry=reader.Bool();candidate.flags.parity=reader.Bool();candidate.flags.zero=reader.Bool();
    candidate.flags.sign=reader.Bool();candidate.flags.overflow=reader.Bool();candidate.flags.direction=reader.Bool();candidate.flags.validMask=reader.U8();
    const auto regions=reader.U32();if(regions>256)return {false,"Excessive VM snapshot memory regions"};
    std::size_t totalMemory=0;
    for(std::uint32_t i=0;i<regions;++i) {
        VmMemoryRegion region;region.address=reader.U32();region.bytes=reader.Blob();region.initialized=reader.Blob();region.writable=reader.Bool();
        totalMemory+=region.bytes.size();
        if(region.bytes.empty() || region.bytes.size()!=region.initialized.size() || totalMemory>16*1024*1024 ||
            static_cast<std::uint64_t>(region.address)+region.bytes.size()>0x100000000ull ||
            std::any_of(region.initialized.begin(),region.initialized.end(),[](std::uint8_t byte){return byte>1;}))return {false,"Invalid VM snapshot memory region"};
        for(const auto& previous:candidate.memory) if(region.address<static_cast<std::uint64_t>(previous.address)+previous.bytes.size() && previous.address<static_cast<std::uint64_t>(region.address)+region.bytes.size())return {false,"Overlapping VM snapshot memory regions"};
        candidate.memory.push_back(std::move(region));
    }
    const auto returns=reader.U32();if(returns>16384)return {false,"Excessive VM call depth"};
    for(std::uint32_t i=0;i<returns;++i)candidate.returnAddresses.push_back(reader.U32());
    candidate.stackBase=reader.U32();candidate.stackSize=reader.U32();candidate.dsBase=reader.U32();candidate.esBase=reader.U32();candidate.ssBase=reader.U32();
    candidate.halted=reader.Bool();candidate.yielded=reader.Bool();candidate.faulted=reader.Bool();
    candidate.pendingCall.address=reader.U32();candidate.pendingCall.callSite=reader.U32();candidate.pendingCall.returnAddress=reader.U32();
    candidate.faultPc=reader.U32();candidate.fault=reader.Text();candidate.executed=reader.U64();
    if(version>=2){candidate.fpu.depth=reader.U8();const auto control=reader.U32();if(control>65535 || (control&0x3f)!=0x3f)return {false,"Invalid source FPU control word"};
        candidate.fpu.controlWord=static_cast<std::uint16_t>(control);for(auto& value:candidate.fpu.values)value=std::bit_cast<double>(reader.U64());
        if(candidate.fpu.depth>8 || std::any_of(candidate.fpu.values.begin(),candidate.fpu.values.end(),[](double value){return !std::isfinite(value);}))return {false,"Invalid source FPU stack"};}
    if(version>=3){
        const auto registers=reader.U32();if(registers>8)return {false,"Invalid extended register count"};
        for(unsigned i=0;i<registers;++i){const auto index=reader.U32();const auto value=std::bit_cast<Number>(reader.U64());
            if(index>=8 || !candidate.wideRegisters.emplace(index,value).second)return {false,"Invalid extended register"};}
        const auto cells=reader.U32();if(cells>1024*1024)return {false,"Excessive extended number cells"};
        for(unsigned i=0;i<cells;++i){const auto address=reader.U32(),width=reader.U32();const auto value=std::bit_cast<Number>(reader.U64());
            if((width!=1&&width!=2&&width!=4)||std::uint64_t(address)+width>0x100000000ull ||
                !candidate.wideMemory.emplace(address,VmState::WideCell{width,value}).second)return {false,"Invalid extended number cell"};}
        for(auto& value:candidate.fpu.progression)value=reader.Bool();
    }
    if(!reader.valid || reader.cursor!=reader.bytes.size() || candidate.flags.validMask>31 || candidate.stackSize>1024*1024 ||
        (!candidate.halted && !candidate.faulted && !code_.contains(candidate.pc)) ||
        (candidate.yielded && (candidate.halted || candidate.faulted || !code_.contains(candidate.pendingCall.callSite) || (!code_.contains(candidate.pendingCall.returnAddress) && !(candidate.pendingCall.returnAddress==ReturnSentinel && candidate.returnAddresses==std::vector<std::uint32_t>{ReturnSentinel} && Lower(Trim(code_.at(candidate.pendingCall.callSite).mnemonic))=="jmp")))))
        return {false,"Invalid or truncated VM snapshot state"};
    if(candidate.stackSize && std::none_of(candidate.memory.begin(),candidate.memory.end(),[&](const VmMemoryRegion& region){return region.address==candidate.stackBase && region.bytes.size()==candidate.stackSize && region.writable;}))
        return {false,"VM stack region is missing"};
    state_=std::move(candidate);activeHost_=nullptr;return {true,{}};
}

} // namespace fd2
