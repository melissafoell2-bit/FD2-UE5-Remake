#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2SourceMdi502.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2SourceMusicPrograms.inl"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalMdi502ContinuousTest,"Fd2.Dos.OriginalMdi502Continuous",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalMdi502ContinuousTest::RunTest(const FString&)
{
    FString Json;TSharedPtr<FJsonObject> Oracle;
    if(!FFileHelper::LoadFileToString(Json,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-mdi502-continuous.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Oracle)||!Oracle)
    {AddError(TEXT("Original MDI502 continuous fixture is absent"));return false;}
    const auto Decode=[](const FString& Hex)
    {
        TArray<uint8> Bytes;
        if(Hex.Len()%2)return Bytes;
        Bytes.SetNumUninitialized(Hex.Len()/2);
        if(HexToBytes(Hex,Bytes.GetData())!=Bytes.Num())Bytes.Reset();
        return Bytes;
    };
    TArray<uint8> Driver=Decode(Oracle->GetStringField(TEXT("initial_mdi_hex")));
    if(!TestEqual(TEXT("Original502 initial MDI has its complete allocation"),Driver.Num(),16541))return false;
    constexpr uint32 InputAddress=0x1ef5d8u,DepthAddress=0x1ec000u+0x2beau,NestingAddress=0x1ec000u+0x4178u;
    uint32 Depth=0,Nesting=0,UnusedInputReads=0,Calls=0;
    std::array<std::uint16_t,6> Input{};
    fd2::SourceDriverMemory Memory;
    Memory.read=[&](uint32 Address,unsigned Width,uint32& Value)
    {
        // Source3C85B never reads the input AX/BX words. Their owner is
        // deliberately absent; CX/DX/SI/DI retain the actual IRQ input.
        if(Address>=InputAddress&&Address<InputAddress+4){++UnusedInputReads;return false;}
        if(Address>=InputAddress+4&&Address<InputAddress+12&&Width==2&&(Address-InputAddress)%2==0)
        {Value=Input[(Address-InputAddress)/2];return true;}
        if(Address==0x1f6124u&&Width==4){Value=0xf710u;return true;}
        if(Address==DepthAddress&&Width==4){Value=Depth;return true;}
        if(Address==NestingAddress&&Width==4){Value=Nesting;return true;}
        // Both independent before-init and callback Object2 captures own0 here.
        if(Address==0x1f0174u&&Width==4){Value=0;return true;}
        if(Address<0xf710u||uint64(Address)+Width>0xf710u+uint64(Driver.Num()))return false;
        Value=0;for(unsigned I=0;I<Width;++I)Value|=uint32(Driver[Address-0xf710u+I])<<(I*8);return true;
    };
    Memory.write=[&](uint32 Address,unsigned Width,uint32 Value)
    {
        if(Address==DepthAddress&&Width==4){Depth=Value;return true;}
        if(Address==NestingAddress&&Width==4){Nesting=Value;return true;}
        if(Address<0xf710u||uint64(Address)+Width>0xf710u+uint64(Driver.Num()))return false;
        for(unsigned I=0;I<Width;++I)Driver[Address-0xf710u+I]=uint8(Value>>(I*8));return true;
    };
    TArray<uint8> Events;fd2::SourceMdi502Ports Ports;
    const auto Record=[&](uint8 Kind,uint16 Port,uint8 Value){Events.Append({Kind,uint8(Port),uint8(Port>>8),Value});return true;};
    Ports.write=[&](uint16 Port,uint8 Value){return Record(1,Port,Value);};
    Ports.delayRead=[&](uint16 Port){return Record(0,Port,0);};
    fd2::SourceMdi502Stats Stats;fd2::SourceDriverReply Reply;
    fd2::SourceDriverHardware Hardware=[&](const fd2::SourceDriverCommand& Command,fd2::SourceDriverReply& Out)
    {
        ++Calls;auto Result=fd2::ExecuteSourceMdi502({0xf710u,16541u},Memory,Ports,Command,Out,Stats);Reply=Out;return Result;
    };
    fd2::SourceDriverLibrary Library;
    auto Result=Library.Initialize(SourceMusicPrograms(),Memory,Hardware);
    if(!Result.ok){AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    uint64 ExpectedWrites=0,ExpectedReads=0;
    for(const auto& Value:Oracle->GetArrayField(TEXT("cases")))
    {
        const auto Row=Value->AsObject();const FString Label=FString::Printf(TEXT("actual callback%d"),Row->GetIntegerField(TEXT("capture_index")));
        const auto Queue=Decode(Row->GetStringField(TEXT("queue_hex")));
        if(Queue.Num()>512){AddError(Label+TEXT(" source queue is invalid"));return false;}
        // The original32-bit library only supplies this queue. No expected
        // voice/cache byte from a later frame is loaded into current state.
        for(int32 I=0;I<Queue.Num();++I)Driver[0x370+I]=Queue[I];
        const auto& Words=Row->GetArrayField(TEXT("input_words"));
        if(Words.Num()!=6){AddError(Label+TEXT(" source register input is invalid"));return false;}
        for(int32 I=0;I<6;++I)Input[I]=uint16(Words[I]->AsNumber());
        Events.Reset();uint32 Returned=0;uint64 Instructions=0;
        const uint32 Arguments[]={0x1f611cu,0x502u,InputAddress,0};
        Result=Library.CallOriginal(0x19e8b8u+0x35a31u,Arguments,Returned,Instructions);
        if(!Result.ok){AddError(Label+TEXT(": ")+UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        FSHAHash Hash;FSHA1::HashBuffer(Driver.GetData(),Driver.Num(),Hash.Hash);
        if(!TestEqual(Label+TEXT(" complete MDI equals original16-bit execution"),Hash.ToString().ToLower(),Row->GetStringField(TEXT("mdi_sha1"))))return false;
        const auto ExpectedPorts=Decode(Row->GetStringField(TEXT("ports_hex")));
        if(!TestTrue(Label+TEXT(" every original OPL write and delay cycle matches"),Events==ExpectedPorts))return false;
        const auto& Output=Row->GetArrayField(TEXT("output_words"));
        if(Output.Num()!=6){AddError(Label+TEXT(" source register output is invalid"));return false;}
        for(int32 I=0;I<6;++I)if(!TestEqual(Label+FString::Printf(TEXT(" reply word%d"),I),uint32(Reply.output[I]),uint32(Output[I]->AsNumber())))return false;
        if(!TestTrue(Label+TEXT(" original35A31 returns signedAX and both nesting counters"),Returned==1&&Depth==0&&Nesting==0))return false;
        ExpectedWrites+=uint64(Row->GetIntegerField(TEXT("port_writes")));ExpectedReads+=uint64(Row->GetIntegerField(TEXT("delay_reads")));
    }
    TestEqual(TEXT("Only7 of the12 recorded callbacks actually call502"),Calls,uint32(7));
    TestEqual(TEXT("Original3C85B does not read unused AX/BX input words"),UnusedInputReads,uint32(0));
    TestEqual(TEXT("Original OPL write count"),Stats.portWrites,ExpectedWrites);
    TestEqual(TEXT("Original I/O delay count"),Stats.delayReads,ExpectedReads);
    AddInfo(TEXT("Same physical MDI lifetime across seven original502 calls; delay-read AL stays unknown throughout native execution. This covers software driver state and the OPL command protocol. DPMI kernel stack effects, IRQ timing, OPL synthesis and DMA remain separate device boundaries."));
    return !HasAnyErrors();
}
#endif
