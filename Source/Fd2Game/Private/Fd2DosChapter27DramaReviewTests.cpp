#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "HAL/FileManager.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2Chapter27DramaReviewFixtureTest,"Fd2.Dos.Chapter27DramaReviewFixture",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2Chapter27DramaReviewFixtureTest::RunTest(const FString&)
{
    // Declared later component input for ordinary Load -> Town -> B26 ->
    // original10DB2 RHI acceptance. This does not execute C25/A25 or a campaign.
    FFd2DosAssets Assets;fd2::Database Data;fd2::Game Game;FFd2DosStory Story;
    FString Text,Error;TSharedPtr<FJsonObject> Base;TArray<uint8> CoreBytes;
    const FString Input=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-chapter5-exit45/natural-T10.fd2");
    const auto Ok=[&](const fd2::CommandResult& R){if(!R.ok)AddError(UTF8_TO_TCHAR(R.message.c_str()));return R.ok;};
    if(!FFileHelper::LoadFileToString(Text,*Input)||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Base)||!Base||
       !Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||
       !FBase64::Decode(Base->GetStringField(TEXT("core")),CoreBytes)||!Ok(Game.LoadDatabase(Data))||
       !Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num())))||
       !Story.Initialize(Assets.Data(),Game,Error)||!Story.RestoreRuntimeState(Base->GetStringField(TEXT("source_context")),Base->GetStringField(TEXT("source_vm")),Error))
    {AddError(Error.IsEmpty()?TEXT("Missing valid retained natural T10 input"):Error);return false;}
    if(!TestEqual(TEXT("retained input chapter"),Game.State().chapter.value,5)||
       !TestEqual(TEXT("retained input map"),Game.State().map.value,4)||
       !TestEqual(TEXT("retained input turn"),Game.State().turn,10)||
       !TestEqual(TEXT("retained input RNG"),int32(Game.State().rng),53427)||
       !TestEqual(TEXT("retained persistent party"),int32(Game.State().party.size()),7))return false;
    auto* Context=Story.SourceRuntime();if(!Context){AddError(TEXT("Missing source context"));return false;}
    for(const uint8 Identity:{3,5,11,21,24,6,7,10,12})
    {
        fd2::ScriptVm Args;
        if(!Ok(Args.MapMemory(0x60000000,{0,0,0,0,Identity,0,0,0})))return false;
        Args.SetRegister(fd2::VmRegister::Esp,0x60000000);
        const auto Result=Context->Call(Args,{0xe9ed,0,0});
        if(Result.disposition!=fd2::VmCallDisposition::Completed)
        {AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
    }
    if(!TestEqual(TEXT("nine original E9ED records added"),int32(Game.State().party.size()),16))return false;
    fd2::SourceDispatch Dispatch;fd2::SourceDispatchCompletion Completion;fd2::VmState Returned;
    Returned.halted=true;
    Returned.registers=Context->State().callerRegisters.values;
    Returned.dsBase=Context->State().callerRegisters.dsBase;
    Returned.esBase=Context->State().callerRegisters.esBase;
    Returned.ssBase=Context->State().callerRegisters.ssBase;
    if(!Ok(Context->BeginDispatch({fd2::SourceDispatchKind::Outro,fd2::ChapterId(26)},Dispatch))||
       !Ok(Context->BindGlobal(0x3c03,4,26))||!Ok(Context->CompleteDispatch(Returned,Completion))||
       !Ok(Game.ResolveStoryOutcome(fd2::BattleOutcome::Victory)))return false;
    if(!TestTrue(TEXT("declared returned A25 requests ordinary Town before Intro27"),
        Completion.requiresInterchapterMenu&&Completion.next.has_value()&&
        Completion.next->kind==fd2::SourceDispatchKind::Intro&&Completion.next->chapter==fd2::ChapterId(27)))return false;
    FString Source,Machine;
    if(!Story.SaveRuntimeState(Source,Machine,Error)||!Story.ValidateRuntimeState(Game,Source,Machine,Error))
    {AddError(Error);return false;}
    const auto Core=Game.Serialize();fd2::Game Restored;FFd2DosStory RestoredStory;
    if(!Ok(Restored.LoadDatabase(Data))||!Ok(Restored.Deserialize(Core))||
       !RestoredStory.Initialize(Assets.Data(),Restored,Error)||!RestoredStory.RestoreRuntimeState(Source,Machine,Error)||
       !TestTrue(TEXT("strict restore preserves assembled Core bytes"),Restored.Serialize()==Core))
    {AddError(Error);return false;}
    if(!TestTrue(TEXT("restore preserves ordinary interchapter owner"),RestoredStory.SourceRuntime()->State().awaitingInterchapterMenu))return false;
    auto Row=MakeShared<FJsonObject>();Row->Values=Base->Values;
    Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
    Row->SetStringField(TEXT("source_context"),Source);Row->SetStringField(TEXT("source_vm"),Machine);
    Row->SetNumberField(TEXT("chapter"),27);Row->SetStringField(TEXT("surface"),TEXT("town"));
    Row->SetStringField(TEXT("qa_provenance"),TEXT("SOURCE COMPONENT REVIEW ONLY: actual C5/T10 map4 checkpoint with retained initialized source memory and52 raw units; original E9ED adds identities3,5,11,21,24,6,7,10,12 to its seven existing persistent records. Explicit returned-A25 dispatch, next-index3C03=26 and Victory outcome enables ordinary Town27. Source T10 camera/cursor remain valid. C25/A25 and natural late recruitment were not executed. No B26 PC, pose, camera, clock, audio, unknown memory or renderer is injected. Normal Load/Town departure must execute complete original B26. Not natural chapter27 arrival or campaign completion."));
    Row->SetStringField(TEXT("qa_input"),Input);Row->SetNumberField(TEXT("qa_retained_core_chapter"),5);
    Row->SetNumberField(TEXT("qa_retained_core_map"),4);Row->SetNumberField(TEXT("qa_retained_core_turn"),10);
    FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Text));
    const FString Output=FPaths::ProjectSavedDir()/TEXT("Checks/chapter27-town-source-component51c.fd2");
    IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output),true);
    if(!FFileHelper::SaveStringToFile(Text,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
    AddInfo(TEXT("Prepared explicit Town27 from natural T10 for real ordinary B26/RHI; natural C6 save is unchanged."));return true;
}
#endif
