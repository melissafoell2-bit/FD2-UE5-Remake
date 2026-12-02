#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosBattle.h"
#include "Fd2DosDatabase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalPlayerAttackOptionTest,"Fd2.Dos.OriginalPlayerAttackOption",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalPlayerAttackOptionTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error,Text;fd2::Database Data;fd2::SourceRuntimeData SourceData;
    TSharedPtr<FJsonObject> Saved;TArray<uint8> GameBytes,ContextBytes;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error) || !FFd2DosDatabase::Build(Assets.Data(),Data,Error) ||
       !FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error) ||
       !FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Saved) || !Saved ||
       !FBase64::Decode(Saved->GetStringField(TEXT("core")),GameBytes) ||
       !FBase64::Decode(Saved->GetStringField(TEXT("source_context")),ContextBytes))
    {AddError(Error.IsEmpty()?TEXT("Missing legal player attack fixture"):Error);return false;}
    std::string Baseline;TArray<FString> BaselineSounds;
    for(bool Animation:{true,false})for(double Delta:{1./240.,.25})
    {
        fd2::Game Game;fd2::SourceRuntimeContext Context;
        if(!Game.LoadDatabase(Data) || !Game.Deserialize(std::string_view(reinterpret_cast<const char*>(GameBytes.GetData()),GameBytes.Num())) ||
           !Context.Configure(Game,SourceData) || !Context.Deserialize(std::string_view(reinterpret_cast<const char*>(ContextBytes.GetData()),ContextBytes.Num())))
        {AddError(TEXT("Unable to restore unchanged player attack checkpoint"));return false;}
        Context.BindGlobal(0x3af9,1,Animation?0:1);
        FFd2DosBattle Battle;Battle.Initialize(Assets.Data());Battle.SetSourceState(&Context.State());
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);auto Hud=[](const fd2::Unit&,FIntPoint){};
        if(!TestTrue(TEXT("Sol legally attacks adjacent source slot16"),Game.Attack(fd2::RuntimeSlot(0),fd2::RuntimeSlot(16)).ok))return false;
        const auto Rng=Game.State().rng;
        Battle.Advance(Game,Assets,&Context,0.,Animation);Battle.Render(Game,Assets,Canvas,Hud);
        TestEqual(TEXT("Player1670E enters full2B9F8 under either3AF9 setting"),Battle.Diagnostics()->GetIntegerField(TEXT("transition_stage")),1);
        TestTrue(TEXT("Entry preserves pending caller"),Game.HasPendingAction());
        TestEqual(TEXT("No combat random draw before entry fade"),Game.State().rng,Rng);
        TArray<FString> Sounds;int32 Iterations=0;
        for(;Iterations<12000 && (Battle.Visible() || (Game.HasPendingAction() &&
            Game.State().pending.steps[Game.State().pending.cursor].kind!=fd2::StepKind::PhysicalCleanup));++Iterations)
        {
            Battle.Advance(Game,Assets,&Context,Delta,Animation);
            if(!Battle.Error().IsEmpty()){AddError(Battle.Error());return false;}
            if(Battle.Visible())Battle.Render(Game,Assets,Canvas,Hud);
            for(const auto& Cue:Battle.DrainAudio())Sounds.Add(Cue);
            for(const auto& Cue:Battle.DrainSourceAudio())Sounds.Add(FString::Printf(TEXT("%d:%d"),Cue.Chunk,Cue.Sub));
        }
        TestTrue(TEXT("Full original player attack returns to caller"),Iterations<12000);
        TestTrue(TEXT("Original physical sound events are retained"),!Sounds.IsEmpty());
        TestTrue(TEXT("Full caller defers original death/rewards until cleanup"),Game.HasPendingAction()&&
            Game.State().pending.steps[Game.State().pending.cursor].kind==fd2::StepKind::PhysicalCleanup);
        if(Baseline.empty()){Baseline=Game.Serialize();BaselineSounds=Sounds;}
        else
        {
            TestTrue(TEXT("Player option and catchup retain complete rules/RNG state"),Baseline==Game.Serialize());
            TestTrue(TEXT("Player option and catchup retain ordered sound events"),BaselineSounds==Sounds);
        }
    }
    return true;
}
#endif
