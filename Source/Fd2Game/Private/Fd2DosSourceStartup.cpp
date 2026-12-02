#include "Fd2DosSourceStartup.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include <algorithm>
namespace
{
using FObject=TSharedPtr<FJsonObject>;
const TArray<TSharedPtr<FJsonValue>> Empty;
const TArray<TSharedPtr<FJsonValue>>& Array(const FObject& O,const TCHAR* Key)
{const TArray<TSharedPtr<FJsonValue>>* A=nullptr;return O&&O->TryGetArrayField(Key,A)?*A:Empty;}
FString String(const FObject& O,const TCHAR* Key){FString Value;if(O)O->TryGetStringField(Key,Value);return Value;}
bool U32(const FObject& O,const TCHAR* Key,uint32& Value)
{double V=0;if(!O||!O->TryGetNumberField(Key,V)||V<0||V>4294967295.||V!=FMath::FloorToDouble(V))return false;Value=static_cast<uint32>(V);return true;}
bool Bytes(const FObject& O,const TCHAR* PathKey,const TCHAR* HashKey,uint32 Length,std::vector<uint8>& Out,FString& Error)
{
    const auto Path=String(O,PathKey),Hash=String(O,HashKey);
    if(!Path.StartsWith(TEXT("source_startup/"))||Path.Contains(TEXT(".."))||Hash.Len()!=40||!Length||Length>16*1024*1024)
    {Error=TEXT("Source startup span path/hash/length is invalid");return false;}
    TArray<uint8> Raw;
    if(!FFileHelper::LoadFileToArray(Raw,*(FPaths::ProjectContentDir()/TEXT("Dos")/Path))||Raw.Num()!=static_cast<int32>(Length))
    {Error=TEXT("Source startup input span is absent or truncated");return false;}
    FSHAHash Actual;FSHA1::HashBuffer(Raw.GetData(),Raw.Num(),Actual.Hash);
    if(Actual.ToString().ToLower()!=Hash){Error=TEXT("Source startup input differs from its immutable capture");return false;}
    Out.assign(Raw.GetData(),Raw.GetData()+Raw.Num());return true;
}
bool Span(const FObject& Row,fd2::SourceHeapRegion& Out,FString& Error)
{
    uint32 Length=0;
    if(!U32(Row,TEXT("address"),Out.address)||!U32(Row,TEXT("length"),Length))
    {Error=TEXT("Source startup span has no original address/extent");return false;}
    if(!Bytes(Row,TEXT("path"),TEXT("sha1"),Length,Out.bytes,Error)||
       !Bytes(Row,TEXT("known_path"),TEXT("known_sha1"),Length,Out.known,Error))return false;
    if(std::any_of(Out.known.begin(),Out.known.end(),[](auto B){return B>1;}))
    {Error=TEXT("Source startup known-mask is not binary");return false;}
    return true;
}
bool ProfileValid(const FObject& Profile)
{
    uint32 Schema=0;return U32(Profile,TEXT("schema"),Schema)&&Schema==1&&
        String(Profile,TEXT("initialized_at_pc"))==TEXT("0x233ab")&&String(Profile,TEXT("replay_until_pc"))==TEXT("0x234ae")&&
        String(Profile,TEXT("source_exe_sha256"))==TEXT("8f4fdf4a86826b9e6a45a9464d30f313c2506febc67162d4a349094d566cb96b")&&
        !String(Profile,TEXT("origin")).IsEmpty();
}
fd2::SourceHeapResult Next(const FObject& Profile,uint32 Request,const std::vector<fd2::SourceHeapRegion>& Admitted,fd2::SourceHeapRegion& Out)
{
    if(!ProfileValid(Profile))return {false,"Original DPMI input profile is invalid"};
    std::vector<std::pair<uint32,uint32>> Initial;
    for(const auto& V:Array(Profile,TEXT("initial_regions"))){uint32 Address=0,Length=0;
        if(!U32(V->AsObject(),TEXT("address"),Address)||!U32(V->AsObject(),TEXT("length"),Length))
            return {false,"Original DPMI input lacks its startup address/extent"};
        Initial.emplace_back(Address,Length);}
    TArray<const TArray<TSharedPtr<FJsonValue>>*> Rows;
    Rows.Add(&Array(Profile,TEXT("arena_returns")));
    for(const auto& V:Array(Profile,TEXT("arena_return_histories")))Rows.Add(&Array(V->AsObject(),TEXT("arena_returns")));
    std::vector<std::vector<fd2::SourceStartupArenaStep>> Histories;
    for(const auto* History:Rows){auto& Steps=Histories.emplace_back();
        for(const auto& V:*History){const auto Row=V->AsObject();fd2::SourceStartupArenaStep Step;
            if(!U32(Row,TEXT("address"),Step.address)||!U32(Row,TEXT("length"),Step.length)||!U32(Row,TEXT("requested_bytes"),Step.requestedBytes))
                return {false,"Original DPMI input lacks its request/address/extent"};
            Step.bytesDigest=TCHAR_TO_UTF8(*String(Row,TEXT("sha1")));
            Step.knownDigest=TCHAR_TO_UTF8(*String(Row,TEXT("known_sha1")));Steps.push_back(std::move(Step));}
    }
    fd2::SourceStartupArenaSelection Selected;
    auto Matched=fd2::SelectSourceStartupArena(Initial,Histories,Admitted,Request,Selected,true);if(!Matched.ok)return Matched;
    if(!Selected.captured)
    {
        // Captures describe specific OS inputs, not all future gameplay mallocs.
        // New host arenas live in their own virtual range. Their payload stays
        // unknown until the original allocator/caller writes it; they are never
        // presented as captured DOS bytes or substituted for an observed return.
        constexpr uint64 Begin=0x10000000,Limit=0x11000000,Page=0x1000,HeapLimit=16*1024*1024;
        size_t Prefix=Initial.size();
        while(Prefix<Admitted.size() && Admitted[Prefix].address<Begin)++Prefix;
        bool CapturedPrefix=false;
        for(const auto& H:Histories){
            if(Prefix-Initial.size()>H.size())continue;
            bool Same=true;for(size_t I=Initial.size();I<Prefix;++I)
                Same&=Admitted[I].address==H[I-Initial.size()].address && Admitted[I].bytes.size()==H[I-Initial.size()].length;
            CapturedPrefix|=Same;
        }
        if(!CapturedPrefix)return {false,"Runtime DPMI growth has an invalid captured prefix"};
        uint64 Next=Begin,Total=0;
        for(size_t I=0;I<Admitted.size();++I){const auto& A=Admitted[I];Total+=A.bytes.size();
            if(I<Prefix)continue;
            if(A.address!=Next || A.bytes.empty() || A.bytes.size()%Page || Next+A.bytes.size()>Limit)
                return {false,"Runtime DPMI arena history is outside its reserved range"};
            Next+=A.bytes.size()+Page;
        }
        // Pinned FD2.EXE3AFAB..3B007: align4(request), eight bytes for the
        // DPMI block,32 allocator bytes, then round up to4096. The captured
        // post-driver233AB input has37F0=0x8000 (CRT arena minimum).
        const uint64 Length=(std::max<uint64>(((uint64(Request)+3)&~uint64(3))+40,0x8000)+Page-1)&~(Page-1);
        if(!Request || Admitted.size()>=256 || Next+Length>Limit || Total+Length>HeapLimit)
            return {false,"Runtime DPMI allocation exceeds the bounded source heap"};
        Out={};Out.address=static_cast<uint32>(Next);Out.bytes.resize(Length);Out.known.assign(Length,0);
        return {true,{}};
    }
    FString Error;
    if(!Span((*Rows[static_cast<int32>(Selected.history)])[static_cast<int32>(Selected.index)]->AsObject(),Out,Error))
        return {false,TCHAR_TO_UTF8(*Error)};
    return {true,{}};
}
}
bool FFd2DosSourceStartup::ReadMusicIrq(const FObject& Profile,fd2::SourceHeapRegion& Out,FString& Error)
{
    const FObject* Row=nullptr;
    if(!ProfileValid(Profile)||!Profile->TryGetObjectField(TEXT("music_irq_initial"),Row))
    {Error=TEXT("Original startup has no233AB IRQ memory input");return false;}
    if(!Span(*Row,Out,Error))return false;
    if(Out.address!=0x1eea54u || Out.bytes.size()!=0xbb0u)
    {Error=TEXT("Original IRQ input is not its2A54..3604 Object2 extent");return false;}
    return true;
}
bool FFd2DosSourceStartup::ReadMusicDriver(const FObject& Profile,fd2::SourceHeapRegion& Out,FString& Error)
{
    const FObject* Row=nullptr;
    if(!ProfileValid(Profile)||!Profile->TryGetObjectField(TEXT("music_driver_initial"),Row))
    {Error=TEXT("Original startup has no initialized SBPRO2.MDI input");return false;}
    if(!Span(*Row,Out,Error))return false;
    if(Out.address!=0xf710u || Out.bytes.size()!=16541u)
    {Error=TEXT("Original MDI startup allocation has a different address or extent");return false;}
    return true;
}
bool FFd2DosSourceStartup::ReadMusicSampleOpl(const FObject& Profile,std::vector<uint8>& Out,FString& Error)
{
    const FObject* Row=nullptr;uint32 Length=0;
    if(!ProfileValid(Profile)||!Profile->TryGetObjectField(TEXT("music_sample_opl"),Row)||!U32(*Row,TEXT("length"),Length))
    {Error=TEXT("Original MDI has no SAMPLE.OPL file input");return false;}
    return Bytes(*Row,TEXT("path"),TEXT("sha1"),Length,Out,Error);
}
bool FFd2DosSourceStartup::ReadRasterScratch(const FObject& Profile,fd2::SourceHeapRegion& Out,FString& Error)
{
    const FObject* Row=nullptr;if(!Profile->TryGetObjectField(TEXT("raster_scratch"),Row) || !Span(*Row,Out,Error))return false;
    if(Out.address!=0x8027a3 || Out.bytes.size()!=0x15){Error=TEXT("Original raster scratch is not its Object3 span");return false;}
    return true;
}
bool FFd2DosSourceStartup::Read(const FObject& Profile,fd2::SourceStartupInput& Input,FString& Error)
{
    Input={};
    if(!ProfileValid(Profile)||!U32(Profile,TEXT("control_address"),Input.afterAudio.control))
    {Error=TEXT("Original startup has no pinned233AB input profile");return false;}
    Input.afterAudio.origin=TCHAR_TO_UTF8(*String(Profile,TEXT("origin")));
    for(const auto& V:Array(Profile,TEXT("initial_regions"))){fd2::SourceHeapRegion R;if(!Span(V->AsObject(),R,Error))return false;Input.afterAudio.regions.push_back(std::move(R));}
    for(const auto& V:Array(Profile,TEXT("arena_returns"))){fd2::SourceStartupArena A;
        if(!U32(V->AsObject(),TEXT("requested_bytes"),A.requestedBytes)||!Span(V->AsObject(),A.returned,Error))return false;
        Input.arenaReturns.push_back(std::move(A));}
    return true;
}
fd2::SourceHeapArenaProvider FFd2DosSourceStartup::ArenaProvider(const FObject& Profile)
{return [Profile](uint32 Request,const std::vector<fd2::SourceHeapRegion>& Admitted,fd2::SourceHeapRegion& Out){return Next(Profile,Request,Admitted,Out);};}
fd2::SourceHeapArenaProvider FFd2DosSourceStartup::ArenaProvider(const fd2::ScriptVm& Machine)
{
    std::string Origin;const auto Identity=fd2::SourceHeapVm::Origin(Machine,Origin);
    return [Origin,Identity](uint32 Request,const std::vector<fd2::SourceHeapRegion>& Admitted,fd2::SourceHeapRegion& Out){
        if(!Identity.ok)return Identity;
        FString Text;FObject Profile;
        if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Dos/source_startup/profile.json")))||
           !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Profile)||String(Profile,TEXT("origin"))!=UTF8_TO_TCHAR(Origin.c_str()))
            return fd2::SourceHeapResult{false,"Saved source heap has no matching original OS input profile"};
        return Next(Profile,Request,Admitted,Out);
    };
}
