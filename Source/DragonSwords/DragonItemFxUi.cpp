#include "DragonItemFxUi.h"
#include "DragonLaserMapVfx.h"
#include "DragonCanvas.h"
#include "DragonGameInstance.h"
#include "DragonSettings.h"
#include "DragonUiResources.h"
#include "StoryDirector.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "UnrealClient.h"

namespace
{
constexpr float ItemFxDuration = 1.65f;
constexpr float ItemFxSkipUnlock = 0.85f;
}

float FDragonItemFxUi::Ease(float X)
{
    X = FMath::Clamp(X, 0.f, 1.f);
    return X * X * (3.f - 2.f * X);
}

void FDragonItemFxUi::Cue(const TCHAR* Name) const
{
    if (Director && Name && *Name)
    {
        Director->GetGameInstance()->GetSubsystem<UDragonSettings>()->PlayCue(Name);
    }
}

void FDragonItemFxUi::BeginReceipt(const TSharedRef<FJsonObject>& Receipt)
{
    bActive = true;
    ActiveSerial = static_cast<uint64>(Receipt->GetNumberField(TEXT("serial")));
    StartAt = Now;
    ActorSlot = Receipt->GetIntegerField(TEXT("actor"));
    ItemId = Receipt->GetIntegerField(TEXT("item_id"));
    EffectKind = Receipt->GetIntegerField(TEXT("effect_kind"));
    EffectSpell = Receipt->GetIntegerField(TEXT("effect_spell"));
    bImpactPlayed = false;
    bNumberPlayed = false;
    bLaserVfxActive = false;
    ActiveDuration = ItemFxDuration;
    ActiveSkipUnlock = ItemFxSkipUnlock;
    NumberCueAt = 0.25f;
    Targets.Reset();

    const bool bIsLaserBeamItem = (EffectKind == 24 || ItemId == 79);

    // Classify CC item_fx palette + UI audio cues from effect_kind / effect_spell.
    if (EffectKind == 5 || EffectKind == 13)
    {
        MainColor = FDragonCanvas::RGB(124, 246, 152);
        HaloColor = FDragonCanvas::RGB(64, 216, 112);
        OutlineColor = FDragonCanvas::RGB(14, 64, 28);
        ImpactCue = TEXT("fx_hp");
        NumberCue = TEXT("num_hp");
    }
    else if (EffectKind == 11)
    {
        MainColor = FDragonCanvas::RGB(126, 196, 255);
        HaloColor = FDragonCanvas::RGB(72, 150, 255);
        OutlineColor = FDragonCanvas::RGB(14, 42, 88);
        ImpactCue = TEXT("fx_mp");
        NumberCue = TEXT("num_mp");
    }
    else if (EffectKind == 6 || EffectKind == 7)
    {
        MainColor = FDragonCanvas::RGB(218, 178, 255);
        HaloColor = FDragonCanvas::RGB(172, 118, 255);
        OutlineColor = FDragonCanvas::RGB(52, 22, 88);
        ImpactCue = TEXT("fx_cure");
        NumberCue = TEXT("num_buff");
    }
    else if (EffectKind == 14 || EffectKind == 20 || EffectKind == 21 || EffectKind == 22 || EffectKind == 24)
    {
        MainColor = FDragonCanvas::RGB(255, 134, 122);
        HaloColor = bIsLaserBeamItem ? FDragonCanvas::RGB(255, 196, 84) : FDragonCanvas::RGB(255, 88, 76);
        OutlineColor = FDragonCanvas::RGB(86, 20, 16);
        ImpactCue = bIsLaserBeamItem ? TEXT("") : TEXT("fx_stat");
        NumberCue = TEXT("num_dmg");
    }
    else
    {
        MainColor = FDragonCanvas::RGB(255, 222, 118);
        HaloColor = FDragonCanvas::RGB(255, 188, 76);
        OutlineColor = FDragonCanvas::RGB(96, 58, 10);
        ImpactCue = TEXT("fx_stat");
        NumberCue = TEXT("num_buff");
    }

    Director->GetGameInstance()->GetSubsystem<UDragonUiResources>()->PrepareItemKindIcons();

    bool bAllMissed = true;
    TArray<FLaserMapTargetSpec> LaserSpecs;
    const auto& RawTargets = Receipt->GetArrayField(TEXT("targets"));
    for (const auto& Val : RawTargets)
    {
        const auto Obj = Val->AsObject();
        if (!Obj) continue;
        FTargetFx T;
        T.Slot = Obj->GetIntegerField(TEXT("target"));
        T.Form = Obj->GetIntegerField(TEXT("form"));
        const auto CellObj = Obj->GetObjectField(TEXT("cell"));
        T.Cell = FIntPoint(CellObj->GetIntegerField(TEXT("x")), CellObj->GetIntegerField(TEXT("y")));
        T.bMiss = Obj->GetBoolField(TEXT("miss"));
        T.DisplayAmount = static_cast<int64>(Obj->GetNumberField(TEXT("display_amount")));
        T.HpBefore = static_cast<int64>(Obj->GetNumberField(TEXT("hp_before")));
        T.HpAfter = static_cast<int64>(Obj->GetNumberField(TEXT("hp_after")));
        T.MaxHpBefore = FMath::Max<int64>(1, static_cast<int64>(Obj->GetNumberField(TEXT("max_hp_before"))));
        T.MaxHpAfter = FMath::Max<int64>(1, static_cast<int64>(Obj->GetNumberField(TEXT("max_hp_after"))));
        T.MpBefore = static_cast<int64>(Obj->GetNumberField(TEXT("mp_before")));
        T.MpAfter = static_cast<int64>(Obj->GetNumberField(TEXT("mp_after")));
        T.MaxMpBefore = FMath::Max<int64>(0, static_cast<int64>(Obj->GetNumberField(TEXT("max_mp_before"))));
        T.MaxMpAfter = FMath::Max<int64>(0, static_cast<int64>(Obj->GetNumberField(TEXT("max_mp_after"))));

        bAllMissed &= T.bMiss;

        if (T.bMiss)
        {
            T.FloatingText = TEXT("MISS");
            T.bNumberFont = true;
        }
        else if (EffectKind == 5 || EffectKind == 13)
        {
            const int64 Gain = FMath::Max<int64>(0, T.HpAfter - T.HpBefore);
            T.FloatingText = FString::Printf(TEXT("+%lld"), Gain > 0 ? Gain : T.DisplayAmount);
            T.bNumberFont = true;
            T.Bar = FTargetFx::EBar::Hp;
        }
        else if (EffectKind == 11)
        {
            const int64 Gain = FMath::Max<int64>(0, T.MpAfter - T.MpBefore);
            T.FloatingText = FString::Printf(TEXT("+%lld"), Gain > 0 ? Gain : T.DisplayAmount);
            T.bNumberFont = true;
            T.Bar = FTargetFx::EBar::Mp;
        }
        else if (EffectKind == 6 || EffectKind == 7)
        {
            const FString CureLabel = EffectKind == 6 ? TEXT("解毒") : TEXT("解除麻痺");
            const int64 Gain = FMath::Max<int64>(0, T.HpAfter - T.HpBefore);
            T.FloatingText = Gain > 0 ? FString::Printf(TEXT("%s +%lld"), *CureLabel, Gain) : CureLabel;
            T.bNumberFont = false;
            if (Gain > 0) T.Bar = FTargetFx::EBar::Hp;
        }
        else if (EffectKind == 14 || EffectKind == 20 || EffectKind == 21 || EffectKind == 22 || EffectKind == 24)
        {
            const int64 Loss = FMath::Max<int64>(0, T.HpBefore - T.HpAfter);
            const int64 Shown = Loss > 0 ? Loss : T.DisplayAmount;
            if (Shown > 0)
            {
                T.FloatingText = FString::Printf(TEXT("-%lld"), Shown);
                T.bNumberFont = true;
            }
            else
            {
                T.FloatingText = EffectKind == 20 ? TEXT("中毒") : EffectKind == 21 ? TEXT("麻痺") : EffectKind == 22 ? TEXT("禁咒") : TEXT("HIT");
                T.bNumberFont = false;
            }
            T.Bar = FTargetFx::EBar::Hp;
        }
        else
        {
            T.bNumberFont = false;
            const int64 Amt = FMath::Max<int64>(0, T.DisplayAmount);
            if (EffectKind == 8) T.FloatingText = Amt > 0 ? FString::Printf(TEXT("AP +%lld"), Amt) : TEXT("AP UP");
            else if (EffectKind == 9) T.FloatingText = Amt > 0 ? FString::Printf(TEXT("DP +%lld"), Amt) : TEXT("DP UP");
            else if (EffectKind == 10) T.FloatingText = Amt > 0 ? FString::Printf(TEXT("DX +%lld"), Amt) : TEXT("DX UP");
            else if (EffectKind == 12) T.FloatingText = TEXT("速度上升");
            else if (EffectKind == 15) T.FloatingText = TEXT("防禦上升");
            else if (EffectKind == 16) T.FloatingText = TEXT("攻擊上升");
            else if (EffectKind == 17) { T.FloatingText = FString::Printf(TEXT("MHP +%lld"), FMath::Max<int64>(Amt, T.MaxHpAfter - T.MaxHpBefore)); T.Bar = FTargetFx::EBar::Hp; }
            else if (EffectKind == 18) { T.FloatingText = FString::Printf(TEXT("MMP +%lld"), FMath::Max<int64>(Amt, T.MaxMpAfter - T.MaxMpBefore)); T.Bar = FTargetFx::EBar::Mp; }
            else if (EffectKind == 19 || EffectKind == 26) T.FloatingText = Amt > 0 ? FString::Printf(TEXT("MV +%lld"), Amt) : TEXT("移動上升");
            else if (EffectKind == 25) T.FloatingText = Amt > 0 ? FString::Printf(TEXT("EXP +%lld"), Amt) : TEXT("EXP UP");
            else if (EffectSpell == 25) T.FloatingText = TEXT("再行動");
            else T.FloatingText = Amt > 0 ? FString::Printf(TEXT("+%lld"), Amt) : TEXT("EFFECT");
        }

        if (bIsLaserBeamItem)
        {
            FLaserMapTargetSpec Spec;
            Spec.Slot = T.Slot;
            Spec.Cell = T.Cell;
            Spec.bMiss = T.bMiss;
            Spec.bLethal = (T.HpAfter <= 0);
            LaserSpecs.Add(Spec);
        }
        else
        {
            Director->AddGroundFx(T.Cell, HaloColor, MainColor);
            Director->PulseTacticalUnit(T.Slot, MainColor);
        }
        Targets.Add(MoveTemp(T));
    }

    if (bIsLaserBeamItem && !LaserSpecs.IsEmpty())
    {
        bLaserVfxActive = Director->BeginLaserItemFx(ActorSlot, LaserSpecs);
        if (bLaserVfxActive)
        {
            ActiveDuration = Director->GetLaserTotalDuration();
            ActiveSkipUnlock = UDragonLaserMapVfx::DefaultSkipUnlock;
            NumberCueAt = Director->GetLaserFirstImpactTime() + 0.08f;
            for (FTargetFx& T : Targets)
            {
                T.ImpactAt = Director->GetLaserTargetImpactTime(T.Slot);
            }
        }
        else
        {
            // Fallback to generic ground pulse if laser assets fail to resolve.
            ImpactCue = TEXT("fx_stat");
            for (const FTargetFx& T : Targets)
            {
                Director->AddGroundFx(T.Cell, HaloColor, MainColor);
                Director->PulseTacticalUnit(T.Slot, MainColor);
            }
        }
    }

    if (RawTargets.Num() > 0 && bAllMissed)
    {
        NumberCue = TEXT("num_miss");
    }
}

void FDragonItemFxUi::FinishReceipt()
{
    if (!bActive || !Director) return;
    if (bLaserVfxActive)
    {
        Director->EndLaserItemFx();
        bLaserVfxActive = false;
    }
    auto* GI = Director->GetGameInstance<UDragonGameInstance>();
    FString Error;
    if (GI && !GI->AcknowledgeItemPresentation(ActiveSerial, Error))
    {
        Director->TacticalError = Error;
    }
    LastCompletedSerial = ActiveSerial;
    bActive = false;
    ActiveSerial = 0;
    Targets.Reset();
    Director->RefreshTacticalState();
}

void FDragonItemFxUi::Tick(AStoryDirector* Owner)
{
    Director = Owner;
    if (!Owner || !Owner->GetWorld()) return;
    Now = Owner->GetWorld()->GetTimeSeconds();
    auto* GI = Owner->GetGameInstance<UDragonGameInstance>();
    if (!GI) return;

    const auto Receipt = GI->OriginalItemReceipt();
    const bool ReceiptActive = Receipt->GetBoolField(TEXT("active"));
    if (ReceiptActive)
    {
        // Laser beam weapons (Item 79 / effect_kind=24) play their 3D battle scene FIRST (same as AoE spells),
        // then return to the tactical map and wait for IsTacticalReady() before launching the 3D map laser VFX.
        if (GI->NeedsItemLaserBattleFirst(Receipt) || GI->ItemLaserBattleWorld())
        {
            return;
        }
        const int32 RcptEff = Receipt->GetIntegerField(TEXT("effect_kind"));
        const int32 RcptItem = Receipt->GetIntegerField(TEXT("item_id"));
        if ((RcptEff == 24 || RcptItem == 79) && !Owner->IsTacticalReady())
        {
            return;
        }
        const uint64 Serial = static_cast<uint64>(Receipt->GetNumberField(TEXT("serial")));
        if (!bActive || Serial != ActiveSerial)
        {
            BeginReceipt(Receipt);
        }
    }
    else if (bActive)
    {
        if (bLaserVfxActive)
        {
            Director->EndLaserItemFx();
            bLaserVfxActive = false;
        }
        bActive = false;
        ActiveSerial = 0;
        Targets.Reset();
        return;
    }

    if (!bActive) return;

    const float Elapsed = Now - StartAt;
    if (bLaserVfxActive)
    {
        Director->UpdateLaserItemFx(Elapsed);
    }
    if (!bImpactPlayed && Elapsed >= 0.04f)
    {
        bImpactPlayed = true;
        if (!ImpactCue.IsEmpty()) Cue(*ImpactCue);
    }
    if (!bNumberPlayed && Elapsed >= NumberCueAt)
    {
        bNumberPlayed = true;
        Cue(*NumberCue);
    }
    if (Elapsed >= ActiveDuration)
    {
        FinishReceipt();
    }
}

bool FDragonItemFxUi::Key(FKey Key)
{
    if (!bActive) return false;
    const bool Confirm = Key == EKeys::Enter || Key == EKeys::SpaceBar || Key == EKeys::Escape;
    if (Confirm && (Now - StartAt) >= ActiveSkipUnlock)
    {
        FinishReceipt();
    }
    return true;
}

bool FDragonItemFxUi::Pointer(FVector2D, bool Click, bool Cancel)
{
    if (!bActive) return false;
    if ((Click || Cancel) && (Now - StartAt) >= ActiveSkipUnlock)
    {
        FinishReceipt();
    }
    return true;
}

FVector2D FDragonItemFxUi::TargetHead(const FTargetFx& T) const
{
    const FVector2D Viewport(GEngine->GameViewport->Viewport->GetSizeXY());
    FVector2D H = Director->TacticalUnitScreen(T.Slot, true) * (1080.f / FMath::Max(1.f, Viewport.Y));
    if (H.IsNearlyZero())
    {
        H = Director->TacticalGridScreen(T.Cell.X, T.Cell.Y) * (1080.f / FMath::Max(1.f, Viewport.Y)) - FVector2D(0.f, 82.f);
    }
    const float RefW = Viewport.X / FMath::Max(1.f, Viewport.Y) * 1080.f;
    H.X = FMath::Clamp(H.X, 90.f, RefW - 90.f);
    H.Y = FMath::Clamp(H.Y, 150.f, 860.f);
    return H;
}

FVector2D FDragonItemFxUi::TargetFoot(const FTargetFx& T, float RefW) const
{
    const FVector2D Viewport(GEngine->GameViewport->Viewport->GetSizeXY());
    FVector2D F = Director->TacticalGridScreen(T.Cell.X, T.Cell.Y) / FVector2D(FMath::Max(1.f, Viewport.X), FMath::Max(1.f, Viewport.Y)) * FVector2D(RefW, 1080.f);
    F.X = FMath::Clamp(F.X, 80.f, RefW - 80.f);
    F.Y = FMath::Clamp(F.Y, 120.f, 1020.f);
    return F;
}

void FDragonItemFxUi::Draw(FDragonCanvas& C) const
{
    if (!bActive || !Director) return;
    const float Elapsed = Now - StartAt;
    if (Elapsed < 0.f) return;

    auto* UI = C.UI;

    // 1. Top-center item use callout badge so the player immediately sees which item was used.
    const float BadgeEnd = FMath::Max(1.50f, ActiveDuration - 0.18f);
    if (ItemId >= 0 && Elapsed < BadgeEnd)
    {
        const FString Name = UI->ItemName(ItemId);
        if (!Name.IsEmpty())
        {
            const float BadgeA = Ease(Elapsed / 0.14f) * (1.f - Ease((Elapsed - (BadgeEnd - 0.25f)) / 0.25f));
            const float TextW = C.Measure(Name, 34, true, false);
            const float BoxW = FMath::Max(280.f, TextW + 132.f);
            const float BX = (C.W - BoxW) * 0.5f;
            const float BY = 38.f - 10.f * (1.f - Ease(Elapsed / 0.18f));
            const FLinearColor AccentCol = bLaserVfxActive ? HaloColor : MainColor;
            C.Rect(BX, BY, BoxW, 66.f, FDragonCanvas::RGB(4, 12, 30, 0.84f * BadgeA), 2);
            C.Line(BX, BY, BX + BoxW, BY, 1.8f, FLinearColor(AccentCol.R, AccentCol.G, AccentCol.B, 0.85f * BadgeA));
            C.Line(BX, BY + 66.f, BX + BoxW, BY + 66.f, 1.8f, FLinearColor(AccentCol.R, AccentCol.G, AccentCol.B, 0.65f * BadgeA));
            if (const auto* Icon = UI->ThemeBrush(TEXT("tile_item")))
            {
                const float IS = 48.f;
                FSlateDrawElement::MakeBox(C.Out, C.L + 4, C.Geo(BX + 20.f, BY + 9.f, IS, IS), Icon, ESlateDrawEffect::None, FLinearColor(1, 1, 1, BadgeA));
            }
            const float PrevOp = C.Opacity;
            C.Opacity = BadgeA;
            C.Text(BX + 82.f, BY + 15.f, Name, 34, FDragonCanvas::RGB(244, 248, 255), true, false, 0.f);
            C.Opacity = PrevOp;
        }
    }

    const FSlateBrush* RingBrush = UI->ThemeBrush(TEXT("fx_ground_ring"));
    const FSlateBrush* StarBrush = UI->ThemeBrush(TEXT("fx_star4"));
    const FSlateBrush* DotBrush = UI->ThemeBrush(TEXT("fx_soft_dot"));
    const FSlateBrush* BarEmpty = UI->ThemeBrush(TEXT("item_bar_empty"));

    // Deterministic 16-particle table matching CC item_fx rising sparkles/motes.
    static const struct { float Delay, Angle, Radius, Rise, Scale; bool Star; } Particles[16] = {
        {0.02f, 0.15f, 0.72f, 118.f, 0.95f, true},  {0.06f, 0.82f, 0.45f, 134.f, 0.72f, false},
        {0.09f, 1.48f, 0.86f, 108.f, 0.88f, true},  {0.12f, 2.15f, 0.54f, 142.f, 0.68f, false},
        {0.15f, 2.74f, 0.78f, 124.f, 1.02f, true},  {0.18f, 3.36f, 0.42f, 138.f, 0.76f, false},
        {0.21f, 3.95f, 0.88f, 112.f, 0.90f, true},  {0.24f, 4.58f, 0.60f, 148.f, 0.65f, false},
        {0.27f, 5.18f, 0.76f, 128.f, 0.96f, true},  {0.30f, 5.84f, 0.48f, 136.f, 0.74f, false},
        {0.08f, 0.52f, 0.34f, 154.f, 0.84f, true},  {0.14f, 1.86f, 0.38f, 150.f, 0.70f, false},
        {0.20f, 3.05f, 0.66f, 130.f, 0.92f, true},  {0.26f, 4.22f, 0.50f, 144.f, 0.78f, false},
        {0.32f, 5.46f, 0.68f, 122.f, 0.86f, true},  {0.36f, 2.48f, 0.30f, 158.f, 0.80f, false},
    };

    for (int32 TIdx = 0; TIdx < Targets.Num(); ++TIdx)
    {
        const FTargetFx& T = Targets[TIdx];
        const FVector2D Head = TargetHead(T);
        const FVector2D Foot = TargetFoot(T, C.W);
        const float LocalElapsed = bLaserVfxActive ? (Elapsed - T.ImpactAt) : Elapsed;

        // 2 & 3. Generic 2D foot ring & sparkles (suppressed for 3D laser beam VFX which renders full 3D plasma/VDB/scorch).
        if (!bLaserVfxActive)
        {
            if (RingBrush && Elapsed < 0.95f)
            {
                const float U = FMath::Clamp(Elapsed / 0.85f, 0.f, 1.f);
                const float RingScale = 0.42f + 0.68f * (1.f - FMath::Pow(1.f - U, 3.f));
                const float RingAlpha = FMath::Min(1.f, Elapsed / 0.08f) * (1.f - Ease((Elapsed - 0.38f) / 0.52f)) * 0.62f;
                const FVector2D RS = RingBrush->ImageSize * RingScale;
                FLinearColor RC = HaloColor;
                RC.A = RingAlpha;
                FSlateDrawElement::MakeBox(C.Out, C.L + 1, C.Geo(Foot.X - RS.X * 0.5f, Foot.Y - RS.Y * 0.5f, RS.X, RS.Y), RingBrush, ESlateDrawEffect::None, RC);
            }

            for (int32 PIdx = 0; PIdx < 16; ++PIdx)
            {
                const auto& P = Particles[PIdx];
                const float PU = Elapsed - P.Delay;
                if (PU < 0.f || PU >= 0.92f) continue;
                const float Norm = PU / 0.92f;
                const float Alpha = FMath::Sin(PI * FMath::Clamp(Norm, 0.f, 1.f));
                const float Swirl = P.Angle + Norm * 1.15f + TIdx * 0.7f;
                const float SpreadX = FMath::Cos(Swirl) * 58.f * P.Radius * (1.f - 0.25f * Norm);
                const float SpreadY = FMath::Sin(Swirl) * 20.f * P.Radius;
                const float PX = Foot.X + SpreadX;
                const float PY = Foot.Y - 18.f + SpreadY - P.Rise * (1.f - FMath::Pow(1.f - Norm, 2.2f));
                const FSlateBrush* B = P.Star ? StarBrush : DotBrush;
                if (!B) continue;
                const float Pulse = P.Star ? (0.75f + 0.35f * FMath::Sin(PI * Norm * 3.f)) : 1.f;
                const FVector2D BS = B->ImageSize * (P.Scale * Pulse * 0.68f);
                FLinearColor PC = P.Star ? FMath::Lerp(MainColor, FLinearColor::White, 0.45f) : MainColor;
                PC.A = Alpha * 0.92f;
                FSlateDrawElement::MakeBox(C.Out, C.L + 3, C.Geo(PX - BS.X * 0.5f, PY - BS.Y * 0.5f, BS.X, BS.Y), B, ESlateDrawEffect::None, PC);
            }
        }

        // 4. Overhead HP / MP animated fill bar (synced to beam impact for laser VFX).
        const float BarStart = bLaserVfxActive ? 0.02f : 0.14f;
        const float BarEnd = bLaserVfxActive ? 1.54f : 1.56f;
        if (T.Bar != FTargetFx::EBar::None && BarEmpty && LocalElapsed >= BarStart && LocalElapsed < BarEnd)
        {
            const bool bMp = T.Bar == FTargetFx::EBar::Mp;
            const FSlateBrush* BarFill = UI->ThemeBrush(bMp ? TEXT("item_bar_mp") : TEXT("item_bar_hp"));
            const float BarAlpha = Ease((LocalElapsed - BarStart) / 0.14f) * (1.f - Ease((LocalElapsed - (BarEnd - 0.24f)) / 0.24f));
            const float LerpT = Ease((LocalElapsed - (BarStart + 0.10f)) / 0.58f);
            const double BeforeVal = bMp ? double(T.MpBefore) : double(T.HpBefore);
            const double AfterVal = bMp ? double(T.MpAfter) : double(T.HpAfter);
            const double MaxVal = FMath::Max(1.0, bMp ? double(T.MaxMpAfter) : double(T.MaxHpAfter));
            const float Frac = FMath::Clamp(float(FMath::Lerp(BeforeVal, AfterVal, double(LerpT)) / MaxVal), 0.f, 1.f);

            const float BW = BarEmpty->ImageSize.X; // 131
            const float BH = BarEmpty->ImageSize.Y; // 9
            const float BX = Head.X - BW * 0.5f;
            const float BY = Head.Y - 18.f;
            C.Rect(BX - 3.f, BY - 3.f, BW + 6.f, BH + 6.f, FDragonCanvas::RGB(2, 8, 22, 0.72f * BarAlpha), 3);
            FSlateDrawElement::MakeBox(C.Out, C.L + 4, C.Geo(BX, BY, BW, BH), BarEmpty, ESlateDrawEffect::None, FLinearColor(1, 1, 1, BarAlpha));
            if (BarFill && Frac > 0.001f)
            {
                C.Out.PushClip(FSlateClippingZone(C.G.ToPaintGeometry(FVector2D(BW * Frac * C.S, (BH + 2.f) * C.S), FSlateLayoutTransform(FVector2D(BX * C.S, (BY - 1.f) * C.S)))));
                FSlateDrawElement::MakeBox(C.Out, C.L + 5, C.Geo(BX, BY, BW, BH), BarFill, ESlateDrawEffect::None, FLinearColor(1, 1, 1, BarAlpha));
                C.Out.PopClip();
            }
        }

        // 5. CC map_numbers.py hopping per-glyph floating number / status callout (synced to beam impact for laser VFX).
        const float TN = LocalElapsed - (bLaserVfxActive ? 0.08f : 0.24f);
        if (!T.FloatingText.IsEmpty() && TN >= 0.f && TN < 1.44f)
        {
            const int32 FontSize = T.bNumberFont ? 48 : 38;
            const bool bBold = !T.bNumberFont;
            const float Spacing = T.bNumberFont ? 3.f : 2.f;
            float TotalW = 0.f;
            for (TCHAR Ch : T.FloatingText)
            {
                TotalW += C.Measure(FString::Chr(Ch), FontSize, bBold, T.bNumberFont) + Spacing;
            }
            float X = Head.X - FMath::Max(0.f, TotalW - Spacing) * 0.5f;
            const float TextAlpha = FMath::Min(1.f, TN / 0.06f) * (1.f - Ease((TN - 1.16f) / 0.26f));
            const float PrevOp = C.Opacity;
            const float PrevShadow = C.ShadowAlpha;
            C.Opacity = 1.f;
            C.ShadowAlpha = 0.f;

            for (int32 I = 0; I < T.FloatingText.Len(); ++I)
            {
                float U = TN - 0.036f * I;
                float Hop = 0.f;
                if (U >= 0.f && U < 0.24f) Hop = 38.f * FMath::Sin(PI * U / 0.24f);
                const float U2 = U - 0.28f;
                if (U2 >= 0.f && U2 < 0.16f) Hop = 12.f * FMath::Sin(PI * U2 / 0.16f);

                const float BaseY = Head.Y - (T.Bar != FTargetFx::EBar::None ? 72.f : 56.f) - Hop;
                const FString Ch = T.FloatingText.Mid(I, 1);
                const float Adv = C.Measure(Ch, FontSize, bBold, T.bNumberFont) + Spacing;

                FLinearColor OutCol = OutlineColor;
                OutCol.A = TextAlpha;
                for (int32 J = 0; J < 8; ++J)
                {
                    const float Ang = PI * J / 4.f;
                    C.Text(X + 3.5f * FMath::Cos(Ang), BaseY + 3.5f * FMath::Sin(Ang), Ch, FontSize, OutCol, bBold, T.bNumberFont);
                }
                FLinearColor FillCol = T.bMiss ? FDragonCanvas::RGB(210, 220, 238) : MainColor;
                FillCol.A = TextAlpha;
                C.Text(X, BaseY, Ch, FontSize, FillCol, bBold, T.bNumberFont);
                X += Adv;
            }

            C.Opacity = PrevOp;
            C.ShadowAlpha = PrevShadow;
        }
    }
}

TSharedRef<FJsonObject> FDragonItemFxUi::Diagnostics() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("active"), bActive);
    O->SetNumberField(TEXT("serial"), static_cast<double>(ActiveSerial));
    O->SetNumberField(TEXT("last_completed_serial"), static_cast<double>(LastCompletedSerial));
    O->SetNumberField(TEXT("item_id"), ItemId);
    O->SetNumberField(TEXT("effect_kind"), EffectKind);
    O->SetNumberField(TEXT("target_count"), Targets.Num());
    O->SetNumberField(TEXT("elapsed"), bActive ? Now - StartAt : -1.f);
    O->SetNumberField(TEXT("duration"), ActiveDuration);
    O->SetBoolField(TEXT("laser_vfx_active"), bLaserVfxActive);
    if (bLaserVfxActive && Director)
    {
        if (TSharedPtr<FJsonObject> LD = Director->LaserMapVfxDiagnostics())
        {
            O->SetObjectField(TEXT("laser_vfx"), LD);
        }
    }
    if (bActive && Targets.Num() > 0)
    {
        O->SetStringField(TEXT("primary_text"), Targets[0].FloatingText);
    }
    return O;
}
