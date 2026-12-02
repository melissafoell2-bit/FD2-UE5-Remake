#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/Base64.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "Fd2DosAssets.h"
#include "Fd2DosDatabase.h"
#include "Fd2DosFxVm.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFd2OriginalFxModesTest,"Fd2.Dos.OriginalFxModes",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FFd2OriginalFxModesTest::RunTest(const FString&)
{
    FFd2DosAssets Assets;FString Error;
    if(!TestTrue(TEXT("Load immutable source catalog"),Assets.Load(FPaths::ProjectContentDir()/TEXT("Dos"),Error))) {AddError(Error);return false;}
    fd2::Database Data;fd2::SourceRuntimeData SourceData;
    if(!TestTrue(TEXT("Build original rules data"),FFd2DosDatabase::Build(Assets.Data(),Data,Error)) ||
       !TestTrue(TEXT("Build original caller memory"),FFd2DosDatabase::BuildSourceRuntimeData(Assets.Data(),Data,SourceData,Error))) {AddError(Error);return false;}
    fd2::Game Game;fd2::SourceRuntimeContext Context;
    const auto Loaded=Game.LoadDatabase(std::move(Data));if(!TestTrue(TEXT("Rules accept catalog"),Loaded.ok))return false;
    // ReloadField intentionally clears the tactical roster before B creates
    // it. Use the captured natural B1 completion, not that incomplete stage.
    FString Saved;TSharedPtr<FJsonObject> Checkpoint;TArray<uint8> CoreBytes,ContextBytes;
    if(!FFileHelper::LoadFileToString(Saved,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/chapter2-first-control.fd2"))) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Saved),Checkpoint) || !Checkpoint ||
       !FBase64::Decode(Checkpoint->GetStringField(TEXT("core")),CoreBytes) ||
       !FBase64::Decode(Checkpoint->GetStringField(TEXT("source_context")),ContextBytes))
    {AddError(TEXT("Missing natural chapter2 caller fixture"));return false;}
    const auto Restored=Game.Deserialize(std::string_view(reinterpret_cast<const char*>(CoreBytes.GetData()),CoreBytes.Num()));
    if(!TestTrue(TEXT("Restore real source-created units"),Restored.ok) || !TestTrue(TEXT("Bind source context"),Context.Configure(Game,std::move(SourceData)).ok))return false;
    const auto SourceRestored=Context.Deserialize(std::string_view(reinterpret_cast<const char*>(ContextBytes.GetData()),ContextBytes.Num()));
    if(!TestTrue(TEXT("Restore original caller memory"),SourceRestored.ok)) {AddError(UTF8_TO_TCHAR(SourceRestored.message.c_str()));return false;}
    Context.BindGlobal(0x3ef1,1,1);Context.BindGlobal(0x1e62,1,1); // declared enabled source sample driver
    int32 Friend=-1,Enemy=-1;
    for(const auto& U:Game.State().units) if(U.Alive())
    { if(U.camp==fd2::Camp::Friend && Friend<0)Friend=U.slot.value;if(U.camp==fd2::Camp::Enemy && Enemy<0)Enemy=U.slot.value; }
    if(!TestTrue(TEXT("Actual friend and enemy actors exist"),Friend>=0&&Enemy>=0))return false;
    const auto Fx=Assets.Data()->GetObjectField(TEXT("spell_fx"));
    FFd2DosFxVm Machine;if(!TestTrue(TEXT("Load source effect programs"),Machine.Initialize(Assets.Data(),Error))) {AddError(Error);return false;}
    TArray<TSharedPtr<FJsonValue>> Cases;
    for(int32 Camp=0;Camp<2;++Camp)
    {
        const auto& Images=Fx->GetArrayField(Camp?TEXT("enemy_image_chunks"):TEXT("friend_image_chunks"));
        const auto& Sounds=Fx->GetArrayField(TEXT("audio_chunks"));
        // The friend table really has nine entries. Do not manufacture the
        // uninitialized tenth friend stack entry from the enemy table.
        for(int32 Id=0;Id<Images.Num();++Id)
        {
            const int32 Caster=Camp?Enemy:Friend;
            if(!Machine.Begin(Assets,Context,Caster,Id,Images[Id]->AsNumber(),Sounds[Id]->AsNumber(),Error)) {AddError(Error);return false;}
            int32 Modes=0,Draws=0;
            for(int32 Stage=0;Stage<3;++Stage)
            {
                int32 Count=0;
                if(!Machine.RunMode(Stage*3,Count,Error)) {AddError(Error);return false;}++Modes;
                if(!TestTrue(TEXT("Source phase count bounded"),Count>=0&&Count<=4096))return false;
                for(int32 Tick=0;Tick<Count;++Tick) for(int32 Layer=1;Layer<=2;++Layer)
                {
                    int32 Result=0;if(!Machine.RunMode(Stage*3+Layer,Result,Error)) {AddError(Error);return false;}++Modes;
                    for(const auto& Draw:Machine.Draws())
                        if(!TestNotNull(TEXT("Emitted original frame exists"),Assets.Image(Draw.Image)))return false;
                    Draws+=Machine.Draws().Num();
                }
            }
            auto Row=Machine.Diagnostics();Row->SetNumberField(TEXT("source_camp"),Camp);Row->SetNumberField(TEXT("mode_calls_this_case"),Modes);Row->SetNumberField(TEXT("draws_this_case"),Draws);
            Row->SetNumberField(TEXT("rng_after"),Game.State().rng);Cases.Add(MakeShared<FJsonValueObject>(Row));Machine.DrainAudio();
        }
    }
    auto Report=MakeShared<FJsonObject>();Report->SetArrayField(TEXT("cases"),Cases);Report->SetStringField(TEXT("scope"),TEXT("Native execution of original effect modes and frame references; gameplay cast scheduling and visual comparison are separate"));
    FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
    FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectSavedDir()/TEXT("Checks/fx-original-modes.json")));
    TestEqual(TEXT("Nine original friend and ten enemy source tables"),Cases.Num(),19);
    return true;
}
#endif
