#include "DragonLevelUpUi.h"
#include "DragonCanvas.h"
#include "DragonGameInstance.h"
#include "DragonSettings.h"
#include "DragonUiResources.h"
#include "StoryDirector.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"

float FDragonLevelUpUi::Ease(float X)
{
    X = FMath::Clamp(X, 0.f, 1.f);
    return X * X * (3.f - 2.f * X);
}

void FDragonLevelUpUi::Cue(const TCHAR* Name) const
{
    if (Director && Name && *Name)
    {
        Director->GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(Name);
    }
}

bool FDragonLevelUpUi::Modal() const
{
    return bActive;
}

bool FDragonLevelUpUi::DialogueBlurVisible() const
{
    return bActive && ClosedAt < 0.f;
}

float FDragonLevelUpUi::FillStartTime() const
{
    return StartAt + 0.14f + InitialLine.Len() / 28.f + 0.08f;
}

float FDragonLevelUpUi::Hit100Time() const
{
    const float Span = FMath::Clamp(float(100 - FMath::Clamp<int64>(ExpBefore, 0, 99)) / 140.f, 0.24f, 0.58f);
    return FillStartTime() + Span;
}

float FDragonLevelUpUi::PostFillStartTime() const
{
    return Hit100Time() + 0.18f;
}

float FDragonLevelUpUi::PostFillEndTime() const
{
    const float Span = ExpAfter > 0 ? FMath::Clamp(float(FMath::Clamp<int64>(ExpAfter, 0, 100)) / 140.f, 0.16f, 0.50f) : 0.05f;
    return PostFillStartTime() + Span;
}

float FDragonLevelUpUi::CardOpenTime() const
{
    return Hit100Time() + 0.06f;
}

float FDragonLevelUpUi::TotalDoneTime() const
{
    if (!bLeveledUp)
    {
        const float Span = FMath::Clamp(float(FMath::Max<int64>(1, ExpAfter - ExpBefore)) / 140.f, 0.24f, 0.62f);
        return FillStartTime() + Span;
    }
    const float LastStat = CardOpenTime() + 0.22f + 4 * 0.22f + 0.22f;
    const float SpellDone = LearnedSpells.Num() > 0 ? (LastStat + 0.28f) : LastStat;
    return FMath::Max(PostFillEndTime(), SpellDone);
}

bool FDragonLevelUpUi::AnimationFinished() const
{
    return bSkipped || Now >= TotalDoneTime();
}

int32 FDragonLevelUpUi::CurrentDisplayExp() const
{
    const int32 StartExp = FMath::Clamp(int32(ExpBefore), 0, 100);
    const int32 FinalExp = FMath::Clamp(int32(ExpAfter), 0, 100);
    if (bSkipped) return FinalExp;
    if (!bLeveledUp)
    {
        const float EndT = TotalDoneTime();
        const float U = FMath::Clamp((Now - FillStartTime()) / FMath::Max(0.05f, EndT - FillStartTime()), 0.f, 1.f);
        return FMath::RoundToInt(FMath::Lerp(float(StartExp), float(FinalExp), Ease(U)));
    }
    if (Now < Hit100Time())
    {
        const float U = FMath::Clamp((Now - FillStartTime()) / FMath::Max(0.05f, Hit100Time() - FillStartTime()), 0.f, 1.f);
        return FMath::RoundToInt(FMath::Lerp(float(StartExp), 100.f, U));
    }
    if (Now < PostFillStartTime())
    {
        return 100;
    }
    const float U = FMath::Clamp((Now - PostFillStartTime()) / FMath::Max(0.05f, PostFillEndTime() - PostFillStartTime()), 0.f, 1.f);
    return FMath::RoundToInt(FMath::Lerp(0.f, float(FinalExp), Ease(U)));
}

void FDragonLevelUpUi::BeginReceipt(const TSharedRef<FJsonObject>& Receipt)
{
    auto* UI = Director->GetGameInstance()->GetSubsystem<UDragonUiResources>();
    bActive = true;
    ActiveSerial = static_cast<uint64>(Receipt->GetNumberField(TEXT("serial")));
    StartAt = Now;
    SkipAt = -1.f;
    ClosedAt = -1.f;
    bSkipped = false;

    UnitSlot = Receipt->GetIntegerField(TEXT("slot"));
    Form = Receipt->GetIntegerField(TEXT("form"));
    UnitName = UI->String(Receipt->GetIntegerField(TEXT("name_sid")));
    if (UnitName.IsEmpty()) UnitName = TEXT("夥伴");
    const auto CellObj = Receipt->GetObjectField(TEXT("cell"));
    Cell = FIntPoint(CellObj->GetIntegerField(TEXT("x")), CellObj->GetIntegerField(TEXT("y")));

    ExpBefore = static_cast<int64>(Receipt->GetNumberField(TEXT("exp_before")));
    ExpAfter = static_cast<int64>(Receipt->GetNumberField(TEXT("exp_after")));
    ExpGain = static_cast<int64>(Receipt->GetNumberField(TEXT("exp_gain")));
    LevelBefore = static_cast<int64>(Receipt->GetNumberField(TEXT("level_before")));
    LevelAfter = static_cast<int64>(Receipt->GetNumberField(TEXT("level_after")));
    bLeveledUp = LevelAfter > LevelBefore;

    Stats[0] = {TEXT("力量"), static_cast<int64>(Receipt->GetNumberField(TEXT("ap_before"))), static_cast<int64>(Receipt->GetNumberField(TEXT("ap_after")))};
    Stats[1] = {TEXT("耐力"), static_cast<int64>(Receipt->GetNumberField(TEXT("dp_before"))), static_cast<int64>(Receipt->GetNumberField(TEXT("dp_after")))};
    Stats[2] = {TEXT("速度"), static_cast<int64>(Receipt->GetNumberField(TEXT("dx_before"))), static_cast<int64>(Receipt->GetNumberField(TEXT("dx_after")))};
    Stats[3] = {TEXT("MHP"), static_cast<int64>(Receipt->GetNumberField(TEXT("mhp_before"))), static_cast<int64>(Receipt->GetNumberField(TEXT("mhp_after")))};
    Stats[4] = {TEXT("MMP"), static_cast<int64>(Receipt->GetNumberField(TEXT("mmp_before"))), static_cast<int64>(Receipt->GetNumberField(TEXT("mmp_after")))};

    LearnedSpells.Reset();
    const TArray<TSharedPtr<FJsonValue>>* SpellsArr = nullptr;
    if (Receipt->TryGetArrayField(TEXT("learned_spells"), SpellsArr) && SpellsArr)
    {
        for (const auto& V : *SpellsArr)
        {
            const auto SO = V->AsObject();
            if (SO) LearnedSpells.Add({SO->GetIntegerField(TEXT("id")), SO->GetIntegerField(TEXT("mp_cost"))});
        }
    }

    const FString Raw488 = UI->String(488);
    InitialLine = Raw488.Contains(TEXT("□"))
        ? Raw488.Replace(TEXT("□"), *FString::Printf(TEXT(" %lld "), ExpGain))
        : FString::Printf(TEXT("得到經驗 %lld 點！"), ExpGain);
    const FString Raw489 = UI->String(489);
    LevelUpLine = !Raw489.IsEmpty()
        ? Raw489.Replace(TEXT("□"), TEXT(""))
        : TEXT("等級上升了！！");

    AudioGlyphs = 0;
    LastExpTickBucket = int32(FMath::Clamp<int64>(ExpBefore, 0, 100)) / 4;
    bLevelUpTriggered = false;
    StatRowsSounded = 0;
    bSpellSounded = false;

    UI->PrepareDialoguePortrait(Form, false);
    Cue(TEXT("panel_open"));
}

void FDragonLevelUpUi::RequestClose()
{
    if (!bActive || ClosedAt >= 0.f) return;
    ClosedAt = Now;
    Cue(TEXT("panel_close"));
}

void FDragonLevelUpUi::CompleteClose()
{
    if (!bActive || !Director) return;
    auto* GI = Director->GetGameInstance<UDragonGameInstance>();
    FString Error;
    if (GI && !GI->AcknowledgeProgressionPresentation(ActiveSerial, Error))
    {
        Director->TacticalError = Error;
    }
    LastCompletedSerial = ActiveSerial;
    bActive = false;
    ActiveSerial = 0;
    ClosedAt = -1.f;
    Director->RefreshTacticalState();
}

void FDragonLevelUpUi::Tick(AStoryDirector* Owner)
{
    Director = Owner;
    if (!Owner || !Owner->GetWorld()) return;
    Now = Owner->GetWorld()->GetTimeSeconds();
    auto* GI = Owner->GetGameInstance<UDragonGameInstance>();
    if (!GI) return;

    if (bActive && ClosedAt >= 0.f)
    {
        if (Now >= ClosedAt + 0.16f)
        {
            CompleteClose();
        }
        else
        {
            return;
        }
    }

    const auto Receipt = GI->OriginalProgressionReceipt();
    if (Receipt->GetBoolField(TEXT("active")))
    {
        const uint64 Serial = static_cast<uint64>(Receipt->GetNumberField(TEXT("serial")));
        if (!bActive || Serial != ActiveSerial)
        {
            BeginReceipt(Receipt);
        }
    }
    else if (bActive)
    {
        bActive = false;
        ActiveSerial = 0;
        ClosedAt = -1.f;
        return;
    }

    if (!bActive || ClosedAt >= 0.f) return;

    // Typing ticks for initial EXP message
    if (!bSkipped && Now < FillStartTime())
    {
        const int32 Typed = FMath::Clamp(FMath::FloorToInt((Now - (StartAt + 0.14f)) * 28.f), 0, InitialLine.Len());
        if (Typed / 2 > AudioGlyphs / 2) Cue(TEXT("text_tick"));
        AudioGlyphs = Typed;
    }

    // EXP bar ticks
    if (!bSkipped && Now >= FillStartTime())
    {
        const int32 Disp = CurrentDisplayExp();
        const int32 Bucket = Disp / 4 + (bLevelUpTriggered && Now >= PostFillStartTime() ? 30 : 0);
        if (Bucket > LastExpTickBucket)
        {
            LastExpTickBucket = Bucket;
            Cue(TEXT("exp_tick"));
        }
    }

    // Level-Up trigger moment
    if (bLeveledUp && !bLevelUpTriggered && (bSkipped || Now >= Hit100Time()))
    {
        bLevelUpTriggered = true;
        Cue(TEXT("levelup"));
        Director->AddGroundFx(Cell, FDragonCanvas::RGB(255, 198, 84), FDragonCanvas::RGB(255, 242, 186));
        Director->PulseTacticalUnit(UnitSlot, FDragonCanvas::RGB(255, 220, 118));
    }

    // Stat row sound cues
    if (bLeveledUp && !bSkipped && bLevelUpTriggered)
    {
        for (int32 I = StatRowsSounded; I < 5; ++I)
        {
            if (Now >= CardOpenTime() + 0.22f + I * 0.22f)
            {
                StatRowsSounded = I + 1;
                Cue(TEXT("stat_row"));
            }
        }
        if (LearnedSpells.Num() > 0 && !bSpellSounded && Now >= CardOpenTime() + 0.22f + 5 * 0.22f + 0.06f)
        {
            bSpellSounded = true;
            Cue(TEXT("learn_spell"));
        }
    }
}

bool FDragonLevelUpUi::Key(FKey K)
{
    if (!bActive) return false;
    if (ClosedAt >= 0.f) return true;
    if (Now - StartAt < 0.24f) return true;
    const bool Action = K == EKeys::Enter || K == EKeys::SpaceBar || K == EKeys::Escape || K == EKeys::BackSpace;
    if (!Action) return true;
    if (!AnimationFinished())
    {
        bSkipped = true;
        SkipAt = Now;
        if (bLeveledUp && !bLevelUpTriggered)
        {
            bLevelUpTriggered = true;
            Cue(TEXT("levelup"));
            Director->AddGroundFx(Cell, FDragonCanvas::RGB(255, 198, 84), FDragonCanvas::RGB(255, 242, 186));
            Director->PulseTacticalUnit(UnitSlot, FDragonCanvas::RGB(255, 220, 118));
        }
        StatRowsSounded = 5;
        bSpellSounded = true;
        Cue(TEXT("confirm"));
        return true;
    }
    if (bSkipped && SkipAt >= 0.f && Now - SkipAt < 0.18f) return true;
    RequestClose();
    return true;
}

bool FDragonLevelUpUi::Pointer(FVector2D, bool Click, bool Cancel)
{
    if (!bActive) return false;
    if (Click || Cancel)
    {
        Key(Cancel ? EKeys::Escape : EKeys::Enter);
    }
    return true;
}

void FDragonLevelUpUi::Draw(FDragonCanvas& C) const
{
    if (!bActive || !Director) return;
    const float K = Ease((Now - StartAt) / 0.22f) * (ClosedAt < 0.f ? 1.f : 1.f - Ease((Now - ClosedAt) / 0.16f));
    if (K <= 0.001f) return;
    const float DY = FMath::RoundToFloat(26.f * (1.f - K));

    auto* UI = C.UI;
    C.Opacity = K;
    C.ShadowAlpha = 200.f / 255.f;

    // 1. Bottom Dialogue Box (exact CC dialogue frame + 280x280 portrait)
    C.Rect(30.f, 769.f + DY, C.W - 60.f, 300.f, FDragonCanvas::RGB(0, 4, 16, 0.64f), 0);
    PanelBrush.SetResourceObject(Director->UiTex(0));
    PanelBrush.DrawAs = ESlateBrushDrawType::Image;
    FSlateDrawElement::MakeBox(C.Out, C.L + 2, C.Geo(30.f - 39.5f, 769.f - 39.5f + DY, C.W - 60.f + 79.f, 379.f), &PanelBrush, ESlateDrawEffect::None, FLinearColor(1, 1, 1, K));

    const bool bShowLevelMsg = bLeveledUp && (bSkipped || Now >= Hit100Time() + 0.15f);
    const float LevelMsgStart = Hit100Time() + 0.15f;
    const bool bTypingInitial = !bSkipped && !bShowLevelMsg && Now >= (StartAt + 0.14f) && Now < (StartAt + 0.14f + InitialLine.Len() / 28.f);
    const bool bTypingLevelMsg = !bSkipped && bShowLevelMsg && Now < (LevelMsgStart + LevelUpLine.Len() / 24.f);
    static const float BlinkDurations[] = {1.428f, .110f, .989f, .110f, 2.417f, .110f, 1.099f, .110f, 3.515f, .110f};
    float BT = FMath::Fmod(Now + UnitSlot * 0.6f, 9.998f);
    bool bBlink = false;
    for (int32 I = 0; I < 10; ++I) { if (BT < BlinkDurations[I]) { bBlink = I % 2 != 0; break; } BT -= BlinkDurations[I]; }
    const int32 Mouth[4] = {0, 1, 2, 1};
    const int32 PortraitFrame = (bTypingInitial || bTypingLevelMsg) ? Mouth[int32(Now / 0.08f) % 4] : (bBlink ? 3 : 0);
    UTexture2D* PortTex = UI->DialoguePortrait(PortraitFrame);
    if (!PortTex) PortTex = UI->SystemPortrait(0);
    if (PortTex)
    {
        PortraitBrush.SetResourceObject(PortTex);
        PortraitBrush.DrawAs = ESlateBrushDrawType::Image;
        FSlateDrawElement::MakeBox(C.Out, C.L + 3, C.Geo(40.f, 779.f + DY, 280.f, 280.f), &PortraitBrush, ESlateDrawEffect::None, FLinearColor(1, 1, 1, K));
    }

    if (bShowLevelMsg)
    {
        const int32 Limit = bSkipped ? LevelUpLine.Len() : FMath::Clamp(FMath::FloorToInt((Now - LevelMsgStart) * 24.f), 0, LevelUpLine.Len());
        const float PopAge = bSkipped ? 1.f : FMath::Clamp((Now - LevelMsgStart) / 0.22f, 0.f, 1.f);
        const float Flash = 1.f - PopAge;
        const FLinearColor GoldMsg = FMath::Lerp(FDragonCanvas::RGB(255, 214, 110), FLinearColor::White, Flash * 0.45f);
        C.Text(360.f, 798.f + DY, LevelUpLine.Left(Limit), 58, GoldMsg, true, false, 0.f);
    }
    else
    {
        const int32 Limit = bSkipped ? InitialLine.Len() : FMath::Clamp(FMath::FloorToInt((Now - (StartAt + 0.14f)) * 28.f), 0, InitialLine.Len());
        C.Text(360.f, 798.f + DY, InitialLine.Left(Limit), 58, FDragonCanvas::RGB(244, 246, 252), false, false, 0.f);
    }

    // 2. EXP Bar (exp_bar_empty + clipped exp_bar_full + exp_bar_glow bloom on level-up)
    const int32 DispExp = CurrentDisplayExp();
    const float Frac = FMath::Clamp(DispExp / 100.f, 0.f, 1.f);
    const float BarX = 450.f;
    const float BarY = 932.f + DY;
    C.Text(360.f, BarY - 12.f, TEXT("EXP"), 30, FDragonCanvas::RGB(150, 200, 255), false, true, 0.f);
    C.Image(TEXT("exp_bar_empty"), BarX, BarY, 1.f);
    if (const auto* FullB = UI->ThemeBrush(TEXT("exp_bar_full")); FullB && Frac > 0.001f)
    {
        C.Out.PushClip(FSlateClippingZone(C.G.ToPaintGeometry(FVector2D(804.f * Frac * C.S, 14.f * C.S), FSlateLayoutTransform(FVector2D(BarX * C.S, (BarY - 1.f) * C.S)))));
        C.Image(TEXT("exp_bar_full"), BarX, BarY, 1.f);
        C.Out.PopClip();
    }
    if (bLeveledUp && (bSkipped || Now >= Hit100Time()))
    {
        const float GlowAge = bSkipped ? 0.35f : (Now - Hit100Time());
        const float GlowA = GlowAge < 0.55f ? FMath::Sin(PI * FMath::Clamp(GlowAge / 0.55f, 0.f, 1.f)) * 0.95f : (0.28f + 0.12f * FMath::Sin(Now * 4.5f));
        C.Image(TEXT("exp_bar_glow"), BarX - 4.f - 39.f, BarY - 4.f - 39.f, GlowA);
    }
    C.Text(BarX + 828.f, BarY - 15.f, FString::Printf(TEXT("%d / 100"), DispExp), 36, FDragonCanvas::RGB(236, 244, 255), false, true, 0.f);

    // 3. FF7R Left Level-Up Card (levelup_panel_0 = 780x446 or levelup_panel_1 = 780x518 at (60, 150))
    if (bLeveledUp && (bSkipped || Now >= CardOpenTime()))
    {
        const float CardElapsed = bSkipped ? 10.f : (Now - CardOpenTime());
        const float CardK = Ease(CardElapsed / 0.24f) * K;
        const float CX = 60.f - 24.f * (1.f - Ease(CardElapsed / 0.24f));
        const float CY = 150.f;
        C.Opacity = CardK;

        const bool bHasSpell = LearnedSpells.Num() > 0;
        C.Panel(bHasSpell ? TEXT("levelup_panel_1") : TEXT("levelup_panel_0"), CX, CY, 1.f);

        // Card Header: 'LEVEL UP' + inline UnitName + right-aligned 'LV old -> new' (exact levelup_video.py)
        C.Text(CX + 36.f, CY + 22.f, TEXT("LEVEL UP"), 50, FDragonCanvas::RGB(255, 214, 110), false, true, 0.f);
        const float LvHeadW = C.Measure(TEXT("LEVEL UP"), 50, false, true);
        C.Text(CX + 36.f + LvHeadW + 24.f, CY + 34.f, UnitName, 34, FDragonCanvas::RGB(244, 248, 255), true, false, 0.f);

        const float LvAge = bSkipped ? 10.f : (CardElapsed - 0.15f);
        const float LvPop = (LvAge > 0.f && LvAge < 0.25f) ? 1.f + 0.25f * (1.f - LvAge / 0.25f) : 1.f;
        const int32 NewLvSize = FMath::RoundToInt(64.f * LvPop);
        const FString NewLvText = FString::Printf(TEXT("%lld"), LvAge > 0.f ? LevelAfter : LevelBefore);
        const FString OldLvText = FString::Printf(TEXT("LV  %lld"), LevelBefore);
        const float RightEdge = CX + 744.f;
        const float BaseNewLvW = C.Measure(FString::Printf(TEXT("%lld"), LevelAfter), 64, false, true);
        C.Text(RightEdge, CY + 18.f - (NewLvSize - 64) * 0.5f, NewLvText, NewLvSize, LvAge > 0.f ? FDragonCanvas::RGB(255, 214, 110) : FDragonCanvas::RGB(244, 248, 255), false, true, 1.f);
        const float ArrowRight = RightEdge - BaseNewLvW - 18.f;
        C.Text(ArrowRight, CY + 38.f, TEXT("→"), 30, FDragonCanvas::RGB(150, 200, 255), false, false, 1.f);
        const float OldLvRight = ArrowRight - C.Measure(TEXT("→"), 30, false, false) - 14.f;
        C.Text(OldLvRight, CY + 40.f, OldLvText, 30, FDragonCanvas::RGB(150, 200, 255), false, true, 1.f);

        C.Divider(CX + 30.f, CY + 112.f, 720.f, 0.72f);

        // 5 Staggered Stat Rows (力量, 耐力, 速度, MHP, MMP) — roll up cur & show +0 in muted gray
        auto EaseOut3 = [](float V) { V = FMath::Clamp(V, 0.f, 1.f); return 1.f - FMath::Pow(1.f - V, 3.f); };
        auto EaseBack = [](float V) { const float X = FMath::Clamp(V, 0.f, 1.f) - 1.f; return 1.f + 2.8f * X * X * X + 1.8f * X * X; };
        for (int32 I = 0; I < 5; ++I)
        {
            const float RowAge = bSkipped ? 10.f : (CardElapsed - (0.20f + I * 0.22f));
            if (RowAge < 0.f) continue;
            const float RowA = EaseOut3(RowAge / 0.20f);
            const float SlideX = -24.f * (1.f - RowA);
            const float RY = CY + 136.f + I * 58.f;
            const int64 Delta = Stats[I].After - Stats[I].Before;
            const bool bNumberLabel = I >= 3; // MHP / MMP use numeral font
            const int64 CurVal = bSkipped
                ? Stats[I].After
                : FMath::RoundToInt64(double(Stats[I].Before) + double(Delta) * double(EaseOut3((RowAge - 0.10f) / 0.35f)));

            C.Opacity = CardK * RowA;
            C.Text(CX + 36.f + SlideX, RY, Stats[I].Label, bNumberLabel ? 34 : 36, FDragonCanvas::RGB(150, 200, 255), false, bNumberLabel, 0.f);
            C.Text(CX + 286.f + SlideX, RY - 4.f, FString::Printf(TEXT("%lld"), Stats[I].Before), 42, FDragonCanvas::RGB(200, 210, 230), false, true, 1.f);
            C.Text(CX + 336.f + SlideX, RY + 2.f, TEXT("→"), 32, FDragonCanvas::RGB(150, 200, 255), false, false, 0.f);
            C.Text(CX + 506.f + SlideX, RY - 4.f, FString::Printf(TEXT("%lld"), CurVal), 42, FDragonCanvas::RGB(244, 248, 255), false, true, 1.f);

            const float Pop = bSkipped ? 1.f : EaseBack((RowAge - 0.15f) / 0.25f);
            if (Pop > 0.01f)
            {
                const int32 GainSize = FMath::Max(12, FMath::RoundToInt(40.f * FMath::Min(1.3f, Pop)));
                const FLinearColor GainColor = Delta != 0 ? FDragonCanvas::RGB(255, 214, 110) : FDragonCanvas::RGB(130, 142, 166);
                C.Text(CX + 626.f + SlideX, RY - 4.f - (GainSize - 40) * 0.5f, FString::Printf(TEXT("+%lld"), Delta), GainSize, GainColor, false, true, 1.f);
            }
        }

        // Optional Learned Spell Row (y = CY + 440 = 590, matching 708x48 learn_row_glow)
        if (bHasSpell)
        {
            const float SpellAge = bSkipped ? 10.f : (CardElapsed - (0.20f + 5 * 0.22f + 0.06f));
            if (SpellAge >= 0.f)
            {
                const float SpellA = Ease(SpellAge / 0.20f);
                C.Opacity = CardK * SpellA;
                const float LX = CX + 36.f;
                const float LY = CY + 440.f;
                const float Pulse = 0.78f + 0.22f * FMath::Sin(Now * 5.f);
                C.Image(TEXT("learn_row_glow"), LX - 39.f, LY - 39.f, Pulse);

                const auto& FirstSpell = LearnedSpells[0];
                FString SpellLabel = UI->SpellName(FirstSpell.Id);
                if (LearnedSpells.Num() > 1)
                {
                    SpellLabel += FString::Printf(TEXT(" 等 %d 項"), LearnedSpells.Num());
                }
                C.Text(LX + 20.f, LY + 9.f, TEXT("學會了"), 28, FDragonCanvas::RGB(168, 216, 255), true, false, 0.f);
                C.Text(LX + 132.f, LY + 5.f, SpellLabel, 36, FDragonCanvas::RGB(255, 232, 148), true, false, 0.f);
                if (FirstSpell.MpCost > 0)
                {
                    C.Text(LX + 688.f, LY + 9.f, FString::Printf(TEXT("−MP %d"), FirstSpell.MpCost), 30, FDragonCanvas::RGB(186, 216, 255), false, true, 1.f);
                }
            }
        }
    }

    // 4. Breathing downward wait triangle when ready to dismiss
    C.Opacity = K;
    if (AnimationFinished())
    {
        const float Bob = FMath::Abs(FMath::Sin(PI * Now / 0.66f));
        const float Y = 1031.f + 5.f * Bob + DY;
        for (float Width : {13.f, 7.f, 3.f})
        {
            const auto Glow = FDragonCanvas::RGB(110, 175, 255, (0.75f + 0.25f * Bob) * 0.07f);
            C.Line(C.W * 0.5f - 15.f, Y - 8.f, C.W * 0.5f + 15.f, Y - 8.f, Width, Glow);
            C.Line(C.W * 0.5f + 15.f, Y - 8.f, C.W * 0.5f, Y + 9.f, Width, Glow);
            C.Line(C.W * 0.5f, Y + 9.f, C.W * 0.5f - 15.f, Y - 8.f, Width, Glow);
        }
        for (int32 I = 0; I < 17; ++I)
        {
            const float Half = 15.f * (1.f - I / 17.f);
            C.Line(C.W * 0.5f - Half, Y - 8.f + I, C.W * 0.5f + Half, Y - 8.f + I, 1.5f, FDragonCanvas::RGB(190, 225, 255, 0.75f + 0.25f * Bob));
        }
    }

    C.Opacity = 1.f;
    C.ShadowAlpha = 0.67f;
}

TSharedRef<FJsonObject> FDragonLevelUpUi::Diagnostics() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("active"), bActive);
    O->SetBoolField(TEXT("closing"), ClosedAt >= 0.f);
    O->SetBoolField(TEXT("animation_finished"), bActive && AnimationFinished());
    O->SetBoolField(TEXT("leveled_up"), bLeveledUp);
    O->SetNumberField(TEXT("serial"), static_cast<double>(ActiveSerial));
    O->SetNumberField(TEXT("last_completed_serial"), static_cast<double>(LastCompletedSerial));
    O->SetNumberField(TEXT("slot"), UnitSlot);
    O->SetStringField(TEXT("unit_name"), UnitName);
    O->SetNumberField(TEXT("exp_gain"), static_cast<double>(ExpGain));
    O->SetNumberField(TEXT("level_before"), static_cast<double>(LevelBefore));
    O->SetNumberField(TEXT("level_after"), static_cast<double>(LevelAfter));
    O->SetNumberField(TEXT("display_exp"), bActive ? CurrentDisplayExp() : 0);
    return O;
}
