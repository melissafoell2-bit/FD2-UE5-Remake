#if WITH_DEV_AUTOMATION_TESTS
#include "DragonPhaseBannerUi.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "HAL/FileManager.h"
#include "ImageCore.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FString ComputePhaseAssetSha256Hex(const TArray<uint8>& Data)
{
    static const uint32 K[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };
    auto RotR = [](uint32 X, uint32 N) { return (X >> N) | (X << (32u - N)); };
    uint32 H[8] = {
        0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
        0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u
    };
    TArray<uint8> Msg = Data;
    const uint64 BitLen = uint64(Data.Num()) * 8ull;
    Msg.Add(0x80u);
    while ((Msg.Num() % 64) != 56) Msg.Add(0u);
    for (int32 I = 7; I >= 0; --I) Msg.Add(uint8((BitLen >> (I * 8)) & 0xffu));

    for (int32 Off = 0; Off < Msg.Num(); Off += 64)
    {
        uint32 W[64];
        for (int32 I = 0; I < 16; ++I)
        {
            const int32 P = Off + I * 4;
            W[I] = (uint32(Msg[P]) << 24) | (uint32(Msg[P + 1]) << 16) | (uint32(Msg[P + 2]) << 8) | uint32(Msg[P + 3]);
        }
        for (int32 I = 16; I < 64; ++I)
        {
            const uint32 S0 = RotR(W[I - 15], 7) ^ RotR(W[I - 15], 18) ^ (W[I - 15] >> 3);
            const uint32 S1 = RotR(W[I - 2], 17) ^ RotR(W[I - 2], 19) ^ (W[I - 2] >> 10);
            W[I] = W[I - 16] + S0 + W[I - 7] + S1;
        }
        uint32 A = H[0], B = H[1], C = H[2], D = H[3], E = H[4], F = H[5], G = H[6], HH = H[7];
        for (int32 I = 0; I < 64; ++I)
        {
            const uint32 S1 = RotR(E, 6) ^ RotR(E, 11) ^ RotR(E, 25);
            const uint32 Ch = (E & F) ^ ((~E) & G);
            const uint32 Temp1 = HH + S1 + Ch + K[I] + W[I];
            const uint32 S0 = RotR(A, 2) ^ RotR(A, 13) ^ RotR(A, 22);
            const uint32 Maj = (A & B) ^ (A & C) ^ (B & C);
            const uint32 Temp2 = S0 + Maj;
            HH = G; G = F; F = E; E = D + Temp1; D = C; C = B; B = A; A = Temp1 + Temp2;
        }
        H[0] += A; H[1] += B; H[2] += C; H[3] += D;
        H[4] += E; H[5] += F; H[6] += G; H[7] += HH;
    }
    return FString::Printf(TEXT("%08x%08x%08x%08x%08x%08x%08x%08x"),
        H[0], H[1], H[2], H[3], H[4], H[5], H[6], H[7]);
}
TSharedRef<FJsonObject> MakeSyntheticFieldState(
    int32 Chapter,
    int32 Map,
    int32 Turn,
    int32 Phase,
    bool bCampaignBound,
    bool bSourcePhaseActive = false,
    double PhaseStartedSeconds = 0.0,
    double PhaseSourceSeconds = 0.0,
    bool bDialogVisible = false,
    int32 ActiveMenuPage = -1)
{
    auto Root = MakeShared<FJsonObject>();
    Root->SetStringField(TEXT("surface"), TEXT("field"));
    Root->SetNumberField(TEXT("chapter"), Chapter);
    Root->SetNumberField(TEXT("map"), Map);
    Root->SetNumberField(TEXT("turn"), Turn);
    Root->SetNumberField(TEXT("phase"), Phase);
    Root->SetNumberField(TEXT("outcome"), 0);

    auto Story = MakeShared<FJsonObject>();
    Story->SetBoolField(TEXT("campaign_bound"), bCampaignBound);
    Story->SetBoolField(TEXT("active"), bSourcePhaseActive || bDialogVisible);
    Story->SetBoolField(TEXT("source_phase_presentation_active"), bSourcePhaseActive);
    Story->SetNumberField(TEXT("phase_started_seconds"), PhaseStartedSeconds);
    Story->SetNumberField(TEXT("phase_source_seconds"), PhaseSourceSeconds);
    Story->SetBoolField(TEXT("dialog_visible"), bDialogVisible);
    Root->SetObjectField(TEXT("story"), Story);

    auto Menu = MakeShared<FJsonObject>();
    Menu->SetBoolField(TEXT("active"), ActiveMenuPage >= 0);
    Menu->SetNumberField(TEXT("page"), FMath::Max(0, ActiveMenuPage));
    Root->SetObjectField(TEXT("source_menu"), Menu);

    return Root;
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonPhaseCurvesAndDosTimingTest,
    "DragonSwords.PhaseTransition.CurvesAndDosTimingParity",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonPhaseCurvesAndDosTimingTest::RunTest(const FString&)
{
    const double Bios = FDragonPhaseBannerUi::BiosTickSeconds;
    TestNearlyEqual(TEXT("Enemy phase card duration matches 45 BIOS ticks + 20ms hold"),
        FDragonPhaseBannerUi::PhaseCardDuration(false), 45.0 * Bios + 0.02, 1e-6);
    TestNearlyEqual(TEXT("Player phase card duration matches 45 BIOS ticks + 150ms hold"),
        FDragonPhaseBannerUi::PhaseCardDuration(true), 45.0 * Bios + 0.15, 1e-6);
    TestNearlyEqual(TEXT("Turn banner visual duration matches 9*70ms + 500ms + 4 BIOS ticks"),
        FDragonPhaseBannerUi::TurnBannerVisualDuration(), 0.63 + 0.50 + 4.0 * Bios, 1e-6);
    TestNearlyEqual(TEXT("Player total transition includes 200ms DOS tail wait"),
        FDragonPhaseBannerUi::TotalTransitionDuration(true),
        FDragonPhaseBannerUi::PhaseCardDuration(true) + FDragonPhaseBannerUi::TurnBannerVisualDuration() + 0.20, 1e-6);

    const auto StartCard = FDragonPhaseBannerUi::EvaluatePhaseCard(0.0, true);
    TestTrue(TEXT("Phase card active at t=0"), StartCard.bActive);
    TestEqual(TEXT("Phase card starts at mosaic block 1"), StartCard.MosaicBlock, 1);
    TestEqual(TEXT("Phase card starts at darken 0"), StartCard.DarkenLevel, 0);
    TestNearlyEqual(TEXT("Phase card starts at full slide offset 1.0"), StartCard.WordOffset, 1.f, 1e-4f);
    TestNearlyEqual(TEXT("Phase card starts at line_expand 0.0"), StartCard.LineExpand, 0.f, 1e-4f);

    const auto BounceCard = FDragonPhaseBannerUi::EvaluatePhaseCard(7.0 * Bios * 0.875, true);
    TestTrue(TEXT("Slide-in tail exhibits DOS subtle overshoot bounce (< 0)"), BounceCard.WordOffset < 0.f);

    const double HoldMidPlayer = 23.0 * Bios + 0.075;
    const auto HoldCard = FDragonPhaseBannerUi::EvaluatePhaseCard(HoldMidPlayer, true);
    TestTrue(TEXT("Phase card active during hold"), HoldCard.bActive);
    TestEqual(TEXT("Peak mosaic block is 16"), HoldCard.MosaicBlock, 16);
    TestEqual(TEXT("Peak darken level is 15"), HoldCard.DarkenLevel, 15);
    TestNearlyEqual(TEXT("Peak darken alpha matches DOS 15/63"), HoldCard.DarkenAlpha, 15.f / 63.f, 1e-4f);
    TestNearlyEqual(TEXT("Words centered at hold"), HoldCard.WordOffset, 0.f, 1e-4f);
    TestNearlyEqual(TEXT("FF7R glow lines fully expanded at hold"), HoldCard.LineExpand, 1.f, 1e-4f);

    const auto DoneCard = FDragonPhaseBannerUi::EvaluatePhaseCard(FDragonPhaseBannerUi::PhaseCardDuration(false) + 0.001, false);
    TestFalse(TEXT("Enemy phase card inactive past duration"), DoneCard.bActive);
    TestTrue(TEXT("Enemy phase card marked finished"), DoneCard.bFinished);

    const auto EarlyTurn = FDragonPhaseBannerUi::EvaluateTurnBanner(0.10, 1080.0);
    TestTrue(TEXT("Turn banner active during initial horizontal line grow"), EarlyTurn.bActive);
    TestTrue(TEXT("Turn banner starts as glowing center line only"), EarlyTurn.bLineOnly);
    TestTrue(TEXT("Turn banner width expanding"), EarlyTurn.WidthExpand > 0.f);
    TestNearlyEqual(TEXT("Turn banner height still zero before u=0.45"), EarlyTurn.HeightExpand, 0.f, 1e-4f);

    const auto HoldTurn = FDragonPhaseBannerUi::EvaluateTurnBanner(0.85, 1080.0);
    TestTrue(TEXT("Turn banner active during 500ms hold"), HoldTurn.bActive);
    TestFalse(TEXT("Turn banner full box open during hold"), HoldTurn.bLineOnly);
    TestNearlyEqual(TEXT("Turn banner full width=1"), HoldTurn.WidthExpand, 1.f, 1e-4f);
    TestNearlyEqual(TEXT("Turn banner full height=1"), HoldTurn.HeightExpand, 1.f, 1e-4f);
    TestNearlyEqual(TEXT("Turn banner full text alpha=1"), HoldTurn.TextAlpha, 1.f, 1e-4f);
    TestNearlyEqual(TEXT("Turn banner zero slide offset during hold"), HoldTurn.SlideOffsetY, 0.f, 1e-4f);

    const auto EndSlideTurn = FDragonPhaseBannerUi::EvaluateTurnBanner(FDragonPhaseBannerUi::TurnBannerVisualDuration(), 1080.0);
    TestNearlyEqual(TEXT("Turn banner slides down 81/200 of reference height"), EndSlideTurn.SlideOffsetY, float(1080.0 * 81.0 / 200.0), 0.05f);

    // Verify CC hud_video.py nearest-neighbor square pixel mosaic quantizer & DOS 48/63 sRGB shade
    {
        constexpr int32 SrcW = 640;
        constexpr int32 SrcH = 360;
        TArray<FColor> Src;
        Src.SetNumUninitialized(SrcW * SrcH);
        for (int32 Y = 0; Y < SrcH; ++Y)
        {
            for (int32 X = 0; X < SrcW; ++X)
            {
                Src[Y * SrcW + X] = (X < SrcW / 2) ? FColor(210, 42, 63, 255) : FColor(42, 126, 252, 255);
            }
        }

        TArray<FColor> Mos16;
        int32 W16 = 0, H16 = 0;
        FDragonPhaseBannerUi::BuildMosaicImage(Src, SrcW, SrcH, 16, 15, Mos16, W16, H16, 1920, 1080);
        TestEqual(TEXT("Peak b=16 mosaic width is 1920 // 96 == 20"), W16, 20);
        TestEqual(TEXT("Peak b=16 mosaic height is 1080 // 96 == 11"), H16, 11);
        if (TestEqual(TEXT("Peak b=16 mosaic pixel count is 220"), Mos16.Num(), 220))
        {
            const FColor LeftBlock = Mos16[5 * W16 + 9];
            const FColor RightBlock = Mos16[5 * W16 + 10];
            TestEqual(TEXT("Hard-edge seam left R == 210 * 48/63 == 160"), int32(LeftBlock.R), 160);
            TestEqual(TEXT("Hard-edge seam left G == 42 * 48/63 == 32"), int32(LeftBlock.G), 32);
            TestEqual(TEXT("Hard-edge seam left B == 63 * 48/63 == 48"), int32(LeftBlock.B), 48);
            TestEqual(TEXT("Hard-edge seam right R == 42 * 48/63 == 32"), int32(RightBlock.R), 32);
            TestEqual(TEXT("Hard-edge seam right G == 126 * 48/63 == 96"), int32(RightBlock.G), 96);
            TestEqual(TEXT("Hard-edge seam right B == 252 * 48/63 == 192"), int32(RightBlock.B), 192);
            TestEqual(TEXT("Mosaic block alpha is opaque 255"), int32(RightBlock.A), 255);
        }

        TArray<FColor> Mos2;
        int32 W2 = 0, H2 = 0;
        FDragonPhaseBannerUi::BuildMosaicImage(Src, SrcW, SrcH, 2, 1, Mos2, W2, H2, 1920, 1080);
        TestEqual(TEXT("Step b=2 mosaic width is 1920 // 12 == 160"), W2, 160);
        TestEqual(TEXT("Step b=2 mosaic height is 1080 // 12 == 90"), H2, 90);
    }

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonPhaseCampaignAndCuesTest,
    "DragonSwords.PhaseTransition.CampaignStateAndAudioCues",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonPhaseCampaignAndCuesTest::RunTest(const FString&)
{
    // Verify story cutscene classifier excludes phase & rest helpers
    {
        auto PureStory = MakeSyntheticFieldState(1, 1, 1, 0, true, false, 0.0, 0.0, false);
        PureStory->GetObjectField(TEXT("story"))->SetBoolField(TEXT("active"), true);
        TestTrue(TEXT("Genuine story dispatch is classified as story cutscene"), FDragonPhaseBannerUi::IsStoryCutsceneState(PureStory));

        auto PhaseStory = MakeSyntheticFieldState(1, 1, 1, 2, true, true, 10.0, 10.5, false);
        TestFalse(TEXT("Phase raster helper must NOT be classified as story cutscene"), FDragonPhaseBannerUi::IsStoryCutsceneState(PhaseStory));

        auto RestStory = MakeSyntheticFieldState(1, 1, 1, 0, true, false, 0.0, 0.0, false);
        RestStory->GetObjectField(TEXT("story"))->SetBoolField(TEXT("active"), true);
        RestStory->GetObjectField(TEXT("story"))->SetBoolField(TEXT("source_rest_presentation_active"), true);
        TestFalse(TEXT("Rest raster helper must NOT be classified as story cutscene"), FDragonPhaseBannerUi::IsStoryCutsceneState(RestStory));
    }

    FDragonPhaseBannerUi Ui;
    TArray<FName> Cues;

    // 1) Turn 1 initial entry: no phase transition banner, persistent HUD immediately displays Turn 1 Friend
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 0, true, false), 0.016f, Cues, true);
    TestFalse(TEXT("Turn 1 opening does not trigger phase banner"), Ui.IsActive());
    TestEqual(TEXT("Turn 1 opening emits zero banner cues"), Cues.Num(), 0);
    {
        const auto TurnDiag = Ui.TurnUiDiagnostics();
        TestTrue(TEXT("Turn 1 persistent HUD badge is visible"), TurnDiag->GetBoolField(TEXT("visible")));
        TestEqual(TEXT("Turn 1 number is 1"), int32(TurnDiag->GetNumberField(TEXT("turn"))), 1);
        TestEqual(TEXT("Turn 1 phase is Friend (0)"), int32(TurnDiag->GetNumberField(TEXT("phase"))), 0);
        TestEqual(TEXT("Turn 1 Chinese phase label"), TurnDiag->GetStringField(TEXT("phase_label_zh")), FString(TEXT("我方回合")));
        TestEqual(TEXT("Turn 1 Chinese turn label"), TurnDiag->GetStringField(TEXT("turn_label_zh")), FString(TEXT("第 1 回合")));
        TestEqual(TEXT("Turn 1 panel brush is blue"), TurnDiag->GetStringField(TEXT("panel_brush")), FString(TEXT("hud_turn_panel")));
    }

    // 2) Camp::Npc pass-through: no phase banner, HUD updates to Ally/NPC when visible
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 1, true, false), 0.016f, Cues, true);
    TestFalse(TEXT("NPC phase does not trigger phase banner (DOS 0x17A53)"), Ui.IsActive());
    TestEqual(TEXT("NPC phase HUD label"), Ui.TurnUiDiagnostics()->GetStringField(TEXT("phase_label_zh")), FString(TEXT("友軍回合")));

    // 3) Turn 1 Enemy Phase transition
    Cues.Reset();
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, true, true, 10.0, 10.02), 0.016f, Cues, true);
    TestTrue(TEXT("Enemy phase banner activates"), Ui.IsActive());
    TestTrue(TEXT("Enemy phase banner locks field input"), Ui.BlocksFieldInput());
    TestFalse(TEXT("Persistent corner HUD hides while full-screen phase banner is active"), Ui.HudTurnBadgeVisible());
    TestEqual(TEXT("Enemy start cue emitted immediately"), Cues.Num(), 1);
    TestEqual(TEXT("First enemy cue is phase_enemy"), Cues[0], FName(TEXT("phase_enemy")));

    // Peak hold of Enemy Phase card
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, true, true, 10.0, 11.27), 0.016f, Cues, true);
    {
        const auto PB = Ui.PhaseBannerDiagnostics();
        TestEqual(TEXT("Enemy serial is 1"), int32(PB->GetNumberField(TEXT("serial"))), 1);
        TestEqual(TEXT("Enemy stage is phase_card"), PB->GetStringField(TEXT("stage")), FString(TEXT("phase_card")));
        TestEqual(TEXT("Enemy side is enemy"), PB->GetStringField(TEXT("side")), FString(TEXT("enemy")));
        TestEqual(TEXT("Enemy mosaic reaches 16"), int32(PB->GetNumberField(TEXT("mosaic_block"))), 16);
        TestEqual(TEXT("Enemy banner title"), PB->GetStringField(TEXT("banner_title_en")), FString(TEXT("ENEMY PHASE")));
        TestEqual(TEXT("Enemy banner subtitle includes turn"), PB->GetStringField(TEXT("banner_subtitle_zh")), FString(TEXT("第 1 回合 · 敵方回合")));
    }

    // Enemy slide-out & completion
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, true, true, 10.0, 12.30), 0.016f, Cues, true);
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, true, false, 10.0, 12.55), 0.016f, Cues, true);
    TestFalse(TEXT("Enemy phase banner finishes when source_phase_presentation_active ends"), Ui.IsActive());
    TestEqual(TEXT("Enemy transition emitted exactly 2 cues"), Cues.Num(), 2);
    TestEqual(TEXT("Second enemy cue is phase_out"), Cues[1], FName(TEXT("phase_out")));
    {
        const auto TurnDiag = Ui.TurnUiDiagnostics();
        TestTrue(TEXT("Enemy persistent HUD badge visible during Enemy AI actions"), TurnDiag->GetBoolField(TEXT("visible")));
        TestEqual(TEXT("Enemy HUD label"), TurnDiag->GetStringField(TEXT("phase_label_zh")), FString(TEXT("敵方回合")));
        TestEqual(TEXT("Enemy HUD red panel brush"), TurnDiag->GetStringField(TEXT("panel_brush")), FString(TEXT("hud_turn_panel_enemy")));
    }

    // 4) Turn 2 Friend Phase transition (PLAYER PHASE card -> TURN 2 banner -> tail hold -> idle)
    Cues.Reset();
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 25.01), 0.016f, Cues, true);
    TestTrue(TEXT("Friend Turn 2 banner activates"), Ui.IsActive());
    TestEqual(TEXT("Friend serial increments to 2"), int32(Ui.CurrentSerial()), 2);

    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 26.35), 0.016f, Cues, true);
    TestNearlyEqual(TEXT("Gaussian background blur is disabled during PhaseCard (uses hard-edge pixel mosaic)"), Ui.BackgroundBlurStrength(1.f), 0.f, 1e-5f);
    TestNearlyEqual(TEXT("PhaseBanner diagnostics blur_strength is 0.0"), float(Ui.PhaseBannerDiagnostics()->GetNumberField(TEXT("blur_strength"))), 0.f, 1e-5f);
    TestEqual(TEXT("Friend card subtitle shows Turn 2"),
        Ui.PhaseBannerDiagnostics()->GetStringField(TEXT("banner_subtitle_zh")),
        FString(TEXT("第 2 回合 · 我方回合")));

    // Slide-out of PLAYER PHASE card
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 27.45), 0.016f, Cues, true);
    // Enter TURN 2 banner grow
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 27.75), 0.016f, Cues, true);
    TestEqual(TEXT("Stage switches to turn_banner after card completes"),
        Ui.PhaseBannerDiagnostics()->GetStringField(TEXT("stage")), FString(TEXT("turn_banner")));
    // Full TURN 2 hold
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 28.50), 0.016f, Cues, true);
    TestNearlyEqual(TEXT("TURN 2 text alpha is 1.0 during hold"),
        float(Ui.PhaseBannerDiagnostics()->GetNumberField(TEXT("turn_text_alpha"))), 1.f, 1e-4f);
    // Slide-out of TURN 2 banner
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 28.82), 0.016f, Cues, true);
    // 200ms DOS tail wait (visual banner finished, HUD badge already visible)
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, true, 25.0, 29.05), 0.016f, Cues, true);
    TestEqual(TEXT("Stage enters tail_hold during final 200ms DOS wait"),
        Ui.PhaseBannerDiagnostics()->GetStringField(TEXT("stage")), FString(TEXT("tail_hold")));
    TestFalse(TEXT("Field input unlocked once visual banner has slid off"), Ui.BlocksFieldInput());
    TestTrue(TEXT("Persistent Turn 2 HUD badge visible during tail hold"), Ui.HudTurnBadgeVisible());

    // Complete Turn 2 transition
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 2, 0, true, false, 25.0, 29.20), 0.016f, Cues, true);
    TestFalse(TEXT("Friend Turn 2 banner completes cleanly"), Ui.IsActive());
    if (TestEqual(TEXT("Friend Turn 2 transition emits exact 5 SFX cues"), Cues.Num(), 5))
    {
        TestEqual(TEXT("Cue[0] == phase_player"), Cues[0], FName(TEXT("phase_player")));
        TestEqual(TEXT("Cue[1] == phase_out"), Cues[1], FName(TEXT("phase_out")));
        TestEqual(TEXT("Cue[2] == turn_open"), Cues[2], FName(TEXT("turn_open")));
        TestEqual(TEXT("Cue[3] == stat_row"), Cues[3], FName(TEXT("stat_row")));
        TestEqual(TEXT("Cue[4] == phase_out"), Cues[4], FName(TEXT("phase_out")));
    }

    const auto FinalTurnUi = Ui.TurnUiDiagnostics();
    TestTrue(TEXT("Turn 2 HUD badge remains visible on idle field"), FinalTurnUi->GetBoolField(TEXT("visible")));
    TestEqual(TEXT("Turn 2 HUD turn is 2"), int32(FinalTurnUi->GetNumberField(TEXT("turn"))), 2);
    TestEqual(TEXT("Turn 2 HUD Chinese label is 第 2 回合"), FinalTurnUi->GetStringField(TEXT("turn_label_zh")), FString(TEXT("第 2 回合")));
    TestEqual(TEXT("Turn 2 HUD English label is TURN 02"), FinalTurnUi->GetStringField(TEXT("turn_label_en")), FString(TEXT("TURN 02")));

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonPhaseModalAndFallbackTest,
    "DragonSwords.PhaseTransition.ModalSuppressionAndStandaloneFallback",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonPhaseModalAndFallbackTest::RunTest(const FString&)
{
    FDragonPhaseBannerUi Ui;
    TArray<FName> Cues;

    // Command ring (page 1) and Cast popup (page 3) keep top-right HUD visible; full panels (page 4, 7) and dialogues hide it
    Ui.ObserveState(MakeSyntheticFieldState(2, 2, 3, 0, true, false, 0.0, 0.0, false, 1), 0.016f, Cues, true);
    TestTrue(TEXT("Command ring (page 1) keeps Turn HUD visible"), Ui.HudTurnBadgeVisible());

    Ui.ObserveState(MakeSyntheticFieldState(2, 2, 3, 0, true, false, 0.0, 0.0, false, 3), 0.016f, Cues, true);
    TestTrue(TEXT("Cast popup (page 3) keeps Turn HUD visible"), Ui.HudTurnBadgeVisible());

    Ui.ObserveState(MakeSyntheticFieldState(2, 2, 3, 0, true, false, 0.0, 0.0, false, 7), 0.016f, Cues, true);
    TestFalse(TEXT("Conditions modal (page 7) hides Turn HUD"), Ui.HudTurnBadgeVisible());

    Ui.ObserveState(MakeSyntheticFieldState(2, 2, 3, 0, true, false, 0.0, 0.0, true, -1), 0.016f, Cues, true);
    TestFalse(TEXT("Active dialogue hides Turn HUD"), Ui.HudTurnBadgeVisible());

    // Standalone (campaign_bound == false) local clock fallback
    Ui.Reset();
    Cues.Reset();
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 0, false), 0.016f, Cues, true);
    TestFalse(TEXT("Standalone initial seed does not play banner"), Ui.IsActive());

    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, false), 0.016f, Cues, true);
    TestTrue(TEXT("Standalone phase change to Enemy starts fallback banner"), Ui.IsActive());
    // Zero-delta ReviewTick observer call must NOT advance fallback clock
    const double BeforeZeroTick = Ui.PhaseBannerDiagnostics()->GetNumberField(TEXT("elapsed"));
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, false), 0.0f, Cues, true);
    TestNearlyEqual(TEXT("Zero-delta observer call is idempotent"),
        Ui.PhaseBannerDiagnostics()->GetNumberField(TEXT("elapsed")), BeforeZeroTick, 1e-6);

    // Advance past Enemy card duration
    Ui.ObserveState(MakeSyntheticFieldState(1, 1, 1, 2, false), 3.0f, Cues, true);
    TestFalse(TEXT("Standalone Enemy banner completes after duration"), Ui.IsActive());

    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonPhaseAssetsAndAudioRegistryTest,
    "DragonSwords.PhaseTransition.AssetsAndAudioRegistry",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonPhaseAssetsAndAudioRegistryTest::RunTest(const FString&)
{
    const FString ThemeDir = FPaths::ProjectContentDir() / TEXT("Remake/UI/Theme");
    FString ManifestText;
    TSharedPtr<FJsonObject> Manifest;
    if (!TestTrue(TEXT("Load Content/Remake/UI/Theme/manifest.json"),
            FFileHelper::LoadFileToString(ManifestText, *(ThemeDir / TEXT("manifest.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(ManifestText), Manifest) &&
            Manifest.IsValid()))
    {
        return false;
    }

    const auto Files = Manifest->GetObjectField(TEXT("files"));
    struct FExpectedThemeAsset
    {
        const TCHAR* Key;
        int32 W;
        int32 H;
    };
    const FExpectedThemeAsset Expected[] = {
        {TEXT("phase_word_player"), 617, 115},
        {TEXT("phase_word_enemy"), 561, 113},
        {TEXT("phase_word_phase"), 512, 118},
        {TEXT("turn_banner_panel"), 408, 144},
        {TEXT("hud_turn_panel"), 374, 156},
        {TEXT("hud_turn_panel_enemy"), 374, 156},
        {TEXT("hud_turn_panel_npc"), 374, 156},
        {TEXT("camp_friend"), 95, 84},
        {TEXT("camp_enemy"), 95, 84},
        {TEXT("camp_npc"), 95, 84},
    };

    for (const auto& Item : Expected)
    {
        const TSharedPtr<FJsonObject>* Meta = nullptr;
        if (!TestTrue(FString::Printf(TEXT("Theme manifest contains '%s'"), Item.Key),
                Files->TryGetObjectField(Item.Key, Meta) && Meta && Meta->IsValid()))
        {
            return false;
        }
        const FString PngPath = ThemeDir / (FString(Item.Key) + TEXT(".png"));
        FImage Img;
        if (!TestTrue(FString::Printf(TEXT("Load PNG '%s'"), *PngPath), FImageUtils::LoadImage(*PngPath, Img)))
        {
            return false;
        }
        TestEqual(FString::Printf(TEXT("'%s' width"), Item.Key), Img.SizeX, Item.W);
        TestEqual(FString::Printf(TEXT("'%s' height"), Item.Key), Img.SizeY, Item.H);

        FString ExpectedSha;
        if ((*Meta)->TryGetStringField(TEXT("sha256"), ExpectedSha) && !ExpectedSha.IsEmpty())
        {
            TArray<uint8> RawBytes;
            if (TestTrue(FString::Printf(TEXT("Read raw PNG bytes '%s'"), Item.Key), FFileHelper::LoadFileToArray(RawBytes, *PngPath)))
            {
                TestEqual(FString::Printf(TEXT("'%s' SHA-256 matches manifest"), Item.Key),
                    ComputePhaseAssetSha256Hex(RawBytes), ExpectedSha.ToLower());
            }
        }
    }

    FString AudioJsonText;
    TSharedPtr<FJsonObject> AudioJson;
    if (!TestTrue(TEXT("Load Content/Remake/Data/ui-audio.json"),
            FFileHelper::LoadFileToString(AudioJsonText, *(FPaths::ProjectContentDir() / TEXT("Remake/Data/ui-audio.json"))) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(AudioJsonText), AudioJson) &&
            AudioJson.IsValid()))
    {
        return false;
    }

    const auto CuesObj = AudioJson->GetObjectField(TEXT("cues"));
    for (const TCHAR* CueKey : {TEXT("phase_player"), TEXT("phase_enemy"), TEXT("phase_out"), TEXT("turn_open"), TEXT("stat_row")})
    {
        FString AssetPath;
        if (!TestTrue(FString::Printf(TEXT("ui-audio.json defines '%s'"), CueKey), CuesObj->TryGetStringField(CueKey, AssetPath) && !AssetPath.IsEmpty()))
        {
            return false;
        }
        const FString PkgName = FPackageName::ObjectPathToPackageName(AssetPath);
        TestTrue(FString::Printf(TEXT("Native sound package exists for '%s': %s"), CueKey, *PkgName), FPackageName::DoesPackageExist(PkgName));
    }

    return true;
}
#endif
