#pragma once
#include "CoreMinimal.h"
#include "Fd2DosFieldEffects.h"

// Original AI12BD6 simplified physical presentation. Rules, random numbers,
// HP, facing and the separate postbattle caller remain SourceRuntime-owned.
class FFd2DosFieldPhysical
{
public:
    bool Initialize(const TSharedPtr<FJsonObject>& Data,FString& Error);
    bool Begin(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext& Context,
               const FFd2IndexedCanvas& CurrentField,FFd2FieldEffectHost Host);
    bool Advance(double Seconds);
    void Render(FFd2IndexedCanvas& Canvas) const {Canvas=Frame;}
    void Reset();
    bool Active() const {return Stage!=EStage::Idle;}
    const FString& Error() const {return LastError;}
    TArray<FFd2SourceAudioCue> DrainAudio();
    TSharedRef<FJsonObject> Diagnostics() const;
    static FIntPoint PanelPosition(const fd2::Unit& Unit,FIntPoint CameraPixels);
    static bool DrawBar(FFd2IndexedCanvas& Canvas,FFd2DosAssets& Assets,FIntPoint Origin,int32 Length);
private:
    enum class EStage:uint8 {Idle,Panels,FaceResetWait,Palette,Impact,Bar,FinalResetWait};
    struct FImpact {FString Image;int32 Sound=255;};
    TMap<int32,TArray<FImpact>> Styles;
    fd2::Game* Core=nullptr;
    fd2::SourceRuntimeContext* Source=nullptr;
    FFd2DosAssets* Assets=nullptr;
    FFd2FieldEffectHost Host;
    FFd2IndexedCanvas Frame,PanelBackground,BeforeOverlay;
    TArray<FFd2SourceAudioCue> Audio;
    TMap<int32,FIntPoint> Panels;
    fd2::RuntimeSlot Caller,Defender,LastSeriesActor;
    EStage Stage=EStage::Idle;
    bool CounterPanel=false,PoisonPalette=false;
    int32 Index=0,BarLength=0,BarEnd=0,PanelFrames=0,ImpactFrames=0,BarFrames=0,Strikes=0,PaletteFlashes=0;
    double Remaining=0.,Elapsed=0.,SourceTime=0.;
    FString LastError,InitializationError;
    bool Check(fd2::CommandResult Result);
    bool Image(const FString& Key,FIntPoint Position);
    bool DrawPanelFrame();
    bool DrawInitialBars();
    bool DrawImpact();
    bool DrawTargetIcon(bool Solid);
    bool AdvanceRule();
    bool FinishStage();
    bool BeginNextStrike();
    void SetFlash(bool On);
};
