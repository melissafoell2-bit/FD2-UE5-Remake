#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosStory.h"
#include "Fd2DosDatabase.h"
#include "Fd2Core.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSourcePoseByteTest,"Fd2.Dos.OriginalSourcePoseByte",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSourcePoseByteTest::RunTest(const FString&)
{
    const FString Root=FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/source-pose44");
    FString Error,ProofText;TArray<uint8> Saved,Source;TSharedPtr<FJsonObject> Proof;
    FFd2DosAssets Assets;fd2::Database Data;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    if(!FFileHelper::LoadFileToArray(Saved,*(Root/TEXT("natural.core")))||
       !FFileHelper::LoadFileToArray(Source,*(Root/TEXT("natural.source_context")))||
       !FFileHelper::LoadFileToString(ProofText,*(Root/TEXT("source-frame-pointer.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ProofText),Proof))return false;
    const auto Ok=[&](const fd2::CommandResult& Result){if(!Result.ok)AddError(UTF8_TO_TCHAR(Result.message.c_str()));return Result.ok;};
    auto LeafData=MakeShared<FJsonObject>(*Assets.Data());LeafData->Values.Remove(TEXT("source_startup"));
    fd2::Game Game;FFd2DosStory Story;
    if(!Ok(Game.LoadDatabase(Data))||!Ok(Game.Deserialize(std::string_view(reinterpret_cast<const char*>(Saved.GetData()),Saved.Num())))||
       !Story.Initialize(LeafData,Game,Error)||!Ok(Story.Context.Deserialize(std::string_view(reinterpret_cast<const char*>(Source.GetData()),Source.Num()))))
    {AddError(Error);return false;}
    Story.CampaignBound=true;Story.RefreshActorsFromCore();
    if(!Story.QueueDrama(24,Error)){AddError(Error);return false;}
    if(!TestEqual(TEXT("actual C5T8 actor count"),Game.State().units.size(),size_t(52))||
       !TestEqual(TEXT("original drama24 contains one pose"),Story.Actions.Num(),1))return false;
    const auto& Pose=Story.Actions[0];
    if(!TestEqual(TEXT("original last drama pair is runtime1 raw5"),Pose.Pairs.Last(),FIntPoint(1,5)))return false;
    const uint32 Address=fd2::SourceRuntimeContext::UnitBuffer+80+3;
    if(!TestTrue(TEXT("source byte write accepts original pose5"),Story.Context.WriteMemory(Address,1,5)==fd2::VmMemoryResult::Handled))return false;
    uint32 Raw=0;
    if(!TestTrue(TEXT("source byte reads back unchanged"),Story.Context.ReadMemory(Address,1,Raw)==fd2::VmMemoryResult::Handled&&Raw==5)||
       !TestEqual(TEXT("core retains raw source pose"),Game.FindUnit(fd2::RuntimeSlot(1))->facing,5)||
       !TestFalse(TEXT("ordinary directional API does not synthesize pose5"),Game.SetFacing(fd2::RuntimeSlot(1),5).ok))return false;
    for(const auto& V:Proof->GetArrayField(TEXT("captures")))
    {
        const auto Capture=V->AsObject();const int32 Phase=Capture->GetIntegerField(TEXT("phase"));
        const FString Key=Capture->GetStringField(TEXT("image_key"));const int32 Expected=FCString::Atoi(*Key.RightChop(6));
        if(!TestEqual(FString::Printf(TEXT("original FF28 cache pointer phase%d"),Phase),Story.SourceFieldIconFrame(1,5,Phase),Expected))return false;
    }
    fd2::Game Restored;if(!Ok(Restored.LoadDatabase(Data))||!Ok(Restored.Deserialize(Game.Serialize())))return false;
    if(!TestEqual(TEXT("save preserves original raw pose"),Restored.FindUnit(fd2::RuntimeSlot(1))->facing,5)||
       !Ok(Story.Context.ResetPhysicalFacings())||!TestEqual(TEXT("original10C2C restores directional zero"),Game.FindUnit(fd2::RuntimeSlot(1))->facing,0))return false;
    return true;
}
#endif
