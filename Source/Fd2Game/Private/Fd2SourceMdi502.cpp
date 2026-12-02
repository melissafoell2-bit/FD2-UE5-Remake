#include "Fd2SourceMdi502.h"
#include <algorithm>
#include <array>
#include <bit>
#include <limits>
#include <sstream>

namespace fd2 { namespace {
enum class R { AX,CX,DX,BX,SP,BP,SI,DI,ES,CS,SS,DS,AL,CL,DL,BL,AH,CH,DH,BH,None };
enum class K { None,Reg,Imm,Mem };
struct Operand {K kind=K::None;unsigned width=0;R reg=R::None,base=R::None,index=R::None;std::int32_t immediate=0;};
enum class Op;
struct Instruction {std::uint16_t pc,next;Op op;Operand a,b;};
#include "Fd2SourceMdi502Programs.inl"
struct Value {std::uint32_t bits=0,known=0;};
constexpr unsigned Mask(unsigned width){return width==1?255u:width==2?65535u:0xffffffffu;}
class Machine {
    const SourceMdi502Config& config;const SourceDriverMemory& memory;const SourceMdi502Ports& ports;SourceMdi502Stats& stats;
    std::array<Value,12> regs;std::array<std::uint8_t,65536> stack{},stackKnown{};
    std::uint16_t ip=0x3ed8;bool good=true,halted=false;std::string error;
    bool carry=false,zero=false,sign=false,overflow=false,parity=false;unsigned flagKnown=0;
    static constexpr unsigned C=1,Z=2,S=4,O=8,P=16;
    void Fault(const char* text,std::uint32_t address=0){if(!good)return;std::ostringstream s;s<<text<<" at MDI0x"<<std::hex<<ip;if(address)s<<" address0x"<<address;error=s.str();good=false;}
    Value Get(R r){const auto i=unsigned(r);if(i<12)return regs[i];if(i<16){auto x=regs[i-12];return {x.bits&255,x.known&255};}if(i<20){auto x=regs[i-16];return {(x.bits>>8)&255,(x.known>>8)&255};}return {0,0xffff};}
    void Set(R r,Value v){const auto i=unsigned(r);if(i<12){regs[i]={v.bits&65535,v.known&65535};return;}const bool high=i>=16;const auto at=i-(high?16:12);const unsigned shift=high?8u:0u,mask=255u<<shift;regs[at].bits=(regs[at].bits&~mask)|((v.bits&255)<<shift);regs[at].known=(regs[at].known&~mask)|((v.known&255)<<shift);}
    void Set(R r,unsigned v){Set(r,{v,65535});}
    unsigned Need(Value v,unsigned width){if((v.known&Mask(width))!=Mask(width))Fault("Original502 consumes an unknown value");return v.bits&Mask(width);}
    Value ReadMemory(unsigned a,unsigned n){if(!good)return {};++stats.reads;
        const auto begin=0xe0000u,end=0xf0000u;if(a>=begin&&std::uint64_t(a)+n<=end){Value v;for(unsigned i=0;i<n;++i){v.bits|=unsigned(stack[a-begin+i])<<(8*i);if(stackKnown[a-begin+i])v.known|=255u<<(8*i);}return v;}
        unsigned v=0;if(!memory.read(a,n,v)){Fault("Original502 reads unknown physical memory",a);return {};}
        return {v&Mask(n),Mask(n)};
    }
    void WriteMemory(unsigned a,unsigned n,Value v){if(!good)return;++stats.writes;
        const auto begin=0xe0000u,end=0xf0000u;if(a>=begin&&std::uint64_t(a)+n<=end){for(unsigned i=0;i<n;++i){stack[a-begin+i]=v.bits>>(8*i);stackKnown[a-begin+i]=((v.known>>(8*i))&255)==255;}return;}
        if((v.known&Mask(n))!=Mask(n)){Fault("Original502 would expose an unknown delay-read byte",a);return;}
        if(!memory.write(a,n,v.bits&Mask(n)))Fault("Original502 writes unowned physical memory",a);
    }
    unsigned Address(const Operand&o){R segment=o.reg;
        if(segment==R::None)segment=(o.base==R::BP||o.index==R::BP)?R::SS:R::DS;
        const auto off=std::uint16_t(Need(Get(o.base),2)+Need(Get(o.index),2)+o.immediate);
        return (Need(Get(segment),2)<<4)+off;
    }
    Value Read(const Operand&o){if(o.kind==K::Reg)return Get(o.reg);if(o.kind==K::Imm)return {unsigned(o.immediate)&Mask(o.width),Mask(o.width)};if(o.kind==K::Mem)return ReadMemory(Address(o),o.width);Fault("Original502 operand is absent");return {};}
    void Write(const Operand&o,Value v){v.bits&=Mask(o.width);v.known&=Mask(o.width);if(o.kind==K::Reg)Set(o.reg,v);else if(o.kind==K::Mem)WriteMemory(Address(o),o.width,v);else Fault("Original502 destination is invalid");}
    void Push(Value v){const auto sp=std::uint16_t(Need(Get(R::SP),2)-2);Set(R::SP,sp);WriteMemory((Need(Get(R::SS),2)<<4)+sp,2,v);}
    Value Pop(){const auto sp=Need(Get(R::SP),2);auto v=ReadMemory((Need(Get(R::SS),2)<<4)+sp,2);Set(R::SP,std::uint16_t(sp+2));return v;}
    void ResultFlags(unsigned value,unsigned width){value&=Mask(width);zero=value==0;sign=(value&(1u<<(width*8-1)))!=0;parity=(std::popcount(value&255u)&1)==0;flagKnown|=Z|S|P;}
    Value Arithmetic(Op op,Value av,Value bv,unsigned n){const auto mask=Mask(n),signBit=1u<<(n*8-1);unsigned a=av.bits&mask,b=bv.bits&mask,result=0;
        if((av.known&bv.known&mask)!=mask){flagKnown=0;return {};}
        const bool subtract=op==Op::Sub||op==Op::Cmp||op==Op::Sbb||op==Op::Dec;
        unsigned extra=0;if(op==Op::Adc||op==Op::Sbb){if(!(flagKnown&C)){Fault("Original502 arithmetic requires unknown carry");return {};}extra=carry;}
        const auto amount=std::uint64_t(b)+extra;result=subtract?a-unsigned(amount):a+unsigned(amount);
        carry=subtract?std::uint64_t(a)<amount:std::uint64_t(a)+amount>mask;
        overflow=subtract?((a^b)&(a^result)&signBit)!=0:((~(a^b))&(a^result)&signBit)!=0;
        flagKnown=C|O;ResultFlags(result,n);return {result&mask,mask};
    }
    bool Test(unsigned needed,bool value){if((flagKnown&needed)!=needed)Fault("Original502 branches on unknown flags");return value;}
    void Step(const Instruction&i){const auto next=i.next;bool jumped=false;auto a=Value{},b=Value{},v=Value{};
        switch(i.op){
        case Op::Mov:Write(i.a,Read(i.b));break;
        case Op::Push:Push(Read(i.a));break;
        case Op::Pop:Write(i.a,Pop());break;
        case Op::Call:Push({next,65535});ip=Need(Read(i.a),2);jumped=true;break;
        case Op::Ret:{auto at=Need(Pop(),2);if(at==0xffff)halted=true;else{ip=at;jumped=true;}break;}
        case Op::Lds:{auto at=Address(i.b);Write(i.a,ReadMemory(at,2));Set(R::DS,ReadMemory(at+2,2));break;}
        case Op::Cbw:{a=Get(R::AL);Set(R::AX,(a.known&255)==255?Value{unsigned(std::uint16_t(std::int16_t(std::int8_t(a.bits)))),65535}:Value{});break;}
        case Op::Xlatb:{const auto at=(Need(Get(R::DS),2)<<4)+std::uint16_t(Need(Get(R::BX),2)+Need(Get(R::AL),1));Set(R::AL,ReadMemory(at,1));break;}
        case Op::Not:a=Read(i.a);Write(i.a,{~a.bits,a.known});break;
        case Op::Add:case Op::Adc:case Op::Sub:case Op::Sbb:case Op::Cmp:
            v=Arithmetic(i.op,Read(i.a),Read(i.b),i.a.width);if(i.op!=Op::Cmp)Write(i.a,v);break;
        case Op::Inc:case Op::Dec:{const auto old=carry;const auto known=flagKnown&C;v=Arithmetic(i.op,Read(i.a),{1,Mask(i.a.width)},i.a.width);carry=old;flagKnown=(flagKnown&~C)|known;Write(i.a,v);break;}
        case Op::And:case Op::Or:case Op::Test:{a=Read(i.a);b=Read(i.b);const auto mask=Mask(i.a.width);const bool both=i.op!=Op::Or;
            v.bits=both?(a.bits&b.bits):(a.bits|b.bits);v.known=(a.known&b.known)|(both?((a.known&~a.bits)|(b.known&~b.bits)):((a.known&a.bits)|(b.known&b.bits)));v.known&=mask;
            carry=overflow=false;flagKnown=C|O;if(v.known==mask)ResultFlags(v.bits,i.a.width);if(i.op!=Op::Test)Write(i.a,v);break;}
        case Op::Shl:case Op::Shr:case Op::Sar:case Op::Rcl:{a=Read(i.a);const auto count=Need(Read(i.b),i.b.width)&31u;if(!count)break;const auto mask=Mask(i.a.width),bits=i.a.width*8;
            if((a.known&mask)!=mask){Write(i.a,{});flagKnown=0;break;}
            unsigned x=a.bits&mask;const auto original=x;for(unsigned n=0;n<count;++n){const auto before=carry;
                if(i.op==Op::Shl||i.op==Op::Rcl){if(i.op==Op::Rcl&&!(flagKnown&C)){Fault("Original502 RCL requires unknown carry");break;}carry=(x&(1u<<(bits-1)))!=0;x=((x<<1)|(i.op==Op::Rcl?unsigned(before):0u))&mask;}
                else{carry=x&1u;x=(x>>1)|(i.op==Op::Sar?(x&(1u<<(bits-1))):0u);}flagKnown|=C;}
            if(i.op!=Op::Rcl)ResultFlags(x,i.a.width);if(count==1){overflow=i.op==Op::Shr?(original&(1u<<(bits-1)))!=0:i.op==Op::Sar?false:((x>>(bits-1))&1)!=carry;flagKnown|=O;}else flagKnown&=~O;
            Write(i.a,{x,mask});break;}
        case Op::Mul:case Op::Imul:{const auto n=i.a.width;const auto operand=Need(Read(i.a),n),left=Need(Get(n==1?R::AL:R::AX),n);std::uint32_t result;
            if(i.op==Op::Imul)result=std::uint32_t(std::int32_t(std::int16_t(left))*std::int32_t(std::int16_t(operand)));
            else result=left*operand;Set(R::AX,result);if(n==2)Set(R::DX,result>>16);
            carry=overflow=n==1?(result>>8)!=0:i.op==Op::Imul?std::int32_t(result)!=std::int16_t(result):(result>>16)!=0;flagKnown=C|O;break;}
        case Op::Div:{const auto n=i.a.width,divisor=Need(Read(i.a),n);if(!divisor){Fault("Original502 division by zero");break;}
            const auto dividend=n==1?Need(Get(R::AX),2):(Need(Get(R::DX),2)<<16)|Need(Get(R::AX),2);const auto quotient=dividend/divisor,remainder=dividend%divisor;
            if(quotient>Mask(n)){Fault("Original502 division overflow");break;}if(n==1){Set(R::AL,quotient);Set(R::AH,remainder);}else{Set(R::AX,quotient);Set(R::DX,remainder);}flagKnown=0;break;}
        case Op::In:{const auto port=Need(Read(i.b),2);if(!good)break;if(ip!=0x2aea&&ip!=0x2af6){Fault("Original502 has an unbound device read");break;}
            if(!ports.delayRead||!ports.delayRead(std::uint16_t(port))){Fault("Original502 I/O delay has no owner");break;}++stats.delayReads;Write(i.a,{});break;}
        case Op::Out:{const auto port=Need(Read(i.a),2),value=Need(Read(i.b),1);if(!good)break;
            if(!ports.write||!ports.write(std::uint16_t(port),std::uint8_t(value))){Fault("Original502 OPL port write has no owner");break;}++stats.portWrites;break;}
        case Op::Loop:{const auto cx=std::uint16_t(Need(Get(R::CX),2)-1);Set(R::CX,cx);if(cx){ip=Need(Read(i.a),2);jumped=true;}break;}
        case Op::Jmp:case Op::Ja:case Op::Jae:case Op::Jb:case Op::Jbe:case Op::Je:case Op::Jne:case Op::Jg:case Op::Jge:case Op::Jl:case Op::Js:case Op::Jcxz:{bool take=false;
            switch(i.op){case Op::Jmp:take=true;break;case Op::Ja:take=Test(C|Z,!carry&&!zero);break;case Op::Jae:take=Test(C,!carry);break;
            case Op::Jb:take=Test(C,carry);break;case Op::Jbe:take=Test(C|Z,carry||zero);break;case Op::Je:take=Test(Z,zero);break;case Op::Jne:take=Test(Z,!zero);break;
            case Op::Jg:take=Test(Z|S|O,!zero&&sign==overflow);break;case Op::Jge:take=Test(S|O,sign==overflow);break;case Op::Jl:take=Test(S|O,sign!=overflow);break;
            case Op::Js:take=Test(S,sign);break;case Op::Jcxz:take=Need(Get(R::CX),2)==0;break;default:break;}
            if(take){ip=Need(Read(i.a),2);jumped=true;}break;}
        }
        if(!jumped)ip=next;
    }
public:
    Machine(const SourceMdi502Config&c,const SourceDriverMemory&m,const SourceMdi502Ports&p,SourceMdi502Stats&s):config(c),memory(m),ports(p),stats(s){for(auto&r:regs)r={0,65535};}
    CommandResult Run(const SourceDriverCommand&command,SourceDriverReply&reply){
        if(!memory.read||!memory.write||config.address%16||config.length!=16541||command.function!=0x502||!command.hasInput||command.hasOutput)
            return {false,"Original MDI502 requires its current allocation and exact3C85B input command"};
        const auto descriptor=Need(ReadMemory(command.driver+8,4),4);if(!good)return {false,error};if(descriptor!=config.address)return {false,"Original502 descriptor does not own its current MDI allocation"};
        const auto id=Need(ReadMemory(config.address+0x32,2),2),busy=Need(ReadMemory(config.address+0x30,2),2);if(!good)return {false,error};
        if(busy){reply.eax=0x502;reply.output={0x502,std::uint16_t(id),command.input[2],command.input[3],command.input[4],command.input[5]};return {true,{}};}
        WriteMemory(config.address+0x30,2,{std::uint16_t(busy+1),65535});
        std::array<std::uint16_t,6> incoming={0x502,std::uint16_t(id),command.input[2],command.input[3],command.input[4],command.input[5]};
        for(unsigned i=0;i<6;++i)WriteMemory(config.address+0x126+2*i,2,{incoming[i],65535});WriteMemory(config.address+0x126,2,{65535,65535});
        Set(R::AX,2);Set(R::BX,4);Set(R::CX,command.input[2]);Set(R::DX,command.input[3]);Set(R::SI,0x118);Set(R::DI,command.input[5]);
        Set(R::CS,config.address>>4);Set(R::DS,config.address>>4);Set(R::ES,config.address>>4);Set(R::SS,0xe000);Set(R::SP,0xff00);Push({0xffff,65535});
        for(unsigned count=0;good&&!halted&&count<1000000;++count){const auto i=std::lower_bound(std::begin(Program),std::end(Program),ip,[](const Instruction&i,unsigned pc){return i.pc<pc;});
            if(i==std::end(Program)||i->pc!=ip){Fault("Original502 reaches an unbound instruction");break;}++stats.instructions;Step(*i);}
        if(!good)return {false,error};if(!halted)return {false,"Original502 exceeded its finite instruction boundary"};
        for(unsigned i=0;i<6;++i)reply.output[i]=Need(ReadMemory(config.address+0x126+i*2,2),2);
        WriteMemory(config.address+0x30,2,{std::uint16_t(Need(ReadMemory(config.address+0x30,2),2)-1),65535});
        reply.eax=std::uint32_t(std::int32_t(std::int16_t(reply.output[0])));return {good,error};
    }
};
}}
namespace fd2 {
CommandResult ExecuteSourceMdi502(const SourceMdi502Config&c,const SourceDriverMemory&m,const SourceMdi502Ports&p,
                                 const SourceDriverCommand&command,SourceDriverReply&reply,SourceMdi502Stats&s)
{return Machine(c,m,p,s).Run(command,reply);}
}
