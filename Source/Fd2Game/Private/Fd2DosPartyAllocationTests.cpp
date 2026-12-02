#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2SourceRuntime.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2DosPartyAllocationTest,"Fd2.Dos.OriginalPartyAllocation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2DosPartyAllocationTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;fd2::SourceRuntimeData SourceData;FString Error,Text;
    TArray<uint8> Initial;TSharedPtr<FJsonObject> Original;
    const FString Fixtures=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures");
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error) ||
       !FFileHelper::LoadFileToArray(Initial,*(Fixtures/TEXT("initial-party-A00.bin"))) ||
       !FFileHelper::LoadFileToString(Text,*(Fixtures/TEXT("party-inheritance-source.json"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Original) || !Original)
    {AddError(Error.IsEmpty()?TEXT("Original E9ED/A00 fixtures unavailable"):Error);return false;}
    if(!TestEqual(TEXT("Actual original A00 input size"),Initial.Num(),0xa00))return false;
    uint8 InputDigest[20];FSHA1::HashBuffer(Initial.GetData(),Initial.Num(),InputDigest);
    if(!TestEqual(TEXT("Pinned original startup allocation input"),BytesToHex(InputDigest,20).ToLower(),
        FString(TEXT("9236decb9f3b2cad9b95aeffc58f7f4396a5553e"))))return false;
    const auto Ok=[this](fd2::CommandResult Result){if(!Result.ok)AddError(UTF8_TO_TCHAR(Result.message.c_str()));return Result.ok;};
    const auto Setup=[&](fd2::Game& Game,fd2::SourceRuntimeContext& Context)
    {
        return Ok(Game.LoadDatabase(Data)) && Ok(Game.NewGame(1234,fd2::ChapterId(1))) &&
               Ok(Context.Configure(Game,SourceData)) && Ok(Context.ResetNewGame());
    };
    const auto Invoke=[&](fd2::SourceRuntimeContext& Context,uint32 Address,std::vector<uint32> Arguments)
    {
        // Only a valid ABI stack for the adapter. The expected records were
        // produced by the separately retained original x86 E9ED instruction run.
        fd2::ScriptProgram Program;Program.id="party-adapter-ABI";Program.entry=Address;
        Program.instructions={{Address,1,"ret",""}};fd2::ScriptVm Vm;
        if(!Ok(Vm.LoadPrograms({Program},Data.sourceVariant)) || !Ok(Vm.Start(Address,{},Arguments)))
            return fd2::VmCallResult{fd2::VmCallDisposition::Fault,false,0,"ABI setup failed"};
        return Context.Call(Vm,{Address,0,0});
    };
    const auto Read=[&](fd2::SourceRuntimeContext& Context,uint32 Address)
    {
        uint32 Value=0;return Context.ReadMemory(Address,1,Value)==fd2::VmMemoryResult::Handled?static_cast<int32>(Value):-1;
    };
    auto Report=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows;int32 Compared=0,Mismatches=0;
    bool Passed=true;
    const auto Require=[&](bool Value,const TCHAR* Label){Passed=TestTrue(Label,Value)&&Passed;return Value;};
    std::vector<uint8> Known(Initial.Num(),1);const std::span<const uint8> Bytes(Initial.GetData(),Initial.Num());
    fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!Setup(Game,Context) || !Ok(Context.BindInitialPartyAllocation(Bytes,Known)))return false;
    const auto& Cases=Original->GetArrayField(TEXT("cases"));
    for(const auto& Value:Cases)
    {
        const auto Case=Value->AsObject();const int32 Identity=Case->GetIntegerField(TEXT("identity"));
        const int32 Slot=Case->GetIntegerField(TEXT("slot"));const auto Result=Invoke(Context,0xe9ed,{static_cast<uint32>(Identity)});
        if(!Require(Result.disposition==fd2::VmCallDisposition::Completed,TEXT("Original named constructor completed from actual A00")))
        {AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        const FString Hex=Case->GetStringField(TEXT("raw80"));uint8 Expected[80];
        if(!Require(Hex.Len()==160 && HexToBytes(Hex,Expected)==80,TEXT("Original full80 reference record")))return false;
        auto Row=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Differences;
        for(int32 Offset=0;Offset<80;++Offset)
        {
            const int32 Actual=Read(Context,fd2::SourceRuntimeContext::PartyBuffer+Slot*80+Offset);++Compared;
            if(Actual!=Expected[Offset])
            {
                auto Difference=MakeShared<FJsonObject>();Difference->SetNumberField(TEXT("offset"),Offset);
                Difference->SetNumberField(TEXT("expected_original"),Expected[Offset]);Difference->SetNumberField(TEXT("actual"),Actual);
                Differences.Add(MakeShared<FJsonValueObject>(Difference));++Mismatches;
            }
        }
        Row->SetNumberField(TEXT("identity"),Identity);Row->SetNumberField(TEXT("slot"),Slot);Row->SetArrayField(TEXT("differences"),Differences);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Require(Compared==320 && Mismatches==0,TEXT("All four constructed party records equal original x86 output at every byte"));
    Require(Game.State().party[1].facing==0 && Game.State().party[3].facing==0 &&
        Read(Context,fd2::SourceRuntimeContext::PartyBuffer+80+3)==0xc1 &&
        Read(Context,fd2::SourceRuntimeContext::PartyBuffer+240+3)==0xef,
        TEXT("Inherited raw C1/EF facing is preserved without invalid typed gameplay directions"));
    Require(Game.State().party[0].inventory[6].Empty() && Game.State().party[0].inventory[7].Empty() &&
        Game.State().party[0].inventory[6].item.value==Initial[0x17] && Game.State().party[0].inventory[7].item.value==Initial[0x19],
        TEXT("Empty inventory slots retain the actual old item bytes for future compaction"));
    if(!Ok(Context.ReloadField(fd2::MapId(0),true)))return false;
    for(int32 Slot=0;Slot<4;++Slot)
    {
        const auto* Unit=Game.FindUnit(fd2::RuntimeSlot(Slot));
        Require(Unit && Unit->facing==0 && Read(Context,fd2::SourceRuntimeContext::UnitBuffer+Slot*80+3)==0 &&
            Read(Context,fd2::SourceRuntimeContext::UnitBuffer+Slot*80+4)==0 &&
            Read(Context,fd2::SourceRuntimeContext::UnitBuffer+Slot*80+0x34)==Initial[Slot*80+0x34],
            TEXT("DFD5 deployment overrides position/facing scratch and retains inherited byte34"));
    }
    const auto Core=Game.Serialize(),Source=Context.Serialize();fd2::Game Restored;fd2::SourceRuntimeContext RestoredContext;
    if(!Setup(Restored,RestoredContext) || !Ok(Restored.Deserialize(Core)) || !Ok(RestoredContext.Deserialize(Source)))return false;
    Require(Source[4]==16 && RestoredContext.State().partyAllocationBound && Restored.Serialize()==Core && RestoredContext.Serialize()==Source,
        TEXT("Version16 restores the same raw allocation and typed records exactly"));
    const auto Checkpoint=Invoke(RestoredContext,0xec4e,{});
    Require(Checkpoint.disposition==fd2::VmCallDisposition::Completed &&
        Read(RestoredContext,fd2::SourceRuntimeContext::PartyBuffer+240+3)==0 &&
        Read(RestoredContext,fd2::SourceRuntimeContext::PartyBuffer+240+0x34)==Initial[240+0x34],
        TEXT("EC4E writes deployed facing back while preserving inherited byte34"));
    std::vector<int32> BeforeOrder;
    for(int32 Offset=0;Offset<0xa00;++Offset)BeforeOrder.push_back(Read(RestoredContext,fd2::SourceRuntimeContext::PartyBuffer+Offset));
    // An explicit returned-outro fixture exercises the public Town API here.
    // No battle victory, source A playback, or natural campaign is claimed.
    Restored.SetSourceOutcomeManaged(true);fd2::SourceDispatch Dispatch;fd2::SourceDispatchCompletion Completion;
    if(!Ok(Restored.ResolveStoryOutcome(fd2::BattleOutcome::Victory)) ||
       !Ok(RestoredContext.BeginDispatch({fd2::SourceDispatchKind::Outro,fd2::ChapterId(1)},Dispatch)) ||
       !Ok(RestoredContext.BindGlobal(0x3c03,4,1)))return false;
    fd2::VmState Returned;Returned.halted=true;
    if(!Ok(RestoredContext.CompleteDispatch(Returned,Completion)) ||
       !Ok(RestoredContext.ReorderParty({fd2::PartyIndex(0),fd2::PartyIndex(3),fd2::PartyIndex(1),fd2::PartyIndex(2)})))return false;
    bool OrderMatches=true;
    for(int32 Offset=0;Offset<0xa00;++Offset)
    {
        const int32 Order[4]={0,3,1,2};
        const int32 OriginalOffset=Offset<320?Order[Offset/80]*80+Offset%80:Offset;
        if(Read(RestoredContext,fd2::SourceRuntimeContext::PartyBuffer+Offset)!=BeforeOrder[OriginalOffset])OrderMatches=false;
    }
    Require(OrderMatches && Restored.State().party[0].sourceIdentityByte8==0 && Restored.State().party[1].sourceIdentityByte8==30,
        TEXT("Party order moves all80 byte records with their owner and retains the unused A00 tail"));

    fd2::Game SparseGame;fd2::SourceRuntimeContext Sparse;
    if(!Setup(SparseGame,Sparse))return false;
    auto SparseKnown=Known;SparseKnown[4]=0;SparseKnown[9]=0;SparseKnown[0x34]=0;SparseKnown[999]=0;
    if(!Ok(Sparse.BindInitialPartyAllocation(Bytes,SparseKnown)))return false;
    Require(Invoke(Sparse,0xe9ed,{0}).disposition==fd2::VmCallDisposition::Completed &&
        Read(Sparse,fd2::SourceRuntimeContext::PartyBuffer+4)==-1 &&
        Read(Sparse,fd2::SourceRuntimeContext::PartyBuffer+9)==0 &&
        Read(Sparse,fd2::SourceRuntimeContext::PartyBuffer+0x34)==-1 &&
        Read(Sparse,fd2::SourceRuntimeContext::PartyBuffer+999)==-1 &&
        Read(Sparse,fd2::SourceRuntimeContext::PartyBuffer+998)==Initial[998],
        TEXT("Unknown inherited bytes stay unknown; original EA91 alone makes byte9 known"));
    fd2::Game UnknownGame;fd2::SourceRuntimeContext Unknown;
    if(!Setup(UnknownGame,Unknown))return false;
    auto MissingTail=Known;MissingTail[0x17]=0;if(!Ok(Unknown.BindInitialPartyAllocation(Bytes,MissingTail)))return false;
    const auto BeforeCore=UnknownGame.Serialize(),BeforeSource=Unknown.Serialize();
    Require(Invoke(Unknown,0xe9ed,{0}).disposition==fd2::VmCallDisposition::Fault &&
        UnknownGame.Serialize()==BeforeCore && Unknown.Serialize()==BeforeSource,
        TEXT("Unknown empty item byte rejects before mutating the original party count or record"));
    fd2::Game LegacyGame;fd2::SourceRuntimeContext Legacy;
    if(!Setup(LegacyGame,Legacy))return false;
    const auto LegacySave=Legacy.Serialize();
    Require(LegacySave[4]==15 && Ok(Legacy.Deserialize(LegacySave)) && !Legacy.State().partyAllocationBound &&
        Read(Legacy,fd2::SourceRuntimeContext::PartyBuffer+999)==-1 && Legacy.Serialize()==LegacySave,
        TEXT("Unbound version15 saves do not acquire a new startup heap seed"));

    Report->SetBoolField(TEXT("ok"),Passed);Report->SetNumberField(TEXT("compared_original_bytes"),Compared);
    Report->SetNumberField(TEXT("original_byte_mismatches"),Mismatches);Report->SetArrayField(TEXT("constructors"),Rows);
    Report->SetStringField(TEXT("scope"),TEXT("Actual UE adapter against four separately replayed original E9ED records from a captured original A00 input. Does not prove production startup heap ownership or natural new-game reachability."));
    const FString Directory=FPaths::ProjectSavedDir()/TEXT("Checks");IFileManager::Get().MakeDirectory(*Directory,true);
    FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Text));
    if(!FFileHelper::SaveStringToFile(Text,*(Directory/TEXT("party-allocation34-native.json")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
    return Passed;
}
#endif
