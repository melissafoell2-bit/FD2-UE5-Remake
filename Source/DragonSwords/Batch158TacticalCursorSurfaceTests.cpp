#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "DragonGameInstance.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Fd2DosDatabase.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StoryDirector.h"

namespace
{
TSharedPtr<FJsonObject> ParseB158Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch158All31MapsBridgeWaterAndChasmAuditTest,
    "DragonSwords.TacticalCursor.All31MapsBridgeWaterAndChasmAudit",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FBatch158All31MapsBridgeWaterAndChasmAuditTest::RunTest(const FString& Parameters)
{
    FString RegRaw, DbRaw;
    if (!TestTrue(TEXT("Load Content/Remake/Data/tactical-registry.json"),
            FFileHelper::LoadFileToString(RegRaw, *(FPaths::ProjectContentDir() / TEXT("Remake/Data/tactical-registry.json")))))
    {
        return false;
    }
    if (!TestTrue(TEXT("Load Content/Dos/db.json"),
            FFileHelper::LoadFileToString(DbRaw, *(FPaths::ProjectContentDir() / TEXT("Dos/db.json")))))
    {
        return false;
    }

    const TSharedPtr<FJsonObject> RegJson = ParseB158Json(RegRaw);
    const TSharedPtr<FJsonObject> DbJson = ParseB158Json(DbRaw);
    if (!TestTrue(TEXT("Deserialize tactical-registry.json & db.json"), RegJson.IsValid() && DbJson.IsValid()))
    {
        return false;
    }

    const TSharedPtr<FJsonObject> MapsObj = RegJson->GetObjectField(TEXT("maps"));
    const TArray<TSharedPtr<FJsonValue>>& DbMaps = DbJson->GetArrayField(TEXT("maps"));
    if (!TestEqual(TEXT("tactical-registry contains all 31 maps (0..30)"), MapsObj->Values.Num(), 31))
    {
        return false;
    }

    for (int32 Mid = 0; Mid <= 30; ++Mid)
    {
        const FString Key = FString::FromInt(Mid);
        const TSharedPtr<FJsonObject> M = MapsObj->GetObjectField(Key);
        if (!TestTrue(*FString::Printf(TEXT("Map %d valid"), Mid), M.IsValid()))
        {
            return false;
        }
        const TArray<TSharedPtr<FJsonValue>>& CellZRows = M->GetArrayField(TEXT("cell_z"));
        const TArray<TSharedPtr<FJsonValue>>& CursorZRows = M->GetArrayField(TEXT("cursor_z"));
        const int32 H = CellZRows.Num();
        const int32 W = H > 0 ? CellZRows[0]->AsArray().Num() : 0;
        TestTrue(*FString::Printf(TEXT("Map %d non-empty dimensions (%dx%d)"), Mid, W, H), W > 0 && H > 0);
        TestEqual(*FString::Printf(TEXT("Map %d cursor_z row count matches cell_z"), Mid), CursorZRows.Num(), H);

        TArray<TArray<int32>> Terr;
        if (Mid < 30 && DbMaps.IsValidIndex(Mid))
        {
            const auto& TRows = DbMaps[Mid]->AsObject()->GetArrayField(TEXT("terrain"));
            TestEqual(*FString::Printf(TEXT("Map %d db terrain height matches cell_z"), Mid), TRows.Num(), H);
            Terr.SetNum(H);
            for (int32 Y = 0; Y < H; ++Y)
            {
                const auto& TRow = TRows[Y]->AsArray();
                TestEqual(*FString::Printf(TEXT("Map %d row %d width matches"), Mid, Y), TRow.Num(), W);
                Terr[Y].SetNum(W);
                for (int32 X = 0; X < W; ++X)
                {
                    Terr[Y][X] = int32(TRow[X]->AsNumber());
                }
            }
        }

        auto GetCZ = [&](int32 X, int32 Y) -> float { return float(CellZRows[Y]->AsArray()[X]->AsNumber()); };
        auto GetCurZ = [&](int32 X, int32 Y) -> float { return float(CursorZRows[Y]->AsArray()[X]->AsNumber()); };

        for (int32 Y = 0; Y < H; ++Y)
        {
            const auto& CRow = CursorZRows[Y]->AsArray();
            TestEqual(*FString::Printf(TEXT("Map %d cursor_z row %d width"), Mid, Y), CRow.Num(), W);
            for (int32 X = 0; X < W; ++X)
            {
                const float CZ = GetCZ(X, Y);
                const float CurZ = GetCurZ(X, Y);
                if (!FMath::IsFinite(CZ) || !FMath::IsFinite(CurZ) || CurZ + 0.05f < CZ)
                {
                    AddError(FString::Printf(TEXT("Map %d cell (%d,%d) invalid Z: cell_z=%.2f cursor_z=%.2f"), Mid, X, Y, CZ, CurZ));
                    return false;
                }
            }
        }

        // Chapter-specific surface invariants
        if (Mid == 0) // Ch01: Island Sea (-42cm + swell -> -38cm cursor_z; Pirate surf wading preserved)
        {
            TestTrue(TEXT("Ch01 sea cursor_z >= -38cm"), GetCurZ(1, 3) >= -38.05f && GetCurZ(2, 22) >= -38.05f);
            TestTrue(TEXT("Ch01 Pirate surf-wading cell_z preserved"), GetCZ(1, 3) < -60.f && GetCZ(2, 22) < -80.f);
        }
        else if (Mid == 2) // Ch03: River Bridge (+10cm) & River Water (-140cm)
        {
            TestTrue(TEXT("Ch03 bridge deck at +10cm"), FMath::IsNearlyEqual(GetCurZ(8, 12), 10.f, 0.5f));
            TestTrue(TEXT("Ch03 river water >= -140cm"), GetCurZ(2, 12) >= -140.05f && GetCZ(2, 12) >= -140.05f);
        }
        else if (Mid == 5) // Ch06: Pritz Harbour Sea (-46cm)
        {
            TestTrue(TEXT("Ch06 north harbour sea raised from -247cm to -46cm"), GetCZ(0, 0) >= -46.05f && GetCurZ(0, 0) >= -46.05f);
        }
        else if (Mid == 7) // Ch08: Castle Gate Drawbridge row 9 + Moat (-42cm)
        {
            for (int32 X = 11; X <= 17; ++X)
            {
                TestTrue(*FString::Printf(TEXT("Ch08 drawbridge hinge (%d,9) raised from -133cm to +75.5cm"), X),
                    GetCZ(X, 9) >= 75.f && GetCurZ(X, 9) >= 75.f);
            }
            TestTrue(TEXT("Ch08 moat water >= -42cm"), GetCZ(5, 11) >= -42.05f && GetCurZ(5, 11) >= -42.05f);
        }
        else if (Mid == 10) // Ch11: Forest Ponds
        {
            TestTrue(TEXT("Ch11 forest ponds raised above pond water (>0cm)"), GetCZ(30, 0) >= 35.f && GetCurZ(30, 0) >= 35.f);
        }
        else if (Mid == 12) // Ch13: Hasmir Lakes & Well
        {
            TestTrue(TEXT("Ch13 Hasmir lakes >= -31.5cm"), GetCZ(6, 0) >= -27.5f && GetCurZ(38, 0) >= -31.5f);
            TestTrue(TEXT("Ch13 village well (21,8) at +11.7cm"), GetCurZ(21, 8) >= 11.6f);
        }
        else if (Mid == 14) // Ch15: Laka Lake + 3 Swaying Bridges + Pier (User-reported!)
        {
            // 1. All T=1 lake cells & T=0 shallow shoreline cells have cursor_z >= -60.0 cm
            for (int32 Y = 0; Y < H; ++Y)
            {
                for (int32 X = 0; X < W; ++X)
                {
                    if (GetCurZ(X, Y) < -60.05f)
                    {
                        AddError(FString::Printf(TEXT("Ch15 cell (%d,%d) cursor_z=%.2f submerged below ZW=-60cm"), X, Y, GetCurZ(X, Y)));
                        return false;
                    }
                    if (Terr[Y][X] == 1 && GetCZ(X, Y) < -60.05f)
                    {
                        AddError(FString::Printf(TEXT("Ch15 T=1 water cell (%d,%d) cell_z=%.2f submerged below ZW=-60cm"), X, Y, GetCZ(X, Y)));
                        return false;
                    }
                }
            }
            // 2. Pier (cols 10..14, rows 20..22) at +15.0 cm
            for (int32 Y = 20; Y <= 22; ++Y)
                for (int32 X = 10; X <= 14; ++X)
                    TestTrue(*FString::Printf(TEXT("Ch15 Pier (%d,%d) at +15cm"), X, Y), FMath::IsNearlyEqual(GetCZ(X, Y), 15.f, 0.2f));
            // 3. Bridge 2 West (cols 0..17, rows 38..40), Bridge 3 East (cols 28..36, rows 38..41), Bridge 4 South (cols 21..24, rows 44..48)
            for (int32 Y = 38; Y <= 40; ++Y)
                for (int32 X = 0; X <= 17; ++X)
                    TestTrue(*FString::Printf(TEXT("Ch15 West Bridge 2 (%d,%d) on deck (cz=%.1f cur=%.1f)"), X, Y, GetCZ(X, Y), GetCurZ(X, Y)),
                        GetCZ(X, Y) > -30.f && GetCurZ(X, Y) >= GetCZ(X, Y));
            for (int32 Y = 38; Y <= 41; ++Y)
                for (int32 X = 28; X <= 36; ++X)
                    TestTrue(*FString::Printf(TEXT("Ch15 East Bridge 3 (%d,%d) on deck"), X, Y), GetCZ(X, Y) > -10.f && GetCurZ(X, Y) >= GetCZ(X, Y));
            for (int32 Y = 44; Y <= 48; ++Y)
                for (int32 X = 21; X <= 24; ++X)
                    TestTrue(*FString::Printf(TEXT("Ch15 South Bridge 4 (%d,%d) on deck"), X, Y), GetCZ(X, Y) > -5.f && GetCurZ(X, Y) >= GetCZ(X, Y));
        }
        else if (Mid == 15 || Mid == 16) // Ch16 & Ch17: Frozen Lakes / Moats
        {
            const float MinIce = (Mid == 15) ? -31.5f : -40.0f;
            for (int32 Y = 0; Y < H; ++Y)
                for (int32 X = 0; X < W; ++X)
                    if (Terr[Y][X] == 1 && GetCurZ(X, Y) < MinIce)
                    {
                        AddError(FString::Printf(TEXT("Ch%d ice cell (%d,%d) cursor_z=%.2f < %.1f"), Mid + 1, X, Y, GetCurZ(X, Y), MinIce));
                        return false;
                    }
        }
        else if (Mid == 17) // Ch18: Distant Shore Bridge Sway + Valley Stairs
        {
            TestTrue(TEXT("Ch18 bridge mid-span has upward WPO sway margin in cursor_z"), GetCurZ(22, 7) > GetCZ(22, 7) + 3.f);
            TestTrue(TEXT("Ch18 west stair (1,15) raised above -51cm stone tread"), GetCZ(1, 15) > -51.f && GetCurZ(1, 15) > -51.f);
        }
        else if (Mid == 19) // Ch20: Poison Swamp (-60cm cursor_z, -95cm wading/Lurker121 cell_z)
        {
            TestTrue(TEXT("Ch20 poison swamp preserves -95cm cell_z while cursor_z == -60cm"),
                FMath::IsNearlyEqual(GetCZ(26, 28), -95.f, 0.2f) && FMath::IsNearlyEqual(GetCurZ(26, 28), -60.f, 0.2f));
        }
        else if (Mid == 21 || Mid == 22 || Mid == 25 || Mid == 27 || Mid == 28 || Mid == 29) // Sky / Lava / Space Chasm Chapters
        {
            for (int32 Y = 0; Y < H; ++Y)
            {
                for (int32 X = 0; X < W; ++X)
                {
                    if (GetCurZ(X, Y) < -50.f)
                    {
                        AddError(FString::Printf(TEXT("Ch%d void cell (%d,%d) cursor_z=%.1f plunged into abyss"), Mid + 1, X, Y, GetCurZ(X, Y)));
                        return false;
                    }
                    if (Terr[Y][X] != 5 && GetCZ(X, Y) < -50.f)
                    {
                        AddError(FString::Printf(TEXT("Ch%d playable/flyable cell (%d,%d) T=%d cell_z=%.1f plunged into abyss"),
                            Mid + 1, X, Y, Terr[Y][X], GetCZ(X, Y)));
                        return false;
                    }
                }
            }
        }
    }

    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch158Ch15AndCh20LiveSelectionMeshVerificationTest,
    "DragonSwords.TacticalCursor.Ch15AndCh20LiveSelectionMeshVerification",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FBatch158Ch15AndCh20LiveSelectionMeshVerificationTest::RunTest(const FString& Parameters)
{
    auto* GI = NewObject<UDragonGameInstance>();
    GI->SetExternalPresentation(true);
    GI->Init();
    GI->OnStart();
    ON_SCOPE_EXIT { GI->Shutdown(); };

    FString DbRaw, DbErr;
    TSharedPtr<FJsonObject> DbJson;
    if (!FFileHelper::LoadFileToString(DbRaw, *(FPaths::ProjectContentDir() / TEXT("Dos/db.json"))) ||
        !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(DbRaw), DbJson) || !DbJson.IsValid())
    {
        AddError(TEXT("Failed to load Content/Dos/db.json"));
        return false;
    }
    fd2::Database CoreDb;
    if (!FFd2DosDatabase::Build(DbJson, CoreDb, DbErr))
    {
        AddError(DbErr);
        return false;
    }

    // --- 1. Live Chapter 15 (Map 14) Flying Unit over Laka Lake Water + West Bridge 2 + Pier ---
    fd2::Game Ch15Game;
    if (!TestTrue(TEXT("Start Ch15 fd2::Game"), Ch15Game.LoadDatabase(CoreDb).ok && Ch15Game.NewGame(0, fd2::ChapterId(15), fd2::Difficulty::Easy).ok))
    {
        return false;
    }
    auto& Ch15Units = const_cast<std::vector<fd2::Unit>&>(Ch15Game.State().units);
    Ch15Units[0].job = 19; // Dragon Knight (flying)
    Ch15Units[0].move = 12;
    Ch15Units[0].cell = fd2::Cell{10, 39}; // Mid-east of West Bridge 2, surrounded by Laka Lake water!
    Ch15Units[0].acted = false;

    const auto Ch15Move = Ch15Game.Movement(Ch15Units[0].slot);
    TArray<TSharedPtr<FJsonValue>> Ch15CellsJson;
    bool bHasWaterInRange = false;
    bool bHasBridgeInRange = false;
    const fd2::Map* Ch15Map = Ch15Game.CurrentMap();
    for (const auto& P : Ch15Move)
    {
        if (!P.canStop) continue;
        auto C = MakeShared<FJsonObject>();
        C->SetNumberField(TEXT("x"), P.cell.x);
        C->SetNumberField(TEXT("y"), P.cell.y);
        Ch15CellsJson.Add(MakeShared<FJsonValueObject>(C));
        const int32 TCode = Ch15Map->terrain[P.cell.y * Ch15Map->width + P.cell.x];
        if (TCode == 1) bHasWaterInRange = true;
        if (P.cell.y == 39 && P.cell.x >= 4 && P.cell.x <= 15) bHasBridgeInRange = true;
    }
    // Also add Pier cell (11, 21) so Sec0 tests Pier + Bridge + Water simultaneously
    {
        auto PierCell = MakeShared<FJsonObject>();
        PierCell->SetNumberField(TEXT("x"), 11);
        PierCell->SetNumberField(TEXT("y"), 21);
        Ch15CellsJson.Add(MakeShared<FJsonValueObject>(PierCell));
    }
    TestTrue(TEXT("Ch15 Dragon Knight movement range covers both Laka Lake water and Bridge 2"), bHasWaterInRange && bHasBridgeInRange);

    TestTrue(TEXT("GI new_game chapter 15"),
        ParseB158Json(GI->SubmitCommandJson(TEXT("{\"action\":\"new_game\",\"chapter\":15,\"difficulty\":\"easy\",\"seed\":0}")))->GetBoolField(TEXT("ok")));
    auto Ch15State = ParseB158Json(GI->GetDiagnosticsJson());
    Ch15State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), Ch15CellsJson);
    Ch15State->GetObjectField(TEXT("player_target_selection"))->SetNumberField(TEXT("source_cursor_mode"), 1);

    {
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
        Director->TacticalState = Ch15State;
        Director->ForceInitMapSelectionForTest();

        TestEqual(TEXT("SelectionMesh TranslucencySortPriority == 100"), Director->GetSelectionTranslucentSortPriorityForTest(), 100);
        TestTrue(TEXT("Ch15 Pier (11,21) CursorGroundZ == +15cm"), FMath::IsNearlyEqual(Director->GetCursorGroundZForTest(11, 21), 15.f, 0.2f));
        TestTrue(TEXT("Ch15 Lake Water (8,42) CursorGroundZ == -60cm"), FMath::IsNearlyEqual(Director->GetCursorGroundZForTest(8, 42), -60.f, 0.2f));
        TestTrue(TEXT("Ch15 Bridge 2 (8,39) GroundZ > -30cm & CursorGroundZ > GroundZ (sway margin)"),
            Director->GetGroundZForTest(8, 39) > -30.f && Director->GetCursorGroundZForTest(8, 39) > Director->GetGroundZForTest(8, 39) + 2.f);

        // Hover cursor on Laka Lake water cell (8, 42)
        Ch15State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("x"), 8);
        Ch15State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("y"), 42);
        Director->ForceUpdateMapSelectionForTest();

        const int32 Sec0Quads = Director->GetSelectionSec0ActiveQuadsForTest();
        const int32 Sec1Quads = Director->GetSelectionSec1ActiveQuadsForTest();
        TestTrue(TEXT("Ch15 SelectionMesh generated active Sec0 range quads & Sec1 cursor quads on water"), Sec0Quads > 50 && Sec1Quads >= 9);

        const TArray<FVector>& V0 = Director->GetSelectionSec0VerticesForTest();
        for (int32 I = 0; I < Sec0Quads * 4; ++I)
        {
            if (V0[I].Z < -54.2f)
            {
                AddError(FString::Printf(TEXT("Ch15 Sec0 vertex %d at Z=%.2f submerged below ZW+5.8cm (-54.2cm)"), I, V0[I].Z));
                return false;
            }
        }
        const TArray<FVector>& V1Water = Director->GetSelectionSec1VerticesForTest();
        for (int32 I = 0; I < Sec1Quads * 4; ++I)
        {
            if (V1Water[I].Z < -54.1f)
            {
                AddError(FString::Printf(TEXT("Ch15 water cursor Sec1 vertex %d at Z=%.2f submerged"), I, V1Water[I].Z));
                return false;
            }
        }

        // Hover cursor on West Bridge 2 cell (8, 39)
        Ch15State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("x"), 8);
        Ch15State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("y"), 39);
        Director->ForceUpdateMapSelectionForTest();
        const int32 BridgeSec1Quads = Director->GetSelectionSec1ActiveQuadsForTest();
        const TArray<FVector>& V1Bridge = Director->GetSelectionSec1VerticesForTest();
        const float ExpectedBridgeMinZ = Director->GetGroundZForTest(8, 39) + 5.5f;
        for (int32 I = 0; I < BridgeSec1Quads * 4; ++I)
        {
            if (V1Bridge[I].Z < ExpectedBridgeMinZ)
            {
                AddError(FString::Printf(TEXT("Ch15 bridge cursor Sec1 vertex %d at Z=%.2f < %.2f"), I, V1Bridge[I].Z, ExpectedBridgeMinZ));
                return false;
            }
        }

        Director->CleanupStoryActorsForTest();
    }

    // --- 2. Live Chapter 20 (Map 19) Poison Swamp Cursor (-54cm above -60cm poison) vs Wading/Lurker (-95cm) ---
    TestTrue(TEXT("GI new_game chapter 20"),
        ParseB158Json(GI->SubmitCommandJson(TEXT("{\"action\":\"new_game\",\"chapter\":20,\"difficulty\":\"easy\",\"seed\":0}")))->GetBoolField(TEXT("ok")));
    auto Ch20State = ParseB158Json(GI->GetDiagnosticsJson());
    TArray<TSharedPtr<FJsonValue>> SwampRange;
    for (int32 DY = -1; DY <= 1; ++DY)
    {
        for (int32 DX = -1; DX <= 1; ++DX)
        {
            auto C = MakeShared<FJsonObject>();
            C->SetNumberField(TEXT("x"), 26 + DX);
            C->SetNumberField(TEXT("y"), 28 + DY);
            SwampRange.Add(MakeShared<FJsonValueObject>(C));
        }
    }
    Ch20State->GetObjectField(TEXT("field_presentation"))->SetArrayField(TEXT("selected_cells"), SwampRange);
    Ch20State->GetObjectField(TEXT("player_target_selection"))->SetNumberField(TEXT("source_cursor_mode"), 1);
    Ch20State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("x"), 26);
    Ch20State->GetObjectField(TEXT("cursor"))->SetNumberField(TEXT("y"), 28);

    {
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
        Director->TacticalState = Ch20State;
        Director->ForceInitMapSelectionForTest();
        Director->ForceUpdateMapSelectionForTest();

        TestTrue(TEXT("Ch20 swamp GroundZ == -95cm (wading/Lurker121 intact)"), FMath::IsNearlyEqual(Director->GetGroundZForTest(26, 28), -95.f, 0.2f));
        TestTrue(TEXT("Ch20 swamp CursorGroundZ == -60cm (poison surface)"), FMath::IsNearlyEqual(Director->GetCursorGroundZForTest(26, 28), -60.f, 0.2f));
        const int32 SwampSec1 = Director->GetSelectionSec1ActiveQuadsForTest();
        const TArray<FVector>& V1Swamp = Director->GetSelectionSec1VerticesForTest();
        TestTrue(TEXT("Ch20 swamp cursor active"), SwampSec1 >= 9);
        for (int32 I = 0; I < SwampSec1 * 4; ++I)
        {
            if (V1Swamp[I].Z < -54.1f)
            {
                AddError(FString::Printf(TEXT("Ch20 swamp cursor vertex %d Z=%.2f buried under -60cm poison"), I, V1Swamp[I].Z));
                return false;
            }
        }
        Director->CleanupStoryActorsForTest();
    }

    return !HasAnyErrors();
}
#endif
