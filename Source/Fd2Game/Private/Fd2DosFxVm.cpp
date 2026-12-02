#include "Fd2DosFxVm.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
using FObject=TSharedPtr<FJsonObject>;
FObject O(const FObject& J,const TCHAR* K) { const FObject* V=nullptr;return J&&J->TryGetObjectField(K,V)?*V:nullptr; }
const TArray<TSharedPtr<FJsonValue>>& A(const FObject& J,const TCHAR* K)
{ static const TArray<TSharedPtr<FJsonValue>> Empty;const TArray<TSharedPtr<FJsonValue>>* V=nullptr;return J&&J->TryGetArrayField(K,V)?*V:Empty; }
int32 N(const FObject& J,const TCHAR* K,int32 D=0) { double V;return J&&J->TryGetNumberField(K,V)?static_cast<int32>(V):D; }
FString S(const FObject& J,const TCHAR* K) { FString V;if(J)J->TryGetStringField(K,V);return V; }
uint32 Hex(const FString& V) { return static_cast<uint32>(FCString::Strtoui64(*V,nullptr,16)); }
bool Bytes(const FString& Text,std::vector<uint8>& Out)
{
    if(Text.Len()%2)return false;Out.clear();Out.reserve(Text.Len()/2);
    for(int32 I=0;I<Text.Len();I+=2)
    { const FString Pair=Text.Mid(I,2);TCHAR* End=nullptr;const auto V=FCString::Strtoui64(*Pair,&End,16);if(!End||*End||V>255)return false;Out.push_back(V); }
    return true;
}
fd2::VmCallResult Done() { fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Completed;return R; }
fd2::VmCallResult Fault(const char* Why) { fd2::VmCallResult R;R.disposition=fd2::VmCallDisposition::Fault;R.message=Why;return R; }
}

bool FFd2DosFxVm::Initialize(const FObject& Json,FString& Error)
{
    Data=Json;Entries.Empty();Frames.Empty();DrawCommands.Empty();Audio.Empty();Context=nullptr;HasPayload=false;
    const auto Fx=O(Data,TEXT("spell_fx"));TSet<uint32> Owned;
    for(const auto& V:A(Fx,TEXT("handler_table")))
    { const auto H=V->AsObject();if(N(H,TEXT("id"),-1)!=Entries.Num()) { Error=TEXT("Unordered source FX table");return false; }const uint32 Pc=Hex(S(H,TEXT("pc")));Entries.Add(Pc);Owned.Add(Pc); }
    if(Entries.Num()!=10) { Error=TEXT("The source FX table requires ten original handlers");return false; }
    Owned.Add(0x296cb); // source FX2's composite frame/latency helper
    std::vector<fd2::ScriptProgram> Programs;
    for(const auto& V:A(O(Data,TEXT("events")),TEXT("helper_programs")))
    {
        const auto Row=V->AsObject();const uint32 Entry=Hex(S(Row,TEXT("entry")));if(!Owned.Contains(Entry))continue;
        fd2::ScriptProgram P;P.entry=Entry;P.id=TCHAR_TO_UTF8(*FString::Printf(TEXT("spell_fx/%x"),Entry));
        for(const auto& B:A(O(Row,TEXT("cfg")),TEXT("blocks"))) for(const auto& W:A(B->AsObject(),TEXT("instructions")))
        { const auto I=W->AsObject();P.instructions.push_back({Hex(S(I,TEXT("pc"))),static_cast<uint32>(N(I,TEXT("size"))),TCHAR_TO_UTF8(*S(I,TEXT("mnemonic"))),TCHAR_TO_UTF8(*S(I,TEXT("op_str")))}); }
        Programs.push_back(std::move(P));
    }
    if(Programs.size()!=11) { Error=TEXT("The original effect CFG set is incomplete");return false; }
    auto R=Vm.LoadPrograms(std::move(Programs),TCHAR_TO_UTF8(*S(Data,TEXT("source_variant"))));
    if(!R) { Error=UTF8_TO_TCHAR(R.message.c_str());return false; }
    // Map compiler-proven initialized bytes. Object2's BSS is explicitly
    // zero-filled by the LE loader; it must never be read from Object3's file data.
    std::map<uint32,uint8> Constants;
    for(const auto& V:A(Fx,TEXT("static_memory_spans")))
    {
        const auto Span=V->AsObject();std::vector<uint8> Raw;
        if(N(Span,TEXT("target_object"))!=2||!Bytes(S(Span,TEXT("raw_hex")),Raw)||Raw.size()!=static_cast<size_t>(N(Span,TEXT("byte_length"))))
        { Error=TEXT("Invalid relocated FX constant span");return false; }
        const uint32 Address=N(Span,TEXT("ds_offset"));
        for(uint32 I=0;I<Raw.size();++I)
        { auto Old=Constants.find(Address+I);if(Old!=Constants.end()&&Old->second!=Raw[I]) { Error=TEXT("Conflicting source FX constants");return false; }Constants[Address+I]=Raw[I]; }
    }
    if(Constants.empty()) { Error=TEXT("Original effect constants are absent");return false; }
    for(auto I=Constants.begin();I!=Constants.end();)
    {
        const uint32 Base=I->first;std::vector<uint8> Raw;
        do { Raw.push_back(I->second);++I; } while(I!=Constants.end()&&I->first==Base+Raw.size());
        R=Vm.MapMemory(Base,std::move(Raw),false);if(!R) { Error=UTF8_TO_TCHAR(R.message.c_str());return false; }
    }
    std::map<uint32,uint8> Writable;
    for(const auto& V:A(Fx,TEXT("scratch_global_ranges")))
    {
        const auto Span=V->AsObject();std::vector<uint8> Raw;const FString Kind=S(Span,TEXT("initialization"));
        if((Kind!=TEXT("file")&&Kind!=TEXT("LE_zero_fill"))||!Bytes(S(Span,TEXT("raw_hex")),Raw)||Raw.size()!=static_cast<size_t>(N(Span,TEXT("byte_length"))))
        { Error=TEXT("Original effect scratch initialization is absent");return false; }
        const uint32 Address=N(Span,TEXT("ds_offset"));
        for(uint32 I=0;I<Raw.size();++I)
        {auto Old=Writable.find(Address+I);if(Old!=Writable.end()&&Old->second!=Raw[I]){Error=TEXT("Conflicting source FX scratch bytes");return false;}Writable[Address+I]=Raw[I];}
    }
    // The source DWORD at3FFD crosses initialized data into LE zero-fill.
    // Coalesce adjacent writable bytes, keeping exactly the proven address set.
    for(auto I=Writable.begin();I!=Writable.end();)
    {
        const uint32 Base=I->first;std::vector<uint8> Raw;
        do {Raw.push_back(I->second);++I;} while(I!=Writable.end()&&I->first==Base+Raw.size());
        R=Vm.MapMemory(Base,std::move(Raw),true);if(!R){Error=UTF8_TO_TCHAR(R.message.c_str());return false;}
    }
    return true;
}

bool FFd2DosFxVm::Begin(FFd2DosAssets& Assets,fd2::SourceRuntimeContext& Source,int32 Unit,
                       int32 Effect,int32 Images,int32 SoundChunk,FString& Error)
{
    if(!Entries.IsValidIndex(Effect)) { Error=TEXT("Invalid source effect handler");return false; }
    FString Path;
    for(const auto& V:A(O(Data,TEXT("source_chunks")),TEXT("fdother"))) if(N(V->AsObject(),TEXT("id"),-1)==Images)Path=S(V->AsObject(),TEXT("path"));
    TArray<uint8> Raw;
    if(Path.IsEmpty()||!FFileHelper::LoadFileToArray(Raw,*FPaths::Combine(Assets.Root(),Path)))
    { Error=TEXT("Source effect payload is missing");return false; }
    if(HasPayload) { const auto R=Vm.UnmapMemory(Payload);if(!R) { Error=UTF8_TO_TCHAR(R.message.c_str());return false; } }
    std::vector<uint8> Bytes(Raw.GetData(),Raw.GetData()+Raw.Num());const auto R=Vm.MapMemory(Payload,std::move(Bytes),false);
    if(!R) { Error=UTF8_TO_TCHAR(R.message.c_str());return false; }HasPayload=true;
    Frames.Empty();
    for(const auto& V:A(Data,TEXT("ui_animations"))) if(N(V->AsObject(),TEXT("chunk"),-1)==Images)
        for(const auto& F:A(V->AsObject(),TEXT("frames")))
        { auto Q=F->AsObject();Frames.Add({S(Q,TEXT("image_key")),N(Q,TEXT("x")),N(Q,TEXT("y"))}); }
    if(Frames.IsEmpty()) { Error=TEXT("Source effect frame metadata is missing");return false; }
    Context=&Source;Caster=Unit;Handler=Effect;ImageChunk=Images;AudioChunk=SoundChunk;DrawCommands.Empty();Audio.Empty();return true;
}

bool FFd2DosFxVm::RunMode(int32 Mode,int32& Result,FString& Error)
{
    if(!Context||!Entries.IsValidIndex(Handler)) { Error=TEXT("Source effect caller is absent");return false; }
    // Mode0/3/6 initialize source phases. Modes1/2,4/5,7/8 layer the
    // corresponding phase around the stationary caster and target sprite.
    DrawCommands.Empty();LastMode=Mode;
    CallStride=Mode%3==0 ? 320 : Stride;CallBuffer=Mode%3==0 ? Allocation : Viewport;
    fd2::VmInitialRegisters Registers;
    const auto R=Vm.Start(Entries[Handler],Registers,{static_cast<uint32>(Caster),Payload,CallBuffer,CallStride,static_cast<uint32>(Mode)});
    if(!R) { Error=UTF8_TO_TCHAR(R.message.c_str());return false; }
    const auto Run=Vm.Run(*this,100000);Executed+=Run.instructions;++Calls;
    if(Run.state!=fd2::VmRunState::Halted)
    { Error=FString::Printf(TEXT("Source FX%d mode%d at%05x: %s"),Handler,Mode,Run.pc,UTF8_TO_TCHAR(Run.message.c_str()));return false; }
    Result=static_cast<int32>(Vm.Register(fd2::VmRegister::Eax));return true;
}

fd2::VmMemoryResult FFd2DosFxVm::ReadMemory(uint32 Address,unsigned Width,uint32& Value)
{
    if(Address>=0x4153&&uint64(Address)+Width<=0x4157)
    { Value=(Sound>>((Address-0x4153)*8))&(Width==4?0xffffffffu:(1u<<(Width*8))-1);return fd2::VmMemoryResult::Handled; }
    return Context ? Context->ReadMemory(Address,Width,Value) : fd2::VmMemoryResult::Unmapped;
}
fd2::VmMemoryResult FFd2DosFxVm::WriteMemory(uint32,unsigned,uint32)
{ return fd2::VmMemoryResult::Unmapped; }
bool FFd2DosFxVm::OwnsCall(uint32 Address) const
{ return Address==0x2c2e7||Address==0x231de||Address==0x2328d||(Context&&Context->OwnsCall(Address)); }
fd2::VmCallResult FFd2DosFxVm::Call(fd2::ScriptVm& Machine,const fd2::VmCall& Call)
{
    uint32 A0=0,A1=0,A2=0,A3=0,A4=0;
    if(Call.address==0x2c2e7)
    {
        if(!Machine.ReadArgument(0,A0)||!Machine.ReadArgument(1,A1)||!Machine.ReadArgument(2,A2)||!Machine.ReadArgument(3,A3)||!Machine.ReadArgument(4,A4))return Fault("FX blit arguments are unmapped");
        if(A0!=Payload||A3!=CallStride||!Frames.IsValidIndex(static_cast<int32>(A1)))return Fault("FX blit identity/frame/stride is invalid");
        const auto& F=Frames[A1];const int32 Offset=static_cast<int32>(A2-CallBuffer)+F.Y*CallStride+F.X;
        DrawCommands.Add({F.Image,Offset,static_cast<int32>(CallStride),static_cast<int32>(A4)});return Done();
    }
    if(Call.address==0x231de||Call.address==0x2328d)
    {
        if(!Context)return Fault("FX audio has no source sample-gate owner");
        bool Allowed=false;const auto Gate=Context->ReadSourceSampleGate(Allowed);
        if(!Gate.ok){auto Result=Fault("Unbound source FX sample gate");Result.message=Gate.message;return Result;}
        if(!Allowed)return Done();
        if(!Machine.ReadArgument(1,A1))return Fault("FX audio sub-index is unmapped");
        const bool Stop=A1==0xffffffffu;
        if(!Stop && (!Machine.ReadArgument(0,A0)||!Machine.ReadArgument(2,A2)||A0!=Sound))return Fault("FX audio source is unmapped");
        FFd2SourceAudioCue Cue;Cue.Chunk=AudioChunk;Cue.Sub=static_cast<int32>(A1);Cue.Channel=Call.address==0x2328d?1:0;Cue.LoopCount=Stop?1:A2;Cue.Stop=Stop;Audio.Add(Cue);
        return Done();
    }
    if(Context&&Context->OwnsCall(Call.address))
    { if(Call.address==0x4c32b)++RandomCalls;return Context->Call(Machine,Call); }
    return {};
}
bool FFd2DosFxVm::NextRandom(int32& Value,FString& Error)
{
    if(!Context) { Error=TEXT("Source effect RNG has no campaign owner");return false; }
    fd2::VmCall Call;Call.address=0x4c32b;const auto R=Context->Call(Vm,Call);
    if(R.disposition!=fd2::VmCallDisposition::Completed||!R.writesEax) { Error=TEXT("Source RNG helper is unbound");return false; }
    ++RandomCalls;Value=R.eax;return true;
}
void FFd2DosFxVm::Draw(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas,const TArray<FFd2FxDraw>& Commands) const
{ for(const auto& C:Commands)if(const auto* I=Assets.Image(C.Image))Canvas.BlitLinear(*I,C.BufferOffset,C.BufferStride,C.Tint); }
TArray<FFd2SourceAudioCue> FFd2DosFxVm::DrainAudio()
{ auto Result=MoveTemp(Audio);Audio.Empty();return Result; }
TSharedRef<FJsonObject> FFd2DosFxVm::Diagnostics() const
{
    auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("handler"),Handler);R->SetNumberField(TEXT("image_chunk"),ImageChunk);R->SetNumberField(TEXT("audio_chunk"),AudioChunk);
    R->SetNumberField(TEXT("mode"),LastMode);R->SetNumberField(TEXT("calls"),Calls);R->SetNumberField(TEXT("source_instructions"),Executed);R->SetNumberField(TEXT("rng_calls"),RandomCalls);return R;
}
