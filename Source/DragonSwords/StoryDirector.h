#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Styling/SlateBrush.h"
#include "ProceduralMeshComponent.h"
#include "CastPresentation.h"
#include "StoryDirector.generated.h"

class ASkeletalMeshActor;
class AStaticMeshActor;
class UMaterialInstanceDynamic;
class ACineCameraActor;
class APointLight;
class UAnimSequence;
class USkeletalMesh;
class USoundBase;
class UTexture2D;
class UStaticMeshComponent;
class UMaterialParameterCollection;
class ANiagaraActor;
class UNiagaraComponent;
class SPrologueDialog;
class FJsonObject;
class FJsonValue;

// 一个出场人物（原版运行槽）
struct FStoryUnit
{
	TWeakObjectPtr<ASkeletalMeshActor> Actor;
	int32 Form = 0;
	FIntPoint Cell = FIntPoint::ZeroValue;
	FVector2D SubCellOffset = FVector2D::ZeroVector;
	int32 Facing = 0;				// 原版方向：0 下 / 1 左 / 2 上 / 3 右
	float Yaw = 0.f;				// 当前朝向（平滑转身）
	bool bRetired = false;
	bool bActed = false; // Original acted bit, delayed only by an owned map presentation.
	bool bMoving = false;			// 正在走一格
	FIntPoint MoveFrom = FIntPoint::ZeroValue;
	float MoveT = 0.f;				// 0–1
	int32 TilesLeft = 0;			// 这一段还要走几格
	float HopT = -1.f;				// 原地跳（anim 段 0x80）
	float EntryT = -1.f;			// 出场特效进度（0x300e1）
	float SpinT = -1.f;				// 地图死亡动作：原地越转越快、升起、缩没
	float BaseScale = 1.f;
	float HoverCm = 0.f;
	bool bFlyingJob = false;
	FVector PresentationOffset = FVector::ZeroVector;
	FVector TransientFxOffset = FVector::ZeroVector;
	FName PresentationFocusSocket = NAME_None;
	bool bFixedFacing = false, bPresentationHidden = false;
	float FixedYaw = 0.f;
	bool bWalkAnim = false;
	// Batch 205: 1-tick dual-sample continuous walk interpolation + Walk animation hysteresis
	bool bSmoothWalkActive = false;
	bool bSmoothWalkInitialized = false;
	FVector2D SmoothPrevGrid = FVector2D::ZeroVector;
	FVector2D SmoothCurrGrid = FVector2D::ZeroVector;
	FVector2D SmoothVisualGrid = FVector2D::ZeroVector;
	double SmoothSampleTimeSec = 0.0;
	float SmoothPeriodSec = 65536.f / 1193182.f;
	float WalkAnimGraceSec = 0.f;
	float LeanBase = 0.f, LeanNow = 0.f;	// 仰头角（cast.json lean / maps.json lean_deg）
	UAnimSequence* Idle = nullptr;
	UAnimSequence* Walk = nullptr;
	UAnimSequence* Cast = nullptr;	// cast：施法（通用动作 ACT06）
	TWeakObjectPtr<UStaticMeshComponent> Prop;
	FVector PropPos = FVector::ZeroVector;
	float PropPhase = 0.f;
	float PropSide = 0.f, PropFront = 0.f, PropHeight = 0.f;
	float PropBob = 0.f, PropBobHz = 0.f, PropLag = 5.f;
	float PropTiltBack = 0.f, PropTiltOut = 0.f, PropSway = 0.f;
};

// 对话框给 Slate 读的状态
struct FDialogView
{
	bool bOpen = false;
	bool bTop = false;
	FText Name;
	FText Text;
	bool bArrow = false;
	UTexture2D* Portrait = nullptr;
	float Fade = 1.f;				// 0 = 看得见，1 = 全黑
	float TitleAlpha = 0.f;
	FText Title;
	FText Menu;
	float White = 0.f;				// 全屏闪白（原版调色板 +63）
	UTexture2D* OvSky = nullptr;
	UTexture2D* OvCity = nullptr;
	UTexture2D* OvEnd = nullptr;
	UTexture2D* EpPortrait = nullptr;
	float OvSkyA = 0.f, OvCityA = 0.f, OvEndA = 0.f, OvSkyScale = 1.f, OvCityScale = 1.f, OvCityY = 0.f, OvEndScale = 1.035f;
	FText CenterText;
	float CenterA = 0.f;
	FText EpName, EpJob, EpBody;
	float EpA = 0.f;
	float EpDimA = 0.f;
	bool bEpFlush = false;
	UTexture2D* BeamTex = nullptr;
	float BeamA = 0.f;
};

/**
 * 序章导演：读 Content/Prologue/Data 下的 prologue_script.json（原版 B0 指令流整理）、maps.json（原版格 → 世界坐标、机位）、cast.json（形象 → Q 版资产、头像）。
 * 逐步执行：换图（OpenLevel，步号存在 GameInstance）、镜头格、剧情走位（每格 6 BIOS tick）、对白（逐字 1 tick、点击翻页）、音乐、淡入 / 走位渐黑、上场 / 带特效上场、撤下、转向。
 * 命令行：-PrologueStart=N 从第 N 步开始；-PrologueAuto=秒 自动翻页；-PrologueShots 每个对白框出截图；-PrologueQuit 演完退出；
 *   -PrologueRecord 每帧连对话框截图到 Saved/PrologueRecord（配 -BENCHMARK -FPS=30 固定步长，出审阅视频）
 */
UCLASS()
class AStoryDirector : public AActor
{
	GENERATED_BODY()
	friend class FBattlefieldEnemyDropSmoothnessPerfTest;
	friend class FBattlefieldDragonKnightRangeSmoothnessPerfTest;

public:
	AStoryDirector();
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void Tick(float DeltaSeconds) override;

	void Advance();
    bool bTactical=false;
    void StartTactical();
    void TacticalClick(FVector2D Screen);
    void TacticalKey(FKey Key,bool PlayInputCue=true);
    void TacticalMenuChoice(int32 Index,bool Confirm,bool PlayInputCue=true);
    const FSlateBrush* TerrainPreviewBrush()const;
    FVector2D TacticalUnitScreen(int32 Slot,bool Head=false)const;
    TSharedRef<FJsonObject> TacticalSpecialUnitsDiagnostics()const;
    TSharedRef<FJsonObject> TacticalActedDiagnostics()const;
    FVector2D TacticalGridScreen(float X,float Y);
    TSharedPtr<FJsonObject> TacticalState;
    TSharedPtr<FJsonObject> TreasureUiDiagnostics;
    TSharedPtr<FJsonObject> ItemFxUiDiagnostics;
    TSharedPtr<FJsonObject> LevelUpUiDiagnostics;
    TSet<int32> ItemFxActiveSlots;
    float TreasureFxAt=-1;
    FIntPoint TreasureFxCell=FIntPoint::ZeroValue;
    FString TacticalError;
    bool IsTacticalReady()const{return bTacticalReady;}
    bool IsFastBattleReturn()const{return bFastBattleReturn;}
    void SuspendForStreamedBattle();
    void ResumeFromStreamedBattle();
    bool IsSuspendedForStreamedBattle()const{return bSuspendedForBattle;}
    void AddGroundFx(FIntPoint Cell,FLinearColor Halo,FLinearColor Core);
    void PulseTacticalUnit(int32 Slot,FLinearColor Color);
    bool BeginLaserItemFx(int32 ActorSlot,const TArray<struct FLaserMapTargetSpec>& Targets);
    void UpdateLaserItemFx(float ElapsedSeconds);
    void EndLaserItemFx();
    void SetTacticalUnitLaserAim(int32 Slot,int32 RayDirIndex);
    void SetTacticalUnitTransientOffset(int32 Slot,const FVector& Offset);
    void ClearTacticalUnitLaserOverrides();
    void TriggerTacticalShake(float DurationSeconds,float AmplitudeCm);
    float GetLaserTargetImpactTime(int32 TargetSlot)const;
    float GetLaserFirstImpactTime()const;
    float GetLaserTotalDuration()const;
    TSharedPtr<FJsonObject> LaserMapVfxDiagnostics()const;
    void RefreshTacticalState();
    TSharedRef<FJsonObject> TacticalChestsDiagnostics()const;
    class UDragonMapSpellVfx* MapSpell()const{return MapSpellVfx;}
    void PrepareMapSpell();
    void PrepareTurnPoison();
    TSharedRef<FJsonObject> TurnPoisonViewDiagnostics()const;
    class UDragonMapSpellVfx* TurnPoisonEffect()const{return PoisonTickVfx;}
    bool TeleportReadyForRules()const;
    bool FinishTeleportPresentation();
    TSharedRef<FJsonObject> TeleportDiagnostics()const;
    bool bCastSkillsTab=false;
    bool bEndingMode=false;
    bool IsRitualActive()const{return RitualT>=0.f;}
    TSharedRef<FJsonObject> StoryFxDiagnostics()const;
    void BeginUnitDeath(int32 Slot,FStoryUnit& U);
    bool HasBlockingUnitDeath()const;
    bool HasActiveUnitDeath()const{return !UnitDeaths.IsEmpty();}
    TSharedRef<FJsonObject> UnitDeathDiagnostics()const;
    void PrewarmGroundGrid(int32 Width,int32 Height);
    int64 GetGroundLineTraceCount()const{return GroundLineTraceCount;}
    int64 GetSelectionSceneProxyRebuildCount()const{return SelectionSceneProxyRebuildCount;}
    int64 GetSelectionSection0UpdateCount()const{return SelectionSection0UpdateCount;}
    int64 GetSelectionSection1UpdateCount()const{return SelectionSection1UpdateCount;}
    int64 GetUnitDeathRuntimeSpawnCount()const{return UnitDeathRuntimeSpawnCount;}
    void ResetSmoothnessPerfCounters()
    {
        GroundLineTraceCount=0;
        SelectionSceneProxyRebuildCount=0;
        SelectionSection0UpdateCount=0;
        SelectionSection1UpdateCount=0;
        UnitDeathRuntimeSpawnCount=0;
    }
    void ForceUpdateMapSelectionForTest(){UpdateMapSelection();}
    void ForceInitMapSelectionForTest(){if(!SelectionMesh)InitMapSelection();}
    void ClearAuthoredCellZForFallbackTest()
    {
        CellZ.Reset();CursorZ.Reset();GroundCache.Reset();
        FlatGroundZ.Reset();FlatGroundWidth=FlatGroundHeight=0;
        FlatCursorZ.Reset();FlatCursorWidth=FlatCursorHeight=0;
        SelectionSec0Key=FSelectionRangeCacheKey{};
    }
    float GetGroundZForTest(int32 GX,int32 GY){return GroundZ(GX,GY);}
    float GetCursorGroundZForTest(int32 GX,int32 GY){return CursorGroundZ(GX,GY);}
    int32 GetSelectionSec0ActiveQuadsForTest()const{return SelectionSec0ActiveQuads;}
    int32 GetSelectionSec1ActiveQuadsForTest()const{return SelectionSec1ActiveQuads;}
    const TArray<FVector>& GetSelectionSec0VerticesForTest()const{return Sec0Vertices;}
    const TArray<FVector>& GetSelectionSec1VerticesForTest()const{return Sec1Vertices;}
    const TArray<FLinearColor>& GetSelectionSec0ColorsForTest()const{return Sec0Colors;}
    const TArray<FLinearColor>& GetSelectionSec1ColorsForTest()const{return Sec1Colors;}
    bool IsSnowGroundUiForTest()const{return bSnowGroundUi;}
    int32 GetSelectionTranslucentSortPriorityForTest()const;
	void CleanupStoryActorsForTest(){CleanupStoryActors();}
	static FVector2D ComputeTacticalAiCameraCell(FVector2D ActorGrid,int32 MapWidth,int32 MapHeight);
	static void PushUnitSmoothWalkSample(FStoryUnit& U, const FVector2D& GoalGrid, double NowSec);
	static void SnapUnitSmoothWalk(FStoryUnit& U, const FVector2D& Grid, double NowSec);
	static void AdvanceUnitSmoothWalk(FStoryUnit& U, double NowSec, float Dt);
	TSharedRef<FJsonObject> AiCameraTrackDiagnostics()const;
	void SetFast(bool bOn) { bFast = bOn; }
	const FDialogView& GetView() const { return View; }
	UTexture2D* UiTex(int32 Index) const { return UiTextures.IsValidIndex(Index) ? UiTextures[Index].Get() : nullptr; }	// 0 面板（头像在左）/ 1 面板（头像在右）/ 2 翻页菱形 / 3 章节标题底带

private:
    UPROPERTY() TObjectPtr<class UDragonMapSpellVfx> MapSpellVfx;
    UPROPERTY() TObjectPtr<class UDragonMapSpellVfx> PoisonTickVfx;
    UPROPERTY() TObjectPtr<class UDragonTeleportVfx> TeleportVfx;
    UPROPERTY() TObjectPtr<class UDragonLaserMapVfx> LaserMapVfx;
    struct FLaserAimBackup
    {
        int32 UnitIndex = INDEX_NONE;
        bool bPrevFixedFacing = false;
        float PrevFixedYaw = 0.f;
    };
    TArray<FLaserAimBackup> LaserAimBackups;
    FVector TeleportGoals[2],TeleportGoal=FVector::ZeroVector;
    bool bTeleportView=false;
    TSharedPtr<FJsonObject> LastTeleportDiagnostics;
    void UpdateTeleportCamera();
    void AdvanceTeleportPresentation(float Dt);
    TArray<TArray<int32>> PoisonPages;
    TArray<FVector> PoisonPageGoals;
    TSet<int32> PoisonCompletedHidden;
    int64 PoisonViewSerial=-1;
    int32 PoisonPageIndex=0;
    bool bPoisonPageWaitingDeaths=false;
    void UpdateTurnPoisonCamera();
    void UpdateMapCastCamera();
    bool bMapCastView=false;
    FVector MapCastGoal=FVector::ZeroVector;
    TArray<TArray<int32>> MapCastPages;
    TArray<FVector> MapCastPageGoals;
    bool TurnPoisonCameraReady()const;
    void FinishTurnPoisonPage();
    UPROPERTY() TObjectPtr<class UProceduralMeshComponent> SelectionMesh;
    UPROPERTY() TObjectPtr<class USceneCaptureComponent2D> TerrainCapture;
    UPROPERTY() TObjectPtr<class UTextureRenderTarget2D> TerrainTarget;
    FSlateBrush TerrainBrush;
    FIntPoint LastTerrainCell=FIntPoint(-1,-1);
    float TerrainCaptureClock=0;
    struct FSelectionRangeCacheKey
    {
        TArray<FIntPoint> SortedCells;
        bool bAiming=false;
        bool bPreview=false;
        bool bFriendly=false;
        bool bSnow=false;
        FIntPoint ViewportSize=FIntPoint::ZeroValue;
        FVector CamLoc=FVector::ZeroVector;
        FRotator CamRot=FRotator::ZeroRotator;
        float CamFov=0.f;
        bool bValid=false;
    };
    FSelectionRangeCacheKey SelectionSec0Key;
    int32 SelectionSec0AllocatedQuads=0;
    int32 SelectionSec0ActiveQuads=0;
    int32 SelectionSec1AllocatedQuads=0;
    int32 SelectionSec1ActiveQuads=0;
    TArray<FVector> Sec0Vertices,Sec0Normals,Sec1Vertices,Sec1Normals;
    TArray<int32> Sec0Triangles,Sec1Triangles;
    TArray<FVector2D> Sec0UV,Sec1UV;
    TArray<FLinearColor> Sec0Colors,Sec1Colors;
    TArray<FProcMeshTangent> Sec0Tangents,Sec1Tangents;
    int64 GroundLineTraceCount=0;
    int64 SelectionSceneProxyRebuildCount=0;
    int64 SelectionSection0UpdateCount=0;
    int64 SelectionSection1UpdateCount=0;
    int64 UnitDeathRuntimeSpawnCount=0;
    void InitMapSelection();
    void UpdateMapSelection();
    void UpdateTerrainPreview(float Dt);
	enum class EPhase : uint8 { Run, Drama, Dialogue, Wait, Fade, Loading, Done, Caption, Ritual, Center, Epilogue, StoryEnd };

	void CleanupStoryActors();
	void BuildEndingSteps();
	int32 FindSilvaUnitIndex() const;
	float TheEndHold = 0.f;
	bool bTheEndFadingOut = false;

	// 后期剧情特效与结局。StoryFx.cpp
	float ShakeLeft = 0.f, ShakeAmp = 0.f, ShakeClock = 0.f;
	float WhiteFrom = 0.f, WhiteTo = 0.f, WhiteT = 0.f, WhiteDur = 0.f;
	float CamPanRate = 0.f;
	float CamDrift = 0.f;
	struct FBeamFx
	{
		TWeakObjectPtr<AStaticMeshActor> Column, Ring;
		TWeakObjectPtr<APointLight> Light;
		UMaterialInstanceDynamic* ColumnMid = nullptr;
		UMaterialInstanceDynamic* RingMid = nullptr;
		FVector Foot = FVector::ZeroVector;
		float T = -1.f, Dur = 0.f, R0 = 0.f, R1 = 0.f, Height = 0.f, Gain = 1.f;
		float FlashFrom = -1.f;
		int32 TeleportSlot = -1;
		bool bTeleportIn = false;
		bool bWhiteEnd = false;
		float WidePx = 0.f;
		bool bWideReady = false;
		bool bKeepWhite = false;
	};
	FBeamFx Beam;
	float BlinkLeft = 0.f, BlinkClock = 0.f;
	int32 BlinkSlot = -1;
	void StartBeam(const FVector& Foot, float R0, float R1, float Dur, float FlashFrom, float Gain, const FLinearColor& Color, int32 TeleportSlot);
	void UpdateFx(float Dt);
	void BuildWideBeam();
	struct FOvFade { float* Value = nullptr; float From = 0.f, To = 0.f, T = 0.f, Dur = 0.f; };
	TArray<FOvFade> OvFades;
	void OvFadeTo(float& Value, float To, float Sec);
	float SkyDrift = 0.f;
	float CaptionT = 0.f, CaptionDur = 1.f;
	float CenterT = 0.f, CenterDur = 0.f, CenterIn = 0.f, CenterOut = 0.f;
	FString EpFull;
	TArray<FString> EpPages;
	int32 EpPage = 0;
	float EpT = 0.f, EpSec = 0.f;
	void StartEpilogue(const TSharedPtr<FJsonObject>& S);
	void UpdateEpilogue(float Dt);
	UTexture2D* LoadUi(const FString& Name);
	void EndBeam();
	FVector UnitFoot(int32 Slot);

	// 天空之钥（0x21A7E）。SkyKeyRitual.cpp
	struct FKeyGem
	{
		TWeakObjectPtr<AStaticMeshActor> OnKey, Loose;
		TWeakObjectPtr<APointLight> Light;
		FVector Local = FVector::ZeroVector;
		float Angle = 0.f;
		bool bShown = false, bLanded = false;
	};
	TArray<FKeyGem> KeyGems;
	TArray<TWeakObjectPtr<AStaticMeshActor>> KeySmall;
	TWeakObjectPtr<AStaticMeshActor> KeyGold, KeyBlack;
	TArray<TWeakObjectPtr<APointLight>> KeyStudio, CircleLamps;
	TWeakObjectPtr<APointLight> KeyGlow;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> CircleMid;
	float RitualT = -1.f, KeyFloatT = -1.f, KeyHideT = -1.f;
	int32 RitualStage = 0, CastCount = 0;
	float CastEnd = -1.f;
	bool bCamOverride = false;
	FVector CamOvLoc = FVector::ZeroVector;
	FRotator CamOvRot = FRotator::ZeroRotator;
	float CamOvFov = 42.f;
	void PrepareKey();
	void StartRitual();
	void UpdateRitual(float Dt);
	void UpdateKeyFloat(float Dt);
	void PlaceKeyFacingCamera(const FVector& P, float Scale, float SwayDeg);
	void PlayCast();
	void SetCircleGlow(float K);
	void SetKeyVisible(bool bVisible);

	// 战术地图内原版剧情（Ch01..Ch30）实时同步跟踪
	bool bLastStoryActive = false;
	bool bStoryRitualTriggered = false;
	bool bLastStoryBeam = false;
	bool bLastStoryShake = false;
	bool bLastStoryTeleport = false;
	FIntPoint LastStoryTelOrigin = FIntPoint(-1, -1);
	FIntPoint LastStoryTelDest = FIntPoint(-1, -1);
	int32 LastStoryTelSlot = -1;
	int32 LastStoryMusicSpan = -999;
	FVector2D PrevStoryCamCell = FVector2D(-999.f, -999.f);
	float TacticalWarmFade = 1.f;
	TSet<int32> StoryTriggeredEntries;
	TSet<int32> StoryTriggeredSpins;
    struct FUnitDeathFx
    {
        int32 Slot=-1;
        FVector GroundPos=FVector::ZeroVector;
        float Elapsed=0.f;
        double LastStarSz=0.0;
        double LastGlowSz=0.0;
        TWeakObjectPtr<AStaticMeshActor> StarQuad;
        TWeakObjectPtr<AStaticMeshActor> GlowQuad;
        TWeakObjectPtr<ANiagaraActor> EmberActor;
        TWeakObjectPtr<UNiagaraComponent> EmberComp;
        TWeakObjectPtr<APointLight> FlashLight;
        bool bEmberActivated=false;
    };
    TArray<FUnitDeathFx> UnitDeaths;
    TArray<FUnitDeathFx> PooledUnitDeaths;
    FUnitDeathFx CreateUnitDeathFxActors();
    void ResetAndPoolUnitDeathFx(FUnitDeathFx& Fx);
    TSet<int32> PreviouslyAliveSlots;
    TSet<int32> PoisonTriggeredDeaths;
    int32 TotalUnitDeathsStarted=0;
    int32 TotalUnitDeathsCompleted=0;
    TArray<int32> UnitDeathHistorySlots;
    bool bUnitDeathAssetsReady=false;
#if WITH_EDITOR
    TSet<TObjectPtr<UMaterialInterface>> RequestedDeathShaders;
#endif
    bool WarmUnitDeathAssets();
    void UpdateUnitDeaths(float Dt);
    void CleanupUnitDeaths();

	// 数据
	TSharedPtr<FJsonObject> Script, Maps, CastData;
    TSharedPtr<FJsonObject> TacticalMap;
    int32 TacticalWarmFrames=0;
    bool bTacticalReady=false;
    bool bTacticalRosterReady=false;
    int32 TacticalStreamingReadyFrames=0;
    // CC rigid foliage shadows need one uncached render after textures finish streaming.
    // Preserve a deliberately disabled cache and restore it if travel interrupts warm-up.
    int32 TacticalShadowCacheOriginal=-1;
    struct FMapClock
    {
        TObjectPtr<UMaterialParameterCollection> Collection;
        FName Parameter;
        float Fps = 24.f;
        float Offset = 48.f;
        double AccumulatedFrames = 0.0;
        bool bInitialized = false;
    };
    TArray<FMapClock> MapClocks;
    int32 StoryBackgroundScrollSpeed = 1;
    float MapClockSpeedScale = 1.f;
    float FlightTurbulenceClock = 0.f;
    float FlightTurbulenceAmp = 0.f;
	TArray<TSharedPtr<FJsonValue>> Steps;
	bool LoadData();
	TSharedPtr<FJsonObject> StepObj(int32 Index) const;

	// 地图
	int32 MapId = -1;
	FVector2D Origin = FVector2D::ZeroVector, AxisGX = FVector2D(100, 0), AxisGY = FVector2D(0, 100);
	float CamPitch = 55.f, CamFov = 42.f, CamDist = 1850.f, CamZ = 20.f, UnitScale = 1.f, YawOffset = 0.f;
	TArray<FString> GroundMatch;
	TMap<FIntPoint, float> GroundCache;
	int32 FlatGroundWidth = 0, FlatGroundHeight = 0;
	TArray<float> FlatGroundZ;
	int32 FlatCursorWidth = 0, FlatCursorHeight = 0;
	TArray<float> FlatCursorZ;
	TMap<FIntPoint, FVector> ParsedCellOffsets;
	TArray<TArray<float>> CellZ;		// maps.json cell_z：逐格地面高（厘米，行 = gy）
	TArray<TArray<float>> CursorZ;		// tactical-registry cursor_z：逐格光标/水面/桥面视觉表面高（厘米，行 = gy）
	bool bCamFollowGround = false;	// maps.json cam_follow_ground：镜头目标跟地面高（有台阶的图）
	bool bSnowGroundUi = false;		// tactical-registry ground_ui_theme == "snow"（第 16 / 17 章雪地高对比度地面 UI）
	TArray<TSharedPtr<FJsonValue>> Roster;
	int32 CurrentMapIdForLevel() const;
	void SetupMap(const TSharedPtr<FJsonObject>& Step);
	FVector CellToWorld(float GX, float GY) const;
	float GroundZ(int32 GX, int32 GY);
	float CursorGroundZ(int32 GX, int32 GY);
	float DirYaw(int32 Dir) const;

	// 人物
	TArray<FStoryUnit> Units;
	int32 SpawnUnit(int32 Form, int32 GX, int32 GY, bool bEntryFx);
	TMap<int32, float> LeanDegBySlot;				// maps.json lean_deg：按单位改仰头角度（身后贴着王座靠背 / 墙的人抬少一点）
	void SpawnGroup(int32 Group, bool bEntryFx);
	void PrestreamRoster();
	void UpdateUnits(float Dt);
	void PlaceUnit(FStoryUnit& U, float Dt);
	void SetWalk(FStoryUnit& U, bool bWalk);

	// 剧情走位
	TArray<TSharedPtr<FJsonValue>> DramaMoves;
	int32 DramaIndex = 0;
	float DramaHold = 0.f;
	bool bDramaFade = false;
	int32 FollowSlot = -1;
	void StartDramaSegment();
	bool DramaBusy() const;

	// 镜头
	TWeakObjectPtr<ACineCameraActor> Cam;
	FVector2D CamCell = FVector2D::ZeroVector;		// 原版镜头左上角格
	int32 CamCenterSlot = -1;						// maps.json cam_center：画面中心一直跟着这个单位（16:9 照原版镜头格拍不到王座上的国王）
	int32 CamCenterUntil = -1;						// 跟到第几步为止（不含）
	TArray<int32> CamCenterHide;					// 跟随期间藏起来的单位（原版镜头格照不到、画面中心跟人后会入画的）
	FVector CamTarget = FVector::ZeroVector;
	bool bCamSnap = true;
	bool bAiCamTracking = false;
	int32 AiCamTrackedSlot = -1;
	FVector2D AiCamTrackedCell = FVector2D::ZeroVector;
	void UpdateCamera(float Dt);

	// 对白
	TArray<TSharedPtr<FJsonValue>> Segments;
	int32 SegIndex = 0, PageIndex = 0, Shown = 0, PageGlyphs = 0;
	int32 LastBuiltDialogueShown = -1, LastBuiltDialoguePage = -1, LastBuiltDialogueSeg = -1;
	FString PageText;
	float TypeTimer = 0.f, BlinkTimer = 2.f, BlinkHold = 0.f, AutoTimer = 0.f;
	int32 PortraitId = -1;
	bool bShotTaken = false;
	void OpenSegment();
	void OpenPage();
	void UpdateDialogue(float Dt);
	UTexture2D* PortraitTex(int32 Id, bool bFacingLeft, int32 Frame);

	// 声音
	UPROPERTY() TObjectPtr<USoundBase> EntrySound;
	void PlayMusic(int32 Span);

	// 推进
	EPhase Phase = EPhase::Run;
	int32 Step = 0;
	float WaitLeft = 0.f, FadeGoal = 0.f, FadeSpeed = 8.f;
	bool bFast = false, bQuitAtEnd = false, bShots = false, bRecord = false;
	FString PinCam;					// -PrologueCam / 巡视
	TArray<FString> Tour;
	int32 TourIdx = -1;
	float TourT = 0.f, TourWait = 2.5f;
	bool bTourShot = false;
	int32 VsmRebuild = 0;				// 换图流送完：2 = 关虚拟阴影缓存一帧，1 = 开回来
	int32 PrestreamWait = 0;			// 换图后黑屏里还要渲几帧才等流送（load_map 设，Fade 阶段倒数）
	bool bPerf = false;				// -ProloguePerf
	int32 PerfLastStep = -1;
	int32 StopStep = -1;				// -PrologueStop=N
	float StopTimer = -1.f;			// 停下后截图 / 退出的倒计时
	int32 RecordFrame = 0;
	TArray<FString> SoundLog;			// 录制模式：每个声音在第几帧响（编码时按帧混音）
	void LogSound(const FString& Key);
	float AutoDelay = -1.f;
	FDialogView View;
	void RunSteps();
	void ExecuteStep(const TSharedPtr<FJsonObject>& S);
	void Shot(const FString& Name);

	UPROPERTY() TArray<TObjectPtr<UObject>> Keep;		// 防 GC：贴图 / 网格 / 动画
	UPROPERTY() TObjectPtr<UMaterialParameterCollection> OccMpc;
	TArray<FLinearColor> CachedOccValues;
	UPROPERTY() TObjectPtr<UMaterialInterface> PhaseMosaicMaterial;
	UPROPERTY() TObjectPtr<USoundBase> CachedStoryBeamSfx;
	UPROPERTY() TObjectPtr<USoundBase> CachedStoryTeleportSfx;
	TArray<TWeakObjectPtr<APointLight>> PooledEntryLights;
	APointLight* AcquireEntryFlashLight(const FVector& Location);
	float BattleOutFade = 0.f;
	UPROPERTY() TObjectPtr<UMaterialParameterCollection> TimeMpc;
	FName TimeParam;
	float TimeFps = 30.f, TimeOffset = 0.f;
	UPROPERTY() TArray<TObjectPtr<UTexture2D>> UiTextures;
	TMap<FString, UTexture2D*> PortraitCache;
	TSharedPtr<SPrologueDialog> Dialog;
	struct FFlash { TWeakObjectPtr<APointLight> Light; float Age = 0.f; };
	TArray<FFlash> Flashes;
    void TickTactical(float Dt);
    void InitTacticalHud();
    TMap<int32,int32> TacticalSlots;
    float TacticalClock=0;
    int32 TacticalLastMenuPage=-1;
    TSharedPtr<class SWidget> TacticalHud;
    TSharedPtr<class SWidget> TacticalHudFocusTarget;
    bool bSuspendedForBattle=false;
    bool bFastBattleReturn=false;
    struct FGroundFxEvent
    {
        FIntPoint Cell=FIntPoint::ZeroValue;
        FLinearColor Halo=FLinearColor::White;
        FLinearColor Core=FLinearColor::White;
        float StartAt=-1.f;
    };
    TArray<FGroundFxEvent> GroundFxEvents;
    struct FTacticalChestBinding
    {
        TWeakObjectPtr<UStaticMeshComponent> Component;
        TWeakObjectPtr<AActor> SpawnedProxy;
        TObjectPtr<UStaticMesh> ClosedMesh;
        TObjectPtr<UStaticMesh> OpenMesh;
        TObjectPtr<UMaterialInterface> SavedMat0;
        FIntPoint Cell=FIntPoint(-1,-1);
        int32 Plane=-1;
        bool bOpened=false;
        FString Variant;
    };
    TArray<FTacticalChestBinding> TacticalChests;
    struct FCh25SwordLightBinding
    {
        TWeakObjectPtr<class UPointLightComponent> Light;
        float InitialIntensity=0.f;
    };
    TArray<TWeakObjectPtr<UStaticMeshComponent>> Ch25DragonSwordMeshes;
    TArray<FCh25SwordLightBinding> Ch25DragonSwordLights;
    bool bCh25DragonSwordHidden=false;
    void BindTacticalChests();
    void UpdateTacticalChests();
};
