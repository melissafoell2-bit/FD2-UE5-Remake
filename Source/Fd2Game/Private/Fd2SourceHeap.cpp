#include "Fd2SourceHeap.h"
#include <algorithm>
#include <limits>

namespace fd2 {
namespace {
SourceHeapResult Yes(){return {true,{}};}
SourceHeapResult No(std::string text){return {false,std::move(text)};}
bool Contains(const SourceHeapRegion& region,std::uint32_t address,std::uint32_t length)
{return address>=region.address && std::uint64_t(address)+length<=std::uint64_t(region.address)+region.bytes.size();}
std::uint64_t Hash(std::string_view value)
{std::uint64_t h=1469598103934665603ull;for(unsigned char b:value){h^=b;h*=1099511628211ull;}return h;}
}
SourceHeapResult SourceHeap::Import(std::uint32_t control,std::vector<SourceHeapRegion> regions)
{
    std::sort(regions.begin(),regions.end(),[](const auto& a,const auto& b){return a.address<b.address;});
    std::uint64_t end=0,total=0;
    for(const auto& region:regions){
        if(region.bytes.empty() || region.bytes.size()!=region.known.size() || region.address<end ||
           std::uint64_t(region.address)+region.bytes.size()>0x100000000ull ||
           std::any_of(region.known.begin(),region.known.end(),[](auto byte){return byte>1;}))
            return No("Invalid source heap byte/known regions");
        end=std::uint64_t(region.address)+region.bytes.size();total+=region.bytes.size();
        if(total>16*1024*1024)return No("Source heap snapshot exceeds its bound");
    }
    if(control<8 || control>0xffffffd7u)return No("Invalid source allocator control address");
    SourceHeap candidate;candidate.control_=control;candidate.regions_=std::move(regions);
    std::vector<std::uint8_t> metadata;auto r=candidate.ReadBytes(control-8,0x30,metadata);if(!r.ok)return r;
    *this=std::move(candidate);return Yes();
}
SourceHeapResult SourceHeap::Read(std::uint32_t address,unsigned width,std::uint32_t& value)const
{
    if(width!=1 && width!=2 && width!=4)return No("Unsupported source heap scalar width");
    std::vector<std::uint8_t> bytes;auto r=ReadBytes(address,width,bytes);if(!r.ok)return r;
    value=0;for(unsigned i=0;i<width;++i)value|=std::uint32_t(bytes[i])<<(8*i);return Yes();
}
SourceHeapResult SourceHeap::ReadBytes(std::uint32_t address,std::uint32_t length,std::vector<std::uint8_t>& bytes)const
{
    bytes.clear();if(!length)return Yes();
    for(const auto& region:regions_)if(Contains(region,address,length)){
        const auto offset=address-region.address;
        for(std::uint32_t i=0;i<length;++i)if(!region.known[offset+i])
            return No("Unwritten source heap byte at "+std::to_string(address+i));
        bytes.assign(region.bytes.begin()+offset,region.bytes.begin()+offset+length);return Yes();
    }
    return No("Unmapped source heap span at "+std::to_string(address));
}
SourceHeapResult SourceHeap::Write(std::uint32_t address,unsigned width,std::uint32_t value)
{
    if(width!=1 && width!=2 && width!=4)return No("Unsupported source heap scalar width");
    std::array<std::uint8_t,4> bytes{};for(unsigned i=0;i<width;++i)bytes[i]=std::uint8_t(value>>(8*i));
    return WriteBytes(address,std::span(bytes).first(width));
}
SourceHeapResult SourceHeap::WriteBytes(std::uint32_t address,std::span<const std::uint8_t> bytes,
                                      std::span<const std::uint8_t> known)
{
    if(!known.empty() && (known.size()!=bytes.size() || std::any_of(known.begin(),known.end(),[](auto b){return b>1;})))
        return No("Invalid source write known mask");
    if(bytes.empty())return Yes();
    if(bytes.size()>std::numeric_limits<std::uint32_t>::max())return No("Source write exceeds address width");
    for(auto& region:regions_)if(Contains(region,address,static_cast<std::uint32_t>(bytes.size()))){
        const auto offset=address-region.address;
        std::copy(bytes.begin(),bytes.end(),region.bytes.begin()+offset);
        if(known.empty())std::fill_n(region.known.begin()+offset,bytes.size(),1);
        else std::copy(known.begin(),known.end(),region.known.begin()+offset);
        return Yes();
    }
    return No("Unmapped source heap write at "+std::to_string(address));
}
SourceHeapResult SourceHeap::CopyBytes(std::uint32_t destination,std::uint32_t source,std::uint32_t length)
{
    for(const auto& region:regions_)if(Contains(region,source,length)){
        const auto offset=source-region.address;
        const std::vector<std::uint8_t> bytes(region.bytes.begin()+offset,region.bytes.begin()+offset+length);
        const std::vector<std::uint8_t> known(region.known.begin()+offset,region.known.begin()+offset+length);
        return WriteBytes(destination,bytes,known);
    }
    return No("Unmapped source memcpy span at "+std::to_string(source));
}

// Source operations are transactional only on an unbound-memory failure; no
// partially evaluated native replacement may become a valid new save state.
SourceHeapResult SourceHeap::AllocateExisting(std::uint32_t length,std::uint32_t& pointer)
{SourceHeap candidate=*this;auto r=candidate.AllocateImpl(length,pointer);
 if(r.ok && length && !pointer)return No("Original malloc needs an uncaptured OS arena");
 if(r.ok)*this=std::move(candidate);return r;}
SourceHeapResult SourceHeap::TryAllocateExisting(std::uint32_t length,std::uint32_t& pointer)
{SourceHeap candidate=*this;auto r=candidate.AllocateImpl(length,pointer);if(r.ok)*this=std::move(candidate);return r;}
SourceHeapResult SourceHeap::Release(std::uint32_t pointer)
{SourceHeap candidate=*this;auto r=candidate.ReleaseImpl(pointer);if(r.ok)*this=std::move(candidate);return r;}

SourceHeapResult SourceHeap::AllocateImpl(std::uint32_t length,std::uint32_t& pointer)
{
    pointer=0;if(!length)return Yes();
    std::string error;
    auto get=[&](std::uint32_t at){std::uint32_t value=0;const auto r=Read(at,4,value);if(!r.ok && error.empty())error=r.message;return value;};
    auto put=[&](std::uint32_t at,std::uint32_t value){const auto r=Write(at,4,value);if(!r.ok && error.empty())error=r.message;};
    if(length>0xfffffff8u)return No("Original3AD08 request overflows before arena growth");
    const std::uint32_t wanted=std::max(12u,(length+7u)&~3u);
    const auto base=control_;std::uint32_t at=get(base+8),largest=get(base+12);
    if(wanted>get(base+16))return error.empty()?Yes():No(error);
    if(wanted<=largest){at=get(base+36);largest=0;}
    for(std::uint32_t count=0;count<100000 && error.empty();++count){
        const auto available=get(at);
        if(!error.empty())break;
        if(wanted<=available){
            const auto leftover=available-wanted,next=get(at+8),previous=get(at+4);
            put(base+12,largest);put(base+20,get(base+20)+1);
            if(leftover>=12){const auto split=at+wanted;
                put(base+8,split);put(split,leftover);put(at,wanted);
                put(split+4,previous);put(split+8,next);put(previous+8,split);put(next+4,split);
            }else{put(base+24,get(base+24)-1);put(previous+8,next);put(next+4,previous);put(base+8,previous);}
            put(at,get(at)|1u);if(!error.empty())return No(error);
            pointer=at+4;return Yes();
        }
        largest=std::max(largest,available);at=get(at+8);
        if(at==base+28){put(base+16,largest);return error.empty()?Yes():No(error);}
    }
    return No(error.empty()?"Source free-list traversal did not reach its sentinel":error);
}

SourceHeapResult SourceHeap::AdmitArena(SourceHeapRegion incoming)
{
    const auto address=incoming.address;
    if(!address || incoming.bytes.size()<40 || incoming.bytes.size()>0xfffffff0u)
        return No("Original3B02F requires a nonzero bounded DPMI result");
    const auto length=static_cast<std::uint32_t>(incoming.bytes.size());
    SourceHeap candidate;auto regions=regions_;regions.push_back(std::move(incoming));
    auto r=candidate.Import(control_,std::move(regions));if(!r.ok)return r;
    std::string error;
    auto get=[&](std::uint32_t at){std::uint32_t value=0;const auto got=candidate.Read(at,4,value);if(!got.ok && error.empty())error=got.message;return value;};
    auto put=[&](std::uint32_t at,std::uint32_t value){const auto wrote=candidate.Write(at,4,value);if(!wrote.ok && error.empty())error=wrote.message;};
    const auto base=control_;const auto headAddress=base-8,tailAddress=base-4;
    put(address,0);put(address+4,1);std::uint32_t header=address+8,size=length-16;
    std::uint32_t block=address,precedingBlock=0;
    const auto head=get(headAddress);
    if(head && head+get(head)==address){
        size+=8;put(head,get(head)+size);
    }else{
        if(size<24)return No("Original3B0BF rejects the short OS span");
        put(header,size);std::uint32_t next=head;unsigned traversed=0;
        while(next && next>=header && error.empty()){
            if(++traversed>100000)return No("Source arena list did not reach insertion point");
            next=get(next+8);
        }
        if(!next){
            put(header+8,0);const auto previous=get(tailAddress);put(header+4,previous);
            if(previous){put(previous+8,header);precedingBlock=previous+12;}
            else put(headAddress,header);
            put(tailAddress,header);
        }else{
            const auto previous=get(next+4);
            if(previous){precedingBlock=previous+12;put(previous+8,header);}
            else put(headAddress,header);
            put(header+4,previous);put(next+4,header);put(header+8,next);
            put(next+get(next)+4,header+12);
        }
        block=header+12;size-=12;
        if(block<=get(base+8) && size>get(base+12))put(base+12,size);
    }
    put(block+size,0xffffffffu);put(block+size+4,precedingBlock);put(block,size|1u);
    put(base+16,0xffffffffu);put(base+20,get(base+20)+1);
    if(!error.empty())return No(error);
    r=candidate.ReleaseImpl(block+4);if(!r.ok)return r;
    *this=std::move(candidate);return Yes();
}

SourceHeapResult SourceHeap::ReleaseImpl(std::uint32_t pointer)
{
    if(!pointer)return Yes();
    std::string error;
    auto get=[&](std::uint32_t at){std::uint32_t value=0;const auto r=Read(at,4,value);if(!r.ok && error.empty())error=r.message;return value;};
    auto put=[&](std::uint32_t at,std::uint32_t value){const auto r=Write(at,4,value);if(!r.ok && error.empty())error=r.message;};
    const auto base=control_;auto block=pointer-4,size=get(block);if(!error.empty())return No(error);
    if(!(size&1))return Yes(); //3ADCB: source double-free bit test
    size&=~1u;std::uint32_t cursor=block+size,merged=size;
    if(!(get(cursor)&1)){
        if(cursor==get(base+8))put(base+8,block);
        size+=get(cursor);put(block,size);const auto previous=get(cursor+4),next=get(cursor+8);
        put(previous+8,next);put(next+4,previous);put(base+24,get(base+24)-1);cursor=next;
        goto insert;
    }
    put(block,size);cursor=get(base+8);
    if(block<cursor){
        if(block>get(cursor+4))goto insert;
        cursor=get(base+36);if(block<cursor)goto insert;
    }else{
        cursor=get(cursor+8);if(block<cursor)goto insert;
        cursor=base+28;if(block>get(base+32))goto insert;
    }
    {
        const auto allocated=get(base+20),freeCount=get(base+24);
        if(freeCount==0xffffffffu)return No("Unbound source free-list division state");
        auto look=allocated/(freeCount+1);
        if(look<freeCount){
            const auto difference=allocated-freeCount;look*=2;if(difference<=freeCount)look=0;
            cursor=block+get(block);
            for(std::uint32_t count=0;count<100000 && error.empty();++count){
                auto word=get(cursor);if(!(word&1))goto insert;
                if(word==0xffffffffu)break;
                cursor+=word&~1u;if(--look==0)break;
            }
        }
        cursor=get(base+8);if(block<cursor)cursor=get(base+36);
        for(std::uint32_t count=0;count<100000 && error.empty();++count){
            if(block<cursor)goto insert;cursor=get(cursor+8);
        }
        return No(error.empty()?"Source insertion search did not reach its neighbor":error);
    }
insert:
    if(!error.empty())return No(error);
    {
        const auto previous=get(cursor+4);merged=get(block);
        if(previous+get(previous)==block){
            merged+=get(previous);put(previous,merged);
            if(block==get(base+8))put(base+8,previous);block=previous;
        }else{
            put(base+24,get(base+24)+1);put(block+8,cursor);put(block+4,previous);
            put(previous+8,block);put(cursor+4,block);
        }
        put(base+20,get(base+20)-1);
        if(block<get(base+8) && merged>get(base+12))put(base+12,merged);
        if(merged>get(base+16))put(base+16,merged);
    }
    return error.empty()?Yes():No(error);
}

SourceHeapResult SourceHeap::BeginInventory(std::span<const std::uint8_t> previous,
                                          std::span<const std::uint8_t> known,SourceInventoryBuffers& buffers)
{
    if(buffers.active || previous.size()!=64000 || known.size()!=64000)return No("15553 needs an inactive three-buffer call and a real320x200 source frame");
    SourceHeap candidate=*this;SourceInventoryBuffers next;
    for(auto& pointer:next.pointers){auto r=candidate.AllocateImpl(64000,pointer);if(!r.ok)return r;if(!pointer)return No("Original malloc needs an uncaptured OS arena");}
    const auto dataBase=control_-0x27b0;
    for(unsigned i=0;i<3;++i){auto r=candidate.Write(dataBase+0x3c5b+4*i,4,next.pointers[i]);if(!r.ok)return r;}
    for(unsigned i=1;i<3;++i){auto r=candidate.WriteBytes(next.pointers[i],previous,known);if(!r.ok)return r;}
    next.active=true;*this=std::move(candidate);buffers=next;return Yes();
}
SourceHeapResult SourceHeap::FinishInventoryFrame(const SourceInventoryBuffers& buffers,
                                                std::span<const std::uint8_t> frame,std::span<const std::uint8_t> known)
{
    if(!buffers.active || frame.size()!=64000 || known.size()!=64000)return No("15553 final frame has no active source buffers");
    SourceHeap candidate=*this;
    auto r=candidate.WriteBytes(buffers.pointers[2],frame,known);if(!r.ok)return r;
    r=candidate.InventoryTransition(buffers,0);if(!r.ok)return r;
    *this=std::move(candidate);return Yes();
}
SourceHeapResult SourceHeap::EndInventory(SourceInventoryBuffers& buffers)
{
    if(!buffers.active)return No("1907A inventory buffers are not active");
    SourceHeap candidate=*this;auto r=candidate.InventoryTransition(buffers,11);if(!r.ok)return r;
    for(const auto pointer:buffers.pointers){r=candidate.ReleaseImpl(pointer);if(!r.ok)return r;}
    *this=std::move(candidate);buffers.active=false;return Yes();
}
SourceHeapResult SourceHeap::InventoryTransition(const SourceInventoryBuffers& buffers,int phase)
{
    if(!buffers.active || phase<0 || phase>11)return No("15B51 phase outside its original0..11 caller");
    const auto destination=buffers.pointers[0],source=buffers.pointers[2];
    auto r=CopyBytes(destination,buffers.pointers[1],64000);if(!r.ok)return r;
    const int x=phase>=6?101-16*phase:5,width=86+std::min(0,x),skip=std::max(0,-x);
    for(int y=0;y<86;++y){r=CopyBytes(destination+0x8c0+std::max(0,x)+y*320,source+0x8c5+skip+y*320,width);if(!r.ok)return r;}
    if(phase<9){const int y0=phase<=2?7:55-16*phase,rows=86+std::min(0,y0),first=std::max(0,-y0);
        for(int y=0;y<rows;++y){r=CopyBytes(destination+92+(std::max(0,y0)+y)*320,source+0x91c+(first+y)*320,223);if(!r.ok)return r;}}
    if(phase<6){const int y0=94+16*phase,rows=std::min(102,200-y0);
        for(int y=0;y<rows;++y){r=CopyBytes(destination+5+(y0+y)*320,source+0x7585+y*320,310);if(!r.ok)return r;}}
    return Yes();
}
SourceHeapResult SourceHeap::ResolveSample(bool allowed,std::uint32_t bank,std::int32_t sub,
                                          std::uint32_t loops,unsigned channel,SourceSampleRead& result)const
{return ResolveSourceSample([this](auto address,auto length,auto& bytes){return ReadBytes(address,length,bytes);},allowed,bank,sub,loops,channel,result);}

SourceHeapResult ResolveSourceSample(const SourceHeapSpanReader& read,bool allowed,std::uint32_t bank,std::int32_t sub,
                                    std::uint32_t loops,unsigned channel,SourceSampleRead& result)
{
    result={};result.channel=channel;result.loops=loops;if(!allowed)return Yes();
    result.action=SourceSampleAction::StopOnly;if(sub==-1)return Yes();
    // x86 arithmetic wraps exactly; no file identity/length is substituted.
    const auto table=bank+6u+static_cast<std::uint32_t>(sub)*4u;
    auto scalar=[&](std::uint32_t at,std::uint32_t& value){std::vector<std::uint8_t> bytes;auto r=read(at,4,bytes);
        if(!r.ok)return r;if(bytes.size()!=4)return No("Source sample reader returned a truncated offset");
        value=0;for(unsigned i=0;i<4;++i)value|=std::uint32_t(bytes[i])<<(8*i);return Yes();};
    std::uint32_t start=0,end=0;auto r=scalar(table,start);if(!r.ok)return r;
    r=scalar(table+4, end);if(!r.ok)return r;
    result.address=bank+start;result.length=end-start;result.action=SourceSampleAction::ResetEmpty;
    //3EE58/3EE5C tests length, then3EE5E/3EE62 rejects a null buffer.
    // Both return after reset without asking the mixer to read sample bytes.
    if(!result.length || !result.address)return Yes();
    r=read(result.address,result.length,result.pcm);if(!r.ok)return r;
    if(result.pcm.size()!=result.length)return No("Source sample reader returned truncated PCM");
    result.action=SourceSampleAction::Start;return Yes();
}

std::string SourceHeap::Serialize()const
{
    std::string bytes="F2HP";
    auto put=[&](std::uint64_t value,unsigned width){for(unsigned i=0;i<width;++i)bytes.push_back(static_cast<char>(value>>(8*i)));};
    put(1,4);put(control_,4);put(regions_.size(),4);
    for(const auto& region:regions_){put(region.address,4);put(region.bytes.size(),4);
        bytes.append(reinterpret_cast<const char*>(region.bytes.data()),region.bytes.size());
        bytes.append(reinterpret_cast<const char*>(region.known.data()),region.known.size());}
    put(Hash(bytes),8);return bytes;
}
SourceHeapResult SourceHeap::Deserialize(std::string_view bytes)
{
    if(bytes.size()<24 || bytes.size()>34*1024*1024 || bytes.substr(0,4)!="F2HP")return No("Not a source heap snapshot; legacy saves require no implicit heap migration");
    std::size_t cursor=4;bool valid=true;
    auto get=[&](unsigned width){std::uint64_t value=0;if(cursor+width>bytes.size()){valid=false;return value;}
        for(unsigned i=0;i<width;++i)value|=std::uint64_t(static_cast<unsigned char>(bytes[cursor++]))<<(8*i);return value;};
    const auto version=get(4),control=get(4),count=get(4);if(version!=1 || count>256)return No("Unsupported source heap snapshot");
    std::vector<SourceHeapRegion> regions;
    for(std::uint64_t i=0;i<count && valid;++i){SourceHeapRegion region;region.address=static_cast<std::uint32_t>(get(4));const auto length=get(4);
        if(length>16*1024*1024 || cursor+2*length+8>bytes.size()){valid=false;break;}
        const auto* at=reinterpret_cast<const std::uint8_t*>(bytes.data()+cursor);
        region.bytes.assign(at,at+length);region.known.assign(at+length,at+2*length);cursor+=2*length;regions.push_back(std::move(region));}
    const auto expected=get(8);if(!valid || cursor!=bytes.size() || expected!=Hash(bytes.substr(0,bytes.size()-8)))return No("Truncated or altered source heap snapshot");
    return Import(static_cast<std::uint32_t>(control),std::move(regions));
}
} // namespace fd2
