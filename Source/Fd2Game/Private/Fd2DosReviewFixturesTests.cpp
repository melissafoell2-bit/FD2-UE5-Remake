#if WITH_DEV_AUTOMATION_TESTS
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"
#include "Fd2SourceRuntime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

// Isolated, explicit review state for the actual town menu/RHI path. The
// original natural town checkpoint and every occupied save slot stay intact.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2TownReviewFixtures,"Fd2.Dos.TownReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2TownReviewFixtures::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;TSharedPtr<FJsonObject> Base;
    fd2::Database Data;fd2::SourceRuntimeData Source;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,Source,Error)||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-town-review-base.fd2")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base)||!Base)
    {AddError(Error.IsEmpty()?TEXT("Missing natural town review inputs"):Error);return false;}
    if(!TestEqual(TEXT("Review retains real interchapter town"),Base->GetStringField(TEXT("surface")),FString(TEXT("town"))))return false;
    TArray<uint8> CoreBytes,ContextBytes;
    if(!FBase64::Decode(Base->GetStringField(TEXT("core")),CoreBytes)||!FBase64::Decode(Base->GetStringField(TEXT("source_context")),ContextBytes))return false;
    const auto Ok=[this](fd2::CommandResult R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    fd2::Game Game;fd2::SourceRuntimeContext Context;
    if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
       !Ok(Context.Configure(Game,Source))||!Ok(Context.Deserialize(std::string_view(reinterpret_cast<const char*>(ContextBytes.GetData()),ContextBytes.Num()))))return false;
    const auto Rng=Game.State().rng;
    const uint32 Address=fd2::SourceRuntimeContext::PartyBuffer+80;
    if(!TestTrue(TEXT("Synthetic casualty source flags and HP only"),Context.WriteMemory(Address+5,1,0x81)==fd2::VmMemoryResult::Handled &&
        Context.WriteMemory(Address+0x40,2,0)==fd2::VmMemoryResult::Handled)||!Ok(Context.BindGlobal(0x3bf3,4,5000)))return false;
    int Cost=0;if(!Ok(Context.PartyRevivalCost(fd2::PartyIndex(1),Cost)))return false;
    TestEqual(TEXT("Review construction consumes no RNG"),Game.State().rng,Rng);
    const auto Core=Game.Serialize(),State=Context.Serialize();
    const FString SourceText=FBase64::Encode(reinterpret_cast<const uint8*>(State.data()),State.size());
    FFd2DosStory Story;
    if(!Story.Initialize(Assets.Data(),Game,Error)||!Story.ValidateRuntimeState(Game,SourceText,Base->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error);return false;}
    auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
    Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
    Row->SetStringField(TEXT("source_context"),SourceText);
    Row->SetStringField(TEXT("qa_provenance"),TEXT("SYNTHETIC REVIEW ONLY: natural B0 victory/Town checkpoint, persistent party member1 flags0x81 HP0 and cash5000 via original source writes. Not a natural casualty or campaign acceptance. MP, RNG and VM remain unchanged."));
    Row->SetNumberField(TEXT("qa_member"),1);Row->SetNumberField(TEXT("qa_cost"),Cost);
    FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
    return FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/TEXT("Checks/town19-review.fd2")),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
#endif
