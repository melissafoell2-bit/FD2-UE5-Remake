#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosStory.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalEndingReviewFixturesTest,"Fd2.Dos.OriginalEndingReviewFixtures",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalEndingReviewFixturesTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;fd2::Database Data;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)||!FFd2DosDatabase::Build(Assets.Data(),Data,Error))
    {AddError(Error);return false;}
    for(const int32 SourceMap:{26,29})
    {
        fd2::Game Game;FFd2DosStory Story;double Time=0.;
        Story.SetSourceAudioHost(true,true);
        if(!Game.LoadDatabase(Data)||!Game.NewGame(0x1234,fd2::ChapterId(1))||
           !Story.Initialize(Assets.Data(),Game,Error)||!Story.BeginIntro(1,Error))
        {AddError(Error);return false;}
        const auto AdvanceToIdle=[&](const TCHAR* Label)
        {
            for(int32 Step=0;Step<120000 && Story.Presentation().Active;++Step)
            {
                Time+=1./60.;Story.Advance(1./60.,Time);
                if(Story.Presentation().AwaitingConfirmation)Story.Confirm();
                if(Story.Presentation().Faulted)
                {AddError(FString::Printf(TEXT("%s PC%x: %s"),Label,Story.Presentation().SourcePc,*Story.Presentation().Error));return false;}
            }
            return TestTrue(FString(Label)+TEXT(" original caller returned"),Story.Presentation().Completed&&!Story.Presentation().Active);
        };
        if(!AdvanceToIdle(TEXT("Actual B0")))return false;
        auto* Context=Story.SourceRuntime();if(!Context)return false;
        // Explicit review party, not a claim that all recruitment episodes
        // were naturally played. Real E9ED initializes every complete record.
        for(const uint8 Identity:{3,5,8,11,21,24,1,2,6,7,10,12})
        {
            fd2::ScriptVm Args;
            if(!Args.MapMemory(0x71000000u,{0,0,0,0,Identity,0,0,0}))return false;
            Args.SetRegister(fd2::VmRegister::Esp,0x71000000u);
            const auto Result=Context->Call(Args,{0xe9ed,0,0});
            if(Result.disposition!=fd2::VmCallDisposition::Completed)
            {AddError(UTF8_TO_TCHAR(Result.message.c_str()));return false;}
        }
        if(!TestEqual(TEXT("Actual16 source records supply late drama and speakers"),static_cast<int32>(Game.State().party.size()),16))return false;
        for(const auto& Member:Game.State().party)for(const auto& Item:Member.inventory)
            if(!Item.Empty()&&Item.item.value==100){AddError(TEXT("Alternate ending fixture must not own the sky-key item"));return false;}
        if(!Story.BeginIntro(SourceMap+1,Error)){AddError(Error);return false;}
        if(!AdvanceToIdle(*FString::Printf(TEXT("Actual B%d"),SourceMap)))return false;
        if(!TestEqual(TEXT("Source intro ends on its original field"),Context->State().field.value,SourceMap))return false;
        uint32 OriginalAudio=0;
        if(SourceMap==26)
        {
            if(!Context->ReadGlobal(0x3b13,4,OriginalAudio)||
               !TestEqual(TEXT("Actual B26 itself leaves its last80 resource live"),Story.ResourceChunk(OriginalAudio),80))return false;
        }
        // Declared gate inputs only. No outcome, dispatch address, resource
        // handle, sound load, phase or RNG is patched. Real player Wait will
        // execute the source C gate and select the original A branch in PIE.
        for(const auto& Unit:Game.State().units)if(Unit.camp!=fd2::Camp::Friend)
            if(Context->WriteMemory(fd2::SourceRuntimeContext::UnitBuffer+Unit.slot.value*80+5,1,1)!=fd2::VmMemoryResult::Handled)return false;
        Story.PullSourcePresentation();
        FString Source,Machine;
        if(!Story.SaveRuntimeState(Source,Machine,Error)||!Story.ValidateRuntimeState(Game,Source,Machine,Error))
        {AddError(Error);return false;}
        const auto Core=Game.Serialize();fd2::Game Restored;FFd2DosStory RestoredStory;
        if(!Restored.LoadDatabase(Data)||!Restored.Deserialize(Core)||!RestoredStory.Initialize(Assets.Data(),Restored,Error)||
           !RestoredStory.RestoreRuntimeState(Source,Machine,Error)||!TestTrue(TEXT("Strict restore preserves all Core bytes"),Restored.Serialize()==Core))
        {AddError(Error);return false;}
        if(SourceMap==26 && !TestEqual(TEXT("Serialized realB26 sound allocation remains live"),RestoredStory.ResourceChunk(OriginalAudio),80))return false;
        auto Row=MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("format"),TEXT("fd2-dos-unreal-checkpoint"));Row->SetNumberField(TEXT("version"),1);
        Row->SetStringField(TEXT("core"),FBase64::Encode(reinterpret_cast<const uint8*>(Core.data()),Core.size()));
        Row->SetNumberField(TEXT("chapter"),Game.State().chapter.value);Row->SetBoolField(TEXT("campaign_bound"),true);
        Row->SetStringField(TEXT("source_context"),Source);Row->SetStringField(TEXT("source_vm"),Machine);
        Row->SetNumberField(TEXT("camera_x"),Story.Presentation().CameraCell.X*24);Row->SetNumberField(TEXT("camera_y"),Story.Presentation().CameraCell.Y*24);
        Row->SetNumberField(TEXT("cursor_x"),Story.Presentation().CursorCell.X);Row->SetNumberField(TEXT("cursor_y"),Story.Presentation().CursorCell.Y);
        Row->SetStringField(TEXT("surface"),TEXT("field"));
        Row->SetStringField(TEXT("qa_provenance"),TEXT("SYNTHETIC LATE REVIEW INPUT: ActualB0 then16 realE9ED named records, actual completeB26/B29 intro, declared nonfriend dead flags. No injected sound allocation, outcome, RNG or script jump. ActualB26 bank80 lifetime is preserved through strict save/restore. Normal playerWait must run realC/A. Not natural campaign, recruitment or freed-memory proof."));
        FString Json;FJsonSerializer::Serialize(Row,TJsonWriterFactory<>::Create(&Json));
        const FString Path=FPaths::ProjectSavedDir()/FString::Printf(TEXT("Checks/ending28-a%d-before-gate.fd2"),SourceMap);
        if(!FFileHelper::SaveStringToFile(Json,*Path,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))return false;
        AddInfo(FString::Printf(TEXT("Prepared declared originalA%d review input after actualB%d intro; not natural progression"),SourceMap,SourceMap));
    }
    return true;
}
#endif
