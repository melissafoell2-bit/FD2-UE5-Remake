#include "Fd2DosStory.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosSourceRaster.h"
#include "Fd2DosSourceStartup.h"
#include "Fd2SourceIconCache.h"
#include <algorithm>
#include <array>
namespace {
bool HeapResult(const fd2::SourceHeapResult& Result,FString& Error)
{if(!Result.ok)Error=UTF8_TO_TCHAR(Result.message.c_str());return Result.ok;}
constexpr uint32 IconFileCopy=0x50600000u; // actual FD2.TMP contents; not an additional heap
bool BackgroundAddress(const fd2::SourceRuntimeContext& Context,uint32 Global,int64 Offset,int32 Length,uint32& Address,FString& Error)
{
    uint32 Pointer=0;
    if((Global!=0x3affu&&Global!=0x3b03u&&Global!=0x3a49u)||Length<0||
       !Context.ReadGlobal(Global,4,Pointer).ok||!Pointer)
    {Error=TEXT("Original field background pointer is unbound");return false;}
    const int64 First=static_cast<int64>(Pointer)+Offset;
    if(First<0||First>MAX_uint32||Length>static_cast<int64>(MAX_uint32)-First)
    {Error=TEXT("Original field background address leaves the32-bit source domain");return false;}
    Address=static_cast<uint32>(First);return true;
}
}

bool FFd2DosStory::HasSourceHeap() const
{return fd2::SourceHeapVm::Present(Vm);}


bool FFd2DosStory::ReadSourceMemory(uint32 Address,unsigned Width,uint32& Value,FString& Error)
{
    // ScriptVm only has an activeHost_ during Run/Call. External renderers
    // must ask this existing semantic owner before reading the physical VM.
    const auto Owned=ReadMemory(Address,Width,Value);
    if(Owned==fd2::VmMemoryResult::Handled)return true;
    if(Owned==fd2::VmMemoryResult::Unmapped && Vm.ReadMemory(Address,Width,Value))return true;
    Error=FString::Printf(TEXT("Original source memory is unknown at0x%x width%u"),Address,Width);return false;
}

bool FFd2DosStory::ReadSourceBackground(uint32 Global,int64 Offset,int32 Length,TArray<uint8>& Bytes,TArray<uint8>& Known,FString& Error) const
{
    uint32 Address=0;if(!BackgroundAddress(Context,Global,Offset,Length,Address,Error))return false;
    fd2::SourceHeapRegion Value;
    if(!HeapResult(fd2::SourceHeapVm::Snapshot(Vm,Address,Length,Value),Error))return false;
    Bytes.Empty(Length);Known.Empty(Length);Bytes.Append(Value.bytes.data(),Value.bytes.size());Known.Append(Value.known.data(),Value.known.size());return true;
}

bool FFd2DosStory::WriteSourceBackground(uint32 Global,int64 Offset,const TArray<uint8>& Bytes,const TArray<uint8>& Known,FString& Error)
{
    uint32 Address=0;if(Bytes.Num()!=Known.Num()){Error=TEXT("Original field copy has no complete known-byte plane");return false;}
    if(!BackgroundAddress(Context,Global,Offset,Bytes.Num(),Address,Error))return false;
    const auto Wrote=Vm.WriteMemoryKnown(Address,std::span<const uint8>(Bytes.GetData(),Bytes.Num()),std::span<const uint8>(Known.GetData(),Known.Num()));
    if(!Wrote.ok){Error=UTF8_TO_TCHAR(Wrote.message.c_str());return false;}return true;
}

bool FFd2DosStory::RotateSourceBackground(FString& Error)
{
    uint32 Pointer=0,Rows=0;
    if(!Context.ReadGlobal(0x3aff,4,Pointer).ok||!Pointer||!Context.ReadGlobal(0x1a10,1,Rows).ok)
    {Error=TEXT("Original2246A source background/speed is unbound");return false;}
    TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
    return HeapResult(fd2::SourceHeapVm::RotateFieldBackground(Vm,Pointer,static_cast<uint8>(Rows),FFd2DosSourceStartup::ArenaProvider(Vm)),Error);
}

bool FFd2DosStory::CopySourceBackgroundWords(uint32 SourceGlobal,int64 SourceOffset,uint32 DestinationGlobal,int64 DestinationOffset,int32 Words,FString& Error)
{
    if(Words<0||Words>MAX_int32/4){Error=TEXT("Original background word count is outside its source domain");return false;}
    uint32 Source=0,Destination=0;
    if(!BackgroundAddress(Context,SourceGlobal,SourceOffset,Words*4,Source,Error)||
       !BackgroundAddress(Context,DestinationGlobal,DestinationOffset,Words*4,Destination,Error))return false;
    return HeapResult(fd2::SourceHeapVm::CopyWordsForward(Vm,Source,Destination,Words),Error);
}

bool FFd2DosStory::LoadHeapArchive(uint8 Archive,int32 Chunk,uint32 Previous,uint32& Pointer,FString& Error)
{
    TArray<uint8> File;if(!ReadSourceArchive(Archive,File,Error))return false;
    fd2::SourceArchiveRead Read;
    if(!HeapResult(fd2::SourceHeapVm::LoadArchive(Vm,std::span<const uint8>(File.GetData(),File.Num()),Archive,Chunk,Previous,Read,
                                               FFd2DosSourceStartup::ArenaProvider(Vm)),Error))return false;
    Pointer=Read.pointer;SetGlobal(0x3bff,Read.length);return true;
}

bool FFd2DosStory::LoadHeapBackground(FString& Error)
{
    uint32 Map=0,Pointer=0;if(!ReadGlobal(0x3c03,Map)){Error=TEXT("DD9A has no current source map");return false;}
    for(const uint32 Global:{0x3affu,0x3b03u}){
        if(!ReadGlobal(Global,Pointer)){Error=TEXT("DD9A background pointer has no initialized source value");return false;}
        if(!HeapResult(fd2::SourceHeapVm::Release(Vm,Pointer),Error))return false;SetGlobal(Global,0);
    }
    if(Map==9 || Map==24 || Map==25 || Map==28 || Map==29){
        if(!LoadHeapArchive('O',Map<28?15:55,0,Pointer,Error))return false;SetGlobal(0x3aff,Pointer);
        if(!FFd2DosSourceRaster::Allocate(Vm,0xfa00,Pointer,Error))return false;SetGlobal(0x3b03,Pointer);
    }else if(Map==17 || Map==21 || Map==22 || Map==27 || Map==23){
        const int32 Width=(Map==21||Map==22)?408:Map==23?312:462;
        const int32 Height=Map==21?276:Map==22?256:Map==27?244:Map==23?192:226;
        const int32 Chunk=Map==21?35:Map==22?40:Map==27?46:Map==23?42:16;
        uint32 Raster=0,Image=0;
        if(!FFd2DosSourceRaster::Allocate(Vm,Width*Height,Raster,Error))return false;SetGlobal(0x3aff,Raster);
        if(!LoadHeapArchive('O',Chunk,0,Image,Error))return false;SetGlobal(0x3b03,Image);
        if(!FFd2DosSourceRaster::FourMode(Vm,Image,0,0,Raster,Width,-1,Error))return false;
        if(Map!=23){
            if(!LoadHeapArchive('O',Chunk+1,Image,Image,Error))return false;SetGlobal(0x3b03,Image);
            if(!FFd2DosSourceRaster::FourMode(Vm,Image,0,Height/2,Raster,Width,-1,Error))return false;
        }
        if(!HeapResult(fd2::SourceHeapVm::Release(Vm,Image),Error))return false;SetGlobal(0x3b03,0);
        if(Map==23){
            if(!RotateSourceBackground(Error))return false;
        }
    }
    View.BackgroundResourceMap=Map;++View.BackgroundRevision;return true;
}

bool FFd2DosStory::PrepareHeapField(int32 ResourceMap,std::map<uint32,uint32>& Pointers,fd2::SourceHeapRegion& Allocation,FString& Error)
{
    if(!FlushSourceMemory(Error))return false;
    TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
    if(!LoadHeapBackground(Error))return false;
    const auto Load=[&](uint32 Global,uint8 Archive,int32 Chunk){uint32 Previous=0,Pointer=0;
        if(!ReadGlobal(Global,Previous)){Error=FString::Printf(TEXT("DFD5 source pointer%04X is unbound"),Global);return false;}
        if(!LoadHeapArchive(Archive,Chunk,Previous,Pointer,Error))return false;SetGlobal(Global,Pointer);Pointers[Global]=Pointer;return true;};
    if(!Load(0x3a79,'X',ResourceMap+1) || !Load(0x3a59,'L',ResourceMap*3+2) ||
       !Load(0x3a55,'L',ResourceMap*3+1) || !Load(0x3a51,'L',ResourceMap*3))return false;
    uint32 Shape=0;if(!Vm.ReadMemory(Pointers.at(0x3a55),1,Shape)){Error=TEXT("DFD5 raw control shape index is unknown");return false;}
    if(!Load(0x3a5d,'S',Shape*2) || !Load(0x3a69,'S',Shape*2+1))return false;
    uint32 Width=0,Height=0;
    if(!Vm.ReadMemory(Pointers.at(0x3a51),2,Width)||!Vm.ReadMemory(Pointers.at(0x3a51)+2,2,Height))
    {Error=TEXT("DFD5 field dimensions are unknown");return false;}
    for(uint32 I=0;I<Width*Height;++I){const uint32 At=Pointers.at(0x3a51)+4+I*4;uint32 A=0,B=0;
        if(!Vm.ReadMemory(At+1,1,A)||!Vm.ReadMemory(At+2,1,B)||!Vm.WriteMemory(At+1,1,A&3)||
           !Vm.WriteMemory(At+2,1,B&31)||!Vm.WriteMemory(At+3,1,255))
        {Error=TEXT("DFD5 original4B694 field initialization leaves the actual allocation");return false;}}
    for(const uint32 Global:{0x3a61u,0x3a45u}){uint32 Old=0;
        if(!ReadGlobal(Global,Old)){Error=TEXT("DFD5 old cache/active pointer is unbound");return false;}
        if(!HeapResult(fd2::SourceHeapVm::Release(Vm,Old),Error))return false;}
    uint32 Units=0;if(!FFd2DosSourceRaster::Allocate(Vm,0x1e00,Units,Error))return false;
    SetGlobal(0x3a45,Units);Pointers[0x3a45]=Units;SetGlobal(0x3bdf,0);
    for(const uint32 Global:{0x3bf7u,0x3ad5u})if(!ReadGlobal(Global,Pointers[Global]))
    {Error=TEXT("DFD5 lost a startup party/flags allocation");return false;}
    return HeapResult(fd2::SourceHeapVm::Snapshot(Vm,Units,0x1e00,Allocation),Error);
}

bool FFd2DosStory::LoadHeapIcon(int32 Form,fd2::SourceHeapFile& Stream,int32& Slot,FString& Error)
{
    TArray<uint8> File;if(!ReadSourceArchive('I',File,Error))return false;
    fd2::SourceIconCacheState Cache;
    if(!ReadGlobal(0x3bdf,Cache.count)||!ReadGlobal(0x3a61,Cache.pointer)||!ReadGlobal(0x39ec,Cache.next))
    {Error=TEXT("E761 original cache globals are unbound");return false;}
    if(Cache.count>40){Error=TEXT("E761 original cache count exceeds its40-frame-offset groups");return false;}
    for(uint32 I=0;I<Cache.count;++I)if(!ReadGlobal(0x3b17+I*4,Cache.forms[I]))
    {Error=TEXT("E761 existing form table is unbound");return false;}
    fd2::SourceIconRead Result;
    if(!HeapResult(fd2::LoadSourceIcon(Vm,std::span<const uint8>(File.GetData(),File.Num()),Stream,Cache,Form,Result,
                                      FFd2DosSourceStartup::ArenaProvider(Vm)),Error))return false;
    SetGlobal(0x3a61,Cache.pointer);SetGlobal(0x39ec,Cache.next);SetGlobal(0x3bdf,Cache.count);
    if(Result.inserted)SetGlobal(0x3b17+Result.slot*4,Form);Slot=Result.slot;return true;
}

bool FFd2DosStory::SaveHeapIconFile(FString& Error)
{
    fd2::SourceIconCacheState Cache;if(!ReadGlobal(0x3a61,Cache.pointer))return false;
    fd2::SourceHeapRegion File;uint32 Buffer=0;
    if(!HeapResult(fd2::WriteSourceIconTemp(Vm,Cache,File,Buffer,FFd2DosSourceStartup::ArenaProvider(Vm)),Error))return false;
    // A real fwrite persists even currently unknown bytes as unknown file data.
    // This region is a file copy, deliberately outside all admitted arenas.
    const bool Exists=std::any_of(Vm.State().memory.begin(),Vm.State().memory.end(),[](const auto& R){return R.address==IconFileCopy;});
    const auto Saved=Exists?Vm.WriteMemoryKnown(IconFileCopy,File.bytes,File.known):Vm.MapMemoryKnown(IconFileCopy,File.bytes,File.known,true);
    if(!Saved.ok){Error=UTF8_TO_TCHAR(Saved.message.c_str());return false;}return true;
}

bool FFd2DosStory::FinishHeapPartySlots(int32 ResourceMap,const std::map<uint32,uint32>& Pointers,FString& Error)
{
    TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
    const auto Units=Pointers.at(0x3a45),Party=Pointers.at(0x3bf7);uint32 Count=0;
    if(!ReadGlobal(0x3be7,Count)||Count>96){Error=TEXT("DFD5 party slot count is unbound");return false;}
    if(!Context.State().usesCoreUnits && Count){Error=TEXT("Unbound scene persistent-party deployment");return false;} // pinned31/32 both0
    fd2::SourceHeapFile Stream;uint32 Member=0;
    for(uint32 I=0;I<Count;++I){bool Present=Member<Core->State().party.size();
        if(Present && ResourceMap<13 && I==6){uint32 Identity=0;
            if(!Vm.ReadMemory(Party+Member*80+8,1,Identity)){Error=TEXT("DFD5 reserved slot identity is unknown");return false;}
            Present=Identity==2;
        }
        fd2::SourceHeapRegion Record;
        if(Present){if(!HeapResult(fd2::SourceHeapVm::Snapshot(Vm,Party+Member*80,80,Record),Error))return false;++Member;}
        else{Record.bytes.assign(80,0);Record.known.assign(80,1);Record.bytes[5]=1;}
        const auto Copied=Vm.WriteMemoryKnown(Units+I*80,Record.bytes,Record.known);
        if(!Copied.ok){Error=UTF8_TO_TCHAR(Copied.message.c_str());return false;}
        if(Present){auto* A=Actor(I);if(!A){Error=TEXT("DFD5 source party slot has no constructed Core projection");return false;}
            int32 Slot=-1;if(!LoadHeapIcon(A->Form,Stream,Slot,Error))return false;
            const auto Bound=Context.BindFieldIconCacheSlot(fd2::RuntimeSlot(I),Slot);
            if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
            A->IconResource=A->Form;
        }
    }
    if(!HeapResult(fd2::SourceHeapVm::CloseFile(Vm,Stream),Error)||
       !HeapResult(fd2::SourceHeapVm::Release(Vm,Pointers.at(0x3a59)),Error))return false;
    SetGlobal(0x3a59,0);return FlushSourceMemory(Error);
}

bool FFd2DosStory::ActivateHeapGroup(int32 Group,FString& Error)
{
    if(!FlushSourceMemory(Error))return false;
    TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
    uint32 Map=0,Previous=0,Positions=0,UnitBase=0;
    if(!ReadGlobal(0x3c03,Map)||!ReadGlobal(0x3a59,Previous)||!ReadGlobal(0x3a45,UnitBase))
    {Error=TEXT("E296 source field pointers are unbound");return false;}
    fd2::SourceHeapFile Stream; // fopen happens before E902; its buffer remains lazy
    if(!LoadHeapArchive('L',Map*3+2,Previous,Positions,Error))return false;SetGlobal(0x3a59,Positions);
    const auto& Control=Context.State().control;
    if(Control.size()<0x83 || Control.size()<0x83+26u*Control[2]){Error=TEXT("E296 control roster is truncated");return false;}
    std::vector<fd2::Unit> Prototypes;
    for(uint32 Record=0;Record<Control[2];++Record){
        const std::span<const uint8> Row(Control.data()+0x83+26*Record,26);if(Row[21]!=Group)continue;
        uint32 X=0,Y=0;if(!Vm.ReadMemory(Positions+2+Record*6,1,X)||!Vm.ReadMemory(Positions+4+Record*6,1,Y))
        {Error=TEXT("E398 original placement bytes are unknown");return false;}
        fd2::Unit Prototype;
        if(!FFd2DosDatabase::BuildSourceRosterPrototype(Database,Core->Data(),Row,{static_cast<int>(X),static_cast<int>(Y)},Prototype,Error))return false;
        Prototype.sourceRecord=fd2::RosterRecordIndex(Record);Prototypes.push_back(std::move(Prototype));
    }
    const int32 First=View.Actors.Num();
    if(Context.State().usesCoreUnits){
        const auto Added=Context.ActivateSourceGroup(Group,Prototypes);
        if(!Added.ok){Error=UTF8_TO_TCHAR(Added.message.c_str());return false;}
        RefreshActorsFromCore();
    }
    for(uint32 Record=0;Record<Control[2];++Record){
        const std::span<const uint8> Row(Control.data()+0x83+26*Record,26);if(Row[21]!=Group)continue;
        FFd2DosStoryActor* Existing=nullptr;
        if(Context.State().usesCoreUnits){
            for(auto& A:View.Actors)if(A.RuntimeSlot>=First && A.SourceRecord==static_cast<int32>(Record)){Existing=&A;break;}
            if(!Existing){Error=TEXT("E296 current control row has no appended source unit");return false;}
        }
        int32 CacheSlot=-1;if(!LoadHeapIcon(Row[1],Stream,CacheSlot,Error))return false;
        if(Context.State().usesCoreUnits){
            const auto Bound=Context.BindFieldIconCacheSlot(fd2::RuntimeSlot(Existing->RuntimeSlot),CacheSlot);
            if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
            Existing->IconResource=Row[1];ActivatedRecords.Add(Record);
        }else{
            const int32 Slot=View.Actors.Num();uint32 X=0,Y=0;
            if(Slot>=96 || !Vm.ReadMemory(Positions+2+Record*6,1,X)||!Vm.ReadMemory(Positions+4+Record*6,1,Y))
            {Error=TEXT("E398 source insertion position leaves its original allocation");return false;}
            uint32 Direct=0;if(!Context.ReadGlobal(0x3afa,1,Direct).ok)
            {Error=TEXT("E398 original placement mode3AFA is unbound");return false;}
            fd2::Cell Cell(static_cast<int>(X),static_cast<int>(Y));
            if(!Direct){uint32 Width=0,Height=0;if(!ReadGlobal(0x3ac1,Width)||!ReadGlobal(0x3ac5,Height))return false;
                int32 Distance=255;bool Found=false;
                for(uint32 Cy=0;Cy<Height;++Cy)for(uint32 Cx=0;Cx<Width;++Cx){const size_t At=4+4*(Cy*Width+Cx);
                    if(At+3>=Context.State().cells.size()){Error=TEXT("E398 placement grid is truncated");return false;}
                    bool Occupied=(Context.State().cells[At+2]&0x40)!=0;
                    for(const auto& A:View.Actors)if(!A.Dead&&A.Cell==FIntPoint(Cx,Cy)){Occupied=true;break;}
                    const int32 D=FMath::Abs(static_cast<int32>(Cx)-static_cast<int32>(X))+FMath::Abs(static_cast<int32>(Cy)-static_cast<int32>(Y));
                    if(!Occupied&&D<=Distance){Distance=D;Cell={static_cast<int>(Cx),static_cast<int>(Cy)};Found=true;}
                }
                if(!Found){Error=TEXT("Original E398 found no initialized nearest-cell result");return false;}
            }
            auto Found=std::find_if(Prototypes.begin(),Prototypes.end(),[&](const auto& P){return P.sourceRecord.value==static_cast<int32>(Record);});
            if(Found==Prototypes.end()){Error=TEXT("Scene current source prototype is absent");return false;}
            fd2::Unit Prototype=*Found;Prototype.cell=Cell;Prototype.slot=fd2::RuntimeSlot(Slot);
            fd2::SourceHeapRegion Before;if(!HeapResult(fd2::SourceHeapVm::Snapshot(Vm,UnitBase+Slot*80,80,Before),Error))return false;
            std::vector<uint8> Bytes,Known;
            const auto Built=Context.ConstructSourceRosterRecord(Prototype,Row,CacheSlot,Before.bytes,Before.known,Bytes,Known);
            if(!Built.ok){Error=UTF8_TO_TCHAR(Built.message.c_str());return false;}
            for(size_t I=0;I<Known.size();++I)if(!Known[I])Bytes[I]=Before.bytes[I]; // source E398 leaves these opaque bytes untouched
            const auto Written=Vm.WriteMemoryKnown(UnitBase+Slot*80,Bytes,Known);
            if(!Written.ok){Error=UTF8_TO_TCHAR(Written.message.c_str());return false;}
            FFd2DosStoryActor ActorView;ActorView.RuntimeSlot=Slot;ActorView.SourceRecord=Record;
            ActorView.Form=Row[1];ActorView.SourceIdentityByte8=Row[1];ActorView.CharacterId=Row[1]<68?Row[1]:-1;
            ActorView.Cell=FIntPoint(Cell.x,Cell.y);ActorView.RawCamp=Row[0];ActorView.IconResource=Row[1];
            View.Actors.Add(ActorView);ActivatedRecords.Add(Record);
            // Only explicit host-owned changes live in SceneBytes. The full
            // constructor record remains exclusively in its physical VM arena.
            SceneBytes.Add(fd2::SourceRuntimeContext::UnitBuffer+Slot*80+2,CacheSlot);
            // E4AC clears the temporary occupancy plane after choosing the cell.
            for(size_t I=4;I<Context.State().cells.size();I+=4){
                const auto A=Context.State().cells[I+1],B=Context.State().cells[I+2];
                if(Context.WriteMemory(fd2::SourceRuntimeContext::CellBuffer+I+1,1,A&3)!=fd2::VmMemoryResult::Handled ||
                   Context.WriteMemory(fd2::SourceRuntimeContext::CellBuffer+I+2,1,B&31)!=fd2::VmMemoryResult::Handled ||
                   Context.WriteMemory(fd2::SourceRuntimeContext::CellBuffer+I+3,1,255)!=fd2::VmMemoryResult::Handled)
                {Error=TEXT("E398 field scratch write is unbound");return false;}}
        }
    }
    if(!HeapResult(fd2::SourceHeapVm::CloseFile(Vm,Stream),Error)||
       !HeapResult(fd2::SourceHeapVm::Release(Vm,Positions),Error))return false;
    SetGlobal(0x3a59,0);SetGlobal(0x3beb,View.Actors.Num());
    if(!SaveHeapIconFile(Error)||!FlushSourceMemory(Error))return false;
    ++View.Revision;return true;
}


bool FFd2DosStory::ReadMovieAniFrame(const FMovieStep& Step,FString& Error)
{
    if(!HasSourceHeap())return true; // legacy declared raster fixture has no physical allocator input
    if(!Movie.AniFile.open)
    {
        if(Step.AniFrame!=0){Error=TEXT("Original ANI continuation has no initial FILE");return false;}
        if(!FlushSourceMemory(Error) || !ReadSourceArchive('N',Movie.AniBytes,Error))return false;
        TGuardValue<bool> OwnerScope(SourceHeapLoading,true);
        if(!HeapResult(fd2::BeginSourceAniFile(Vm,std::span<const uint8>(Movie.AniBytes.GetData(),Movie.AniBytes.Num()),
            Step.AniChunk,Movie.AniFile,FFd2DosSourceStartup::ArenaProvider(Vm)),Error))return false;
        for(const auto& Field:std::initializer_list<std::array<uint32,3>>{{0x2760,2,64000},{0x2762,4,0xa0000},{0x2766,4,Movie.AniFile.palette}})
        {
            const auto Bound=Context.BindGlobal(Field[0],Field[1],Field[2]);
            if(!Bound.ok){Error=UTF8_TO_TCHAR(Bound.message.c_str());return false;}
        }
        Movie.NativeAniChunk=Step.AniChunk;
    }
    if(Movie.NativeAniChunk!=Step.AniChunk || Movie.AniFile.nextFrame!=Step.AniFrame)
    {Error=TEXT("ANI presentation frame diverged from its actual FILE cursor");return false;}
    TGuardValue<bool> OwnerScope(SourceHeapLoading,true);fd2::SourceAniFrameRead Receipt;
    return HeapResult(fd2::ReadSourceAniFrame(Vm,std::span<const uint8>(Movie.AniBytes.GetData(),Movie.AniBytes.Num()),
        Movie.AniFile,Receipt,FFd2DosSourceStartup::ArenaProvider(Vm)),Error);
}

bool FFd2DosStory::CloseMovieAni(FString& Error)
{
    // Original1DCBD/1DCC6 free the768/64000 buffers before231DE(-1)
    // and the optional78 free; only then does1DCF2 close its4096-byte FILE.
    if(Movie.AniFile.open)
    {
        if(!FlushSourceMemory(Error))return false;
        if(!HeapResult(fd2::ReleaseSourceAniBuffers(Vm,Movie.AniFile),Error))return false;
    }
    if(Movie.SoundHandle)
    {
        if(Movie.SoundAllowed)RequestSourceSound(78,-1,1,true);
        if(!FreeSourceResource(Movie.SoundHandle,Error))return false;
        Movie.SoundHandle=0;
    }
    if(Movie.AniFile.open && !HeapResult(fd2::CloseSourceAniFile(Vm,Movie.AniFile),Error))return false;
    Movie.AniBytes.Reset();Movie.NativeAniChunk=-1;return true;
}
