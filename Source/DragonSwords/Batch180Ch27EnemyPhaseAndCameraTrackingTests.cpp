#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "DragonGameInstance.h"
#include "Fd2DosGameInstance.h"
#include "HAL/FileManager.h"
#include "InputCoreTypes.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "StoryDirector.h"
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> ParseB180Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch180Ch27EnemyPhaseAndCameraTrackingTest,
    "DragonSwords.Batch180.Ch27EnemyPhaseAndCameraTracking",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatch180Ch27EnemyPhaseAndCameraTrackingTest::RunTest(const FString&)
{
    // 1. Verify enemy/NPC tactical camera tracking math & map-border clamping on Ch27 (31x57).
    {
        const FVector2D Center17_20 = AStoryDirector::ComputeTacticalAiCameraCell(FVector2D(17.f, 20.f), 31, 57);
        TestTrue(TEXT("Interior enemy (17,20) centers camera at (11, 16.5)"),
            FMath::IsNearlyEqual(Center17_20.X, 11.f, 0.001f) &&
            FMath::IsNearlyEqual(Center17_20.Y, 16.5f, 0.001f));

        const FVector2D SubCellWalk = AStoryDirector::ComputeTacticalAiCameraCell(FVector2D(16.4f, 20.0f), 31, 57);
        TestTrue(TEXT("Sub-cell walking enemy (16.4,20) tracks smoothly at (10.4, 16.5)"),
            FMath::IsNearlyEqual(SubCellWalk.X, 10.4f, 0.001f) &&
            FMath::IsNearlyEqual(SubCellWalk.Y, 16.5f, 0.001f));

        const FVector2D TopLeft = AStoryDirector::ComputeTacticalAiCameraCell(FVector2D(0.f, 0.f), 31, 57);
        TestTrue(TEXT("Top-left border clamps cleanly to (0, 0)"),
            FMath::IsNearlyEqual(TopLeft.X, 0.f, 0.001f) &&
            FMath::IsNearlyEqual(TopLeft.Y, 0.f, 0.001f));

        const FVector2D BottomRight = AStoryDirector::ComputeTacticalAiCameraCell(FVector2D(30.f, 56.f), 31, 57);
        TestTrue(TEXT("Bottom-right border clamps cleanly to (MapW-13=18, MapH-8=49)"),
            FMath::IsNearlyEqual(BottomRight.X, 18.f, 0.001f) &&
            FMath::IsNearlyEqual(BottomRight.Y, 49.f, 0.001f));

        const FVector2D LeftTurret = AStoryDirector::ComputeTacticalAiCameraCell(FVector2D(2.f, 35.f), 31, 57);
        TestTrue(TEXT("Left-edge turret (2,35) clamps X=0 while centering Y=31.5"),
            FMath::IsNearlyEqual(LeftTurret.X, 0.f, 0.001f) &&
            FMath::IsNearlyEqual(LeftTurret.Y, 31.5f, 0.001f));

        const FVector2D RightTurret = AStoryDirector::ComputeTacticalAiCameraCell(FVector2D(28.f, 34.f), 31, 57);
        TestTrue(TEXT("Right-edge turret (28,34) clamps X=18 while centering Y=30.5"),
            FMath::IsNearlyEqual(RightTurret.X, 18.f, 0.001f) &&
            FMath::IsNearlyEqual(RightTurret.Y, 30.5f, 0.001f));
    }

    // 2. Live Ch27 (Map 26, 63 units: 16 friends + 47 enemies + 0 NPCs) Turn 1 End -> Enemy Phase -> Turn 2 simulation.
    const FString TempSavesDir = FPaths::Combine(FPaths::ProjectDir(), TEXT("work/b180_unit_saves"));
    IFileManager::Get().MakeDirectory(*TempSavesDir, true);
    const FString Ch2Ckpt = FPaths::ProjectSavedDir() / TEXT("Checks/chapter2-idle-saul.fd2");
    if (!TestTrue(TEXT("Copy Ch2 idle fixture into isolated b180 saves dir"),
            IFileManager::Get().Copy(*(TempSavesDir / TEXT("field-checkpoint-1.fd2")), *Ch2Ckpt) == COPY_OK))
    {
        return false;
    }

    auto* GI = NewObject<UDragonGameInstance>();
    GI->Init();
    GI->SetSavesDirectoryOverride(TempSavesDir);
    GI->UFd2DosGameInstance::OnStart();
    GI->SetRulesPaused(false);
    ON_SCOPE_EXIT { GI->Shutdown(); };

    const auto LoadRep = ParseB180Json(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
    if (!TestTrue(TEXT("Load Ch2 checkpoint"), LoadRep.IsValid() && LoadRep->GetBoolField(TEXT("ok")) && GI->RuntimeError().IsEmpty()))
    {
        return false;
    }
    for (int32 I = 0; I < 6; ++I) FTSTicker::GetCoreTicker().Tick(1.f / 60.f);

    const auto PartyRep = ParseB180Json(GI->SubmitCommandJson(
        TEXT("{\"action\":\"audit_party\",\"identities\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15]}")));
    const auto IntroRep = ParseB180Json(GI->SubmitCommandJson(TEXT("{\"action\":\"audit_intro\",\"chapter\":27}")));
    if (!TestTrue(TEXT("audit_party + audit_intro(27) succeed"),
            PartyRep.IsValid() && PartyRep->GetBoolField(TEXT("ok")) &&
            IntroRep.IsValid() && IntroRep->GetBoolField(TEXT("ok"))))
    {
        return false;
    }

    // Drain Ch27 intro to Turn 1 Phase 0 idle
    TSharedPtr<FJsonObject> State;
    bool bCh27Ready = false;
    for (int32 Guard = 0; Guard < 3000; ++Guard)
    {
        FTSTicker::GetCoreTicker().Tick(0.05f);
        State = ParseB180Json(GI->GetDiagnosticsJson());
        if (!State.IsValid()) continue;
        if (!TestTrue(FString::Printf(TEXT("No RuntimeError during Ch27 intro (%s)"), *GI->RuntimeError()), GI->RuntimeError().IsEmpty()))
        {
            return false;
        }
        const auto Story = State->GetObjectField(TEXT("story"));
        if (State->GetStringField(TEXT("surface")) == TEXT("field") &&
            State->GetIntegerField(TEXT("chapter")) == 27 &&
            State->GetIntegerField(TEXT("map")) == 26 &&
            State->GetIntegerField(TEXT("turn")) == 1 &&
            State->GetIntegerField(TEXT("phase")) == 0 &&
            !Story->GetBoolField(TEXT("active")) &&
            State->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
            !State->GetBoolField(TEXT("pending_action")))
        {
            bCh27Ready = true;
            break;
        }
        if (Story->GetBoolField(TEXT("active")))
        {
            GI->ConfirmCampaignDialogue();
        }
    }
    if (!TestTrue(TEXT("Ch27 Turn 1 Phase 0 reached cleanly"), bCh27Ready))
    {
        return false;
    }

    // End Turn 1
    const auto EndRep = ParseB180Json(GI->SubmitCommandJson(TEXT("{\"action\":\"end_phase\"}")));
    if (!TestTrue(TEXT("end_phase accepted on Ch27 Turn 1"), EndRep.IsValid() && EndRep->GetBoolField(TEXT("ok"))))
    {
        return false;
    }

    constexpr float StepDt = 1.f / 60.f;
    double Elapsed = 0.0;
    double Phase2EnteredAt = -1.0;
    double Phase2BannerEndedAt = -1.0;
    double FirstMoveActorAt = -1.0;
    double Turn2ReadyAt = -1.0;
    TSet<int32> SeenMoveActors;
    bool bSawPhase2Banner = false;

    for (int32 Guard = 0; Guard < 1800; ++Guard) // max 30s simulated (used to take ~62s!)
    {
        FTSTicker::GetCoreTicker().Tick(StepDt);
        Elapsed += StepDt;
        State = ParseB180Json(GI->GetDiagnosticsJson());
        if (!State.IsValid()) continue;
        if (!TestTrue(FString::Printf(TEXT("No RuntimeError during Ch27 enemy phase (%s)"), *GI->RuntimeError()), GI->RuntimeError().IsEmpty()))
        {
            return false;
        }

        const int32 Turn = State->GetIntegerField(TEXT("turn"));
        const int32 Phase = State->GetIntegerField(TEXT("phase"));
        const auto Story = State->GetObjectField(TEXT("story"));
        if (Story->GetBoolField(TEXT("end_phase_choice_active")))
        {
            GI->HandleKey(EKeys::Enter);
        }
        if (Phase == 2 && Phase2EnteredAt < 0.0)
        {
            Phase2EnteredAt = Elapsed;
        }
        if (Phase == 2)
        {
            const bool bBannerActive = Story->GetBoolField(TEXT("source_phase_presentation_active"));
            if (bBannerActive) bSawPhase2Banner = true;
            if (bSawPhase2Banner && !bBannerActive && Phase2BannerEndedAt < 0.0)
            {
                Phase2BannerEndedAt = Elapsed;
            }
            if (Story->GetBoolField(TEXT("source_movement_active")) || Story->GetBoolField(TEXT("external_source_focus")))
            {
                int32 MoveActor = -1;
                if (Story->TryGetNumberField(TEXT("source_move_actor"), MoveActor) && MoveActor >= 0)
                {
                    SeenMoveActors.Add(MoveActor);
                    if (FirstMoveActorAt < 0.0) FirstMoveActorAt = Elapsed;
                }
            }
        }
        if (Turn == 2 && Phase == 0 &&
            !Story->GetBoolField(TEXT("active")) &&
            !Story->GetBoolField(TEXT("source_phase_presentation_active")) &&
            State->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
            !State->GetBoolField(TEXT("pending_action")))
        {
            Turn2ReadyAt = Elapsed;
            break;
        }
    }

    TestTrue(FString::Printf(TEXT("Reached Ch27 Turn 2 Phase 0 cleanly without stalling (Turn2ReadyAt=%.2fs)"), Turn2ReadyAt),
        Turn2ReadyAt > 0.0 && Turn2ReadyAt <= 14.0);
    TestTrue(FString::Printf(TEXT("Empty NPC Phase 1 drains immediately into Phase 2 (Phase2EnteredAt=%.2fs <= 1.2s; was ~17.9s)"), Phase2EnteredAt),
        Phase2EnteredAt >= 0.0 && Phase2EnteredAt <= 1.2);
    const double BannerToFirstEnemyGap = (FirstMoveActorAt >= 0.0 && Phase2BannerEndedAt >= 0.0)
        ? (FirstMoveActorAt - Phase2BannerEndedAt)
        : 999.0;
    TestTrue(FString::Printf(TEXT("First moving enemy begins promptly after ENEMY PHASE banner (gap=%.2fs <= 1.5s; was ~25s)"), BannerToFirstEnemyGap),
        BannerToFirstEnemyGap >= 0.0 && BannerToFirstEnemyGap <= 1.5);
    TestTrue(TEXT("Observed active Ch27 moving enemies (slots 27 & 28) via source_move_actor"),
        SeenMoveActors.Contains(27) && SeenMoveActors.Contains(28));

    // Verify slots 27 & 28 actually moved to their deterministic DOS destinations!
    bool bSlot27Moved = false, bSlot28Moved = false;
    for (const auto& V : State->GetArrayField(TEXT("units")))
    {
        const auto U = V->AsObject();
        const int32 Sl = U->GetIntegerField(TEXT("slot"));
        const auto C = U->GetObjectField(TEXT("cell"));
        const int32 CX = C->GetIntegerField(TEXT("x"));
        const int32 CY = C->GetIntegerField(TEXT("y"));
        if (Sl == 27 && CX == 15 && CY == 20) bSlot27Moved = true;
        if (Sl == 28 && CX == 14 && CY == 21) bSlot28Moved = true;
    }
    TestTrue(TEXT("Slot 27 reached deterministic cell (15,20)"), bSlot27Moved);
    TestTrue(TEXT("Slot 28 reached deterministic cell (14,21)"), bSlot28Moved);

    AddInfo(FString::Printf(
        TEXT("[Batch180] Ch27 Turn1->Turn2: P1->P2=%.2fs, BannerEnd->FirstMove=%.2fs, Total=%.2fs, ActiveMoveActors=%d"),
        Phase2EnteredAt, BannerToFirstEnemyGap, Turn2ReadyAt, SeenMoveActors.Num()));
    return true;
}
#endif
