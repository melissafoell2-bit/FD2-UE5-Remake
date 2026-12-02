#include "Fd2SourceMdi503.h"
#include <algorithm>
#include <sstream>

namespace fd2 {
namespace {
class Mdi {
    const SourceMdi503Config& config;const SourceDriverMemory& memory;std::span<const std::uint8_t> file;
    SourceMdi503Stats& stats;bool good=true;std::string error;std::uint32_t filePosition=0;
    void Fault(const char* why,std::uint32_t address){if(!good)return;std::ostringstream s;s<<why<<" at0x"<<std::hex<<address;error=s.str();good=false;}
    std::uint32_t Read(std::uint32_t a,unsigned n){std::uint32_t v=0;if(good){++stats.reads;if(!memory.read(a,n,v))Fault("Original MDI reads unknown memory",a);}return v;}
    void Write(std::uint32_t a,unsigned n,std::uint32_t v){if(good){++stats.writes;if(!memory.write(a,n,v))Fault("Original MDI writes unowned memory",a);}}
    std::uint16_t W(std::uint32_t off){return static_cast<std::uint16_t>(Read(config.address+off,2));}
    std::uint8_t B(std::uint32_t off){return static_cast<std::uint8_t>(Read(config.address+off,1));}
    void W(std::uint32_t off,std::uint16_t v){Write(config.address+off,2,v);}
    void B(std::uint32_t off,std::uint8_t v){Write(config.address+off,1,v);}
    std::uint32_t Far(std::uint32_t off){const auto lo=W(off),seg=W(off+2);return (std::uint32_t(seg)<<4)+lo;}
    void FileRead(std::uint32_t address,std::uint16_t requested){
        // Original21/3F may return fewer bytes at EOF; untouched tail bytes
        // retain the original buffer's provenance and never become zero.
        ++stats.fileReads;const auto n=filePosition<file.size()?std::min<std::size_t>(requested,file.size()-filePosition):0;
        for(std::size_t i=0;i<n&&good;++i)Write(address+static_cast<std::uint32_t>(i),1,file[filePosition+i]);
        filePosition+=static_cast<std::uint32_t>(n);stats.fileBytes+=n;
    }
    std::uint16_t Find(std::uint16_t timbre){ // original2CA6
        for(std::uint16_t i=0;i<0xc0&&good;++i)if((B(0x133b+i)&0x80)&&B(0x11bb+i)==(timbre>>8)&&B(0x127b+i)==(timbre&255))return i;
        return 0xffff;
    }
    std::uint16_t Missing(){ // original2D8B(0,0)
        auto descriptor=Far(0x59c);const auto segment=static_cast<std::uint16_t>(Read(descriptor+2,2));
        if(!segment)return 0xffff;auto pointer=(std::uint32_t(segment)<<4)+Read(descriptor,2);
        if(Read(pointer,2)!=0x4954||Read(pointer+2,2)!=0x424d)return 0xffff;
        auto remaining=static_cast<std::uint16_t>(Read(pointer+8,2));auto offset=static_cast<std::uint16_t>(Read(descriptor,2)+10);
        // This preserves the original16-bit offset and count wrap, including
        // the do/while behavior for a literal zero count.
        do{auto timbre=static_cast<std::uint16_t>(Read((std::uint32_t(segment)<<4)+offset,2));
           if(Find(timbre)==0xffff)return timbre;offset=static_cast<std::uint16_t>(offset+2);--remaining;
        }while(good&&remaining);
        return 0xffff;
    }
    void Evict(){
        // All15 original FORM resources need35 slots/490 bytes. No accepted
        // continuous trace reaches2DE3 or its3127 active-voice release. Those
        // hardware/history side effects must be bound before this branch runs.
        Fault("Original MDI cache eviction requires unbound2DE3/3127 history",config.address+0x1401);
    }
    void Install(std::uint16_t timbre){ // original2F15(0,bank,instrument,CS:05A2)
        auto slot=Find(timbre);
        if(slot==0xffff){
            for(unsigned attempts=0;good;++attempts){
                if(attempts>192){Fault("Original MDI cache cannot admit its requested patch",config.address+0x1401);return;}
                slot=0;while(slot<192&&good&&(B(0x133b+slot)&0x80))++slot;
                const auto length=W(0x5a2),used=W(0x1401);const auto sum=static_cast<std::uint16_t>(length+used);
                if(slot<192&&sum<=W(0x13ff)){
                    W(0x1401,sum);B(0x127b+slot,static_cast<std::uint8_t>(timbre));B(0x11bb+slot,static_cast<std::uint8_t>(timbre>>8));B(0x133b+slot,0x80);
                    const auto lo=W(0xd37),hi=W(0xd39);W(0xd37,static_cast<std::uint16_t>(lo+1));W(0xd39,static_cast<std::uint16_t>(hi+(lo==0xffff)));
                    W(0xd3b+slot*2,lo);W(0xebb+slot*2,hi);W(0x103b+slot*2,used);
                    const auto dest=Far(0x13fb)+used;for(unsigned i=0;i<length&&good;++i)Write(dest+i,1,Read(config.address+0x5a2+i,1));break;
                }
                Evict();
            }
        }
        for(unsigned i=0;i<16&&good;++i)if(B(0x19a9+i)==(timbre&255)&&B(0x1999+i)==(timbre>>8))B(0x1989+i,static_cast<std::uint8_t>(slot));
    }
public:
    Mdi(const SourceMdi503Config& c,const SourceDriverMemory& m,std::span<const std::uint8_t> f,SourceMdi503Stats&s):config(c),memory(m),file(f),stats(s){}
    CommandResult Run(const SourceDriverCommand& command,SourceDriverReply& reply){
        if(!memory.read||!memory.write||config.address%16||config.length!=16541||file.empty()||command.function!=0x503||command.hasInput||!command.hasOutput)
            return {false,"Original SBPRO2.MDI503 requires its current initialized allocation and exact3C85B command"};
        const auto descriptor=Read(command.driver+8,4);if(!good)return {false,error};
        if(descriptor!=config.address)return {false,"Original3C85B driver descriptor does not identify the admitted MDI allocation"};
        const auto id=static_cast<std::uint16_t>(Read(descriptor+0x32,2)),busy=W(0x30);if(!good)return {false,error};
        if(busy){reply.output={0x503,id,0,0,0,0};reply.eax=0x503;return {true,{}};}
        W(0x30,static_cast<std::uint16_t>(busy+1));for(unsigned i=0;i<6;++i)W(0x126+i*2,i==0?0x503:i==1?id:0);W(0x126,0xffff);
        W(0x59c,0x598);W(0x59e,static_cast<std::uint16_t>(config.address>>4));W(0x598,0x370);W(0x59a,static_cast<std::uint16_t>(config.address>>4));
        bool complete=false;
        for(unsigned attempt=0;good&&attempt<65536;++attempt){
            const auto missing=Missing();if(!good)break;
            if(missing==0xffff){W(0x126,1);complete=true;break;}
            ++stats.cacheMisses;W(0x128,missing);const auto handle=W(0x5a0);
            if(handle==0xffff){W(0x126,0);complete=true;break;}
            if(handle!=5){Fault("Original MDI SAMPLE.OPL DOS handle is unbound",config.address+0x5a0);break;}
            filePosition=0;++stats.seeks;bool found=false;
            // Original scans6-byte records until bankFF or the exact timbre.
            for(std::size_t records=0;good&&records<=file.size()/6+1;++records){
                FileRead(config.address+0x3a,6);if(!good)break;
                if(B(0x3b)==255){W(0x126,0);complete=true;break;}
                if(W(0x3a)==missing){found=true;break;}
                if(records==file.size()/6+1)Fault("Original SAMPLE.OPL directory has no source terminator",config.address+0x3a);
            }
            if(!good||complete)break;if(!found){Fault("Original SAMPLE.OPL lookup did not return a patch",config.address+0x3a);break;}
            filePosition=(std::uint32_t(W(0x3e))<<16)|W(0x3c);++stats.seeks;
            FileRead(config.address+0x5a2,0x200);Install(missing);
        }
        if(!good)return {false,error};if(!complete)return {false,"Original MDI503 did not reach its source return"};
        for(unsigned i=0;i<6;++i)reply.output[i]=W(0x126+i*2);W(0x30,static_cast<std::uint16_t>(W(0x30)-1));
        reply.eax=static_cast<std::uint32_t>(static_cast<std::int32_t>(static_cast<std::int16_t>(reply.output[0])));return {good,error};
    }
};
}
CommandResult ExecuteSourceMdi503(const SourceMdi503Config& config,const SourceDriverMemory& memory,std::span<const std::uint8_t> file,
                                const SourceDriverCommand& command,SourceDriverReply& reply,SourceMdi503Stats& stats)
{return Mdi(config,memory,file,stats).Run(command,reply);}
}
