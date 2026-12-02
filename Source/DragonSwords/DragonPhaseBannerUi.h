#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"

struct FDragonCanvas;

enum class EDragonPhaseBannerStage : uint8
{
    Idle = 0,
    PhaseCard,
    TurnBanner,
    TailHold,
};

struct FDragonPhaseCardSample
{
    bool bActive = false;
    bool bFinished = false;
    int32 MosaicBlock = 1;
    int32 DarkenLevel = 0;
    float DarkenAlpha = 0.f;
    float WordOffset = 1.f;
    float LineExpand = 0.f;
};

struct FDragonTurnBannerSample
{
    bool bActive = false;
    bool bFinished = false;
    bool bLineOnly = true;
    float WidthExpand = 0.f;
    float HeightExpand = 0.f;
    float TextAlpha = 0.f;
    float SlideOffsetY = 0.f;
};

// DOS Fd2DosPhaseRaster (0x17A53) + CC fd2-ui/scripts/hud_video.py tactical phase & turn presentation.
// Pure presentation observer: reads Fd2Core / Fd2DosStory JSON state without mutating rules or RNG.
class FDragonPhaseBannerUi
{
public:
    static constexpr double BiosTickSeconds = 65536.0 / 1193182.0;

    static double PhaseCardSlideOutStart(bool bPlayerSide);
    static double PhaseCardDuration(bool bPlayerSide);
    static double TurnBannerGrowDuration();
    static double TurnBannerHoldDuration();
    static double TurnBannerSlideDuration();
    static double TurnBannerVisualDuration();
    static double TotalTransitionDuration(bool bPlayerSide);

    static FDragonPhaseCardSample EvaluatePhaseCard(double ElapsedSeconds, bool bPlayerSide);
    static FDragonTurnBannerSample EvaluateTurnBanner(double TurnElapsedSeconds, double ReferenceHeight = 1080.0);
    static bool IsStoryCutsceneState(const TSharedPtr<FJsonObject>& State);
    static void BuildMosaicImage(
        const TArray<FColor>& SrcPixels,
        int32 SrcW,
        int32 SrcH,
        int32 MosaicBlock,
        int32 DarkenLevel,
        TArray<FColor>& OutPixels,
        int32& OutW,
        int32& OutH,
        int32 ReferenceWidth = 1920,
        int32 ReferenceHeight = 1080);

    void Reset();
    void ReleaseResources();
    void ObserveState(const TSharedPtr<FJsonObject>& State, float DeltaSeconds, TArray<FName>& OutCues, bool bHudAllowed = true);

    bool NeedsBaseCapture() const { return bActive && Stage == EDragonPhaseBannerStage::PhaseCard && CapturedMosaicSerial != ActiveSerial; }
    bool HasBaseCapture() const { return bActive && CapturedMosaicSerial == ActiveSerial && ((bGpuMosaicActive && GpuMosaicMaterial.IsValid()) || (BaseCaptureW > 0 && BaseCaptureH > 0 && BaseCapturePixels.Num() == BaseCaptureW * BaseCaptureH)); }
    bool HasValidMosaicBrush() const { return HasBaseCapture() && RenderedMosaicSerial == ActiveSerial && ((bGpuMosaicActive && GpuMosaicMaterial.IsValid()) || MosaicTexture.IsValid()) && MosaicTexW > 0 && MosaicTexH > 0; }
    bool IsUsingGpuMosaic() const { return bGpuMosaicActive && GpuMosaicMaterial.IsValid(); }
    UMaterialInstanceDynamic* GetGpuMosaicMaterial() const { return GpuMosaicMaterial.Get(); }
    int64 GetMosaicTextureCreateCount() const { return MosaicTextureCreateCount; }
    void ResetMosaicPerfCounters() { MosaicTextureCreateCount = 0; }
    void SetBaseCapture(int32 Width, int32 Height, TArray<FColor>&& Pixels);
    bool SetGpuMosaicTarget(UTextureRenderTarget2D* InRenderTarget, UMaterialInterface* InBaseMaterial, UObject* InOuter);
    void ClearGpuMosaicTarget();
    void UpdateMosaicTexture(int32 ReferenceWidth = 1920);

    bool IsActive() const { return bActive; }
    bool VisualActive() const { return bActive && (Stage == EDragonPhaseBannerStage::PhaseCard || Stage == EDragonPhaseBannerStage::TurnBanner); }
    bool BlocksFieldInput() const { return VisualActive(); }
    bool HudTurnBadgeVisible() const { return bHudBadgeVisible && !VisualActive(); }

    uint64 ActiveOrNextSerial() const { return bActive ? ActiveSerial : (LastCompletedSerial + 1); }
    uint64 CurrentSerial() const { return bActive ? ActiveSerial : LastCompletedSerial; }
    uint64 CompletedSerial() const { return LastCompletedSerial; }
    EDragonPhaseBannerStage CurrentStage() const { return Stage; }

    float BackgroundBlurStrength(float UiScale = 1.f) const;

    void DrawTransition(FDragonCanvas& Canvas) const;
    void DrawHudTurnBadge(FDragonCanvas& Canvas) const;

    TSharedRef<FJsonObject> PhaseBannerDiagnostics() const;
    TSharedRef<FJsonObject> TurnUiDiagnostics() const;

    static FString StageToString(EDragonPhaseBannerStage InStage);
    static FString SideToString(int32 CampPhase);
    static FString PhaseLabelZh(int32 CampPhase);
    static FString PhaseLabelEn(int32 CampPhase);
    static FString HudPanelBrushName(int32 CampPhase);
    static FString CampEmblemBrushName(int32 CampPhase);

private:
    void BeginTransition(int32 InPhase, int32 InTurn, bool bInSourceDriven, double InitialElapsed, double InSourceStartedSeconds);
    void UpdateSamplesAndCues(TArray<FName>& OutCues);
    void FinishTransition(TArray<FName>& OutCues);

    bool bSeeded = false;
    int32 SeededChapter = -1;
    int32 SeededMap = -1;
    int32 SeededTurn = 1;
    int32 SeededPhase = 0;

    bool bActive = false;
    bool bSourceDriven = false;
    EDragonPhaseBannerStage Stage = EDragonPhaseBannerStage::Idle;
    uint64 SerialCounter = 0;
    uint64 ActiveSerial = 0;
    uint64 LastCompletedSerial = 0;

    int32 BannerPhase = -1;
    int32 BannerTurn = 1;
    double SourceStartedSeconds = -1.0;
    double ElapsedSeconds = 0.0;
    double StageElapsedSeconds = 0.0;

    uint32 EmittedCueMask = 0;
    TArray<FString> EmittedCueNames;

    FDragonPhaseCardSample CardSample;
    FDragonTurnBannerSample TurnSample;

    bool bHudBadgeVisible = false;
    int32 HudChapter = 0;
    int32 HudMap = 0;
    int32 HudTurn = 1;
    int32 HudPhase = 0;

    uint64 CapturedMosaicSerial = 0;
    int32 BaseCaptureW = 0;
    int32 BaseCaptureH = 0;
    TArray<FColor> BaseCapturePixels;

    uint64 RenderedMosaicSerial = 0;
    int32 RenderedMosaicBlock = 0;
    int32 RenderedDarkenLevel = -1;
    int32 RenderedRefWidth = 0;
    int32 MosaicTexW = 0;
    int32 MosaicTexH = 0;
    TStrongObjectPtr<UTexture2D> MosaicTexture;
    TArray<TStrongObjectPtr<UTexture2D>> RetiredMosaicTextures;
    TStrongObjectPtr<UMaterialInstanceDynamic> GpuMosaicMaterial;
    TWeakObjectPtr<UTextureRenderTarget2D> GpuMosaicRenderTarget;
    bool bGpuMosaicActive = false;
    int64 MosaicTextureCreateCount = 0;
    FSlateBrush MosaicBrush;
};
