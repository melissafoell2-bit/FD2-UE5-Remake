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
#include "UObject/UObjectGlobals.h"

namespace
{
TSharedPtr<FJsonObject> ParseB167Json(const FString& Raw)
{
    TSharedPtr<FJsonObject> Obj;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Raw), Obj);
    return Obj;
}

struct FB167OutroMetrics
{
    bool bOk = false;
    FString Error;
    int32 Dlg1Pages = 0;
    int32 Dlg2Pages = 0;
    double Dlg1ToDlg2GapSec = 0.0;
    double Dlg2ToTownSec = 0.0;
    int32 ScrollWaitHitTicks = 0;
    int32 ScrollWaitDuringDlgTicks = 0;
    TSet<int32> SeenSpeedsGap;
    TSet<int32> SeenSpeedsFade;
    double MaxFadeSeen = 0.0;
    bool bReachedTown = false;
};

FB167OutroMetrics RunCh24OutroSimulation(UFd2DosGameInstance* GI, bool bStartUnpaused, const FString& SavesDir)
{
    FB167OutroMetrics M;
    GI->Init();
    GI->SetSavesDirectoryOverride(SavesDir);
    GI->UFd2DosGameInstance::OnStart();
    if (bStartUnpaused)
    {
        GI->SetRulesPaused(false);
    }
    ON_SCOPE_EXIT { GI->Shutdown(); };

    constexpr float StepDt = 1.f / 60.f;
    auto Step = [&](int32 Count)
    {
        for (int32 I = 0; I < Count; ++I)
        {
            FTSTicker::GetCoreTicker().Tick(StepDt);
        }
    };

    // Load standard Chapter 2 idle checkpoint (same clean campaign fixture as Batch 157 / Wave E),
    // then supply Ch24 party + jump via audit_intro(24) into real Map 23!
    const FString Ch2Ckpt = FPaths::ProjectSavedDir() / TEXT("Checks/chapter2-idle-saul.fd2");
    if (IFileManager::Get().Copy(*(SavesDir / TEXT("field-checkpoint-1.fd2")), *Ch2Ckpt) != COPY_OK)
    {
        M.Error = FString::Printf(TEXT("Failed to copy %s into %s"), *Ch2Ckpt, *SavesDir);
        return M;
    }
    const auto LoadRep = ParseB167Json(GI->SubmitCommandJson(TEXT("{\"action\":\"load\",\"slot\":0,\"pool\":\"field\"}")));
    if (!LoadRep.IsValid() || !LoadRep->GetBoolField(TEXT("ok")) || !GI->RuntimeError().IsEmpty())
    {
        M.Error = FString::Printf(TEXT("Failed to load Ch2 checkpoint: %s"), *GI->RuntimeError());
        return M;
    }
    Step(6);

    auto State = ParseB167Json(GI->GetDiagnosticsJson());
    if (!State.IsValid() || State->GetStringField(TEXT("surface")) != TEXT("field"))
    {
        M.Error = TEXT("Failed to reach idle Ch02 field before jumping to Ch24");
        return M;
    }

    // Supply Ch24 party + jump into Ch24 intro
    const auto PartyRep = ParseB167Json(GI->SubmitCommandJson(
        TEXT("{\"action\":\"audit_party\",\"identities\":[0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15]}")));
    if (!PartyRep.IsValid() || !PartyRep->GetBoolField(TEXT("ok")))
    {
        M.Error = TEXT("audit_party failed");
        return M;
    }
    const auto IntroRep = ParseB167Json(GI->SubmitCommandJson(TEXT("{\"action\":\"audit_intro\",\"chapter\":24}")));
    if (!IntroRep.IsValid() || !IntroRep->GetBoolField(TEXT("ok")))
    {
        M.Error = TEXT("audit_intro(24) failed");
        return M;
    }

    // Drain Ch24 B_intro[23] until idle tactical field on Map 23
    for (int32 Guard = 0; Guard < 2400; ++Guard)
    {
        FTSTicker::GetCoreTicker().Tick(0.05f);
        State = ParseB167Json(GI->GetDiagnosticsJson());
        if (!State.IsValid()) continue;
        if (!GI->RuntimeError().IsEmpty())
        {
            M.Error = FString::Printf(TEXT("RuntimeError during Ch24 intro: %s"), *GI->RuntimeError());
            return M;
        }
        const auto Story = State->GetObjectField(TEXT("story"));
        if (State->GetStringField(TEXT("surface")) == TEXT("field") &&
            State->GetIntegerField(TEXT("chapter")) == 24 &&
            !Story->GetBoolField(TEXT("active")) &&
            State->GetIntegerField(TEXT("source_boundary_work")) == 0 &&
            !State->GetBoolField(TEXT("pending_action")))
        {
            break;
        }
        if (Story->GetBoolField(TEXT("active")))
        {
            if (Story->GetBoolField(TEXT("awaiting_confirmation")) ||
                Story->GetBoolField(TEXT("text_printing")) ||
                Story->GetBoolField(TEXT("dialog_visible")))
            {
                GI->HandleKey(EKeys::Enter);
            }
        }
    }

    // Verify normal combat on Ch24 is NEVER treated as background-scroll acceleration wait
    int32 CheckMap = -1, CheckSpd = 0;
    float CheckFade = 0.f;
    if (GI->OriginalStoryBackgroundScrollWait(CheckMap, CheckSpd, CheckFade))
    {
        M.Error = TEXT("OriginalStoryBackgroundScrollWait unexpectedly returned true during idle Ch24 field");
        return M;
    }

    // Defeat enemies via official audit prereq and trigger real C_gate[23] -> A_outro[23] via normal Wait
    const auto PreRep = ParseB167Json(GI->SubmitCommandJson(TEXT("{\"action\":\"audit_late_outro_prereq\",\"defeat_enemies\":true}")));
    if (!PreRep.IsValid() || !PreRep->GetBoolField(TEXT("ok")))
    {
        M.Error = FString::Printf(TEXT("audit_late_outro_prereq failed: %s"), PreRep.IsValid() ? *PreRep->GetStringField(TEXT("message")) : TEXT("null"));
        return M;
    }
    const auto WaitRep = ParseB167Json(GI->SubmitCommandJson(TEXT("{\"action\":\"wait\",\"actor\":0}")));
    if (!WaitRep.IsValid() || !WaitRep->GetBoolField(TEXT("ok")))
    {
        M.Error = TEXT("wait(actor=0) failed to trigger Ch24 C_gate -> A_outro[23]");
        return M;
    }

    // Step at realistic 60Hz (StepDt = 1/60s) through all of A_outro[23] to Town
    enum class EPhaseStage : uint8 { BeforeDlg1, InDlg1, Gap1To2, InDlg2, FadeToTown };
    EPhaseStage Stage = EPhaseStage::BeforeDlg1;
    int32 GapTicks = 0;
    int32 FadeTicks = 0;
    int32 ConfirmCooldown = 0;

    for (int32 TickIdx = 0; TickIdx < 4000; ++TickIdx)
    {
        FTSTicker::GetCoreTicker().Tick(StepDt);
        State = ParseB167Json(GI->GetDiagnosticsJson());
        if (!State.IsValid()) continue;
        if (!GI->RuntimeError().IsEmpty())
        {
            M.Error = FString::Printf(TEXT("RuntimeError during A_outro[23]: %s"), *GI->RuntimeError());
            return M;
        }
        const FString Surf = State->GetStringField(TEXT("surface"));
        const auto Story = State->GetObjectField(TEXT("story"));
        if (Story->GetBoolField(TEXT("faulted")))
        {
            M.Error = FString::Printf(TEXT("Story faulted during A_outro[23]: %s"), *Story->GetStringField(TEXT("error")));
            return M;
        }
        if (Surf == TEXT("town"))
        {
            M.bReachedTown = true;
            break;
        }

        const bool bActive = Story->GetBoolField(TEXT("active"));
        const bool bDlg = Story->GetBoolField(TEXT("dialog_visible"));
        const bool bPrint = Story->GetBoolField(TEXT("text_printing"));
        const bool bAwait = Story->GetBoolField(TEXT("awaiting_confirmation"));
        const int32 Spd = Story->GetIntegerField(TEXT("background_scroll_speed"));
        const double Fade = Story->GetNumberField(TEXT("fade_to_black"));
        if (Fade > M.MaxFadeSeen) M.MaxFadeSeen = Fade;

        int32 QMap = -1, QSpd = 0;
        float QFade = 0.f;
        const bool bScrollWait = GI->OriginalStoryBackgroundScrollWait(QMap, QSpd, QFade);
        if (bDlg && bScrollWait)
        {
            ++M.ScrollWaitDuringDlgTicks;
        }

        if (Stage == EPhaseStage::BeforeDlg1 && bActive && bDlg)
        {
            Stage = EPhaseStage::InDlg1;
        }
        else if (Stage == EPhaseStage::InDlg1 && bActive && !bDlg)
        {
            Stage = EPhaseStage::Gap1To2;
        }
        else if (Stage == EPhaseStage::Gap1To2)
        {
            if (bDlg)
            {
                Stage = EPhaseStage::InDlg2;
            }
            else
            {
                ++GapTicks;
                M.SeenSpeedsGap.Add(Spd);
                if (bScrollWait && QMap == 23)
                {
                    ++M.ScrollWaitHitTicks;
                }
            }
        }
        else if (Stage == EPhaseStage::InDlg2 && bActive && !bDlg)
        {
            Stage = EPhaseStage::FadeToTown;
        }
        else if (Stage == EPhaseStage::FadeToTown)
        {
            ++FadeTicks;
            M.SeenSpeedsFade.Add(Spd);
        }

        if (ConfirmCooldown > 0) --ConfirmCooldown;
        if (bActive && (bAwait || (bDlg && !bPrint)) && ConfirmCooldown == 0)
        {
            GI->HandleKey(EKeys::Enter);
            ConfirmCooldown = 3;
            if (Stage == EPhaseStage::InDlg1) ++M.Dlg1Pages;
            else if (Stage == EPhaseStage::InDlg2) ++M.Dlg2Pages;
        }
    }

    M.Dlg1ToDlg2GapSec = GapTicks * double(StepDt);
    M.Dlg2ToTownSec = FadeTicks * double(StepDt);
    M.bOk = M.bReachedTown;
    return M;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch167Ch24OutroPacingAndSpeedProgressionTest,
    "DragonSwords.Batch167.Ch24OutroPacingAndSpeedProgression",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FBatch167Ch24OutroPacingAndSpeedProgressionTest::RunTest(const FString&)
{
    const FString TempSavesDir = FPaths::Combine(FPaths::ProjectDir(), TEXT("work/b167_unit_saves"));
    IFileManager::Get().MakeDirectory(*TempSavesDir, true);

    // 1. 3D Remake path (UDragonGameInstance, bExternalPresentation == true):
    //    Silent 240-tick acceleration gap is paced at 4.5x (~2.93s) while hitting every speed stage 2..9,
    //    dialogues stay at 1.0x, and fade-out speeds 10..14 stay natural (~3.3s).
    auto* DragonGI = NewObject<UDragonGameInstance>();
    const FB167OutroMetrics Remake = RunCh24OutroSimulation(DragonGI, true, TempSavesDir);
    if (!TestTrue(FString::Printf(TEXT("3D Remake Ch24 A_outro[23] completes cleanly (%s)"), *Remake.Error), Remake.bOk))
    {
        return false;
    }
    TestTrue(TEXT("3D Remake saw Dialogue 1 (a2=2) pages"), Remake.Dlg1Pages >= 3);
    TestTrue(TEXT("3D Remake saw Dialogue 2 (a2=3) pages"), Remake.Dlg2Pages >= 8);
    TestEqual(TEXT("3D Remake never accelerates during dialogue boxes"), Remake.ScrollWaitDuringDlgTicks, 0);
    TestTrue(TEXT("3D Remake OriginalStoryBackgroundScrollWait engaged during silent Ch24 gap"), Remake.ScrollWaitHitTicks >= 100);
    TestTrue(
        FString::Printf(TEXT("3D Remake silent gap between Dlg1 and Dlg2 is compressed to [2.4s, 3.6s] (actual=%.3fs)"), Remake.Dlg1ToDlg2GapSec),
        Remake.Dlg1ToDlg2GapSec >= 2.4 && Remake.Dlg1ToDlg2GapSec <= 3.6);
    for (int32 Spd = 2; Spd <= 9; ++Spd)
    {
        TestTrue(FString::Printf(TEXT("3D Remake walks acceleration stage speed=%d without skipping"), Spd),
            Remake.SeenSpeedsGap.Contains(Spd));
    }
    for (int32 Spd = 10; Spd <= 14; ++Spd)
    {
        TestTrue(FString::Printf(TEXT("3D Remake walks fade-out stage speed=%d"), Spd),
            Remake.SeenSpeedsFade.Contains(Spd));
    }
    TestTrue(FString::Printf(TEXT("3D Remake fade_to_black reaches >= 0.85 (actual=%.3f)"), Remake.MaxFadeSeen), Remake.MaxFadeSeen >= 0.85);
    TestTrue(
        FString::Printf(TEXT("3D Remake fade-out stays natural [2.6s, 4.0s] (actual=%.3fs)"), Remake.Dlg2ToTownSec),
        Remake.Dlg2ToTownSec >= 2.6 && Remake.Dlg2ToTownSec <= 4.0);

    // 2. Base UFd2DosGameInstance path (unmodified default FilterExternalRuleDelta -> 1.0x):
    //    Uses SetExternalPresentation(true) so -nosound NullRHI test runners skip native DOS audio device creation,
    //    while still exercising the unscaled 1.0x base UFd2DosGameInstance::FilterExternalRuleDelta -> exact 13.18s!
    auto* DosGI = NewObject<UFd2DosGameInstance>();
    DosGI->SetExternalPresentation(true);
    const FB167OutroMetrics Dos = RunCh24OutroSimulation(DosGI, false, TempSavesDir);
    if (!TestTrue(FString::Printf(TEXT("Classic DOS Ch24 A_outro[23] completes cleanly (%s)"), *Dos.Error), Dos.bOk))
    {
        return false;
    }
    TestTrue(
        FString::Printf(TEXT("Classic DOS mode keeps exact ~13.18s 240-tick timing [12.5s, 14.0s] (actual=%.3fs)"), Dos.Dlg1ToDlg2GapSec),
        Dos.Dlg1ToDlg2GapSec >= 12.5 && Dos.Dlg1ToDlg2GapSec <= 14.0);

    AddInfo(FString::Printf(
        TEXT("[Batch167] Ch24 A_outro[23] Dlg1->Dlg2 gap: Classic DOS=%.3fs -> 3D Remake=%.3fs (%.2fx speedup), Fade=%.3fs"),
        Dos.Dlg1ToDlg2GapSec, Remake.Dlg1ToDlg2GapSec, Dos.Dlg1ToDlg2GapSec / FMath::Max(0.01, Remake.Dlg1ToDlg2GapSec), Remake.Dlg2ToTownSec));
    return true;
}
#endif
