#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosStory.h"
#include "Fd2SourceMusicService.h"
#include "Fd2SourceMusicServicePrograms.inl"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMusicServiceTest,"Fd2.Dos.OriginalMusicService",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMusicServiceTest::RunTest(const FString&)
{
    FString Json,Error;TArray<uint8> Blob;TSharedPtr<FJsonObject> Oracle;
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures");
    if(!FFileHelper::LoadFileToString(Json,*(Root/TEXT("source-music-service.json")))||
       !FFileHelper::LoadFileToArray(Blob,*(Root/TEXT("source-music-service-inputs.bin")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Oracle)||!Oracle)
    {AddError(TEXT("Original409B8 source inputs are absent"));return false;}
    const auto Slice=[&](const TSharedPtr<FJsonObject>& Row,const TCHAR* Name,std::vector<uint8>& Bytes)
    {
        const auto Span=Row->GetObjectField(Name);const int32 At=Span->GetIntegerField(TEXT("offset")),Length=Span->GetIntegerField(TEXT("length"));
        if(At<0 || Length<0 || int64(At)+Length>Blob.Num())return false;
        Bytes.assign(Blob.GetData()+At,Blob.GetData()+At+Length);return true;
    };
    FFd2DosStory Story;
    // Serialization binds a real source CFG digest. The physical-memory
    // fixture still needs this production precondition before mapping inputs.
    const auto Loaded=Story.Vm.LoadPrograms(SourceMusicServicePrograms(),
        "FD2.EXE:8f4fdf4a86826b9e6a45a9464d30f313c2506febc67162d4a349094d566cb96b:409B8");
    if(!Loaded.ok){AddError(UTF8_TO_TCHAR(Loaded.message.c_str()));return false;}
    const auto Replace=[&](uint32 Address,std::vector<uint8> Bytes)
    {
        bool Present=false;for(const auto& Region:Story.Vm.State().memory)if(Region.address==Address)Present=true;
        if(Present && !Story.Vm.UnmapMemory(Address).ok)return false;
        return Story.Vm.MapMemory(Address,std::move(Bytes),true).ok;
    };
    const auto RegionAt=[&](uint32 Address)->const fd2::VmMemoryRegion*
    {for(const auto& Region:Story.Vm.State().memory)if(Region.address==Address)return &Region;return nullptr;};
    const auto Digest=[](const std::vector<uint8>& Bytes)
    {FSHAHash Hash;FSHA1::HashBuffer(Bytes.data(),Bytes.size(),Hash.Hash);return Hash.ToString().ToLower();};
    std::vector<uint8> Bytes;
    if(!Slice(Oracle,TEXT("initial_mdi"),Bytes)||!Replace(0xf710u,std::move(Bytes))||
       !Slice(Oracle,TEXT("music"),Bytes)||!Replace(uint32(Oracle->GetIntegerField(TEXT("music_address"))),std::move(Bytes)))
    {AddError(TEXT("Original music inputs have invalid physical extents"));return false;}
    std::vector<uint8> Events;fd2::SourceMdi502Ports Ports;
    const auto Record=[&](uint8 Kind,uint16 Port,uint8 Value){Events.insert(Events.end(),{Kind,uint8(Port),uint8(Port>>8),Value});return true;};
    Ports.write=[&](uint16 Port,uint8 Value){return Record(1,Port,Value);};
    Ports.delayRead=[&](uint16 Port){return Record(0,Port,0);};
    uint64 HardwareCalls=0,Instructions=0,MdiInstructions=0;int32 Count=0;
    for(const auto& Value:Oracle->GetArrayField(TEXT("frames")))
    {
        const auto Row=Value->AsObject();const int32 Index=Row->GetIntegerField(TEXT("index"));
        const FString Label=FString::Printf(TEXT("actual409B8 frame%d"),Index);
        if(Row->HasField(TEXT("heap")))
        {
            // These are three real before-input boundaries. All other frames
            // retain this same Heap/Object2/MDI, including unknown stack bytes.
            if(!Slice(Row,TEXT("object2"),Bytes)||!Replace(0x1ec000u,std::move(Bytes))||
               !Slice(Row,TEXT("heap"),Bytes)||!Replace(0x1f6000u,std::move(Bytes)))
            {AddError(Label+TEXT(" real input boundary is invalid"));return false;}
        }
        fd2::SourceDriverCallFrame Frame;const auto& Input=Row->GetArrayField(TEXT("input_registers"));
        if(Input.Num()!=8){AddError(Label+TEXT(" actual caller registers are invalid"));return false;}
        for(int32 I=0;I<8;++I)Frame.registers.values[I]=uint32(Input[I]->AsNumber());
        Frame.stackBegin=0x1ec000u+0x2bfcu;Frame.stackLength=0xa00u; //3C216's actual Object2 stack
        const auto* BeforeData=RegionAt(0x1ec000u);const uint8 OldOpaque=BeforeData->bytes[0x3518];
        const std::vector<uint8> SavedVector(BeforeData->bytes.begin()+0x2bf4,BeforeData->bytes.begin()+0x2bfc);
        Events.clear();fd2::SourceMusicServiceResult Result;
        if(!Story.RunSourceMusicService(Frame,Ports,Result,Error)){AddError(Label+TEXT(": ")+Error);return false;}
        const auto* Heap=RegionAt(0x1f6000u);const auto* Mdi=RegionAt(0xf710u);const auto* Data=RegionAt(0x1ec000u);
        if(!Heap||!Mdi||!Data){AddError(Label+TEXT(" lost a current physical owner"));return false;}
        if(!TestEqual(Label+TEXT(" complete36864-byte heap equals actual DOS return"),Digest(Heap->bytes),Row->GetStringField(TEXT("actual_heap_sha1")))||
           !TestEqual(Label+TEXT(" complete16541-byte MDI equals original16-bit return"),Digest(Mdi->bytes),Row->GetStringField(TEXT("source_mdi_sha1"))))return false;
        if(!Slice(Row,TEXT("ports"),Bytes)||!TestTrue(Label+TEXT(" exact original OPL command/delay sequence"),Bytes==Events))return false;
        const auto& Output=Row->GetArrayField(TEXT("output_registers"));
        if(Output.Num()!=8){AddError(Label+TEXT(" actual return registers are invalid"));return false;}
        for(int32 I=0;I<8;++I)if(!TestEqual(Label+FString::Printf(TEXT(" actual return register%d"),I),Result.returned.values[I],uint32(Output[I]->AsNumber())))return false;
        const uint64 ExpectedCalls=uint64(Row->GetIntegerField(TEXT("hardware_calls")));
        if(!TestEqual(Label+TEXT(" original emitted502 calls"),Result.hardwareCalls,ExpectedCalls))return false;
        //3C78B/3C791 own2BF4/2BF8 as a saved IRQ vector. The private
        // stack starts only at2BFC; this adjacent live owner must survive.
        if(!TestTrue(Label+TEXT(" saved IRQ vector remains owned outside the private stack"),
            std::equal(SavedVector.begin(),SavedVector.end(),Data->bytes.begin()+0x2bf4) &&
            std::all_of(Data->initialized.begin()+0x2bf4,Data->initialized.begin()+0x2bfc,[](uint8 B){return B==1;})))return false;
        if(ExpectedCalls && !TestTrue(Label+TEXT(" unexecuted DPMI stack stays opaque and unknown"),Data->initialized[0x3518]==0 && Data->bytes[0x3518]==OldOpaque && Result.unknownStackBytes>0))return false;
        if(Index==7)
        {
            const auto Saved=Story.Vm.Serialize();
            if(!TestTrue(TEXT("Original program-bound VM snapshot is nonempty"),!Saved.empty()))return false;
            auto Restored=Story.Vm;const auto Read=Restored.Deserialize(Saved);
            if(!Read.ok){AddError(Label+TEXT(" VM restore: ")+UTF8_TO_TCHAR(Read.message.c_str()));return false;}
            if(!TestTrue(TEXT("Shared MDI/heap and unknown stack masks survive VM persistence"),Restored.Serialize()==Saved))return false;
            Story.Vm=std::move(Restored);
        }
        HardwareCalls+=Result.hardwareCalls;Instructions+=Result.instructions;MdiInstructions+=Result.mdi.instructions;++Count;
    }
    TestEqual(TEXT("12 actual caller frames"),Count,12);
    TestEqual(TEXT("7 actual hardware calls, not a synthesized IRQ schedule"),HardwareCalls,uint64(7));
    TestEqual(TEXT("Original32-bit instruction path including35A31"),Instructions,uint64(17586));
    TestEqual(TEXT("Original16-bit MDI path"),MdiInstructions,uint64(26519));
    AddInfo(TEXT("Production Story host executes original409B8 on its current physical Heap/MDI and actual borrowed IRQ stack.96 actual return registers and every full heap boundary match. External IRQ timing, DPMI kernel frame effects, OPL synthesis and DMA are not supplied by this executor."));
    return !HasAnyErrors();
}
#endif
