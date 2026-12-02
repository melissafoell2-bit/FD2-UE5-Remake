// Included inside fd2 after the original operand decoder. Normal source execution
// never enters this path: only explicitly bound Easy progression numbers carry it.
bool ScriptVm::ReadProgressionNumber(std::uint32_t address,unsigned width,Number& value) {
    if(activeHost_ && activeHost_->ReadProgressionNumber(address,width,value))return true;
    const auto i=state_.wideMemory.find(address);
    if(i==state_.wideMemory.end() || i->second.width!=width)return false;
    value=i->second.value;return true;
}
bool ScriptVm::WriteProgressionNumber(std::uint32_t address,unsigned width,Number value) {
    if(!WriteMemory(address,width,static_cast<std::uint32_t>(value)))return false;
    if(activeHost_ && activeHost_->WriteProgressionNumber(address,width,value))return true;
    state_.wideMemory[address]={width,value};return true;
}
bool ScriptVm::StepProgression(VmHost&,bool& handled) {
    handled=false;
    const auto instruction=code_.find(state_.pc);if(instruction==code_.end())return true;
    const auto op=Lower(Trim(instruction->second.mnemonic));
    const auto args=Split(instruction->second.operands);const auto next=state_.pc+instruction->second.size;
    auto parse=[&](unsigned i,unsigned width,Operand& out){return i<args.size() && ParseOperand(args[i],state_,width,out);};
    auto extended=[&](const Operand& operand,Number& value){
        if(operand.kind==Operand::Kind::Memory)return ReadProgressionNumber(operand.address,operand.width,value);
        if(operand.kind==Operand::Kind::Register && !operand.reg.shift){const auto i=state_.wideRegisters.find(operand.reg.index);
            if(i!=state_.wideRegisters.end()){value=i->second;return true;}}
        return false;
    };
    auto read=[&](const Operand& operand,Number& value){
        if(extended(operand,value))return true;
        std::uint32_t raw=0;
        if(operand.kind==Operand::Kind::Immediate)raw=operand.value;
        else if(operand.kind==Operand::Kind::Register)raw=ReadReg(state_,operand.reg);
        else if(!ReadMemory(operand.address,operand.width,raw))return false;
        value=Signed(raw,operand.width);return true;
    };
    auto write=[&](const Operand& operand,Number value){
        if(operand.kind==Operand::Kind::Register){WriteReg(state_,operand.reg,static_cast<std::uint32_t>(value));
            if(!operand.reg.shift)state_.wideRegisters[operand.reg.index]=value;return true;}
        return operand.kind==Operand::Kind::Memory && WriteProgressionNumber(operand.address,operand.width,value);
    };
    auto reg=[&](VmRegister r,Number value){SetRegister(r,static_cast<std::uint32_t>(value));state_.wideRegisters[static_cast<unsigned>(r)]=value;};
    auto finish=[&](){handled=true;state_.pc=next;return true;};
    auto checked=[&](__int128_t value,Number& out){
        if(value<std::numeric_limits<Number>::min() || value>std::numeric_limits<Number>::max())return Fault("Easy numeric storage overflow");
        out=static_cast<Number>(value);return true;
    };
    auto flags=[&](Number result){state_.flags.zero=result==0;state_.flags.sign=result<0;
        state_.flags.parity=(std::popcount(static_cast<unsigned>(result)&255u)&1)==0;
        state_.flags.overflow=false;state_.flags.carry=false;state_.flags.validMask=AllFlags;};
    if(op=="mov" || op=="movzx" || op=="movsx") {
        Operand dst,src;Number value=0;
        if(!parse(0,4,dst)||!parse(1,dst.width,src)||!extended(src,value))return true;
        if(!write(dst,value))return false;return finish();
    }
    if(op=="xchg") {
        Operand a,b;Number av=0,bv=0;if(!parse(0,4,a)||!parse(1,a.width,b))return true;
        const bool aw=extended(a,av),bw=extended(b,bv);if(!aw&&!bw)return true;
        if(!read(a,av)||!read(b,bv)||!write(a,bv)||!write(b,av))return false;return finish();
    }
    if(op=="lea") {
        Operand dst,src;if(!parse(0,4,dst)||!parse(1,4,src)||src.kind!=Operand::Kind::Memory)return true;
        const auto l=args[1].find('['),r=args[1].find(']');if(l==std::string::npos||r==std::string::npos)return true;
        std::string expression;for(auto c:args[1].substr(l+1,r-l-1))if(!std::isspace(static_cast<unsigned char>(c)))expression+=c;
        __int128_t result=0;bool any=false,negative=false;std::size_t at=0;
        while(at<expression.size()) {
            if(expression[at]=='+'||expression[at]=='-'){negative=expression[at]=='-';++at;}
            const auto start=at;while(at<expression.size()&&expression[at]!='+'&&expression[at]!='-')++at;
            const auto term=expression.substr(start,at-start);const auto star=term.find('*');const auto token=term.substr(0,star);
            const auto rr=RegisterRef(token);Number value=0;std::uint32_t scale=1,raw=0;
            if(star!=std::string::npos&&!ParseNumber(term.substr(star+1),scale))return true;
            if(rr.index>=0){Operand operand;operand.kind=Operand::Kind::Register;operand.reg=rr;operand.width=rr.width;
                any|=extended(operand,value);if(!read(operand,value))return false;}
            else {if(!ParseNumber(token,raw))return true;value=Signed(raw,4);}
            result+=(negative?-1:1)*__int128_t(value)*scale;
        }
        if(!any)return true;Number value=0;if(!checked(result,value)||!write(dst,value))return false;return finish();
    }
    if(op=="push" || op=="pop") {
        Operand operand;if(!parse(0,4,operand))return true;const unsigned width=operand.width==2?2:4;Number value=0;
        if(op=="push") {if(!extended(operand,value))return true;if(!Push(static_cast<std::uint32_t>(value),width))return false;
            state_.wideMemory[Register(VmRegister::Esp)+state_.ssBase]={width,value};}
        else {const auto address=Register(VmRegister::Esp)+state_.ssBase;if(!ReadProgressionNumber(address,width,value))return true;
            std::uint32_t ignored=0;if(!Pop(ignored,width))return false;
            if(operand.kind==Operand::Kind::Memory&&!parse(0,width,operand))return false;if(!write(operand,value))return false;}
        return finish();
    }
    if(op=="pushad"||op=="pushal") {
        if(state_.wideRegisters.empty())return true;const auto wide=state_.wideRegisters;const auto original=state_.registers;
        for(unsigned i:{0u,1u,2u,3u,4u,5u,6u,7u}){if(!Push(original[i]))return false;
            if(const auto v=wide.find(i);v!=wide.end())state_.wideMemory[Register(VmRegister::Esp)+state_.ssBase]={4,v->second};}
        return finish();
    }
    if(op=="popad"||op=="popal") {
        bool any=false;for(unsigned i=0;i<8;++i)any|=state_.wideMemory.contains(Register(VmRegister::Esp)+state_.ssBase+i*4);
        if(!any)return true;
        for(unsigned i:{7u,6u,5u,4u,3u,2u,1u,0u}){if(i==4){SetRegister(VmRegister::Esp,Register(VmRegister::Esp)+4);continue;}
            Number value=0;const bool wide=ReadProgressionNumber(Register(VmRegister::Esp)+state_.ssBase,4,value);
            std::uint32_t raw=0;if(!Pop(raw))return false;SetRegister(static_cast<VmRegister>(i),raw);if(wide)state_.wideRegisters[i]=value;}
        return finish();
    }
    if(op=="cdq"||op=="cwd"||op=="cwde"||op=="cbw") {
        const auto i=state_.wideRegisters.find(0);if(i==state_.wideRegisters.end())return true;
        if(op=="cdq"||op=="cwd")reg(VmRegister::Edx,i->second<0?-1:0);
        return finish();
    }
    if(op=="add"||op=="sub"||op=="cmp"||op=="inc"||op=="dec"||op=="neg"||op=="not"||op=="xor"||op=="and"||op=="or"||op=="test") {
        Operand dst,src;if(!parse(0,4,dst))return true;Number a=0,b=1,value=0;
        const bool unary=op=="inc"||op=="dec"||op=="neg"||op=="not";
        const bool left=extended(dst,a);bool right=false;if(!unary){if(!parse(1,dst.width,src))return true;right=extended(src,b);}
        if(!left&&!right)return true;if(!read(dst,a)||(!unary&&!read(src,b)))return false;
        if(op=="add"||op=="inc"){if(!checked(__int128_t(a)+b,value))return false;}
        else if(op=="sub"||op=="dec"){if(!checked(__int128_t(a)-b,value))return false;}
        else if(op=="cmp")value=a==b?0:a<b?-1:1;
        else if(op=="neg"){if(!checked(-__int128_t(a),value))return false;}
        else if(op=="not")value=~a;
        else value=op=="xor"?a^b:op=="or"?a|b:a&b;
        const bool carry=state_.flags.carry;const auto carryValid=state_.flags.validMask&FlagC;
        if(op!="not") {flags(value);if(op=="cmp"||op=="sub")state_.flags.carry=std::uint64_t(a)<std::uint64_t(b);
            if(op=="inc"||op=="dec"){state_.flags.carry=carry;state_.flags.validMask=static_cast<std::uint8_t>((state_.flags.validMask&~FlagC)|carryValid);}}
        if(op!="cmp"&&op!="test"&&!write(dst,value))return false;return finish();
    }
    if(op=="imul"||op=="mul") {
        Operand dst,src,third;if(!parse(0,4,dst))return true;Number a=0,b=0,result=0;bool any=false;
        if(args.size()==1){Operand eax;eax.kind=Operand::Kind::Register;eax.reg={0,4,0};eax.width=4;
            any=extended(eax,a);any|=extended(dst,b);if(!any)return true;if(!read(eax,a)||!read(dst,b))return false;}
        else if(args.size()==2){if(!parse(1,dst.width,src))return true;any=extended(dst,a);any|=extended(src,b);
            if(!any)return true;if(!read(dst,a)||!read(src,b))return false;}
        else if(args.size()==3){if(!parse(1,dst.width,src)||!parse(2,dst.width,third))return true;
            any=extended(src,a);any|=extended(third,b);if(!any)return true;if(!read(src,a)||!read(third,b))return false;}
        else return true;
        if(!checked(__int128_t(a)*b,result))return false;
        if(args.size()==1){reg(VmRegister::Eax,result);reg(VmRegister::Edx,result<0?-1:0);}else if(!write(dst,result))return false;
        state_.flags.carry=state_.flags.overflow=false;state_.flags.validMask=FlagC|FlagO;return finish();
    }
    if(op=="idiv"||op=="div") {
        Operand src;if(!parse(0,4,src))return true;Number divisor=0,numerator=0;bool any=extended(src,divisor);
        const auto eax=state_.wideRegisters.find(0);any|=eax!=state_.wideRegisters.end();if(!any)return true;
        if(!read(src,divisor))return false;if(!divisor)return Fault("Easy numerical division by zero");
        if(eax!=state_.wideRegisters.end())numerator=eax->second;
        else numerator=static_cast<Number>((std::uint64_t(Register(VmRegister::Edx))<<32)|Register(VmRegister::Eax));
        Number q=0;if(!checked(__int128_t(numerator)/divisor,q))return false;
        reg(VmRegister::Eax,q);reg(VmRegister::Edx,numerator%divisor);state_.flags.validMask=0;return finish();
    }
    if(op=="shl"||op=="sal"||op=="shr"||op=="sar") {
        Operand dst,count;Number value=0,amount=0;if(!parse(0,4,dst)||!parse(1,1,count)||!extended(dst,value))return true;
        if(!read(count,amount))return false;amount&=63;if(!amount)return finish();
        if(op=="shl"||op=="sal"){if(!checked(__int128_t(value)*(__int128_t(1)<<amount),value))return false;}
        else if(op=="shr")value=static_cast<Number>(std::uint64_t(value)>>amount);else value>>=amount;
        flags(value);if(!write(dst,value))return false;return finish();
    }
    return true;
}
