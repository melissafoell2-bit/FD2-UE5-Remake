#pragma once
#include "CoreMinimal.h"
#include "Fd2Core.h"
#include "Fd2DosAssets.h"
#include "Fd2DosFxVm.h"

// The visible crop is sufficient for these field consumers: each lookup uses
// the same destination pixel and none samples across the 312x192 boundary.
enum class EFd2FieldEffectDrawPart : uint8 { Full, TerrainOnly, UnitsAndForeground, UnitsOnly, ForegroundOnly };
struct FFd2FieldEffectHost
{
    // Full is F3F4(0):100C5 before F636 and FEF1. TerrainOnly is F636;
    // UnitsAndForeground is FEF1 and may advance only FF28's sprite clock.
    // Neither a pure F636 nor FEF1 call advances the source slow/fast clock.
    TFunction<void(FFd2IndexedCanvas&,EFd2FieldEffectDrawPart,double)> DrawField;
    TFunction<int32()> ReadSlowPhase;
    // Resolve the per-map raw+2 cache slot through its source cache owner.
    // Real source hosts supply this callback; a synthetic host without a DOS
    // cache may omit it and use its explicitly constructed Unit.form fixture.
    TFunction<int32(int32 RuntimeSlot)> SourceIconResource;
    // Source10432 writes cursor/camera before its F3F4 redraw. The host keeps
    // its field presentation and Context globals in sync at this exact point.
    TFunction<void(FIntPoint CameraPixels,fd2::Cell Cursor)> SetSourceView;
    FIntPoint CameraPixels=FIntPoint::ZeroValue;
    fd2::Cell CursorCell;
    double SourceSeconds=0.;
};

// Synchronous source1EFE2 callbacks. There is no added host duration, sound or
// RNG. Full redraw performs its one original100C5/4BA64; FEF1 does neither.
struct FFd2SourceRippleHost
{
    TFunction<bool(FFd2IndexedCanvas&,EFd2FieldEffectDrawPart,FString&)> DrawField;
    // Indices0..9:1F0CE; index10:finalF3F4. DrawField must never copy by itself.
    TFunction<void(const FFd2IndexedCanvas&,int32 SourceCopyIndex)> CopyViewport;
};

// Source19C14 target frames,19A22 solid flashes,1F5F9 healing beam and
// 1B6A0 floating numbers. Game owns all source-ordered state/RNG writes.
class FFd2DosFieldEffects
{
public:
    static bool SourceRipple(fd2::ScriptVm& Vm,FFd2DosAssets& Assets,FIntPoint ActorCell,FIntPoint CameraCell,
                             int32 Radius,int32 RadiusStep,FFd2IndexedCanvas& Frame,
                             const FFd2SourceRippleHost& Host,FString& Error);
    bool Initialize(const TSharedPtr<FJsonObject>& Data,FString& Error);
    bool Begin(fd2::Game& Game,FFd2DosAssets& Assets,fd2::SourceRuntimeContext& Context,fd2::FieldEffectCaller Caller,
               const FFd2IndexedCanvas& CurrentField,FFd2FieldEffectHost Host);
    bool Advance(double Seconds);
    // Optional presentation barriers. Disabled for the original indexed host.
    // The original field consumer still performs every cost/XP/coordinate write.
    bool EnableExternalTeleport();
    bool ReleaseExternalTeleport(bool Departure,bool Arrival,bool Complete);
    bool TeleportActive()const{return Active()&&SpellId==23;}
    void Render(FFd2IndexedCanvas& Canvas) const;
    void Reset();
    bool Active() const { return Stage!=EStage::Idle; }
    const FString& Error() const { return LastError; }
    TArray<FFd2SourceAudioCue> DrainAudio();
    TSharedRef<FJsonObject> Diagnostics() const;
private:
    friend class FFd2OriginalTeleportTest;
    enum class EStage : uint8 { Idle,Preflash,BeamOut,BeamHold,BeamReturn,BeamFinish,Overlay,Flash,ColorCycle,Ice,Earthquake,Numbers,NumberHold,
                               TeleportFocus,TeleportCircle,TeleportOpen,TeleportHold,TeleportRows,TeleportClose };
    enum class EBody : uint8 { Heal,Support,ColorCycle,Ice,Single,Earthquake,Teleport };
    struct FStyle { TArray<FString> Frames;TMap<int32,TArray<FFd2SourceAudioCue>> Audio;int32 FlashColor=-1; };
    struct FDigit { FString Image;int32 X=0,RelativeY=0,QueueIndex=0; };
    TSharedPtr<FJsonObject> Data,Binding;
    TMap<int32,FStyle> Styles;
    TArray<TArray<uint8>> Lookups;
    TArray<int32> BobY,RampColors;
    TArray<int32> QuakeOffsetX,QuakeOffsetY,QuakeScale;
    TArray<FColor> PreflashColors;
    TArray<FFd2SourceAudioCue> Audio;
    TArray<fd2::RuntimeSlot> Targets;
    TArray<FDigit> Digits;
    // Immutable copies at the original whole-group commit boundary. They
    // survive original pending-action cleanup for an external presentation.
    TArray<TSharedPtr<FJsonValue>> ReceiptGroups;
    fd2::Game* Core=nullptr;
    fd2::SourceRuntimeContext* Source=nullptr;
    FFd2DosAssets* Assets=nullptr;
    FFd2FieldEffectHost Host;
    fd2::FieldEffectCaller Caller;
    EStage Stage=EStage::Idle;
    EBody Body=EBody::Support;
    FFd2IndexedCanvas Frame;
    FFd2IndexedImage Saved,Colored,Terrain,IceSecond;
    FFd2IndexedImage TeleportBeforeRows,TeleportAfterRows;
    TArray<FFd2IndexedImage> QuakeScenes;
    FString LastError,InitializationError;
    int32 StyleId=-1,SpellId=-1,FrameIndex=0,FrameCount=0,BeamRadius=0,BeamStart=0,BeamStep=0;
    int32 TotalOverlayFrames=0,TotalFlashes=0,TotalNumberFrames=0,CostCommits=0,TargetCommits=0;
    int32 TotalBeamFrames=0,TotalCycleFrames=0,TotalIceFrames=0;
    int32 TotalQuakeFrames=0,TotalQuakePreludeFrames=0;
    int32 TotalTeleportCircles=0,TotalTeleportOpenFrames=0,TotalTeleportRows=0,TotalTeleportCloseFrames=0,TeleportPositionCommits=0;
    fd2::Cell TeleportOrigin,TeleportDestination,TeleportDrawCell,TeleportFocusTarget;
    bool TeleportIncoming=false;
    bool ExternalTeleport=false,TeleportDepartureReleased=false,TeleportArrivalReleased=false,TeleportCompleteReleased=false;
    bool TeleportBlocked()const;
    uint32 TeleportFocusMode=0,TeleportMapWidth=0,TeleportMapHeight=0;
    double Remaining=0.,Elapsed=0.,SourceTime=0.;
    bool CostLate=false,CostPaid=false,Preflash=false;
    bool Enter(EStage Next);
    bool FinishFrame();
    bool BeginBody();
    bool ConfigureGroup();
    bool CommitTargets();
    void CaptureCommittedGroup();
    bool PayCost();
    bool Complete();
    void Draw(EFd2FieldEffectDrawPart Part,FFd2IndexedCanvas& Canvas);
    void Capture(FFd2IndexedImage& Image) const;
    void Restore(const FFd2IndexedImage& Image);
    bool QueueSound(int32 Chunk,int32 Sub);
    bool DrawOverlayFrame();
    bool DrawTargetIcons(int32 SolidColor,int32 RampPhase=-1);
    bool DrawIceScene(FFd2IndexedImage& Image,int32 OverlayFrame);
    bool DrawBeam(int32 Radius,int32 LookupId);
    bool DrawQuakePrelude();
    bool PrepareQuakeScenes();
    bool DrawQuakeFrame();
    bool BeginTeleportFocus(fd2::Cell Target);
    bool AdvanceTeleportFocus();
    bool BeginTeleportPhase();
    bool FinishTeleportPhase();
    bool DrawTeleportCircle(int32 ImageIndex);
    bool DrawTeleportBeam(int32 LookupId,int32 StartY);
    bool PrepareTeleportRows();
    bool DrawTeleportRow();
    void LookupSpan(int32 Left,int32 Y,int32 Count,const TArray<uint8>& Lookup);
    void Ellipse(int32 Cx,int32 Cy,int32 Radius,int32 StartY,int32 EndY,const TArray<uint8>& Lookup,int32 WidthNumerator=16);
    void QueueNumber(fd2::RuntimeSlot Target,fd2::Number Value,bool Miss,int32 DigitBase);
    bool DrawNumbers();
    FIntPoint UnitOrigin(const fd2::Unit& Unit) const;
    bool VisibleTarget(const fd2::Unit& Unit,bool Number=false) const;
    void Fail(const FString& Message);
};
