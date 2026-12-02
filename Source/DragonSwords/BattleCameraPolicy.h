#pragma once
#include "CoreMinimal.h"

enum class EDragonCameraGroup : uint8 { Still, Push, Orbit, Windup, Follow };
struct FDragonCameraMove
{
    int32 Form=0, Spell=-1, Chapter=1;
    bool bEnemyActing=false, bMap=false, bBoss=false, bWindup=false, bTravel=false;
    float Start=0, Release=1, FirstHit=1.5, LastHit=2, End=4;
    FVector Friendly=FVector(-100,0,90),Enemy=FVector(220,0,90);
    TArray<FVector2D> Pauses;
};
struct FDragonCameraBase
{
    FVector Location=FVector(60,960,195);
    FRotator Rotation=FRotator(-4.8,-90,0);
    float Focal=31,SensorWidth=36;
};
struct FDragonCameraPose
{
    FVector Location;
    FRotator Rotation;
    float Focal=31;
};
// Only presentation randomness lives here. Never consumes fd2::Game's rule RNG.
class FDragonBattleCameraPolicy
{
public:
    bool Load(const FString& DataRoot,FString& Error);
    bool IsLoaded() const { return Rules.IsValid() && Caps.IsValid(); }
    void SetSeed(int32 Seed) { Random.Initialize(Seed);Previous=EDragonCameraGroup::Still; }
    EDragonCameraGroup Select(const FDragonCameraMove& Move);
    TArray<float> Weights(const FDragonCameraMove& Move) const;
    FDragonCameraPose Evaluate(EDragonCameraGroup Group,const FDragonCameraMove& Move,const FDragonCameraBase& Base,float Time) const;
    static float CameraTime(float Time,const TArray<FVector2D>& Pauses);
    static bool IsBossForm(int32 Form);
    bool IsChapterBoss(int32 Chapter,int32 Camp,int32 RosterRecord,int32 Form) const;
    bool IsStaticCameraChapter(int32 Chapter) const;
    static float ScreenX(const FVector& Point,const FDragonCameraPose& Pose,float SensorWidth);
    // Minimal horizontal truck/backward dolly for authored knockback.
    // Root-centre reserve includes the broad Saka axe at the retreat extreme;
    // 10% kept the torso visible but clipped the outward-facing blade.
    // Preserves the selected camera group's rotation, focal length and height.
    static bool KeepCombatantsInFrame(FDragonCameraPose& Pose,const FDragonCameraMove& Move,float SensorWidth,float Margin=.15f);
    static float ScreenY(const FVector& Point,const FDragonCameraPose& Pose,float SensorHeight);
    // Analytic vertical truck / minimal backward dolly for full poses.
    // No zoom, angle or RNG change; tactical cameras are always excluded.
    static bool KeepPoseInFrame(FDragonCameraPose& Pose,const FDragonCameraMove& Move,const TArray<FVector>& Points,float SensorWidth,float SensorHeight,float Margin=.08f,float TopMargin=-1,float BottomMargin=-1,float RootMargin=.15f);
    // Resolves CC event R (Release) and bWindup for physical attacks:
    // non-stationary runners sprint out of Home immediately (bWindup=false);
    // stationary attacks charge at Home until FirstContact-3/24 or LeaveHomeTime.
    static void ResolvePhysicalTiming(bool bStationary,double Approach,double FirstContact,double LeaveHomeTime,float& OutRelease,bool& OutWindup);
    // Post-Evaluate viewport guard for dynamic camera groups (A/B/C/E) and spell
    // focal pulses: keeps active live combatants within CC's 5% edge reserve
    // (actor-only during Group C windup per cam_groups.py:157) and posed bodies
    // within 3% of viewport borders while preserving focal length and angles.
    static bool ClampDynamicPose(FDragonCameraPose& Pose,EDragonCameraGroup Group,const FDragonCameraMove& Move,float RawTime,const FVector& LiveFriendly,const FVector& LiveEnemy,const TArray<FVector>& ActingPosePoints,const TArray<FVector>& AllPosePoints,float SensorWidth,float SensorHeight,float StageRootMargin=.15f,float StageBodyMarginX=.08f);
    static const TCHAR* Name(EDragonCameraGroup Group);
private:
    FRandomStream Random{0x464432};
    EDragonCameraGroup Previous=EDragonCameraGroup::Still;
    TSharedPtr<class FJsonObject> Rules,Caps,Bosses;
    float Cap(int32 Chapter,const FString& Key) const;
};
