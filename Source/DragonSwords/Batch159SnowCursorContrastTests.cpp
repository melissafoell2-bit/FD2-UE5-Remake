#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "DragonGameInstance.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StoryDirector.h"

namespace
{
TSharedPtr<FJsonObject> ParseB159Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch159SnowRegistryAndContrastAuditTest,
    "DragonSwords.TacticalCursor.SnowChaptersRegistryAndContrastAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch159SnowRegistryAndContrastAuditTest::RunTest(const FString&)
{
    FString RegRaw;
    if (!TestTrue(TEXT("Load Content/Remake/Data/tactical-registry.json"),
            FFileHelper::LoadFileToString(RegRaw, *(FPaths::ProjectContentDir() / TEXT("Remake/Data/tactical-registry.json")))))
    {
        return false;
    }
    const auto RegJson = ParseB159Json(RegRaw);
    if (!TestTrue(TEXT("Deserialize tactical-registry.json"), RegJson.IsValid()))
    {
        return false;
    }
    const auto MapsObj = RegJson->GetObjectField(TEXT("maps"));
    if (!TestEqual(TEXT("tactical-registry contains all 31 maps (0..30)"), MapsObj->Values.Num(), 31))
    {
        return false;
    }

    for (int32 Mid = 0; Mid <= 30; ++Mid)
    {
        const auto M = MapsObj->GetObjectField(FString::FromInt(Mid));
        FString Theme;
        const bool bHasTheme = M->TryGetStringField(TEXT("ground_ui_theme"), Theme);
        if (Mid == 15 || Mid == 16)
        {
            TestTrue(*FString::Printf(TEXT("Snow chapter Map %d (Ch%02d) declares ground_ui_theme == 'snow'"), Mid, Mid + 1),
                bHasTheme && Theme == TEXT("snow"));
        }
        else
        {
            TestTrue(*FString::Printf(TEXT("Non-snow Map %d preserves standard FF7R ground UI theme"), Mid),
                !bHasTheme || Theme != TEXT("snow"));
        }
    }

    // Verify Ch17 (Map 16) walkable stair treads clear banked snow drifts
    const auto M16 = MapsObj->GetObjectField(TEXT("16"));
    const auto& CurRows16 = M16->GetArrayField(TEXT("cursor_z"));
    const float Stair0Sample = float(CurRows16[27]->AsArray()[21]->AsNumber());
    const float Stair1Sample = float(CurRows16[23]->AsArray()[23]->AsNumber());
    TestTrue(TEXT("Ch17 lower staircase tread (21,27) clears banked snow (> 76.5cm)"), Stair0Sample >= 76.5f);
    TestTrue(TEXT("Ch17 upper staircase tread (23,23) clears banked snow (> 226.5cm)"), Stair1Sample >= 226.5f);

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch159LiveSnowCursorSelectionMeshTest,
    "DragonSwords.TacticalCursor.Ch16AndCh17SnowHighContrastSelectionMesh",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch159LiveSnowCursorSelectionMeshTest::RunTest(const FString&)
{
    UDragonGameInstance* GI = NewObject<UDragonGameInstance>(GetTransientPackage());
    GI->AddToRoot();
    ON_SCOPE_EXIT { GI->RemoveFromRoot(); };
    GI->SetSavesDirectoryOverride(FPaths::ProjectSavedDir() / TEXT("Checks/b159-snow-cursor-unit"));
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    auto RunMapCheck = [&](int32 Chapter, int32 CursorX, int32 CursorY, bool bExpectSnow) -> bool
    {
        if (!TestTrue(*FString::Printf(TEXT("Start chapter %d"), Chapter),
                ParseB159Json(GI->SubmitCommandJson(
                    FString::Printf(TEXT("{\"action\":\"new_game\",\"chapter\":%d,\"difficulty\":\"easy\",\"seed\":0}"), Chapter)))->GetBoolField(TEXT("ok"))))
        {
            return false;
        }
        auto State = ParseB159Json(GI->GetDiagnosticsJson());
        TArray<TSharedPtr<FJsonValue>> Range;
        for (int32 DY = -1; DY <= 1; ++DY)
        {
            for (int32 DX = -1; DX <= 1; ++DX)
            {
                auto C = MakeShared<FJsonObject>();
                C->SetNumberField(TEXT("x"), CursorX + DX);
                C->SetNumberField(TEXT("y"), CursorY + DY);
                Range.Add(MakeShared<FJsonValueObject>(C));
            }
        }
        State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), Range);
        State->GetObjectField(TEXT("player_target_selection"))->SetNumberField(TEXT("source_cursor_mode"), 1);
        State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("x"), CursorX);
        State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("y"), CursorY);

        UWorld* World = UWorld::CreateWorld(EWorldType::Game, true);
        FWorldContext& WorldCtx = GEngine->CreateNewWorldContext(EWorldType::Game);
        WorldCtx.SetCurrentWorld(World);
        ON_SCOPE_EXIT
        {
            GEngine->DestroyWorldContext(World);
            World->DestroyWorld(true);
        };
        World->SetGameInstance(GI);

        AStoryDirector* Director = World->SpawnActor<AStoryDirector>();
        Director->bTactical = true;
        World->InitializeActorsForPlay(FURL());
        if (AWorldSettings* WS = World->GetWorldSettings())
        {
            WS->NotifyBeginPlay();
            WS->NotifyMatchStarted();
        }
        Director->TacticalState = State;
        Director->ForceInitMapSelectionForTest();
        Director->ForceUpdateMapSelectionForTest();

        TestEqual(*FString::Printf(TEXT("Ch%02d IsSnowGroundUi == %d"), Chapter, bExpectSnow ? 1 : 0),
            Director->IsSnowGroundUiForTest(), bExpectSnow);

        const int32 Sec0Quads = Director->GetSelectionSec0ActiveQuadsForTest();
        const int32 Sec1Quads = Director->GetSelectionSec1ActiveQuadsForTest();
        const TArray<FLinearColor>& C0 = Director->GetSelectionSec0ColorsForTest();
        const TArray<FLinearColor>& C1 = Director->GetSelectionSec1ColorsForTest();

        if (bExpectSnow)
        {
            // 9 cells * (1 fill + 4 inner grid) + 12 outer edges * 2 (dark casing + sapphire core) = 69 quads
            TestEqual(*FString::Printf(TEXT("Ch%02d snow Sec0 quad count (fill + per-tile grid + dual-layer outer border)"), Chapter), Sec0Quads, 69);
            // 1 backing quad + 8 arms * 4 layers (shadow, dark casing, amber glow, gold core) = 33 quads
            TestEqual(*FString::Printf(TEXT("Ch%02d snow Sec1 quad count (backing + 4-layer navy/gold brackets)"), Chapter), Sec1Quads, 33);

            // Verify deep royal cobalt fill on Sec0 quad 0 (`A == 0.36`, low R/G, strong B)
            TestTrue(*FString::Printf(TEXT("Ch%02d snow movement fill is high-opacity royal cobalt"), Chapter),
                FMath::IsNearlyEqual(C0[0].A, 0.36f, 0.01f) && C0[0].B > 0.5f && C0[0].R < 0.02f);

            // Verify Sec1 includes both deep midnight-navy high-alpha casing (`A >= 0.90, Luma < 0.05`)
            // AND warm gold core (`R > 0.90, G > 0.80, A >= 0.99`)!
            bool bFoundDarkNavyCasing = false;
            bool bFoundGoldCore = false;
            for (int32 I = 0; I < Sec1Quads * 4; I += 4)
            {
                const FLinearColor& Col = C1[I];
                if (Col.A >= 0.90f && Col.R < 0.01f && Col.G < 0.02f && Col.B < 0.06f)
                {
                    bFoundDarkNavyCasing = true;
                }
                if (Col.A >= 0.99f && Col.R > 0.95f && Col.G > 0.80f && Col.B < 0.45f)
                {
                    bFoundGoldCore = true;
                }
            }
            TestTrue(*FString::Printf(TEXT("Ch%02d snow cursor emits high-alpha deep-navy casing & warm gold core"), Chapter),
                bFoundDarkNavyCasing && bFoundGoldCore);
        }
        else
        {
            // Non-snow Ch15 preserves standard 9 fill + 12 single-layer outer edges = 21 quads, and 1 + 8*3 = 25 Sec1 quads
            TestEqual(TEXT("Non-snow Ch15 preserves standard Sec0 quad count"), Sec0Quads, 21);
            TestEqual(TEXT("Non-snow Ch15 preserves standard Sec1 quad count"), Sec1Quads, 25);
            TestTrue(TEXT("Non-snow Ch15 preserves standard 0.16f fill alpha"), FMath::IsNearlyEqual(C0[0].A, 0.16f, 0.01f));
        }

        Director->CleanupStoryActorsForTest();
        return !HasAnyErrors();
    };

    if (!RunMapCheck(16, 10, 10, true)) return false;
    if (!RunMapCheck(17, 23, 36, true)) return false;
    if (!RunMapCheck(15, 38, 45, false)) return false;

    return !HasAnyErrors();
}
#endif
