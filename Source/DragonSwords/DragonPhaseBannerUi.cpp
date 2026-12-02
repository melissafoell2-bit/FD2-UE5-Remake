#include "DragonPhaseBannerUi.h"
#include "DragonCanvas.h"
#include "Dom/JsonValue.h"
#include "Framework/Application/SlateApplication.h"
#include "MaterialShared.h"
#include "Materials/Material.h"
#include "Rendering/DrawElements.h"

namespace
{
double SmoothStep01(double E0, double E1, double X)
{
    if (FMath::IsNearlyEqual(E0, E1))
    {
        return X >= E1 ? 1.0 : 0.0;
    }
    const double T = FMath::Clamp((X - E0) / (E1 - E0), 0.0, 1.0);
    return T * T * (3.0 - 2.0 * T);
}

void DrawGlowLine(const FDragonCanvas& Canvas, float X0, float X1, float Y, float K, bool bWithDiamonds)
{
    if (K <= 0.005f || X1 <= X0 + 0.5f)
    {
        return;
    }
    const float Alpha = FMath::Clamp(K, 0.f, 1.f);
    Canvas.Line(X0, Y, X1, Y, 14.f, FDragonCanvas::RGB(110, 175, 255, 0.14f * Alpha));
    Canvas.Line(X0, Y, X1, Y, 5.5f, FDragonCanvas::RGB(160, 210, 255, 0.34f * Alpha));
    Canvas.Line(X0, Y, X1, Y, 1.8f, FDragonCanvas::RGB(222, 240, 255, 0.96f * Alpha));

    if (bWithDiamonds)
    {
        const FLinearColor DiamondGlow = FDragonCanvas::RGB(140, 200, 255, 0.32f * Alpha);
        const FLinearColor DiamondCore = FDragonCanvas::RGB(222, 240, 255, 0.96f * Alpha);
        constexpr float R = 6.f;
        for (const float EX : {X0, X1})
        {
            TArray<FVector2D> Pts = {
                FVector2D((EX - R) * Canvas.S, Y * Canvas.S),
                FVector2D(EX * Canvas.S, (Y - R) * Canvas.S),
                FVector2D((EX + R) * Canvas.S, Y * Canvas.S),
                FVector2D(EX * Canvas.S, (Y + R) * Canvas.S),
                FVector2D((EX - R) * Canvas.S, Y * Canvas.S),
            };
            FLinearColor GlowC = DiamondGlow;
            GlowC.A *= Canvas.Opacity;
            FLinearColor CoreC = DiamondCore;
            CoreC.A *= Canvas.Opacity;
            FSlateDrawElement::MakeLines(Canvas.Out, Canvas.L + 4, Canvas.G.ToPaintGeometry(), Pts, ESlateDrawEffect::None, GlowC, true, 4.2f * Canvas.S);
            FSlateDrawElement::MakeLines(Canvas.Out, Canvas.L + 5, Canvas.G.ToPaintGeometry(), Pts, ESlateDrawEffect::None, CoreC, true, 1.6f * Canvas.S);
        }
    }
}
} // namespace

double FDragonPhaseBannerUi::PhaseCardSlideOutStart(bool bPlayerSide)
{
    const double Hold = bPlayerSide ? 0.15 : 0.02;
    return (7.0 + 16.0 + 17.0) * BiosTickSeconds + Hold;
}

double FDragonPhaseBannerUi::PhaseCardDuration(bool bPlayerSide)
{
    const double Hold = bPlayerSide ? 0.15 : 0.02;
    return (7.0 + 16.0 + 17.0 + 5.0) * BiosTickSeconds + Hold;
}

double FDragonPhaseBannerUi::TurnBannerGrowDuration()
{
    return 9.0 * 0.07;
}

double FDragonPhaseBannerUi::TurnBannerHoldDuration()
{
    return 0.50;
}

double FDragonPhaseBannerUi::TurnBannerSlideDuration()
{
    return 4.0 * BiosTickSeconds;
}

double FDragonPhaseBannerUi::TurnBannerVisualDuration()
{
    return TurnBannerGrowDuration() + TurnBannerHoldDuration() + TurnBannerSlideDuration();
}

double FDragonPhaseBannerUi::TotalTransitionDuration(bool bPlayerSide)
{
    const double CardLen = PhaseCardDuration(bPlayerSide);
    return bPlayerSide ? (CardLen + TurnBannerVisualDuration() + 0.20) : CardLen;
}

FDragonPhaseCardSample FDragonPhaseBannerUi::EvaluatePhaseCard(double ElapsedSeconds, bool bPlayerSide)
{
    FDragonPhaseCardSample Out;
    const double T = FMath::Max(0.0, ElapsedSeconds);
    const double T1 = 7.0 * BiosTickSeconds;
    const double T2 = T1 + 16.0 * BiosTickSeconds;
    const double T3 = T2 + (bPlayerSide ? 0.15 : 0.02);
    const double T4 = T3 + 17.0 * BiosTickSeconds;
    const double T5 = T4 + 5.0 * BiosTickSeconds;

    if (T < T1)
    {
        const double U = T / T1;
        const double BounceU = FMath::Clamp((U - 0.75) / 0.25, 0.0, 1.0);
        Out.bActive = true;
        Out.MosaicBlock = 1;
        Out.DarkenLevel = 0;
        Out.WordOffset = float(FMath::Pow(1.0 - U, 2.2) - 0.03 * FMath::Sin(PI * BounceU));
        Out.LineExpand = float(SmoothStep01(0.0, 1.0, U));
    }
    else if (T < T2)
    {
        const int32 Lv = FMath::Clamp(int32((T - T1) / BiosTickSeconds), 0, 15);
        Out.bActive = true;
        Out.MosaicBlock = Lv + 1;
        Out.DarkenLevel = Lv;
        Out.WordOffset = 0.f;
        Out.LineExpand = 1.f;
    }
    else if (T < T3)
    {
        Out.bActive = true;
        Out.MosaicBlock = 16;
        Out.DarkenLevel = 15;
        Out.WordOffset = 0.f;
        Out.LineExpand = 1.f;
    }
    else if (T < T4)
    {
        const int32 Lv = FMath::Max(0, 16 - int32((T - T3) / BiosTickSeconds));
        Out.bActive = true;
        Out.MosaicBlock = FMath::Max(1, Lv);
        Out.DarkenLevel = FMath::Max(0, Lv - 1);
        Out.WordOffset = 0.f;
        Out.LineExpand = 1.f;
    }
    else if (T < T5)
    {
        const double U = FMath::Clamp((T - T4) / (T5 - T4), 0.0, 1.0);
        Out.bActive = true;
        Out.MosaicBlock = 1;
        Out.DarkenLevel = 0;
        Out.WordOffset = float(FMath::Pow(U, 1.6));
        Out.LineExpand = float(1.0 - SmoothStep01(0.0, 1.0, U));
    }
    else
    {
        Out.bActive = false;
        Out.bFinished = true;
        Out.MosaicBlock = 1;
        Out.DarkenLevel = 0;
        Out.WordOffset = 1.f;
        Out.LineExpand = 0.f;
    }

    Out.DarkenAlpha = float(Out.DarkenLevel) / 63.f;
    return Out;
}

FDragonTurnBannerSample FDragonPhaseBannerUi::EvaluateTurnBanner(double TurnElapsedSeconds, double ReferenceHeight)
{
    FDragonTurnBannerSample Out;
    if (TurnElapsedSeconds < 0.0)
    {
        return Out;
    }

    const double Grow = TurnBannerGrowDuration();
    const double Hold = TurnBannerHoldDuration();
    const double Slide = TurnBannerSlideDuration();
    const double Total = Grow + Hold + Slide;

    if (TurnElapsedSeconds > Total)
    {
        Out.bActive = false;
        Out.bFinished = true;
        Out.bLineOnly = false;
        Out.WidthExpand = 1.f;
        Out.HeightExpand = 1.f;
        Out.TextAlpha = 1.f;
        Out.SlideOffsetY = float(ReferenceHeight * 81.0 / 200.0);
        return Out;
    }

    Out.bActive = true;
    if (TurnElapsedSeconds < Grow)
    {
        const double U = TurnElapsedSeconds / Grow;
        Out.WidthExpand = float(SmoothStep01(0.0, 0.45, U));
        Out.HeightExpand = float(SmoothStep01(0.45, 0.85, U));
        Out.TextAlpha = float(SmoothStep01(0.78, 1.0, U));
        Out.SlideOffsetY = 0.f;
    }
    else
    {
        Out.WidthExpand = 1.f;
        Out.HeightExpand = 1.f;
        Out.TextAlpha = 1.f;
        const double S = FMath::Clamp((TurnElapsedSeconds - Grow - Hold) / Slide, 0.0, 1.0);
        Out.SlideOffsetY = float(FMath::Pow(S, 2.2) * (ReferenceHeight * 81.0 / 200.0));
    }
    Out.bLineOnly = Out.HeightExpand < 0.02f;
    return Out;
}

bool FDragonPhaseBannerUi::IsStoryCutsceneState(const TSharedPtr<FJsonObject>& State)
{
    if (!State.IsValid())
    {
        return false;
    }
    const TSharedPtr<FJsonObject>* StoryPtr = nullptr;
    if (!State->TryGetObjectField(TEXT("story"), StoryPtr) || !StoryPtr || !StoryPtr->IsValid())
    {
        return false;
    }
    const auto& Story = *StoryPtr;
    bool bStoryActive = false;
    bool bEndingRaster = false;
    Story->TryGetBoolField(TEXT("active"), bStoryActive);
    Story->TryGetBoolField(TEXT("ending_raster_active"), bEndingRaster);
    if (!bStoryActive || bEndingRaster)
    {
        return false;
    }

    auto Flag = [&](const TCHAR* Key)
    {
        bool bVal = false;
        Story->TryGetBoolField(Key, bVal);
        return bVal;
    };
    const bool bHelper =
        Flag(TEXT("physical_cleanup_active")) ||
        Flag(TEXT("spell_cleanup_active")) ||
        Flag(TEXT("item_cleanup_active")) ||
        Flag(TEXT("source_reward_active")) ||
        Flag(TEXT("awaiting_source_choice")) ||
        Flag(TEXT("external_source_focus")) ||
        Flag(TEXT("source_movement_active")) ||
        Flag(TEXT("source_end_phase_menu_active")) ||
        Flag(TEXT("source_end_phase_menu_frame_pending")) ||
        Flag(TEXT("source_rest_presentation_active")) ||
        Flag(TEXT("source_phase_presentation_active")) ||
        Flag(TEXT("awaiting_source_battle"));
    return !bHelper;
}

void FDragonPhaseBannerUi::BuildMosaicImage(
    const TArray<FColor>& SrcPixels,
    int32 SrcW,
    int32 SrcH,
    int32 MosaicBlock,
    int32 DarkenLevel,
    TArray<FColor>& OutPixels,
    int32& OutW,
    int32& OutH,
    int32 ReferenceWidth,
    int32 ReferenceHeight)
{
    OutPixels.Reset();
    OutW = 0;
    OutH = 0;
    if (SrcW <= 0 || SrcH <= 0 || SrcPixels.Num() < SrcW * SrcH)
    {
        return;
    }

    const int32 RefW = FMath::Max(320, ReferenceWidth);
    const int32 RefH = FMath::Max(200, ReferenceHeight);
    const int32 ClampedBlock = FMath::Max(1, MosaicBlock);
    const int32 PxBlock = FMath::Max(1, FMath::RoundToInt(double(ClampedBlock) * (double(RefW) / 320.0)));

    OutW = (ClampedBlock > 1) ? FMath::Max(1, RefW / PxBlock) : SrcW;
    OutH = (ClampedBlock > 1) ? FMath::Max(1, RefH / PxBlock) : SrcH;

    const float Shade = FMath::Clamp(1.f - float(FMath::Max(0, DarkenLevel)) / 63.f, 0.f, 1.f);
    OutPixels.SetNumUninitialized(OutW * OutH);

    for (int32 OY = 0; OY < OutH; ++OY)
    {
        const int32 SY = FMath::Clamp(int32(((double(OY) + 0.5) * double(SrcH)) / double(OutH)), 0, SrcH - 1);
        const FColor* SrcRow = SrcPixels.GetData() + SY * SrcW;
        FColor* DstRow = OutPixels.GetData() + OY * OutW;
        for (int32 OX = 0; OX < OutW; ++OX)
        {
            const int32 SX = FMath::Clamp(int32(((double(OX) + 0.5) * double(SrcW)) / double(OutW)), 0, SrcW - 1);
            const FColor Src = SrcRow[SX];
            DstRow[OX] = FColor(
                uint8(FMath::Clamp(int32(float(Src.R) * Shade), 0, 255)),
                uint8(FMath::Clamp(int32(float(Src.G) * Shade), 0, 255)),
                uint8(FMath::Clamp(int32(float(Src.B) * Shade), 0, 255)),
                255);
        }
    }
}

void FDragonPhaseBannerUi::Reset()
{
    bSeeded = false;
    SeededChapter = -1;
    SeededMap = -1;
    SeededTurn = 1;
    SeededPhase = 0;

    bActive = false;
    bSourceDriven = false;
    Stage = EDragonPhaseBannerStage::Idle;
    ActiveSerial = 0;
    BannerPhase = -1;
    BannerTurn = 1;
    SourceStartedSeconds = -1.0;
    ElapsedSeconds = 0.0;
    StageElapsedSeconds = 0.0;
    EmittedCueMask = 0;
    EmittedCueNames.Reset();
    CardSample = {};
    TurnSample = {};

    bHudBadgeVisible = false;
    HudChapter = 0;
    HudMap = 0;
    HudTurn = 1;
    HudPhase = 0;

    CapturedMosaicSerial = 0;
    BaseCaptureW = 0;
    BaseCaptureH = 0;
    BaseCapturePixels.Reset();
    ClearGpuMosaicTarget();
    RenderedMosaicSerial = 0;
    RenderedMosaicBlock = 0;
    RenderedDarkenLevel = -1;
    RenderedRefWidth = 0;
    MosaicTexW = 0;
    MosaicTexH = 0;
}

void FDragonPhaseBannerUi::ClearGpuMosaicTarget()
{
    bGpuMosaicActive = false;
    GpuMosaicRenderTarget.Reset();
    if (GpuMosaicMaterial.IsValid())
    {
        GpuMosaicMaterial->SetTextureParameterValue(TEXT("SceneRT"), nullptr);
    }
    if (MosaicBrush.GetResourceObject() == GpuMosaicMaterial.Get())
    {
        MosaicBrush = FSlateBrush();
    }
}

void FDragonPhaseBannerUi::ReleaseResources()
{
    CapturedMosaicSerial = 0;
    BaseCaptureW = 0;
    BaseCaptureH = 0;
    BaseCapturePixels.Empty();
    ClearGpuMosaicTarget();
    GpuMosaicMaterial.Reset();
    RenderedMosaicSerial = 0;
    RenderedMosaicBlock = 0;
    RenderedDarkenLevel = -1;
    RenderedRefWidth = 0;
    MosaicTexW = 0;
    MosaicTexH = 0;
    MosaicBrush = FSlateBrush();
    MosaicTexture.Reset();
    RetiredMosaicTextures.Empty();
}

bool FDragonPhaseBannerUi::SetGpuMosaicTarget(UTextureRenderTarget2D* InRenderTarget, UMaterialInterface* InBaseMaterial, UObject* /*InOuter*/)
{
    if (!bActive || !InRenderTarget || !InBaseMaterial)
    {
        return false;
    }
    // Verify Slate UI shader map is compiled and ready when running with a live RHI (prevents invisible box if shader failed).
    if (!GUsingNullRHI && !IsRunningCommandlet())
    {
        const UMaterial* BaseMat = InBaseMaterial->GetMaterial();
        const FMaterialResource* MatRes = BaseMat ? BaseMat->GetMaterialResource(GMaxRHIShaderPlatform) : nullptr;
        const FMaterialShaderMap* ShaderMap = MatRes ? MatRes->GetGameThreadShaderMap() : nullptr;
        const bool bValidMap = ShaderMap && ShaderMap->IsValidForRendering();
        UE_LOG(LogTemp, Display, TEXT("PhaseMosaic GPU bind: Base=%s Domain=%d Blend=%d MatRes=%d ShaderValid=%d RT=%dx%d Fmt=%d"),
            BaseMat ? *BaseMat->GetName() : TEXT("null"),
            BaseMat ? int32(BaseMat->MaterialDomain) : -1,
            BaseMat ? int32(BaseMat->BlendMode) : -1,
            MatRes != nullptr ? 1 : 0,
            bValidMap ? 1 : 0,
            InRenderTarget->SizeX, InRenderTarget->SizeY, int32(InRenderTarget->RenderTargetFormat));
        if (!bValidMap)
        {
            return false;
        }
    }
    // CRITICAL: Always outer the persistent MID to GetTransientPackage() (NEVER a World/Actor!)
    // so level travel GC never leaks the previous TacticalMap UWorld via FSlateMaterialResource.
    if (!GpuMosaicMaterial.IsValid() || GpuMosaicMaterial->Parent != InBaseMaterial)
    {
        UMaterialInstanceDynamic* Mid = UMaterialInstanceDynamic::Create(InBaseMaterial, GetTransientPackage());
        if (!Mid)
        {
            return false;
        }
        GpuMosaicMaterial = TStrongObjectPtr<UMaterialInstanceDynamic>(Mid);
    }
    GpuMosaicRenderTarget = InRenderTarget;
    GpuMosaicMaterial->SetTextureParameterValue(TEXT("SceneRT"), InRenderTarget);
    bGpuMosaicActive = true;
    CapturedMosaicSerial = ActiveSerial;
    BaseCaptureW = InRenderTarget->SizeX;
    BaseCaptureH = InRenderTarget->SizeY;
    BaseCapturePixels.Reset();
    RenderedMosaicSerial = 0;
    RenderedMosaicBlock = 0;
    RenderedDarkenLevel = -1;
    RenderedRefWidth = 0;
    MosaicTexW = 0;
    MosaicTexH = 0;
    MosaicBrush = FSlateBrush();
    MosaicBrush.ImageType = ESlateBrushImageType::FullColor;
    MosaicBrush.DrawAs = ESlateBrushDrawType::Image;
    MosaicBrush.Tiling = ESlateBrushTileType::NoTile;
    MosaicBrush.ImageSize = FVector2D(float(FMath::Max(1, BaseCaptureW)), float(FMath::Max(1, BaseCaptureH)));
    MosaicBrush.SetResourceObject(GpuMosaicMaterial.Get());
    UpdateMosaicTexture(1920);
    return true;
}

void FDragonPhaseBannerUi::SetBaseCapture(int32 Width, int32 Height, TArray<FColor>&& Pixels)
{
    if (!bActive || Width <= 0 || Height <= 0 || Pixels.Num() != Width * Height)
    {
        return;
    }
    bGpuMosaicActive = false;
    CapturedMosaicSerial = ActiveSerial;
    BaseCaptureW = Width;
    BaseCaptureH = Height;
    BaseCapturePixels = MoveTemp(Pixels);
    RenderedMosaicSerial = 0;
    RenderedMosaicBlock = 0;
    RenderedDarkenLevel = -1;
    RenderedRefWidth = 0;
    MosaicTexW = 0;
    MosaicTexH = 0;
    UpdateMosaicTexture(1920);
}

void FDragonPhaseBannerUi::UpdateMosaicTexture(int32 ReferenceWidth)
{
    const int32 RefW = FMath::Max(320, ReferenceWidth);
    if (!bActive || Stage != EDragonPhaseBannerStage::PhaseCard || !HasBaseCapture())
    {
        return;
    }
    if (CardSample.MosaicBlock <= 1 && CardSample.DarkenLevel <= 0)
    {
        return;
    }
    if (RenderedMosaicSerial == ActiveSerial &&
        RenderedMosaicBlock == CardSample.MosaicBlock &&
        RenderedDarkenLevel == CardSample.DarkenLevel &&
        RenderedRefWidth == RefW &&
        ((bGpuMosaicActive && GpuMosaicMaterial.IsValid()) || MosaicTexture.IsValid()))
    {
        return;
    }

    // Batch 205: Pure GPU mosaic path — zero ReadPixels(), zero FlushRenderingCommands(), zero CreateTransient()!
    if (bGpuMosaicActive && GpuMosaicMaterial.IsValid())
    {
        const int32 ClampedBlock = FMath::Max(1, CardSample.MosaicBlock);
        const int32 PxBlock = FMath::Max(1, FMath::RoundToInt(double(ClampedBlock) * (double(RefW) / 320.0)));
        const int32 OutW = (ClampedBlock > 1) ? FMath::Max(1, RefW / PxBlock) : FMath::Max(1, BaseCaptureW);
        const int32 OutH = (ClampedBlock > 1) ? FMath::Max(1, 1080 / PxBlock) : FMath::Max(1, BaseCaptureH);
        const float ShadeSrgb = FMath::Clamp(1.f - float(FMath::Max(0, CardSample.DarkenLevel)) / 63.f, 0.f, 1.f);
        const float ShadeLinear = FMath::Pow(ShadeSrgb, 2.2f);
        if (GpuMosaicRenderTarget.IsValid())
        {
            GpuMosaicMaterial->SetTextureParameterValue(TEXT("SceneRT"), GpuMosaicRenderTarget.Get());
        }
        GpuMosaicMaterial->SetScalarParameterValue(TEXT("GridX"), float(OutW));
        GpuMosaicMaterial->SetScalarParameterValue(TEXT("GridY"), float(OutH));
        GpuMosaicMaterial->SetScalarParameterValue(TEXT("ShadeLinear"), ShadeLinear);
        MosaicBrush.SetResourceObject(GpuMosaicMaterial.Get());
        MosaicBrush.ImageSize = FVector2D(float(OutW), float(OutH));
        MosaicBrush.DrawAs = ESlateBrushDrawType::Image;
        MosaicBrush.Tiling = ESlateBrushTileType::NoTile;

        RenderedMosaicSerial = ActiveSerial;
        RenderedMosaicBlock = CardSample.MosaicBlock;
        RenderedDarkenLevel = CardSample.DarkenLevel;
        RenderedRefWidth = RefW;
        MosaicTexW = OutW;
        MosaicTexH = OutH;
        return;
    }

    if (IsRunningCommandlet() || !FSlateApplication::IsInitialized())
    {
        return;
    }

    TArray<FColor> Quantized;
    int32 OutW = 0;
    int32 OutH = 0;
    BuildMosaicImage(
        BaseCapturePixels,
        BaseCaptureW,
        BaseCaptureH,
        CardSample.MosaicBlock,
        CardSample.DarkenLevel,
        Quantized,
        OutW,
        OutH,
        RefW,
        1080);
    if (OutW <= 0 || OutH <= 0 || Quantized.Num() != OutW * OutH)
    {
        return;
    }

    TArray<uint8> RawBGRA;
    RawBGRA.SetNumUninitialized(OutW * OutH * 4);
    for (int32 I = 0; I < Quantized.Num(); ++I)
    {
        const FColor C = Quantized[I];
        RawBGRA[I * 4 + 0] = C.B;
        RawBGRA[I * 4 + 1] = C.G;
        RawBGRA[I * 4 + 2] = C.R;
        RawBGRA[I * 4 + 3] = 255;
    }

    UTexture2D* NewTex = UTexture2D::CreateTransient(
        OutW,
        OutH,
        PF_B8G8R8A8,
        NAME_None,
        TConstArrayView64<uint8>(RawBGRA.GetData(), RawBGRA.Num()));
    if (!NewTex)
    {
        return;
    }
    ++MosaicTextureCreateCount;
    NewTex->SRGB = true;
    NewTex->Filter = TF_Nearest;
    NewTex->AddressX = TA_Clamp;
    NewTex->AddressY = TA_Clamp;
    NewTex->LODGroup = TEXTUREGROUP_UI;
    NewTex->NeverStream = true;
    NewTex->UpdateResource();

    if (MosaicTexture.IsValid())
    {
        RetiredMosaicTextures.Add(MoveTemp(MosaicTexture));
        while (RetiredMosaicTextures.Num() > 8)
        {
            RetiredMosaicTextures.RemoveAt(0);
        }
    }
    MosaicTexture = TStrongObjectPtr<UTexture2D>(NewTex);
    MosaicBrush = FSlateBrush();
    MosaicBrush.SetResourceObject(NewTex);
    MosaicBrush.ImageSize = FVector2D(float(OutW), float(OutH));
    MosaicBrush.DrawAs = ESlateBrushDrawType::Image;
    MosaicBrush.Tiling = ESlateBrushTileType::NoTile;

    RenderedMosaicSerial = ActiveSerial;
    RenderedMosaicBlock = CardSample.MosaicBlock;
    RenderedDarkenLevel = CardSample.DarkenLevel;
    RenderedRefWidth = RefW;
    MosaicTexW = OutW;
    MosaicTexH = OutH;
}

void FDragonPhaseBannerUi::BeginTransition(int32 InPhase, int32 InTurn, bool bInSourceDriven, double InitialElapsed, double InSourceStartedSeconds)
{
    bActive = true;
    bSourceDriven = bInSourceDriven;
    ActiveSerial = ++SerialCounter;
    BannerPhase = InPhase;
    BannerTurn = FMath::Max(1, InTurn);
    SourceStartedSeconds = InSourceStartedSeconds;
    ElapsedSeconds = FMath::Max(0.0, InitialElapsed);
    StageElapsedSeconds = 0.0;
    EmittedCueMask = 0;
    EmittedCueNames.Reset();
    CardSample = {};
    TurnSample = {};
    CapturedMosaicSerial = 0;
    BaseCaptureW = 0;
    BaseCaptureH = 0;
    BaseCapturePixels.Reset();
    bGpuMosaicActive = false;
    RenderedMosaicSerial = 0;
    RenderedMosaicBlock = 0;
    RenderedDarkenLevel = -1;
    MosaicTexW = 0;
    MosaicTexH = 0;
}

void FDragonPhaseBannerUi::UpdateSamplesAndCues(TArray<FName>& OutCues)
{
    if (!bActive)
    {
        Stage = EDragonPhaseBannerStage::Idle;
        CardSample = {};
        TurnSample = {};
        StageElapsedSeconds = 0.0;
        return;
    }

    const bool bPlayerSide = (BannerPhase == 0);
    const double CardSlideOut = PhaseCardSlideOutStart(bPlayerSide);
    const double CardLen = PhaseCardDuration(bPlayerSide);
    const double TurnGrow = TurnBannerGrowDuration();
    const double TurnHold = TurnBannerHoldDuration();
    const double TurnVis = TurnBannerVisualDuration();

    auto EmitOnce = [&](uint32 Bit, const TCHAR* CueName)
    {
        if ((EmittedCueMask & Bit) == 0u)
        {
            EmittedCueMask |= Bit;
            EmittedCueNames.Add(CueName);
            OutCues.Add(FName(CueName));
        }
    };

    if (ElapsedSeconds >= 0.0)
    {
        EmitOnce(1u << 0, bPlayerSide ? TEXT("phase_player") : TEXT("phase_enemy"));
    }
    if (ElapsedSeconds >= CardSlideOut)
    {
        EmitOnce(1u << 1, TEXT("phase_out"));
    }
    if (bPlayerSide)
    {
        if (ElapsedSeconds >= CardLen)
        {
            EmitOnce(1u << 2, TEXT("turn_open"));
        }
        if (ElapsedSeconds >= CardLen + TurnGrow)
        {
            EmitOnce(1u << 3, TEXT("stat_row"));
        }
        if (ElapsedSeconds >= CardLen + TurnGrow + TurnHold)
        {
            EmitOnce(1u << 4, TEXT("phase_out"));
        }
    }

    CardSample = EvaluatePhaseCard(ElapsedSeconds, bPlayerSide);
    if (!CardSample.bFinished)
    {
        Stage = EDragonPhaseBannerStage::PhaseCard;
        StageElapsedSeconds = ElapsedSeconds;
        TurnSample = {};
        return;
    }

    if (bPlayerSide)
    {
        const double TurnElapsed = ElapsedSeconds - CardLen;
        TurnSample = EvaluateTurnBanner(TurnElapsed);
        if (!TurnSample.bFinished && TurnElapsed <= TurnVis)
        {
            Stage = EDragonPhaseBannerStage::TurnBanner;
            StageElapsedSeconds = TurnElapsed;
            return;
        }
        Stage = EDragonPhaseBannerStage::TailHold;
        StageElapsedSeconds = FMath::Max(0.0, TurnElapsed - TurnVis);
        return;
    }

    TurnSample = {};
    Stage = EDragonPhaseBannerStage::TailHold;
    StageElapsedSeconds = FMath::Max(0.0, ElapsedSeconds - CardLen);
}

void FDragonPhaseBannerUi::FinishTransition(TArray<FName>& OutCues)
{
    if (!bActive)
    {
        return;
    }
    const bool bPlayerSide = (BannerPhase == 0);
    ElapsedSeconds = FMath::Max(ElapsedSeconds, TotalTransitionDuration(bPlayerSide));
    UpdateSamplesAndCues(OutCues);

    LastCompletedSerial = ActiveSerial;
    bActive = false;
    bSourceDriven = false;
    Stage = EDragonPhaseBannerStage::Idle;
    StageElapsedSeconds = 0.0;
    CardSample = {};
    TurnSample = {};
    CapturedMosaicSerial = 0;
    BaseCaptureW = 0;
    BaseCaptureH = 0;
    BaseCapturePixels.Reset();
    ClearGpuMosaicTarget();
    RenderedMosaicSerial = 0;
    MosaicTexW = 0;
    MosaicTexH = 0;
}

void FDragonPhaseBannerUi::ObserveState(const TSharedPtr<FJsonObject>& State, float DeltaSeconds, TArray<FName>& OutCues, bool bHudAllowed)
{
    if (!State.IsValid())
    {
        bHudBadgeVisible = false;
        return;
    }

    FString Surface = TEXT("field");
    State->TryGetStringField(TEXT("surface"), Surface);
    const bool bOnFieldSurface = Surface.IsEmpty() || Surface == TEXT("field");

    int32 Chapter = 0, Map = 0, Turn = 1, Phase = 0, Outcome = 0;
    State->TryGetNumberField(TEXT("chapter"), Chapter);
    State->TryGetNumberField(TEXT("map"), Map);
    State->TryGetNumberField(TEXT("turn"), Turn);
    State->TryGetNumberField(TEXT("phase"), Phase);
    State->TryGetNumberField(TEXT("outcome"), Outcome);
    Turn = FMath::Max(1, Turn);
    Phase = FMath::Clamp(Phase, 0, 2);

    HudChapter = Chapter;
    HudMap = Map;
    HudTurn = Turn;
    HudPhase = Phase;

    const TSharedPtr<FJsonObject>* StoryPtr = nullptr;
    const bool bHasStory = State->TryGetObjectField(TEXT("story"), StoryPtr) && StoryPtr && StoryPtr->IsValid();
    const TSharedPtr<FJsonObject> Story = bHasStory ? *StoryPtr : nullptr;

    bool bCampaignBound = false;
    bool bSourcePhaseActive = false;
    bool bDialogVisible = false;
    double PhaseStarted = 0.0;
    double PhaseSource = 0.0;
    if (Story.IsValid())
    {
        Story->TryGetBoolField(TEXT("campaign_bound"), bCampaignBound);
        Story->TryGetBoolField(TEXT("source_phase_presentation_active"), bSourcePhaseActive);
        Story->TryGetBoolField(TEXT("dialog_visible"), bDialogVisible);
        Story->TryGetNumberField(TEXT("phase_started_seconds"), PhaseStarted);
        if (!Story->TryGetNumberField(TEXT("phase_source_seconds"), PhaseSource))
        {
            PhaseSource = PhaseStarted;
        }
    }

    if (bSourcePhaseActive && (Phase == 0 || Phase == 2))
    {
        const double SourceElapsed = FMath::Max(0.0, PhaseSource - PhaseStarted);
        const bool bNewTransition = !bActive || !bSourceDriven || Phase != BannerPhase || Turn != BannerTurn ||
                                    !FMath::IsNearlyEqual(PhaseStarted, SourceStartedSeconds, 1e-4);
        if (bNewTransition)
        {
            if (bActive)
            {
                FinishTransition(OutCues);
            }
            BeginTransition(Phase, Turn, true, SourceElapsed, PhaseStarted);
        }
        else
        {
            ElapsedSeconds = FMath::Max(ElapsedSeconds, SourceElapsed);
        }
        UpdateSamplesAndCues(OutCues);
        bSeeded = true;
        SeededChapter = Chapter;
        SeededMap = Map;
        SeededTurn = Turn;
        SeededPhase = Phase;
    }
    else
    {
        if (bActive && bSourceDriven)
        {
            FinishTransition(OutCues);
        }

        if (bCampaignBound)
        {
            bSeeded = true;
            SeededChapter = Chapter;
            SeededMap = Map;
            SeededTurn = Turn;
            SeededPhase = Phase;
        }
        else
        {
            if (!bSeeded || Chapter != SeededChapter || Map != SeededMap)
            {
                if (bActive)
                {
                    FinishTransition(OutCues);
                }
                bSeeded = true;
                SeededChapter = Chapter;
                SeededMap = Map;
                SeededTurn = Turn;
                SeededPhase = Phase;
            }
            else if (Phase != SeededPhase || Turn != SeededTurn)
            {
                SeededPhase = Phase;
                SeededTurn = Turn;
                if (bActive)
                {
                    FinishTransition(OutCues);
                }
                if (Phase == 0 || Phase == 2)
                {
                    BeginTransition(Phase, Turn, false, 0.0, -1.0);
                    UpdateSamplesAndCues(OutCues);
                }
            }
            else if (bActive && DeltaSeconds > 0.f)
            {
                ElapsedSeconds += double(DeltaSeconds);
                UpdateSamplesAndCues(OutCues);
                if (ElapsedSeconds >= TotalTransitionDuration(BannerPhase == 0))
                {
                    FinishTransition(OutCues);
                }
            }
        }
    }

    bool bModalMenu = false;
    const TSharedPtr<FJsonObject>* MenuPtr = nullptr;
    if (State->TryGetObjectField(TEXT("source_menu"), MenuPtr) && MenuPtr && MenuPtr->IsValid())
    {
        bool bMenuActive = false;
        (*MenuPtr)->TryGetBoolField(TEXT("active"), bMenuActive);
        if (bMenuActive)
        {
            int32 Page = 0;
            (*MenuPtr)->TryGetNumberField(TEXT("page"), Page);
            if (Page >= 2 && Page != 3)
            {
                bModalMenu = true;
            }
        }
    }

    bHudBadgeVisible = bOnFieldSurface && bHudAllowed && Outcome == 0 && !bDialogVisible && !bModalMenu;
    if (HasBaseCapture())
    {
        UpdateMosaicTexture(RenderedRefWidth > 0 ? RenderedRefWidth : 1920);
    }
}

float FDragonPhaseBannerUi::BackgroundBlurStrength(float /*UiScale*/) const
{
    return 0.f;
}

void FDragonPhaseBannerUi::DrawTransition(FDragonCanvas& Canvas) const
{
    if (!VisualActive())
    {
        return;
    }

    if (Stage == EDragonPhaseBannerStage::PhaseCard)
    {
        if (CardSample.MosaicBlock > 1 || CardSample.DarkenLevel > 0)
        {
            if (HasValidMosaicBrush())
            {
                FSlateDrawElement::MakeBox(
                    Canvas.Out,
                    Canvas.L,
                    Canvas.Geo(0.f, 0.f, Canvas.W, 1080.f),
                    &MosaicBrush,
                    ESlateDrawEffect::None,
                    FLinearColor(1.f, 1.f, 1.f, Canvas.Opacity));
            }
            else if (CardSample.DarkenAlpha > 0.001f)
            {
                Canvas.Rect(0.f, 0.f, Canvas.W, 1080.f, FLinearColor(0.f, 0.f, 0.f, CardSample.DarkenAlpha), 0);
            }
        }

        const bool bPlayerSide = (BannerPhase == 0);
        const FSlateBrush* LeftBrush = Canvas.UI ? Canvas.UI->ThemeBrush(bPlayerSide ? TEXT("phase_word_player") : TEXT("phase_word_enemy")) : nullptr;
        const FSlateBrush* RightBrush = Canvas.UI ? Canvas.UI->ThemeBrush(TEXT("phase_word_phase")) : nullptr;

        constexpr float WordH = 56.f;
        constexpr float Gap = 18.f;
        const float CY = FMath::RoundToFloat(1080.f * (89.f / 200.f));
        const float LeftW = (LeftBrush && LeftBrush->ImageSize.Y > 0.f) ? (LeftBrush->ImageSize.X * (WordH / LeftBrush->ImageSize.Y)) : (bPlayerSide ? 300.45f : 278.02f);
        const float RightW = (RightBrush && RightBrush->ImageSize.Y > 0.f) ? (RightBrush->ImageSize.X * (WordH / RightBrush->ImageSize.Y)) : 242.98f;
        const float SlidePx = CardSample.WordOffset * Canvas.W * (100.f / 320.f);
        const float XL = Canvas.W * 0.5f - Gap * 0.5f - LeftW - SlidePx;
        const float XR = Canvas.W * 0.5f + Gap * 0.5f + SlidePx;

        if (CardSample.LineExpand > 0.01f)
        {
            const float HalfSpan = (LeftW + RightW + Gap) * 0.5f + 60.f;
            const float Span = HalfSpan * CardSample.LineExpand;
            DrawGlowLine(Canvas, Canvas.W * 0.5f - Span, Canvas.W * 0.5f + Span, CY - 46.f, CardSample.LineExpand, true);
            DrawGlowLine(Canvas, Canvas.W * 0.5f - Span, Canvas.W * 0.5f + Span, CY + 46.f, CardSample.LineExpand, true);
        }

        if (LeftBrush)
        {
            FSlateDrawElement::MakeBox(
                Canvas.Out, Canvas.L + 6, Canvas.Geo(XL, CY - WordH * 0.5f, LeftW, WordH),
                LeftBrush, ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, Canvas.Opacity));
        }
        else
        {
            Canvas.Text(XL, CY - 24.f, bPlayerSide ? TEXT("PLAYER") : TEXT("ENEMY"), 52, FDragonCanvas::RGB(255, 214, 110), true, true, 0.f);
        }

        if (RightBrush)
        {
            FSlateDrawElement::MakeBox(
                Canvas.Out, Canvas.L + 6, Canvas.Geo(XR, CY - WordH * 0.5f, RightW, WordH),
                RightBrush, ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, Canvas.Opacity));
        }
        else
        {
            Canvas.Text(XR, CY - 24.f, TEXT("PHASE"), 52, FDragonCanvas::RGB(255, 214, 110), true, true, 0.f);
        }
        return;
    }

    if (Stage == EDragonPhaseBannerStage::TurnBanner)
    {
        const float CX = Canvas.W * 0.5f;
        const float CY = FMath::RoundToFloat(1080.f * (94.f / 200.f));
        constexpr float PW = 330.f;
        constexpr float PH = 66.f;
        constexpr float Margin = 39.f;
        const float DY = TurnSample.SlideOffsetY;

        if (TurnSample.bLineOnly)
        {
            const float HalfL = (PW * 0.5f) * TurnSample.WidthExpand;
            if (HalfL > 0.5f)
            {
                DrawGlowLine(Canvas, CX - HalfL, CX + HalfL, CY, 1.f, false);
            }
            return;
        }

        const float FullW = PW + 2.f * Margin;
        const float ScaledH = FMath::Max(2.f, (PH + 2.f * Margin) * TurnSample.HeightExpand);
        if (const FSlateBrush* PanelBrush = Canvas.UI ? Canvas.UI->ThemeBrush(TEXT("turn_banner_panel")) : nullptr)
        {
            FSlateDrawElement::MakeBox(
                Canvas.Out, Canvas.L + 3, Canvas.Geo(CX - FullW * 0.5f, CY - ScaledH * 0.5f + DY, FullW, ScaledH),
                PanelBrush, ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, Canvas.Opacity));
        }

        if (TurnSample.TextAlpha > 0.01f)
        {
            const float PrevOpacity = Canvas.Opacity;
            Canvas.Opacity *= TurnSample.TextAlpha;
            Canvas.Text(CX - 128.f, CY - 14.f + DY, TEXT("TURN"), 28, FDragonCanvas::RGB(150, 200, 255), true, true, 0.f);
            Canvas.Text(CX + 128.f, CY - 26.f + DY, FString::FromInt(FMath::Max(1, BannerTurn)), 46, FDragonCanvas::RGB(244, 248, 255), true, true, 1.f);
            Canvas.Opacity = PrevOpacity;
        }
    }
}

void FDragonPhaseBannerUi::DrawHudTurnBadge(FDragonCanvas& Canvas) const
{
    if (!HudTurnBadgeVisible() || !Canvas.UI)
    {
        return;
    }

    constexpr float PanelW = 296.f;
    constexpr float PanelH = 78.f;
    const float X = Canvas.W - 30.f - PanelW;
    constexpr float Y = 26.f;

    Canvas.Panel(HudPanelBrushName(HudPhase), X, Y);

    if (const FSlateBrush* Emblem = Canvas.UI->ThemeBrush(CampEmblemBrushName(HudPhase)))
    {
        const float Scale = Emblem->ImageSize.Y > 0.f ? (48.f / Emblem->ImageSize.Y) : 0.5714f;
        const float EW = Emblem->ImageSize.X * Scale;
        const float EH = Emblem->ImageSize.Y * Scale;
        const float EX = X + (74.f - EW) * 0.5f;
        const float EY = Y + (PanelH - EH) * 0.5f;
        FSlateDrawElement::MakeBox(
            Canvas.Out, Canvas.L + 4, Canvas.Geo(EX, EY, EW, EH),
            Emblem, ESlateDrawEffect::None, FLinearColor(1.f, 1.f, 1.f, Canvas.Opacity));
    }

    const FLinearColor PhaseColor = (HudPhase == 2)
        ? FDragonCanvas::RGB(255, 166, 152)
        : (HudPhase == 1 ? FDragonCanvas::RGB(150, 236, 175) : FDragonCanvas::RGB(150, 200, 255));
    const FLinearColor WhiteText = FDragonCanvas::RGB(244, 248, 255);

    Canvas.Text(X + 88.f, Y + 9.f, PhaseLabelZh(HudPhase), 22, PhaseColor, true, false, 0.f);
    FLinearColor EnColor = PhaseColor;
    EnColor.A = 0.82f;
    Canvas.Text(X + 280.f, Y + 13.f, PhaseLabelEn(HudPhase), 15, EnColor, true, true, 1.f);

    const FString TurnDigits = FString::FromInt(FMath::Max(1, HudTurn));
    float CurX = X + 88.f;
    Canvas.Text(CurX, Y + 42.f, TEXT("第"), 23, PhaseColor, true, false, 0.f);
    CurX += Canvas.Measure(TEXT("第"), 23, true, false) + 7.f;
    Canvas.Text(CurX, Y + 34.f, TurnDigits, 34, WhiteText, true, true, 0.f);
    CurX += Canvas.Measure(TurnDigits, 34, true, true) + 7.f;
    Canvas.Text(CurX, Y + 42.f, TEXT("回合"), 23, PhaseColor, true, false, 0.f);
}

TSharedRef<FJsonObject> FDragonPhaseBannerUi::PhaseBannerDiagnostics() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("active"), bActive);
    O->SetBoolField(TEXT("visual_active"), VisualActive());
    O->SetBoolField(TEXT("input_locked"), BlocksFieldInput());
    O->SetNumberField(TEXT("serial"), double(CurrentSerial()));
    O->SetNumberField(TEXT("completed_serial"), double(LastCompletedSerial));
    O->SetStringField(TEXT("stage"), StageToString(Stage));
    O->SetStringField(TEXT("side"), bActive ? SideToString(BannerPhase) : TEXT("none"));
    O->SetNumberField(TEXT("phase"), bActive ? BannerPhase : -1);
    O->SetNumberField(TEXT("turn"), bActive ? BannerTurn : HudTurn);
    O->SetNumberField(TEXT("elapsed"), bActive ? ElapsedSeconds : 0.0);
    O->SetNumberField(TEXT("stage_elapsed"), bActive ? StageElapsedSeconds : 0.0);
    O->SetNumberField(TEXT("duration"), bActive ? TotalTransitionDuration(BannerPhase == 0) : 0.0);
    O->SetBoolField(TEXT("source_driven"), bSourceDriven);
    O->SetNumberField(TEXT("mosaic_block"), bActive ? CardSample.MosaicBlock : 1);
    O->SetNumberField(TEXT("darken_level"), bActive ? CardSample.DarkenLevel : 0);
    O->SetNumberField(TEXT("darken_alpha"), bActive ? CardSample.DarkenAlpha : 0.f);
    O->SetBoolField(TEXT("mosaic_ready"), HasValidMosaicBrush());
    {
        TArray<TSharedPtr<FJsonValue>> TexSize;
        TexSize.Add(MakeShared<FJsonValueNumber>(HasValidMosaicBrush() ? MosaicTexW : 0));
        TexSize.Add(MakeShared<FJsonValueNumber>(HasValidMosaicBrush() ? MosaicTexH : 0));
        O->SetArrayField(TEXT("mosaic_tex_size"), TexSize);
    }
    O->SetNumberField(TEXT("blur_strength"), BackgroundBlurStrength(1.f));
    O->SetNumberField(TEXT("word_offset"), bActive ? CardSample.WordOffset : 1.f);
    O->SetNumberField(TEXT("line_expand"), bActive ? CardSample.LineExpand : 0.f);
    O->SetNumberField(TEXT("turn_width_expand"), bActive ? TurnSample.WidthExpand : 0.f);
    O->SetNumberField(TEXT("turn_height_expand"), bActive ? TurnSample.HeightExpand : 0.f);
    O->SetNumberField(TEXT("turn_text_alpha"), bActive ? TurnSample.TextAlpha : 0.f);
    O->SetNumberField(TEXT("turn_slide_y"), bActive ? TurnSample.SlideOffsetY : 0.f);
    O->SetStringField(
        TEXT("banner_title_en"),
        !bActive ? TEXT("") : (BannerPhase == 0 ? TEXT("PLAYER PHASE") : TEXT("ENEMY PHASE")));
    O->SetStringField(
        TEXT("banner_subtitle_zh"),
        !bActive ? TEXT("") : FString::Printf(TEXT("第 %d 回合 · %s"), FMath::Max(1, BannerTurn), *PhaseLabelZh(BannerPhase)));

    TArray<TSharedPtr<FJsonValue>> CueVals;
    for (const FString& Cue : EmittedCueNames)
    {
        CueVals.Add(MakeShared<FJsonValueString>(Cue));
    }
    O->SetArrayField(TEXT("cues_emitted"), CueVals);
    return O;
}

TSharedRef<FJsonObject> FDragonPhaseBannerUi::TurnUiDiagnostics() const
{
    auto O = MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("visible"), HudTurnBadgeVisible());
    O->SetNumberField(TEXT("chapter"), HudChapter);
    O->SetNumberField(TEXT("map"), HudMap);
    O->SetNumberField(TEXT("turn"), HudTurn);
    O->SetNumberField(TEXT("phase"), HudPhase);
    O->SetStringField(TEXT("side"), SideToString(HudPhase));
    O->SetStringField(TEXT("phase_label_zh"), PhaseLabelZh(HudPhase));
    O->SetStringField(TEXT("phase_label_en"), PhaseLabelEn(HudPhase));
    O->SetStringField(TEXT("turn_label_zh"), FString::Printf(TEXT("第 %d 回合"), FMath::Max(1, HudTurn)));
    O->SetStringField(TEXT("turn_label_en"), FString::Printf(TEXT("TURN %02d"), FMath::Max(1, HudTurn)));
    O->SetStringField(TEXT("panel_brush"), HudPanelBrushName(HudPhase));
    O->SetStringField(TEXT("emblem_brush"), CampEmblemBrushName(HudPhase));
    return O;
}

FString FDragonPhaseBannerUi::StageToString(EDragonPhaseBannerStage InStage)
{
    switch (InStage)
    {
    case EDragonPhaseBannerStage::PhaseCard:
        return TEXT("phase_card");
    case EDragonPhaseBannerStage::TurnBanner:
        return TEXT("turn_banner");
    case EDragonPhaseBannerStage::TailHold:
        return TEXT("tail_hold");
    default:
        return TEXT("idle");
    }
}

FString FDragonPhaseBannerUi::SideToString(int32 CampPhase)
{
    if (CampPhase == 0) return TEXT("friend");
    if (CampPhase == 1) return TEXT("npc");
    if (CampPhase == 2) return TEXT("enemy");
    return TEXT("none");
}

FString FDragonPhaseBannerUi::PhaseLabelZh(int32 CampPhase)
{
    if (CampPhase == 2) return TEXT("敵方回合");
    if (CampPhase == 1) return TEXT("友軍回合");
    return TEXT("我方回合");
}

FString FDragonPhaseBannerUi::PhaseLabelEn(int32 CampPhase)
{
    if (CampPhase == 2) return TEXT("ENEMY");
    if (CampPhase == 1) return TEXT("ALLY");
    return TEXT("PLAYER");
}

FString FDragonPhaseBannerUi::HudPanelBrushName(int32 CampPhase)
{
    if (CampPhase == 2) return TEXT("hud_turn_panel_enemy");
    if (CampPhase == 1) return TEXT("hud_turn_panel_npc");
    return TEXT("hud_turn_panel");
}

FString FDragonPhaseBannerUi::CampEmblemBrushName(int32 CampPhase)
{
    if (CampPhase == 2) return TEXT("camp_enemy");
    if (CampPhase == 1) return TEXT("camp_npc");
    return TEXT("camp_friend");
}
