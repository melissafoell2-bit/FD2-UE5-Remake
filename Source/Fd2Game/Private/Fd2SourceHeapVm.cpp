#include "Fd2SourceHeapVm.h"
#include <algorithm>
#include <limits>

namespace fd2 {
namespace {
SourceHeapResult Yes(){return {true,{}};}
SourceHeapResult No(std::string text){return {false,std::move(text)};}
struct Descriptor {
    std::uint32_t control=0;
    std::string origin;
    std::vector<std::pair<std::uint32_t,std::uint32_t>> regions;
    std::vector<SourceHeapAllocation> allocations;
    std::vector<std::pair<SourceHeapRole,std::uint32_t>> roles;
};
const VmMemoryRegion* Region(const ScriptVm& vm,std::uint32_t address,std::uint32_t length)
{
    for(const auto& region:vm.State().memory)
        if(address>=region.address && std::uint64_t(address)+length<=std::uint64_t(region.address)+region.bytes.size())return &region;
    return nullptr;
}
std::vector<std::uint8_t> Encode(const Descriptor& descriptor)
{
    std::vector<std::uint8_t> out={'F','2','H','V'};
    auto put=[&](std::uint32_t value){for(unsigned i=0;i<4;++i)out.push_back(static_cast<std::uint8_t>(value>>(8*i)));};
    put(2);put(descriptor.control);put(static_cast<std::uint32_t>(descriptor.regions.size()));
    put(static_cast<std::uint32_t>(descriptor.allocations.size()));put(static_cast<std::uint32_t>(descriptor.origin.size()));put(static_cast<std::uint32_t>(descriptor.roles.size()));
    out.insert(out.end(),descriptor.origin.begin(),descriptor.origin.end());
    for(const auto& [address,length]:descriptor.regions){put(address);put(length);}
    for(const auto& value:descriptor.allocations){put(value.address);put(value.length);put(static_cast<std::uint32_t>(value.kind));put(value.archive);put(static_cast<std::uint32_t>(value.chunk));}
    for(const auto& [role,address]:descriptor.roles){put(static_cast<std::uint32_t>(role));put(address);}
    return out;
}
SourceHeapResult ReadDescriptor(const ScriptVm& vm,Descriptor& descriptor)
{
    const auto* region=Region(vm,SourceHeapVm::RegistryAddress,SourceHeapVm::RegistryLength);
    if(!region)return No("Source heap history is absent; no implicit legacy migration");
    if(region->address!=SourceHeapVm::RegistryAddress || region->bytes.size()!=SourceHeapVm::RegistryLength || !region->writable ||
       region->initialized.size()!=region->bytes.size() || std::any_of(region->initialized.begin(),region->initialized.end(),[](auto v){return v!=1;}))
        return No("Source heap registry extent or known mask is invalid");
    const auto& bytes=region->bytes;std::size_t cursor=4;bool valid=true;
    if(!std::equal(bytes.begin(),bytes.begin()+4,"F2HV"))return No("Unrecognized source heap registry");
    auto get=[&](){std::uint32_t value=0;if(cursor+4>bytes.size()){valid=false;return value;}
        for(unsigned i=0;i<4;++i)value|=std::uint32_t(bytes[cursor++])<<(8*i);return value;};
    const auto version=get();descriptor={};descriptor.control=get();
    const auto count=get(),allocations=get(),originLength=get();const auto roles=version>=2?get():0;
    if((version!=1 && version!=2) || roles>3 || count==0 || count>256 || allocations>2048 || originLength==0 || originLength>1024 ||
       cursor+originLength+std::uint64_t(count)*8+std::uint64_t(allocations)*20+std::uint64_t(roles)*8>bytes.size())return No("Source heap registry schema is invalid");
    descriptor.origin.assign(bytes.begin()+cursor,bytes.begin()+cursor+originLength);cursor+=originLength;
    for(std::uint32_t i=0;i<count;++i){const auto address=get(),length=get();descriptor.regions.emplace_back(address,length);}
    for(std::uint32_t i=0;i<allocations;++i){SourceHeapAllocation value;value.address=get();value.length=get();value.kind=static_cast<SourceAllocationKind>(get());
        const auto archive=get();value.archive=static_cast<std::uint8_t>(archive);value.chunk=static_cast<std::int32_t>(get());
        if(archive>255 || value.kind>SourceAllocationKind::Archive || !value.address || !value.length)return No("Invalid source allocation identity");
        descriptor.allocations.push_back(value);}
    for(std::uint32_t i=0;i<roles;++i){const auto role=static_cast<SourceHeapRole>(get());const auto address=get();
        if((role!=SourceHeapRole::FieldBacking && role!=SourceHeapRole::Party && role!=SourceHeapRole::Flags) || !address ||
           std::any_of(descriptor.roles.begin(),descriptor.roles.end(),[&](const auto& binding){return binding.first==role;}))
            return No("Invalid permanent source allocation role");
        descriptor.roles.emplace_back(role,address);}
    return valid?Yes():No("Truncated source heap registry");
}
SourceHeapResult SaveDescriptor(ScriptVm& vm,const Descriptor& descriptor)
{
    auto bytes=Encode(descriptor);if(bytes.size()>SourceHeapVm::RegistryLength)return No("Source heap live registry exceeds its bound");
    // Zero padding belongs only to host metadata, never to DOS arena payload.
    bytes.resize(SourceHeapVm::RegistryLength,0);
    const auto result=vm.WriteMemoryKnown(SourceHeapVm::RegistryAddress,bytes);return {result.ok,result.message};
}
SourceHeapResult LoadHeap(const ScriptVm& vm,Descriptor& descriptor,SourceHeap& heap)
{
    auto result=ReadDescriptor(vm,descriptor);if(!result.ok)return result;
    std::vector<SourceHeapRegion> regions;
    for(const auto& [address,length]:descriptor.regions){const auto* region=Region(vm,address,length);
        if(!region || region->address!=address || region->bytes.size()!=length || !region->writable)
            return No("Source heap arena/control is not its complete VM-owned region");
        regions.push_back({region->address,region->bytes,region->initialized});}
    return heap.Import(descriptor.control,std::move(regions));
}
SourceHeapResult CommitHeap(ScriptVm& vm,const SourceHeap& heap,const Descriptor& descriptor)
{
    ScriptVm candidate=vm;
    for(const auto& region:heap.Regions()){
        const auto result=Region(candidate,region.address,static_cast<std::uint32_t>(region.bytes.size()))
            ?candidate.WriteMemoryKnown(region.address,region.bytes,region.known)
            :candidate.MapMemoryKnown(region.address,region.bytes,region.known,true);
        if(!result.ok)return No(result.message);
    }
    auto result=SaveDescriptor(candidate,descriptor);if(!result.ok)return result;
    vm=std::move(candidate);return Yes();
}
bool InArena(const Descriptor& descriptor,std::uint32_t address,std::uint32_t length)
{
    for(const auto& [base,size]:descriptor.regions)
        if(address>=base && std::uint64_t(address)+length<=std::uint64_t(base)+size &&
           !(descriptor.control>=base && descriptor.control<std::uint64_t(base)+size))return true;
    return false;
}
}

bool SourceHeapVm::Present(const ScriptVm& vm)
{for(const auto& region:vm.State().memory)if(region.address==RegistryAddress)return true;return false;}

SourceHeapResult SourceHeapVm::Install(ScriptVm& vm,SourceHeapInstall input)
{
    if(Present(vm))return No("Source heap owner is already installed");
    if(input.origin.empty() || input.origin.size()>1024 || input.regions.empty() || input.regions.size()>256 || input.allocations.size()>2048)
        return No("Source heap installation requires an explicit bounded origin");
    SourceHeap heap;auto result=heap.Import(input.control,std::move(input.regions));if(!result.ok)return result;
    Descriptor descriptor;descriptor.control=input.control;descriptor.origin=std::move(input.origin);descriptor.allocations=std::move(input.allocations);
    ScriptVm candidate=vm;
    for(const auto& region:heap.Regions()){
        descriptor.regions.emplace_back(region.address,static_cast<std::uint32_t>(region.bytes.size()));
        const auto mapped=candidate.MapMemoryKnown(region.address,region.bytes,region.known,true);if(!mapped.ok)return No(mapped.message);
    }
    auto bytes=Encode(descriptor);if(bytes.size()>RegistryLength)return No("Source heap registry exceeds its bound");bytes.resize(RegistryLength,0);
    const auto mapped=candidate.MapMemory(RegistryAddress,std::move(bytes),true);if(!mapped.ok)return No(mapped.message);
    result=Validate(candidate);if(!result.ok)return result;vm=std::move(candidate);return Yes();
}
bool SourceHeapVm::OwnsAddress(const ScriptVm& vm,std::uint32_t address,std::uint32_t length)
{
    // This predicate is on raw blitter read/write paths. Read the bounded
    // validated region table directly, without allocating a descriptor per pixel.
    const auto* registry=Region(vm,RegistryAddress,RegistryLength);
    if(!registry || registry->bytes.size()!=RegistryLength || !length)return false;
    const auto& b=registry->bytes;const auto word=[&](std::size_t at){return std::uint32_t(b[at])|(std::uint32_t(b[at+1])<<8)|(std::uint32_t(b[at+2])<<16)|(std::uint32_t(b[at+3])<<24);};
    if(!std::equal(b.begin(),b.begin()+4,"F2HV"))return false;
    const auto version=word(4),control=word(8),count=word(12),origin=word(20);
    if((version!=1&&version!=2)||count>256||origin>1024)return false;
    const std::size_t start=(version==1?24:28)+origin;
    if(start+count*8>b.size())return false;
    for(std::uint32_t i=0;i<count;++i){const auto base=word(start+i*8),size=word(start+i*8+4);
        if(address>=base && std::uint64_t(address)+length<=std::uint64_t(base)+size &&
           !(control>=base&&control<std::uint64_t(base)+size))return true;}
    return false;
}
SourceHeapResult SourceHeapVm::Origin(const ScriptVm& vm,std::string& value)
{
    Descriptor descriptor;auto result=ReadDescriptor(vm,descriptor);if(result.ok)value=descriptor.origin;return result;
}
SourceHeapResult SourceHeapVm::CopyMemory(const ScriptVm& from,ScriptVm& to)
{
    Descriptor descriptor;auto result=ReadDescriptor(from,descriptor);if(!result.ok)return result;
    ScriptVm candidate=to;auto regions=descriptor.regions;regions.emplace_back(RegistryAddress,RegistryLength);
    for(const auto& [address,length]:regions){const auto* source=Region(from,address,length);
        if(!source || source->address!=address || source->bytes.size()!=length)return No("Reset source heap span is not mapped in full");
        const auto copied=Region(candidate,address,length)?candidate.WriteMemoryKnown(address,source->bytes,source->initialized)
            :candidate.MapMemoryKnown(address,source->bytes,source->initialized,true);
        if(!copied.ok)return No(copied.message);
    }
    result=Validate(candidate);if(!result.ok)return result;to=std::move(candidate);return Yes();
}
SourceHeapResult SourceHeapVm::Validate(const ScriptVm& vm)
{
    Descriptor descriptor;SourceHeap heap;auto result=LoadHeap(vm,descriptor,heap);if(!result.ok)return result;
    std::vector<std::uint32_t> addresses;
    for(const auto& allocation:descriptor.allocations){
        if(!InArena(descriptor,allocation.address-4,allocation.length+4) ||
           std::find(addresses.begin(),addresses.end(),allocation.address)!=addresses.end())return No("Source allocation leaves its actual arena or repeats an identity");
        std::uint32_t size=0;result=heap.Read(allocation.address-4,4,size);if(!result.ok)return result;
        if(!(size&1) || (size&~1u)<allocation.length+4)return No("Source live identity does not match its allocated block");
        addresses.push_back(allocation.address);
    }
    for(const auto& [role,address]:descriptor.roles){SourceHeapAllocation allocation;result=Role(vm,role,allocation);if(!result.ok)return result;}
    return Yes();
}
SourceHeapResult SourceHeapVm::Allocation(const ScriptVm& vm,std::uint32_t address,SourceHeapAllocation& value)
{
    Descriptor descriptor;auto result=ReadDescriptor(vm,descriptor);if(!result.ok)return result;
    for(const auto& allocation:descriptor.allocations)if(allocation.address==address){value=allocation;return Yes();}
    return No("Source pointer has no live allocation identity");
}
SourceHeapResult SourceHeapVm::BindRole(ScriptVm& vm,SourceHeapRole role,std::uint32_t pointer)
{
    Descriptor descriptor;auto result=ReadDescriptor(vm,descriptor);if(!result.ok)return result;
    SourceHeapAllocation allocation;result=Allocation(vm,pointer,allocation);if(!result.ok)return result;
    const std::uint32_t expected=role==SourceHeapRole::FieldBacking?0x25680:role==SourceHeapRole::Party?0xa00:role==SourceHeapRole::Flags?32:0;
    if(!expected || allocation.length!=expected || allocation.kind!=SourceAllocationKind::Buffer)return No("Permanent role does not identify its original malloc extent");
    for(const auto& binding:descriptor.roles)if(binding.first==role)return binding.second==pointer?Yes():No("Permanent source allocation role is already bound");
    descriptor.roles.emplace_back(role,pointer);return SaveDescriptor(vm,descriptor);
}
SourceHeapResult SourceHeapVm::Role(const ScriptVm& vm,SourceHeapRole role,SourceHeapAllocation& value)
{
    Descriptor descriptor;auto result=ReadDescriptor(vm,descriptor);if(!result.ok)return result;
    for(const auto& binding:descriptor.roles)if(binding.first==role){
        result=Allocation(vm,binding.second,value);if(!result.ok)return result;
        const std::uint32_t expected=role==SourceHeapRole::FieldBacking?0x25680:role==SourceHeapRole::Party?0xa00:role==SourceHeapRole::Flags?32:0;
        if(!expected || value.length!=expected || value.kind!=SourceAllocationKind::Buffer)return No("Permanent source role has a changed allocation extent");
        return Yes();
    }
    return No("Permanent source allocation role is absent");
}
SourceHeapResult SourceHeapVm::Snapshot(const ScriptVm& vm,std::uint32_t address,std::uint32_t length,SourceHeapRegion& value)
{
    if(!OwnsAddress(vm,address,length))return No("Source masked span leaves its actual heap arena");
    const auto* region=Region(vm,address,length);if(!region)return No("Source heap arena is not mapped");
    const auto offset=address-region->address;value={};value.address=address;
    value.bytes.assign(region->bytes.begin()+offset,region->bytes.begin()+offset+length);
    value.known.assign(region->initialized.begin()+offset,region->initialized.begin()+offset+length);return Yes();
}
SourceHeapResult SourceHeapVm::CopyWordsForward(ScriptVm& vm,std::uint32_t source,std::uint32_t destination,std::uint32_t words)
{
    const std::uint64_t count=std::uint64_t(words)*4;
    if(count>UINT32_MAX||std::uint64_t(source)+count>std::uint64_t(UINT32_MAX)+1||
       std::uint64_t(destination)+count>std::uint64_t(UINT32_MAX)+1)return No("Original rep movsd leaves32-bit memory");
    if(!count)return Yes();
    if(!OwnsAddress(vm,source,static_cast<std::uint32_t>(count))||!OwnsAddress(vm,destination,static_cast<std::uint32_t>(count)))
        return No("Original rep movsd leaves admitted source heap bytes");
    const auto copy=[&](std::uint32_t from,std::uint32_t to,std::uint32_t bytes){
        SourceHeapRegion value;auto read=Snapshot(vm,from,bytes,value);if(!read.ok)return read;
        auto write=vm.WriteMemoryKnown(to,value.bytes,value.known);return SourceHeapResult{write.ok,write.message};};
    if(std::uint64_t(source)+count<=destination||std::uint64_t(destination)+count<=source||source==destination)
        return copy(source,destination,static_cast<std::uint32_t>(count));
    for(std::uint32_t i=0;i<words;++i){auto result=copy(source+i*4,destination+i*4,4);if(!result.ok)return result;}
    return Yes();
}
SourceHeapResult SourceHeapVm::Allocate(ScriptVm& vm,std::uint32_t length,std::uint32_t& pointer,
                                      SourceAllocationKind kind,std::uint8_t archive,std::int32_t chunk,const SourceHeapArenaProvider& arenaProvider)
{
    pointer=0;Descriptor descriptor;SourceHeap heap;auto result=LoadHeap(vm,descriptor,heap);if(!result.ok)return result;
    if(!length)return Yes();if(descriptor.allocations.size()>=2048)return No("Source live allocation identity registry is full");
    result=heap.TryAllocateExisting(length,pointer);if(!result.ok)return result;
    if(!pointer){
        if(!arenaProvider)return No("Original malloc needs an uncaptured OS arena");
        SourceHeapRegion returned;result=arenaProvider(length,heap.Regions(),returned);if(!result.ok)return result;
        const auto address=returned.address,size=static_cast<std::uint32_t>(returned.bytes.size());
        result=heap.AdmitArena(std::move(returned));if(!result.ok)return result;
        descriptor.regions.emplace_back(address,size);
        result=heap.TryAllocateExisting(length,pointer);if(!result.ok)return result;
        if(!pointer)return No("Original347C6 retry reaches unbound3B18A after OS growth");
    }
    if(!InArena(descriptor,pointer,length))return No("Original allocator returned outside its admitted arenas");
    descriptor.allocations.erase(std::remove_if(descriptor.allocations.begin(),descriptor.allocations.end(),[&](const auto& a){return a.address==pointer;}),descriptor.allocations.end());
    descriptor.allocations.push_back({pointer,length,kind,archive,chunk});return CommitHeap(vm,heap,descriptor);
}
SourceHeapResult SourceHeapVm::AdmitArena(ScriptVm& vm,SourceHeapRegion incoming)
{
    Descriptor descriptor;SourceHeap heap;auto result=LoadHeap(vm,descriptor,heap);if(!result.ok)return result;
    const auto address=incoming.address,length=static_cast<std::uint32_t>(incoming.bytes.size());
    result=heap.AdmitArena(std::move(incoming));if(!result.ok)return result;
    descriptor.regions.emplace_back(address,length);return CommitHeap(vm,heap,descriptor);
}
SourceHeapResult SourceHeapVm::Release(ScriptVm& vm,std::uint32_t pointer)
{
    if(!pointer)return Yes();Descriptor descriptor;SourceHeap heap;auto result=LoadHeap(vm,descriptor,heap);if(!result.ok)return result;
    if(pointer<4 || !InArena(descriptor,pointer-4,4))return No("Original free pointer is outside its admitted arena");
    result=heap.Release(pointer);if(!result.ok)return result;
    descriptor.allocations.erase(std::remove_if(descriptor.allocations.begin(),descriptor.allocations.end(),[&](const auto& a){return a.address==pointer;}),descriptor.allocations.end());
    descriptor.roles.erase(std::remove_if(descriptor.roles.begin(),descriptor.roles.end(),[&](const auto& binding){return binding.second==pointer;}),descriptor.roles.end());
    return CommitHeap(vm,heap,descriptor);
}

namespace {
SourceHeapResult FillFile(ScriptVm& vm,std::span<const std::uint8_t> file,SourceHeapFile& state,const SourceHeapArenaProvider& provider,
                          std::span<const std::uint8_t> known={})
{
    if(state.position>file.size())return No("Original FILE position leaves its exact bytes");
    if(!state.buffer){auto result=SourceHeapVm::Allocate(vm,4096,state.buffer,SourceAllocationKind::Buffer,0,-1,provider);if(!result.ok)return result;}
    const auto count=std::min<std::uint32_t>(4096,static_cast<std::uint32_t>(file.size())-state.position);
    const auto wrote=vm.WriteMemoryKnown(state.buffer,file.subspan(state.position,count),known.empty()?known:known.subspan(state.position,count));if(!wrote.ok)return No(wrote.message);
    state.writes.push_back({state.position,state.buffer,count});state.position+=count;state.cursor=0;state.available=count;return Yes();
}
}
SourceHeapResult SourceHeapVm::SeekFile(ScriptVm& vm,std::span<const std::uint8_t> file,SourceHeapFile& state,
                                      std::uint32_t offset,const SourceHeapArenaProvider& provider)
{
    if(offset>file.size())return No("Original fseek leaves the supplied file bytes");
    if(!state.available){auto result=FillFile(vm,file,state,provider);if(!result.ok)return result;}
    const auto start=state.position-state.available-state.cursor;
    if(offset>=start && offset<state.position){state.cursor=offset-start;state.available=state.position-offset;}
    else{state.cursor=state.available=0;state.position=offset;}
    return Yes();
}
SourceHeapResult SourceHeapVm::ReadFile(ScriptVm& vm,std::span<const std::uint8_t> file,SourceHeapFile& state,
                                      std::uint32_t destination,std::uint32_t length,const SourceHeapArenaProvider& provider)
{return ReadFileKnown(vm,file,{},state,destination,length,provider);}

SourceHeapResult SourceHeapVm::ReadFileKnown(ScriptVm& vm,std::span<const std::uint8_t> file,std::span<const std::uint8_t> known,
                                           SourceHeapFile& state,std::uint32_t destination,std::uint32_t length,const SourceHeapArenaProvider& provider)
{
    if(!known.empty()&&known.size()!=file.size())return No("Original fread input has an incomplete file known mask");
    //34B50..34B5C calls3B3B1 before even a direct bulk read. This allocation
    // is observable after2C0A3 restoresFD2.TMP without a preceding fseek.
    if(length&&!state.buffer){auto result=Allocate(vm,4096,state.buffer,SourceAllocationKind::Buffer,0,-1,provider);if(!result.ok)return result;}
    std::uint32_t remaining=length;
    while(remaining){
        if(state.available){const auto count=std::min(remaining,state.available);SourceHeapRegion span;
            auto result=Snapshot(vm,state.buffer+state.cursor,count,span);if(!result.ok)return result;
            const auto wrote=vm.WriteMemoryKnown(destination,span.bytes,span.known);if(!wrote.ok)return No(wrote.message);
            destination+=count;remaining-=count;state.cursor+=count;state.available-=count;
            if(state.cursor!=4096 && remaining)return No("Original fread stopped after a short buffered read");
        }
        if(!remaining)break;
        if(remaining>=4096){const auto requested=remaining&~511u;
            if(state.position>file.size())return No("Original fread position leaves its file");
            const auto count=std::min(requested,static_cast<std::uint32_t>(file.size())-state.position);
            const auto wrote=vm.WriteMemoryKnown(destination,file.subspan(state.position,count),known.empty()?known:known.subspan(state.position,count));if(!wrote.ok)return No(wrote.message);
            state.writes.push_back({state.position,destination,count});state.position+=count;destination+=count;remaining-=count;
            if(count!=requested)return No("Original fread direct read is short");
        }else{auto result=FillFile(vm,file,state,provider,known);if(!result.ok)return result;if(!state.available)return No("Original fread reached EOF before resource end");}
    }
    return Yes();
}
SourceHeapResult SourceHeapVm::CloseFile(ScriptVm& vm,SourceHeapFile& state)
{
    auto result=Release(vm,state.buffer);if(!result.ok)return result;
    state.buffer=state.cursor=state.available=0;return Yes();
}

SourceHeapResult SourceHeapVm::RotateFieldBackground(ScriptVm& vm,std::uint32_t pointer,std::uint8_t rows,
                                                     const SourceHeapArenaProvider& provider)
{
    if(rows>192)return No("Original2246A reads outside its192-row allocation");
    const std::uint32_t length=std::uint32_t(rows)*312;
    std::uint32_t temporary=0;auto result=Allocate(vm,length,temporary,SourceAllocationKind::Buffer,0,-1,provider);
    if(!result.ok)return result;
    const auto copy=[&](std::uint32_t destination,std::uint32_t source,std::uint32_t count){
        if(!count)return Yes();SourceHeapRegion value;auto read=Snapshot(vm,source,count,value);if(!read.ok)return read;
        const auto write=vm.WriteMemoryKnown(destination,value.bytes,value.known);return SourceHeapResult{write.ok,write.message};};
    result=copy(temporary,pointer+(192u-rows)*312,length);if(!result.ok)return result;
    for(int row=191-int(rows);row>=0;--row){result=copy(pointer+(std::uint32_t(row)+rows)*312,pointer+std::uint32_t(row)*312,312);if(!result.ok)return result;}
    result=copy(pointer,temporary,length);if(!result.ok)return result;
    return Release(vm,temporary);
}

SourceHeapResult SourceHeapVm::LoadArchive(ScriptVm& vm,std::span<const std::uint8_t> file,
                                         std::uint8_t archive,std::uint32_t chunk,std::uint32_t previous,
                                         SourceArchiveRead& output,const SourceHeapArenaProvider& arenaProvider)
{
    output={};
    const auto table=6ull+std::uint64_t(chunk)*4;
    if(file.size()>16*1024*1024 || table+8>file.size())return No("E902 offset read leaves the supplied exact archive");
    ScriptVm candidate=vm;SourceArchiveRead next;
    auto result=Release(candidate,previous);if(!result.ok)return result;
    result=Allocate(candidate,8,next.scratch,SourceAllocationKind::Buffer,0,-1,arenaProvider);if(!result.ok)return result;
    SourceHeapFile stream;
    result=SeekFile(candidate,file,stream,static_cast<std::uint32_t>(table),arenaProvider);if(!result.ok)return result;
    result=ReadFile(candidate,file,stream,next.scratch,8,arenaProvider);if(!result.ok)return result;
    std::uint32_t start=0,end=0;
    if(!candidate.ReadMemory(next.scratch,4,start) || !candidate.ReadMemory(next.scratch+4,4,end))return No(candidate.State().fault);
    if(end<start || end>file.size() || start>file.size())return No("Original E902 resource offset span leaves the exact file");
    next.length=end-start;
    result=Release(candidate,next.scratch);if(!result.ok)return result;
    result=Allocate(candidate,next.length,next.pointer,SourceAllocationKind::Archive,archive,static_cast<std::int32_t>(chunk),arenaProvider);if(!result.ok)return result;
    if(!next.pointer)return No("Original E902 malloc(0) reaches its fatal allocation branch");
    result=SeekFile(candidate,file,stream,start,arenaProvider);if(!result.ok)return result;result=ReadFile(candidate,file,stream,next.pointer,next.length,arenaProvider);if(!result.ok)return result;
    next.fileBuffer=stream.buffer;next.fileWrites=stream.writes;
    result=CloseFile(candidate,stream);if(!result.ok)return result;
    vm=std::move(candidate);output=std::move(next);return Yes();
}
SourceHeapResult SourceHeapVm::InventoryTransition(ScriptVm& vm,const SourceInventoryBuffers& buffers,int phase)
{
    Descriptor descriptor;SourceHeap heap;auto result=LoadHeap(vm,descriptor,heap);if(!result.ok)return result;
    result=heap.InventoryTransition(buffers,phase);if(!result.ok)return result;
    return CommitHeap(vm,heap,descriptor);
}
} // namespace fd2
