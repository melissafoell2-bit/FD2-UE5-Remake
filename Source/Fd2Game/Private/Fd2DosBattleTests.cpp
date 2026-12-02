#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Fd2DosBattle.h"
#include "Fd2DosDatabase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalSpellCallerTest,"Fd2.Dos.OriginalSpellCaller",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalSpellCallerTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error)){AddError(Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;
    if(!FFd2DosDatabase::Build(Assets.Data(),Data,Error)||!FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error))
    {AddError(Error);return false;}
    FString Text;TSharedPtr<FJsonObject> Saved;TArray<uint8> GameBytes,ContextBytes;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-spell0-precast.fd2")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Saved)||!Saved||
       !FBase64::Decode(Saved->GetStringField(TEXT("core")),GameBytes)||!FBase64::Decode(Saved->GetStringField(TEXT("source_context")),ContextBytes))
    {AddError(TEXT("Missing unchanged legal precast fixture"));return false;}
    std::string ResultSave;
    for(const double Delta:{1./240.,.25,1.})
    {
        fd2::Game Game;fd2::SourceRuntimeContext Context;
        if(!Game.LoadDatabase(Data)||!Game.Deserialize(std::string_view(reinterpret_cast<const char*>(GameBytes.GetData()),GameBytes.Num()))||
           !Context.Configure(Game,SourceData)||!Context.Deserialize(std::string_view(reinterpret_cast<const char*>(ContextBytes.GetData()),ContextBytes.Num())))
        {AddError(TEXT("Unable to restore legal precast state"));return false;}
        Context.BindGlobal(0x3ef1,1,1);Context.BindGlobal(0x1e62,1,1); // explicit native device/SFX inputs
        FFd2DosBattle Battle;Battle.Initialize(Assets.Data());Battle.SetSourceState(&Context.State());
        FFd2IndexedCanvas Canvas;Canvas.Clear(37);auto Hud=[](const fd2::Unit&,FIntPoint){};
        if(!TestTrue(TEXT("Legal offensive cast"),Game.Cast(fd2::RuntimeSlot(1),fd2::SpellId(0),{15,14}).ok))return false;
        Battle.Advance(Game,Assets,&Context,0.,true);Battle.Render(Game,Assets,Canvas,Hud);
        TestEqual(TEXT("Field fade precedes spell"),Battle.Diagnostics()->GetIntegerField(TEXT("transition_stage")),1);
        Battle.Advance(Game,Assets,&Context,.126,true);Battle.Render(Game,Assets,Canvas,Hud);
        TestEqual(TEXT("Field fade is still active at126ms"),Battle.Diagnostics()->GetIntegerField(TEXT("transition_stage")),1);
        TestEqual<fd2::Number>(TEXT("No MP charge before original cast marker"),Game.FindUnit(fd2::RuntimeSlot(1))->mp,14);
        Battle.Advance(Game,Assets,&Context,.002,true);Battle.Render(Game,Assets,Canvas,Hud);
        TestEqual(TEXT("Field fade completes at128ms"),Battle.Diagnostics()->GetIntegerField(TEXT("transition_stage")),2);
        TestEqual(TEXT("Entry copies carry no artificial frame wait"),Battle.Diagnostics()->GetIntegerField(TEXT("entry_viewport_copies")),9);
        bool SawReturnFade=false;int32 Iterations=0,PreviousMarkers=0;
        for(;Iterations<4096 && (Game.HasPendingAction()||Battle.Visible());++Iterations)
        {
            const int32 HpBefore=Game.FindUnit(fd2::RuntimeSlot(16))->hp;
            Battle.Advance(Game,Assets,&Context,Delta,Delta<.01);
            if(!Battle.Error().IsEmpty()){AddError(Battle.Error());return false;}
            if(Battle.Visible())Battle.Render(Game,Assets,Canvas,Hud);
            const int32 Stage=Battle.Diagnostics()->GetIntegerField(TEXT("transition_stage"));
            const auto DrawState=Battle.Diagnostics()->GetObjectField(TEXT("spell_presentation"));
            const int32 Markers=DrawState->GetIntegerField(TEXT("hit_markers"));
            if(Delta<.01 && Markers>PreviousMarkers)
                TestEqual(TEXT("Original VGA hit frame retains preceding HUD HP"),DrawState->GetIntegerField(TEXT("drawn_target_hp")),HpBefore);
            PreviousMarkers=Markers;
            if(Stage==5)
            {
                SawReturnFade=true;
                TestTrue(TEXT("Caller death cleanup waits for field fade"),Game.HasPendingAction());
            }
            Battle.DrainAudio();Battle.DrainSourceAudio();
        }
        TestTrue(TEXT("Caller completes with bounded catchup"),Iterations<4096);
        // A quarter-second step can consume the entire130ms return fade, so
        // only the fine clock promises an observable intermediate stage.
        if(Delta<.01)TestTrue(TEXT("Field fade is observed"),SawReturnFade);
        TestEqual<fd2::Number>(TEXT("Single cast cost"),Game.FindUnit(fd2::RuntimeSlot(1))->mp,12);
        TestEqual<fd2::Number>(TEXT("Source target HP completes"),Game.FindUnit(fd2::RuntimeSlot(16))->hp,0);
        const auto Spell=Battle.Diagnostics()->GetObjectField(TEXT("spell_presentation"));
        TestEqual(TEXT("All seven source hit markers committed"),Spell->GetIntegerField(TEXT("hit_markers")),7);
        const auto& Receipts=Spell->GetArrayField(TEXT("target_receipts"));
        if(!TestEqual(TEXT("One original target produces one receipt"),Receipts.Num(),1))return false;
        const auto Receipt=Receipts[0]->AsObject();
        TestEqual(TEXT("Receipt retains original selected target"),Receipt->GetIntegerField(TEXT("target")),16);
        TestTrue(TEXT("Receipt finishes only after the original target consumer"),Receipt->GetBoolField(TEXT("complete")));
        TestFalse(TEXT("The unchanged fixture is a source hit"),Receipt->GetBoolField(TEXT("miss")));
        TestEqual(TEXT("Receipt observes initial HP"),Receipt->GetIntegerField(TEXT("hp_before")),10);
        TestEqual(TEXT("Receipt observes committed final HP"),Receipt->GetIntegerField(TEXT("hp_after")),0);
        TestEqual(TEXT("Every original multihit ordinal is retained"),Receipt->GetArrayField(TEXT("hits")).Num(),7);
        if(ResultSave.empty())ResultSave=Game.Serialize();
        else TestTrue(TEXT("Large frame delta preserves full rules and RNG state"),Game.Serialize()==ResultSave);
    }
    return true;
}
#endif
