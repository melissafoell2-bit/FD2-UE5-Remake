#pragma once

#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Fd2ScriptVm.h"
#include "Fd2SourceRuntime.h"
#include "Fd2SourceIconCache.h"
#include "Fd2SourceAniFile.h"
#include "Fd2SourceGroupEntry.h"
#include "Fd2DosSourceWalk.h"
#include "Fd2DosExternalText.h"
#include "Fd2DosPhaseRaster.h"
#include "Fd2DosRestRaster.h"
#include "Fd2DosRestWindow.h"
#include "Fd2DosCommandRing.h"
#include "Fd2DosSourceDrama.h"
#include "Fd2DosSourceStoryWalk.h"

class FFd2DosAssets;
enum class EFd2FieldEffectDrawPart : uint8;
class FFd2IndexedCanvas;
class FFd2DosMenus;
class FFd2DosDialogueRunner;
struct FKey;
namespace fd2 {struct SourceDriverCallFrame;struct SourceMdi502Ports;struct SourceMusicServiceResult;}

// Presentation identities are deliberately separate from combat templates. The
// throne-room actors include forms which have no playable-party stat record.
struct FFd2DosStoryActor
{
    int32 RuntimeSlot = -1;
    int32 SourceRecord = -1;
    int32 CharacterId = -1;
    int32 Form = -1; // source unit+7: portrait/combat identity
    int32 IconResource = -1; // source unit+2 cache slot -> DS3B17 original FDICON form
    int32 SourceIdentityByte8 = -1;
    int32 RawCamp = -1;
    uint8 RawFlags = 0;
    FIntPoint Cell = FIntPoint::ZeroValue;
    FVector2D PixelOffset = FVector2D::ZeroVector;
    int32 Facing = 0;
    int32 WalkPhase = 0;
    int32 IconFrame = 0; // final 0..2 image index, independent of WalkPhase
    bool Dead = false;
    int32 EntryEffectFrame = -1; // original FDOTHER effect 9, twelve frames
};

struct FFd2DosStoryPresentation
{
    bool Active = false;
    bool Completed = false;
    bool Faulted = false;
    FString Error;
    int32 CurrentMap = -1;
    int32 BackgroundResourceMap = -1; // DD9A may change it while the tactical field stays intact
    uint64 BackgroundRevision = 0;
    FIntPoint CameraCell = FIntPoint::ZeroValue; // top-left, source 24px cells
    FVector2D CameraPixelOffset = FVector2D::ZeroVector;
    FIntPoint CursorCell = FIntPoint::ZeroValue;
    TArray<FFd2DosStoryActor> Actors;
    TArray<int32> CurrentTextTokens; // glyph IDs plus FFFE newline, no Unicode substitution
    int32 TextChunk = -1;
    int32 TextEntry = -1;
    int32 SpeakerPortrait = -1;
    int32 SpeakerIdentity = -1;
    bool SpeakerUsesRuntimeSlot = false;
    bool DialogTop = false;
    bool PortraitRight = false;
    int32 PortraitFrame = 0;
    FIntPoint PortraitPosition = FIntPoint::ZeroValue;
    bool PortraitMirrored = false;
    bool DialogVisible = false;
    bool TextPrinting = false;
    FIntPoint TextPosition = FIntPoint::ZeroValue;
    int32 TextWidth = 208;
    int32 TextLineAdvance = 19;
    int32 TextForeground = 205, TextShadow = 76, TextBackground = 74;
    bool AwaitingConfirmation = false;
    bool AwaitingSourceChoice = false; // original1709B/1907A leaves the same VM call pending
    bool WaitArrow = false; // only source FFFD wait mode 1
    int32 WaitArrowFrame = 0; // ui/005/018 + frame; starts at original image 18
    FIntPoint WaitArrowPosition = FIntPoint::ZeroValue;
    double WaitStartedAtSourceSeconds = 0.;
    bool AwaitingInterchapterMenu = false;
    bool AwaitingCallerCompletion = false;
    bool AwaitingSourceBattle = false; // source2B9F8 yielded with the original D caller suspended
    bool AwaitingCinematicBattle = false; // original nonzero4133; no tactical action
    bool CampaignEnded = false;
    double Duration = 0.;
    double Remaining = 0.;
    float FadeToBlack = 0.f;
    int32 BackgroundScrollSpeed = 1; // original initialized DS1A10, changed by A23
    int32 PaletteAddLevel = 0; // original six-bit DAC component addition, clamped at 63
    int32 MusicSpan = -2; // -2 no request, -1 source4000ms fade, otherwise source MIDI span
    int32 MusicLoopCount = 0; // literal second230BF argument;0 repeats,1 plays once
    int32 MusicFadeMilliseconds = 0; // new track:2000 or0; track-1:4000
    int32 MusicTargetVolume = 127; // actual3886C argument, before host master gain
    double MusicSourceSeconds = 0.; // original caller time; no wall-clock substitution
    uint64 MusicRevision = 0;
    int32 SoundEffect = -1;
    int32 SoundSub = 0;
    bool SoundStop=false;
    bool SoundRaw=false; // true: current source-memory PCM or selected-channel stop
    int32 SoundChannel=0; //231DE uses0;2328D uses1; a stop never targets both
    TArray<uint8> SoundRawPcm; // original11025Hz unsigned8 mono; empty on stop/reset
    int32 SoundLoopCount=1; // AIL_set_sample_loop_count:0 infinite,1 once
    uint64 SoundRevision = 0;
    uint64 PaletteCycleRevision = 0; // exact4BA64 calls from native movie steps
    double PaletteCycleInterval = 0.; // proven interval between these calls, in seconds
    double PaletteCycleLastCallSeconds = 0.;
    uint64 PaletteWriteRevision = 0; // actual full DAC write, including master level0
    double PaletteWriteLastSeconds = 0.;
    bool MoviePaletteActive = false;
    uint32 SourcePc = 0;
    uint32 Primitive = 0;
    uint64 Revision = 0;
};

class FD2GAME_API FFd2DosStory final : private fd2::VmHost
{
    friend class FFd2DosTitle; // original title native caller shares the existing resource/VM owner
    friend class FFd2DosTitleCaller; // original23603 presentation shares this resource owner
    friend class FFd2OriginalTitleCallerTest; // explicit source presentation and caller-clock fixture
    friend class FFd2OriginalStartupFlowTest; // actual Title→23603→B0 shared-heap fixture
    friend class FFd2OriginalSkipStartupTest; // actual three-skip title→START→first B0 scene
    friend class FFd2OriginalStartupBranchesTest; // real title allocation intervals and START handoff
    friend class FFd2OriginalSourceMusicResourcesTest;
    friend class FFd2OriginalMusicDriverContinuousTest;
    friend class FFd2OriginalMusicServiceTest;
    friend class FFd2OriginalMusicIrqOwnerTest;
    friend class FFd2OriginalSourceMusicMenuSettingTest;
    friend class FFd2OriginalBeamHeapTest; // declared original21D60 allocation/frame fixture
    friend class FFd2OriginalSourceFieldSurfaceTest; // physical456x336 source LUT/cache contract
    friend class FFd2OriginalTitleTest; // verify live title3A65 without inventing a campaign
public:
    FFd2DosStory();
    virtual ~FFd2DosStory() override;
    bool Initialize(const TSharedPtr<FJsonObject>& Json, fd2::Game& Game, FString& Error);
    void SetSourceAudioHost(bool DeviceReady,bool EffectsEnabled); // actual host facts; persists across Reset/BeginIntro
    bool FlushSourceMemory(FString& Error); // before host replaces Game/source projections
    bool HasSourceHeap() const;
    bool SetSourceMusicEnabled(bool Enabled,FString& Error); // initial config byte, no menu volume call
    bool ApplySourceMusicMenuSetting(bool Enabled,FString& Error); // original14AB6 followed by14ACE/3886C
    bool RequestSourceMusic(int32 Track,int32 LoopCount,FString& Error,double SourceSeconds=-1.); // original230BF
    // One already-entered original409B8 callback on the current VM owners.
    // The external IRQ source supplies the frame and OPL sink; no clock is inferred.
    bool RunSourceMusicService(const fd2::SourceDriverCallFrame& Frame,const fd2::SourceMdi502Ports& Ports,
        fd2::SourceMusicServiceResult& Result,FString& Error);
    bool ReadSourceMemory(uint32 Address,unsigned Width,uint32& Value,FString& Error);
    bool ReadSourceBackground(uint32 Global,int64 Offset,int32 Length,TArray<uint8>& Bytes,TArray<uint8>& Known,FString& Error) const;
    bool WriteSourceBackground(uint32 Global,int64 Offset,const TArray<uint8>& Bytes,const TArray<uint8>& Known,FString& Error);
    bool CopySourceBackgroundWords(uint32 SourceGlobal,int64 SourceOffset,uint32 DestinationGlobal,int64 DestinationOffset,int32 Words,FString& Error);
    bool RotateSourceBackground(FString& Error); // original2246A(0), no extra clock
    bool SourceEffectsEnabled() const; // restored1E62 wins; Root reads this before reinjecting host state after Load
    bool BeginIntro(int32 Chapter, FString& Error, double SourceStartSeconds=-1.);
    bool BeginGate(int32 ActorSlot, FString& Error, bool DeferOutcome = true);
    bool FinishCallerBoundary(FString& Error);
    bool FinishPhaseCaller(FString& Error); //17CCA after D/poison/C/countdown; ordinary actions use FinishCallerBoundary
    bool BeginEvent(int32 Event, int32 ActorSlot, FString& Error);
    bool BeginPhysicalCleanup(FString& Error); // source18DFF ->1B2AD ->18165 ->1B9DA, before acted
    bool BeginSpellCleanup(FString& Error); // source player18DFF / AI18D9B ->1B2AD ->18165
    bool BeginItemCleanup(FString& Error); // source1E78E clears XP ->18DFF ->1B2AD ->18165
    bool BeginTreasureDispatch(const fd2::SourceDispatchRequest& Request, FString& Error);
    bool ResumeSourceBattle(FString& Error); // after SourceBattleComplete and the actual battle presentation
    bool ResumeCinematicBattle(const FFd2IndexedCanvas& FinalFrame, FString& Error);
    bool BeginPhaseEvents(fd2::Camp Camp, int32 Turn, FString& Error);
    bool BeginCellEvent(fd2::Cell Cell, int32 Mode, int32 ActorSlot, FString& Error);
    bool RecordCellEvent(fd2::Cell Cell, int32 Mode, int32 ActorSlot, FString& Error);
    bool DispatchPendingEvent(int32 ActorSlot, FString& Error);
    bool ContinueAfterInterchapterMenu(FString& Error);
    bool EnterInterchapterSurface(FString& Error);
    bool IsCampaignBound() const { return CampaignBound; }
    bool BeginSourceEndPhaseMenu(FString& Error,double SourceSeconds=-1.);
    bool BeginSourcePlayerPhase(FString& Error,double SourceSeconds=-1.);
    bool HandleSourceEndPhaseKey(const FKey& Key,double SourceSeconds);
    bool HandleSourceEndPhasePointer(FIntPoint Pixel,bool Click,bool Cancel,double SourceSeconds);
    bool SourceEndPhaseMenuActive() const { return RestMenuStage!=ERestMenuStage::None; }
    bool SourceEndPhaseMenuFramePending() const { return RestMenuHeld; }
    void ReleaseSourceEndPhaseMenuFrame() { RestMenuHeld=false; }
    void DrawSourceEndPhaseMenu(FFd2IndexedCanvas& Canvas);
    bool SourcePlayerPhaseCallerActive() const { return PlayerPhaseOuterActive; }
    bool BeginSourceRest(FString& Error,double SourceSeconds=-1.);
    bool SourceCommandRingActive() const { return CommandRing.Active(); }
    void SetSourceCommandDrawHosts(TFunction<bool(FFd2IndexedCanvas&,double,FString&)> Hud,
        TFunction<bool(FFd2IndexedCanvas&,int32,double,FString&)> Center);
    bool BeginSourceCommandRing(const std::array<uint32,4>& Ids,const std::array<uint32,4>& Disabled,int32 Selected,double Seconds,FString& Error);
    bool ObserveSourceCommandRing(double Seconds,int32 Scan,int32& Selected,int32& Result,FString& Error);
    bool ReconfigureSourceCommandRing(const std::array<uint32,4>& Ids,const std::array<uint32,4>& Disabled,FString& Error);
    bool CloseSourceCommandRing(double Seconds,FString& Error);
    bool DrawSourceCommandRing(FFd2IndexedCanvas& Frame,FString& Error) const;
    bool SourceRestPresentationActive() const { return RestRasterActive; }
    bool SourceRestFramePending() const { return RestRasterFramePending; }
    void ReleaseSourceRestFrame() { RestRasterFramePending=false; }
    bool SourcePhasePresentationActive() const { return PhaseRasterActive; }
    bool SourcePhaseFramePending() const { return PhaseRasterFramePending; }
    void ReleaseSourcePhaseFrame() { PhaseRasterFramePending=false; }
    bool SourcePhaseContinuationReady() const { return PhaseContinuationReady && !View.Active; }
    bool TakeSourcePhaseContinuation(double& SourceSeconds,double& UnusedSeconds);
    bool SourceDialogueRasterActive() const { return DialogueOwnsVga; }
    bool SourceDialogueFramePending() const { return DialogueFramePending; }
    void ReleaseSourceDialogueFrame() { DialogueFramePending=false; }
    bool SourceGroupEntryActive() const { return SourceGroupEntry.Running(); }
    bool SourceGroupEntryFramePending() const { return SourceGroupEntryHeld; }
    void ReleaseSourceGroupEntryFrame() { SourceGroupEntryHeld=false; }
    void DrawSourceGroupEntry(FFd2IndexedCanvas& Canvas);
    bool SourceStoryWaitActive() const {return View.Active && !View.Faulted && ActionCursor<Actions.Num() && Actions[ActionCursor].SourceBiosWait;}
    bool SourceStoryWalkActive() const {return View.Active && !View.Faulted && SourceStoryWalker.Active();}
    uint32 SourceStoryWalkPc() const {return SourceStoryWalker.SourcePc();}
    int32 SourceStoryWalkSlot() const {return SourceStoryWalker.SourceSlot();}
    FIntPoint SourceStoryWalkTerrainCamera() const {return StoryWalkTerrainCamera;}
    bool SourceStoryDramaActive() const {return View.Active && !View.Faulted && SourceDrama.Active();}
    uint32 SourceDramaPc() const {return SourceDrama.SourcePc();}
    int32 SourceDramaRecord() const {return SourceDrama.SourceRecord();}
    bool SourceStoryFocusActive() const { return View.Active && !View.Faulted && SourceFieldDraw && ActionCursor<Actions.Num() && Actions[ActionCursor].SourceFocusStep; }
    bool SourceFieldBackingActive() const { return !SourceStoryWaitActive() && !SourceStoryWalkActive() && !SourceStoryDramaActive() && !SourceStoryFocusActive() && CampaignBound && !SourceGroupEntry.Running() && !SourceGroupEntryHeld && !DialogueOwnsVga && !SourceCommandRingActive() && !SourceEndPhaseMenuActive() && !EndingRasterActive && !PhaseRasterActive && !RestRasterActive && !SourceEndPhaseMenuActive() && !(Beam.MemoryBacked && Beam.HoldFrame); }
    fd2::SourceRuntimeContext* SourceRuntime() { return CampaignBound ? &Context : nullptr; }
    const fd2::SourceRuntimeContext* SourceRuntime() const { return CampaignBound ? &Context : nullptr; }
    const fd2::SourceRuntimeState* SourceState() const { return CampaignBound ? &Context.State() : nullptr; }
    int32 SourceFieldIconResource(int32 RuntimeSlot) const; // -1 means unbound, never a form fallback
    int32 SourceFieldIconFrame(int32 RuntimeSlot,int32 RawFacing,int32 Frame) const; // original map-local cache arithmetic
    void SyncFieldPresentation(FIntPoint Camera, FIntPoint Cursor);
    bool SaveRuntimeState(FString& ContextBase64, FString& VmBase64, FString& Error) const;
    bool ValidateRuntimeState(const fd2::Game& Candidate, const FString& ContextBase64,
                              const FString& VmBase64, FString& Error) const;
    bool RestoreRuntimeState(const FString& ContextBase64, const FString& VmBase64, FString& Error);
    void Advance(double Seconds,double FrameEndSeconds=-1.);
    bool Confirm();
    bool HandleKey(const FKey& Key);
    bool BeginSourceFocus(int32 RuntimeSlot,FString& Error); // original104C3, no VM call or action mutation
    bool BeginSourceCursorFocus(FIntPoint Destination,FString& Error); // original10432, no unit or VM write
    bool SourceFocusActive() const { return ExternalFocusActive && !ExternalMovementActive; }
    bool BeginSourceMovement(FString& Error); // retained core route: actor104C3 ->122C0 -> caller continuation
    bool SourceMovementActive() const { return ExternalMovementActive; }
    double SourceMovementSampleSeconds() const { return SourceMoveFrameSeconds; }
    double SourceMovementContinuationSeconds() const { return SourceMoveCompletedSeconds; }
    void SetSourceFieldSurface(FFd2DosAssets& Assets,TFunction<void(FFd2IndexedCanvas&)> Read,
        TFunction<bool(FFd2IndexedCanvas&,EFd2FieldEffectDrawPart,double,int32,bool,FString&)> Draw,
        TFunction<void(const FFd2IndexedCanvas&,int32)> Copy);
    bool ImportSourceFieldViewport(FFd2IndexedCanvas& Frame,int32 Rows,FString& Error,bool RequireComplete=false);
    bool ExportSourceFieldViewport(const FFd2IndexedCanvas& Frame,int32 Rows,FString& Error);
    bool ImportSourceFieldSurface(FFd2IndexedCanvas& Frame,int32 PixelOffset,FString& Error);
    bool ExportSourceFieldSurface(const FFd2IndexedCanvas& Frame,FString& Error);
    bool ReadSourceFieldViewport(FFd2IndexedCanvas& Frame,int32 PixelOffset,int32 Rows,FString& Error,bool RequireComplete=true);
    void SetSourceMovementObservers(TFunction<void(double)> SpriteClock,TFunction<void(double)> PaletteCycle,
        TFunction<void(double,bool,bool)> DrawFrame); // SourceSeconds,TerrainOnly,FullRedraw
    void Reset();
    const FFd2DosStoryPresentation& Presentation() const { return View; }
    bool FullscreenMovieActive() const { return Movie.HoldFrame; }
    int32 SourceFieldRasterHeight() const { return Shake.HoldFrame && Shake.SourcePixels.IsEmpty() ? 193 : 192; }
    void DrawSourceUnderlay(FFd2DosAssets& Assets, FFd2IndexedCanvas& Canvas);
    void DrawSourceOverlay(FFd2DosAssets& Assets, FFd2IndexedCanvas& Canvas);
    void DrawSourceScreenOverlay(FFd2DosAssets& Assets, FFd2IndexedCanvas& Canvas); // VGA-only shake, after F5F8
    void DrawSourceDialogue(FFd2DosAssets& Assets, FFd2IndexedCanvas& Canvas);
    void DrawSourcePalette(FFd2DosAssets& Assets, FFd2IndexedCanvas& Canvas);
    bool SourceBasePalette(TArray<FColor>& Out,FString& Error) const;
    void BindExternalTextAssets(FFd2DosAssets& Assets); // same live resource cache, non-owning
    void SetExternalTextPaletteObserver(TFunction<void(double,TArray<FColor>&)> Observer);
    void SetSourcePaletteWriteObserver(TFunction<void(const TArray<FColor>&)> Observer) { SourcePaletteWriteObserver=MoveTemp(Observer); }
    bool SetExternalTextSourceSeconds(double Seconds,FString& Error); // idle native caller start
    bool BeginExternalPortrait(int32 Portrait,const FFd2IndexedCanvas& Frame,FString& Error);
    bool SetExternalPortraitPose(int32 Pose,const FFd2IndexedCanvas& Frame,FString& Error);
    bool BeginExternalText(const FFd2DosExternalTextRequest& Request,const FFd2IndexedCanvas& Frame,FString& Error);
    bool BeginExternalTextWait(bool Arrow,const FFd2IndexedCanvas& Frame,FString& Error);
    double AdvanceExternalText(double Delta,double SourceEndSeconds); // unused time only after original RET
    bool ConfirmExternalText();
    void FlushExternalTextKeys();
    bool ExternalTextActive() const { return ExternalUiTextActive; }
    bool ExternalTextFinished() const { return ExternalUiTextFinished; }
    double ExternalTextContinuationSeconds() const { return ExternalUiTextReturnSeconds; }
    void DrawExternalText(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    bool ScrollExternalText(FFd2IndexedCanvas& Canvas,FString& Error);
    bool RebuildPartyIconCache(FString& Error);
    bool BeginExternalConfirmation(const FFd2IndexedCanvas& Frame,FString& Error); // Town1709B, no VM call
    void AdvanceExternalConfirmation(double Delta,double SourceEndSeconds); // one original no-key observation
    bool HandleExternalConfirmationKey(const FKey& Key,double SourceSeconds);
    bool ExternalConfirmationActive() const { return ExternalUiConfirmationActive; }
    bool ExternalConfirmationFinished() const { return ExternalUiConfirmationFinished; }
    int32 ExternalConfirmationResult() const { return ExternalConfirmationReturn; }
    int32 ExternalConfirmationSelection() const { return ChoiceSelected; }
    double ExternalConfirmationContinuationSeconds() const { return ExternalConfirmationReturnSeconds; }
    bool CloseExternalConfirmation(FString& Error); // original16F2D, four copies then direct dialog restore
    void SetExternalConfirmationFrameObserver(TFunction<void(double,const FFd2IndexedCanvas&)> Observer)
    { ExternalConfirmationFrameObserver=std::move(Observer); }
    bool IsSourceRewardActive() const;
    int32 SourceRewardActorSlot() const;
    TSharedPtr<FJsonObject> StateJson() const;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class UFd2DosGameInstance; // explicit editor-only transition audit
#endif
    friend class FFd2OriginalBackgroundClockStartupTest;
    friend class FFd2OriginalLongDialogueRowsTest;
    friend class FFd2OriginalTownFrameHandoffTest;
    friend class FFd2DosDialogueRunner;
    friend class FFd2OriginalDialogueHeapTest;
    friend class FFd2OriginalSkipDialogueStartupTest;
    friend class FFd2OriginalRestMenuTest;
    friend class FFd2OriginalSourcePoseByteTest;
    friend class FFd2OriginalRestRasterTest; // declared source prefix and exact Context write owner
    friend class FFd2OriginalStoryPhaseTest; // declared caller/physical raster bridge fixture
    friend class FFd2OriginalAudioGatesTest;
    friend class FFd2OriginalRawSampleMemoryTest;
    friend class FFd2OriginalSourceHeapVmTest; // declared source heap/caller fixture
    friend class FFd2OriginalExternalTextTest;
    friend class FFd2OriginalExternalConfirmationTest;
    friend class FFd2OriginalChapter13FocusTest; // complete B12 ordinary focus component
    friend class FFd2OriginalStoryFieldTest;
    friend class FFd2OriginalChapter9PanTest; // original D31 camera/key sequencing component
    friend class FFd2OriginalLateFieldReviewTest;
    friend class FFd2OriginalEndingFlowTest;
    friend class FFd2OriginalEndingAudioPrerequisiteTest;
    friend class FFd2OriginalEndingReviewFixturesTest; // declared source-state QA fixture; no gameplay shortcut
    friend class FFd2StoryProgramRestoreTest; // controlled save-domain regression fixture
    enum class EAction : uint8 { Wait, Move, Pose, FadeIn, FadeOut, GroupEntry, CursorStep, Teleport, Death, PaletteCountdown, UnitFlash, Movie, Beam, ScreenShake };
    struct FTimedAction
    {
        EAction Kind = EAction::Wait;
        double Duration = 0.;
        TArray<FIntPoint> Pairs; // X is runtime slot, Y is source direction
        bool FollowCameraUp = false;
        int32 FirstEntrySlot = -1;
        int32 PaletteStart = -1;
        FIntPoint CursorTarget = FIntPoint::ZeroValue;
        FIntPoint CameraTarget = FIntPoint::ZeroValue;
        bool SourceFocusStep=false;
        bool SourceBiosWait=false;
        FIntPoint RelativeCursorTarget=FIntPoint::ZeroValue;
    };
    TSharedPtr<FJsonObject> Database;
    fd2::Game* Core = nullptr;
    fd2::ScriptVm Vm;
    std::vector<fd2::ScriptProgram> VmPrograms;
    std::vector<fd2::VmMemoryRegion> VmStaticData;
    bool MergeSourceStaticMemory(fd2::ScriptVm& Restored,FString& Error) const;
    bool ProgramUpgradedOnRestore=false, LegacyPresentationInitialized=false, ShapeImagesHydratedOnRestore=false;
    bool RestoreVmSnapshot(const TArray<uint8>& Bytes,bool AllowOriginalSeven,
                           fd2::ScriptVm& Restored,bool& Extended,bool& SnapshotEnding,FString& Error) const;
    fd2::SourceRuntimeContext Context;
    fd2::SourceRuntimeData RuntimeData;
    bool AudioHostDeviceReady=false,AudioHostEffectsEnabled=true;
    void BindSourceAudioState(bool RestoreEffects);
    FFd2DosStoryPresentation View;
    TMap<uint32, uint8> SceneBytes; // explicit writes to non-gameplay scene actors
    bool CampaignBound = false;
    bool PhaseEventQueue = false;
    enum class ERestMenuStage:uint8 { None,Prompt,Choice,Reply,Hold };
    ERestMenuStage RestMenuStage=ERestMenuStage::None;
    FFd2DosCommandRing CommandRing;
    TArray<uint8> CommandRingPixels,CommandRingKnown;TArray<FColor> CommandRingPalette;
    TFunction<bool(FFd2IndexedCanvas&,double,FString&)> SourceCommandHud;
    TFunction<bool(FFd2IndexedCanvas&,int32,double,FString&)> SourceCommandCenter;
    uint32 CommandRingPc=0;uint64 CommandRingWrites=0;
    bool RefreshCommandRingFrame(uint32 Pc,double Seconds,FString& Error);
    bool CommandRingFieldLeaf(uint32 Pc,int32 Slot,double Seconds,FString& Error);
    FFd2DosRestWindow RestWindow;
    bool RestMenuHeld=false,RestMenuInternalEntry=false,RestMenuAccepted=false,ExternalUiSourceVga=false;
    bool PlayerPhaseOuterActive=false,PlayerPhaseFinalFocus=false;
    double RestMenuClock=0.,RestMenuStarted=0.,RestMenuTextReturn=0.,RestMenuHoldUntil=0.,PlayerPhaseReturn=-1.;
    uint32 RestMenuPc=0;uint64 RestMenuWrites=0;
    TArray<uint8> RestMenuPixels,RestMenuKnown;TArray<FColor> RestMenuPalette;
    bool RefreshRestMenuFrame(uint32 Pc,double Seconds,bool Deliver,FString& Error);
    bool AdvanceRestMenu(FString& Error);
    bool StartRestMenuText(int32 Entry,uint32 Destination,FString& Error);
    bool RestMenuAfterChoice(FString& Error);
    bool RestMenuFieldLeaf(uint32 Pc,double Seconds,FString& Error);
    bool FinishPlayerPhaseOuter(bool Focus,FString& Error);
    bool CompletePlayerPhaseOuter(FString& Error);
    FFd2DosRestRaster RestRaster;
    bool RestRasterActive=false,RestRasterFramePending=false,RestIconsHydrated=false;
    TArray<uint8> RestIconArchive;
    double RestStartedSeconds=0.,RestLastEventSeconds=0.;
    FString RestLastEvent;
    int32 RestLastEventValue=0;
    bool AdvanceSourceRest(FString& Error);
    bool ReadRestIconByte(uint32 FrameIndex,uint32 Offset,uint8& Value,FString& Error);
    FFd2DosPhaseRaster PhaseRaster;
    bool PhaseRasterActive=false,PhaseResourcesHydrated=false,PhaseRasterFramePending=false;
    double PhaseReturnSeconds=-1.,PhaseReturnUnusedSeconds=0.;
    bool PhaseContinuationTracking=false,PhaseContinuationReady=false;
    void RecordPhaseContinuation();
    FString PhaseLastEvent;
    int32 PhaseLastEventValue=0;
    double PhaseLastEventSeconds=0.,PhaseStartedSeconds=0.;
    bool BindPhaseRasterMemory(FFd2IndexedCanvas& Frame,FString& Error);
    bool BeginPhaseRaster(fd2::Camp Camp,const FFd2IndexedCanvas& Frame,FString& Error);
    bool AdvancePhaseRaster(double Seconds,FString& Error);
    bool ContinuePhaseEventsAfterPrelude(FString& Error);
    enum class EActionCleanupCaller:uint8 { Physical,Spell,Item };
    bool PhysicalCleanupActive=false,PhysicalRewardsRunning=false;
    EActionCleanupCaller CurrentCleanupCaller=EActionCleanupCaller::Physical;
    bool BeginActionCleanup(EActionCleanupCaller Caller,FString& Error);
    bool StartPhysicalRewards(FString& Error);
    bool ExternalFocusActive=false;
    bool ExternalMovementActive=false,ExternalMovementPlaying=false,WalkClockHydratedOnRestore=false;
    bool SourceMoveAwaitingPlayerMenu=false;
    double SourceMoveMenuReadySeconds=0.;
    unsigned SourceMoveFocusRemaining=0;
    double SourceMoveFrameSeconds=0.,SourceMoveCompletedSeconds=0.;
    FFd2DosSourceWalk SourceWalker;
    TFunction<void(double)> SourceMoveSpriteClock,SourceMovePaletteCycle;
    TFunction<void(double,bool,bool)> SourceMoveDrawFrame;
    bool ContinueSourceMovement(FString& Error);
    bool AdvanceSourceMovement(FString& Error);
    bool FinishSourceMovement(FString& Error);
    void AdvanceFocusFrame();
    bool BindSourceWalkClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const;
    bool BindSourceBackgroundClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const;
    enum class ESourceChoice:uint8 { None,Confirmation,Inventory };
    ESourceChoice SourceChoice=ESourceChoice::None;
    int32 ChoiceSelected=0,ChoiceDisplaySelected=0,ChoicePhase=0,ChoiceActor=-1,ChoiceMode=0;
    bool ChoiceMenuReady=false,ChoiceButtonsVisible=false,UiClockHydratedOnRestore=false;
    TSharedPtr<FFd2DosMenus> ChoiceMenus;
    bool BeginSourceChoice(int32 Mode,int32 Actor,int32 ItemMode,FString& Error);
    bool FinishSourceChoice(int32 ReturnValue,FString& Error);
    void AdvanceSourceChoice(double Seconds);
    void DrawSourceChoice(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    bool BindSourceUiClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const;
    bool ExternalUiConfirmationActive=false,ExternalUiConfirmationFinished=false;
    int32 ExternalConfirmationReturn=0,ExternalConfirmationEntryCopies=0,ExternalConfirmationExitCopies=0;
    double ExternalConfirmationReturnSeconds=0.;
    TArray<uint8> ExternalConfirmationSavedPixels;
    TFunction<void(double,const FFd2IndexedCanvas&)> ExternalConfirmationFrameObserver;
    bool CopyConfirmationVgaToBacking(FString& Error);
    bool PaintConfirmationButton(int32 Index,int32 Offset,bool Animated,FString& Error);
    bool CopyConfirmationViewport(FString& Error);
    bool PaintExternalConfirmationFrame(int32 Left,int32 Right,bool Animated,FString& Error);
    bool SetSourceChoicePortrait(int32 Pose,FString& Error);

    TSet<int32> ActivatedRecords;
    TArray<FTimedAction> Actions;
    int32 ActionCursor = 0;
    double ActionElapsed = 0.;
    bool ActionStarted = false;
    double ActionStartedAtSourceSeconds=0.,SourceExecutionSeconds=0.;
    int32 LastPaletteWriteStep=-1;
    TArray<int32> Text;
    int32 TextCursor = 0;
    bool TextEnded = false;
    int32 TextLine = 0;
    int32 TextColumn = 0;
    int32 TextScrollRows = 0;
    TSharedPtr<FFd2DosDialogueRunner> DialogueRunner;
    bool DialogueOwnsVga=false,DialogueFramePending=false;
    fd2::SourceGroupEntry SourceGroupEntry;
    bool SourceGroupEntryHeld=false;uint64 SourceGroupEntryCopies=0;
    bool BeginSourceGroupEntry(int32 Group,FString& Error);
    bool ContinueSourceGroupEntry(FString& Error);
    uint32 DialogueBoxTable=0; int32 DialogueSide=0;
    bool SourceDialogueEnabled() const;
    bool SourceDialogueRunning() const;
    bool StartSourceDialogueProgram(uint32 Entry,const std::vector<uint32>& Args,FString& Error);
    bool ResumeSourceDialogueProgram(FString& Error);
    bool BeginSourceDialogue(FString& Error);
    bool CloseSourceDialogue(FString& Error);
    bool ContinueSourceDialogue(FString& Error);
    bool CopyDialogueFieldToVga(FString& Error);
    bool PresentSourceDialogue(FString& Error);
    bool PaintSourceDialogueGlyph(int32 Token,uint32 Destination,FString& Error);
    bool PaintSourceDialoguePortrait(int32 Pose,bool Initial,FString& Error);
    bool PaintSourceDialogueArrow(bool Clear,FString& Error);
    bool ScrollSourceDialogue(FString& Error);
    void DrawSourceDialogueVga(FFd2IndexedCanvas& Canvas);
    bool TextActive = false, TextOwnsBox = false, TextTimed = false;
    bool TextResetOnResume = false, ExternalTextWait = false;
    bool ExternalUiTextActive=false,ExternalUiTextFinished=false,ExternalUiFrameValid=false;
    double ExternalUiTextReturnSeconds=0.;
    TFunction<void(double,TArray<FColor>&)> ExternalUiPaletteObserver;
    TFunction<void(const TArray<FColor>&)> SourcePaletteWriteObserver; // host dependency retained across Reset/restore
    void DeliverSourcePaletteWrite();
    bool ObserveExternalTextPalette(double Seconds,FString& Error);
    uint64 ExternalUiFrameWrites=0,ExternalUiEntranceCopies=0;
    TArray<uint8> ExternalUiPixels;
    TArray<FColor> ExternalUiPalette;
    bool CheckExternalTextEntry(FString& Error) const;
    bool CaptureExternalTextFrame(const FFd2IndexedCanvas& Frame,FString& Error);
    bool PaintExternalImage(const FString& Key,FIntPoint Position,bool Mirror,FString& Error);
    bool PaintExternalGlyph(int32 Token,uint32 Destination,FString& Error);
    bool PaintExternalPortrait(int32 Pose,FString& Error);
    bool PaintExternalWaitArrow(bool Clear,FString& Error);
    bool ScrollExternalPixels(FString& Error);
    bool AdvanceTextConsumer(double Seconds);
    bool CompleteTextConsumer();
    bool CompleteExternalText();
    bool TextSkipKeyPending = false; // DD68 peeks; the next1439F consumes this key
    double TextDelayRemaining = 0.;
    uint32 TextWritePointer = 0;
    int32 ChapterId = -1;
    int32 LastFadeTick = 0;
    int32 LastMotionPhase = 0;
    int32 FastPhase = 0;
    int32 SlowPhase = 0;
    int64 LastSlowTick = 0;
    double SourceClockSeconds = 0.;
    uint16 LastArrowTick = 0;
    int32 ArrowClockObservations = 0;
    int32 WaitBlinkCountdown = 0, WaitRandomDraws = 0;
    bool WaitPortraitClosed = false;
    TFunction<void(FFd2IndexedCanvas&)> SourceFieldRead;
    TFunction<bool(FFd2IndexedCanvas&,EFd2FieldEffectDrawPart,double,int32,bool,FString&)> SourceFieldDraw;
    TFunction<void(const FFd2IndexedCanvas&,int32)> SourceFieldCopy;
    uint32 SourceFieldCopies=0;
    bool BindSourceFieldBacking(fd2::SourceRuntimeContext& Source,fd2::ScriptVm& Machine,FString& Error) const;
    bool RefreshSourceFieldSurface(int32 Rows,bool CyclePalette,FFd2IndexedCanvas& Frame,FString& Error);
    bool PrepareSourceShakeSurface(FFd2IndexedCanvas& Frame,FString& Error);
    bool RunSourceRipple(int32 Slot,int32 Radius,int32 Step,FString& Error);
    FFd2DosAssets* RasterAssets=nullptr; // non-owning renderer resource provider, never a replacement world
    bool EndingDomainMounted=false,EndingRasterActive=false,EndingKeyPending=false;
    bool CompileEndingPrograms(std::vector<fd2::ScriptProgram>& Programs,FString& Error) const;
    bool ValidateEndingSnapshotMemory(const fd2::ScriptVm& Restored,FString& Error) const;
    bool MountEndingDomain(FString& Error);
    bool BindRawTextChunk(int32 Chunk,uint32& Handle,FString& Error);
    bool BindEndingRasterGlobals(FString& Error);
    bool RunEndingRasterCall(fd2::ScriptVm& Machine,const fd2::VmCall& Call,fd2::VmCallResult& Result);
    bool DirectVgaActive=false,PaletteHydratedOnRestore=false,IconClockHydratedOnRestore=false;
    TArray<FColor> DirectVgaPalette,SourcePaletteBase;
    uint64 DirectVgaPaletteRevision=0;
    uint32 SourcePalettePointer=0;
    bool BindSourcePalette(fd2::SourceRuntimeContext& Source,fd2::ScriptVm& Machine,bool& Hydrated,FString& Error) const;
    bool ReadSourcePalette(const fd2::SourceRuntimeContext& Source,const fd2::ScriptVm& Machine,TArray<FColor>& Colors,uint32& Pointer,FString& Error) const;
    bool CaptureSourcePalette(FString& Error);
    bool BindSourceIconClock(fd2::SourceRuntimeContext& Source,bool& Hydrated,FString& Error) const;
    bool BindFieldIconsForNewActors(FString& Error);
    bool RestoreSourceIcons(fd2::SourceRuntimeContext& Source,const fd2::Game& Rules,bool& Hydrated,FString& Error) const;
    bool IconCacheHydratedOnRestore=false;
    void DrawDirectVga(FFd2IndexedCanvas& Canvas);
    struct FScreenShake
    {
        bool Active=false,HoldFrame=false;
        int32 Frame=0,Count=0;
        TArray<uint8> SourcePixels; // exact312x193 crop prepared before ClipViewport
    } Shake;
    bool QueueScreenShake(int32 Count,FString& Error);
    bool ValidateShakeExtraRow(FFd2DosAssets& Assets,FString& Error) const;
    void DrawScreenShake(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    struct FBeam
    {
        bool Active=false,HoldFrame=false,MemoryBacked=false;
        uint32 Temporary=0;
        double ReleasedAtSeconds=-1.;
        int32 Frame=0,Radius=0,RadiusStep=0;
        FIntPoint Center;
        TSharedPtr<FFd2IndexedCanvas> BaselineFrame,CompletedFrame,DisplayFrame;
    } Beam;
    struct FTeleport
    {
        bool Active=false, Relocated=false, SoundStarted=false;
        int32 Slot=-1, Phase=0, Frame=0, Rows=0, RowCount=24;
        FIntPoint Destination, Origin, BeamCenter;
        TSharedPtr<FFd2IndexedCanvas> PreviousFrame;
    } Teleport;
    struct FDeath
    {
        bool Active=false, Committed=false;
        int32 Tick=0;
        TArray<int32> ZeroHpSlots, RotatingSlots;
        TArray<FIntPoint> EffectPositions;
        TArray<uint8> PreviousPixels;
    } Death;
    struct FScreenBlit
    {
        int32 Chunk=-1, Frame=-1;
        FIntPoint Position, Size;
        TArray<uint8> Indices,Coverage;
        int32 Override=-1;
    };
    struct FUnitFlashSprite {FString Image;FIntPoint Position;};
    struct FUnitFlash {bool Active=false;int32 Tick=0;TArray<int32> FlashSlots;TArray<FUnitFlashSprite> Sprites;TArray<uint8> PreviousPixels;} UnitFlash;
    bool QueueBeam(FIntPoint Center,int32 Radius,int32 RadiusStep,FString& Error);
    bool PrepareBeamSurface(FIntPoint Center,int32 Radius,int32 RadiusStep,FString& Error);
    bool PresentBeamFrame(int32 Index,double Seconds,FString& Error);
    bool AdvanceBeamSurface(FString& Error);
    void DrawBeamDisplay(FFd2IndexedCanvas& Canvas);
    void DrawBeamUnderlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    void DrawBeamOverlay(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    bool QueueUnitFlash(int32 ColorTableIndex,int32 Count,uint32 Slots,FString& Error);
    void DrawSourceUnitFlash(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    struct FMovieStep
    {
        FString Image;
        FIntPoint Position=FIntPoint::ZeroValue;
        int32 AniChunk=-1,AniFrame=-1,PaletteMode=0,PaletteAdd=-1;
        bool RestoreBaseline=false,PaletteCycle=false,PaletteInitialized=false,PaletteWrite=false;
        bool ReadAniFrame=false; // holds keep the image without a second native fread
        double Duration=0.;
    };
    struct FMovie
    {
        bool Active=false,HoldFrame=false,AllowSkip=false,SkipRequested=false,RestoreFieldAtEnd=false;
        int32 Frame=0,SkipFrame=-1,LastCycleFrame=-1,PaletteMode=0;
        double SkipEndTime=0.,StartSourceSeconds=0.;
        uint32 ResourceHandle=0,SoundHandle=0;
        bool SoundAllowed=false;
        fd2::SourceAniFileState AniFile;
        TArray<uint8> AniBytes;
        int32 NativeAniChunk=-1;
        FString BaselineImage;
        FIntPoint BaselinePosition=FIntPoint::ZeroValue;
        TArray<FMovieStep> Frames;
        TArray<FScreenBlit> PrefixBlits;
        TArray<uint8> InitialPixels,BaselinePixels;
        TArray<FColor> InitialPalette;
    } Movie;
    bool AppendAniFrames(int32 Chunk,int32 DelayMilliseconds,FString& Error);
    bool QueueAni(int32 Chunk,int32 DelayMilliseconds,bool AllowSkip,FString& Error);
    bool QueueCastleMovie(FString& Error);
    void DrawSourceMovie(FFd2DosAssets& Assets,FFd2IndexedCanvas& Canvas);
    bool FinishMovie(FString& Error);
    bool ReadMovieAniFrame(const FMovieStep& Step,FString& Error);
    bool CloseMovieAni(FString& Error);
    TArray<FScreenBlit> ScreenBlits;
    bool ResourceIdentity(const fd2::ScriptVm& Machine,uint32 Handle,uint8& Archive,int32& Chunk,uint32& Base) const;
    bool ReadSourceChunk(uint8 Archive,int32 Chunk,TArray<uint8>& Bytes,FString& Error) const;
    bool ReadSourceArchive(uint8 Archive,TArray<uint8>& Bytes,FString& Error) const;
    bool SourceHeapLoading=false; // synchronous native constructor owns raw writes until its RET
    bool LoadHeapArchive(uint8 Archive,int32 Chunk,uint32 Previous,uint32& Pointer,FString& Error);
    bool LoadHeapBackground(FString& Error);
    bool PrepareHeapField(int32 ResourceMap,std::map<uint32,uint32>& Pointers,fd2::SourceHeapRegion& Allocation,FString& Error);
    bool LoadHeapIcon(int32 Form,fd2::SourceHeapFile& Stream,int32& Slot,FString& Error);
    bool SaveHeapIconFile(FString& Error);
    bool FinishHeapPartySlots(int32 ResourceMap,const std::map<uint32,uint32>& Pointers,FString& Error);
    bool ActivateHeapGroup(int32 Group,FString& Error);
    bool InitializeSourceHeap(FString& Error);
    bool CallSourceMusicLibrary(uint32 Entry,std::initializer_list<uint32> Arguments,FString& Error);
    bool PreserveSourceMusicBuffer(const fd2::ScriptVm& Previous,FString& Error);
    bool BindCurrentSourcePartyAllocation(FString& Error);
    bool ConstructLegacySceneActor(FFd2DosStoryActor& Actor,FString& Error);
    bool FlushSourceMemory(fd2::ScriptVm& Machine,FString& Error) const;
    bool MapSourceAllocation(fd2::ScriptVm& Machine,uint8 Archive,int32 Chunk,const TArray<uint8>& Bytes,uint32& Handle,FString& Error) const;
    bool BindShapeImages(fd2::SourceRuntimeContext& Source,fd2::ScriptVm& Machine,bool ReplaceExisting,bool& Hydrated,FString& Error) const;
    int32 ResourceChunk(uint32 Handle) const;
    bool FreeSourceResource(uint32 Handle,FString& Error);
    bool LoadSourceResource(uint32 Filename,uint32 Previous,int32 Chunk,uint32& Handle,FString& Error);
    void RequestSourceSound(int32 Bank,int32 Sub,int32 LoopCount=1,bool Stop=false);
    bool RequestSourceSample(uint32 Handle,int32 Sub,int32 LoopCount,int32 Channel,FString& Error);
    bool QueueSourceFrame(uint32 Handle,int32 Frame,uint32 Destination,int32 Stride,int32 Override,FString& Error);
    bool QueueDeathSweep(FString& Error);
    void DrawSourceDeath(FFd2DosAssets& Assets, FFd2IndexedCanvas& Canvas);

    bool ReadProgressionNumber(uint32 Address,unsigned Width,fd2::Number& Value) override;
    bool WriteProgressionNumber(uint32 Address,unsigned Width,fd2::Number Value) override;
    fd2::VmMemoryResult ReadMemory(uint32 Address, unsigned Width, uint32& Value) override;
    fd2::VmMemoryResult WriteMemory(uint32 Address, unsigned Width, uint32 Value) override;
    bool OwnsCall(uint32 Address) const override;
    fd2::VmCallResult Call(fd2::ScriptVm& Machine, const fd2::VmCall& Call) override;
    bool ReloadField(FString& Error);
    bool LoadEndingField(FString& Error);
    bool ActivateGroup(int32 Group, FString& Error);
    bool QueueDrama(int32 Record, FString& Error);
    bool QueueFocus(FIntPoint Target, FString& Error);
    bool QueueTeleport(int32 Slot, FIntPoint Destination, FIntPoint Origin, FString& Error);
    bool OpenText(int32 Chunk, int32 Entry, uint32 Destination, int32 Foreground,
                  int32 Shadow, int32 Background, int32 LineAdvance, bool Timed, FString& Error);
    bool ExpandText(const TArray<int32>& Tokens, TArray<int32>& Result, int32 Depth, FString& Error);
    bool BeginTextWait(bool Arrow, FString& Error);
    bool SetPortraitFrame(int32 Frame, FString& Error);
    bool ReadWaitRandom(FString& Error);
    bool TextGlyphDelay(FString& Error);
    fd2::VmCallResult TextReturn() const;
    bool NextTextPage(FString& Error);
    void BeginAction(const FTimedAction& Action);
    void UpdateAction(const FTimedAction& Action, double Fraction);
    void EndAction(const FTimedAction& Action);
    void AdvanceIconClock(int32 SourceRedrawCalls = 1,double CallSeconds = -1.);
    void NotePaletteWrite(double Seconds);
    void Pump(double ExecutionSeconds=-1.);
    void Fail(const FString& Error);
    FFd2DosStoryActor* Actor(int32 Slot);
    const TSharedPtr<FJsonObject> MapJson() const;
    bool SyncActorsToCore(FString& Error);
    bool StartDispatch(const fd2::SourceDispatchRequest& Request, FString& Error);
    FFd2DosSourceStoryWalk SourceStoryWalker;
    FIntPoint StoryWalkTerrainCamera=FIntPoint::ZeroValue;
    TArray<FColor> StoryWalkPalette;
    bool SourceStoryWalkLeaf(uint32 Pc,const TArray<uint32>& Args,double Seconds,FString& Error);
    bool BeginSourceStoryWalk(int32 Slot,FString& Error);
    bool AdvanceSourceStoryWalk(FString& Error);
    friend class FFd2OriginalStoryWalkTest;
    friend class FFd2OriginalStoryWalkStartupTest;
    friend class FFd2OriginalStoryBiosWaitTest;
    friend class FFd2OriginalStoryContinuationTest;
    FFd2DosSourceDrama SourceDrama;
    uint32 DramaFieldBase=0;
    bool SyncSourceDramaActors(FString& Error);
    bool SourceDramaLeaf(uint32 Pc,const TArray<uint32>& Args,double Seconds,FString& Error);
    bool BeginSourceDrama(int32 Record,FString& Error);
    bool AdvanceSourceDrama(FString& Error);
    friend class FFd2OriginalDramaCallerTest;
    friend class FFd2OriginalDramaPaletteDeliveryTest;
    bool RequireIdleCampaign(FString& Error) const;
    bool BeginSourcePhaseCaller(fd2::Camp Camp,int32 Turn,FString& Error);
    void PullSourcePresentation();
    void PushSourcePresentation();
    void RefreshActorsFromCore();
    bool ReadGlobal(uint32 Address, uint32& Value) const;
    void SetGlobal(uint32 Address, uint32 Value);
};
