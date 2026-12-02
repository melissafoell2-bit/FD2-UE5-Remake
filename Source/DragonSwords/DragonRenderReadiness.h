#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RenderCommandFence.h"
#include "DragonRenderReadiness.generated.h"

// A zero observed before registration, or a single quiet frame, is not readiness.
// Elapsed wall time is diagnostic only: it never advances gameplay on a timeout.
struct FDragonRenderGateState
{
    int32 Frames=0,QuietFrames=0,PeakPSOs=0;
    bool bReady=false;
    bool Observe(bool DependenciesReady,int32 PSOs,int32 ShaderJobs,int32 AssetJobs,int32 Streaming,bool FenceComplete)
    {
        ++Frames;PeakPSOs=FMath::Max(PeakPSOs,PSOs);
        const bool Quiet=DependenciesReady&&PSOs==0&&ShaderJobs==0&&AssetJobs==0&&Streaming==0&&FenceComplete;
        QuietFrames=Quiet?QuietFrames+1:0;
        bReady=Frames>=12&&QuietFrames>=3;
        return bReady;
    }
    bool ObserveWarmReentry(bool DependenciesReady,int32 PSOs,int32 ShaderJobs,int32 AssetJobs,bool FenceComplete,int32 Streaming=0)
    {
        ++Frames;PeakPSOs=FMath::Max(PeakPSOs,PSOs);
        const bool Quiet=DependenciesReady&&PSOs==0&&ShaderJobs==0&&AssetJobs==0&&Streaming==0&&FenceComplete;
        QuietFrames=Quiet?QuietFrames+1:0;
        // Must exceed UE's r.Streaming.FramesForFullUpdate=5 round-robin scan window so IoStore Mip
        // demands on newly registered primitives are always discovered and drained before readiness.
        bReady=Frames>=6&&QuietFrames>=6;
        return bReady;
    }
};

// Shared by title, chapter, battle and skill presentation. Asset lifetime stays
// in DragonResidencySubsystem; this subsystem never holds actors across travel.
UCLASS()
class UDragonRenderReadiness : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Initialize(FSubsystemCollectionBase& Collection) override;
    virtual void Deinitialize() override;
    void NotifyChapterChanged(int32 Chapter);
    bool IsScopeWarmInChapter(FName Scope)const{return WarmedChapterScopes.Contains(Scope);}
    void Begin(FName Scope);
    bool Update(FName Scope,bool DependenciesReady=true);
    void Release(FName Scope);
    bool IsReady(FName Scope)const;
    FString StatusText(FName Scope)const;
    TSharedRef<FJsonObject> Diagnostics()const;
private:
    struct FGate
    {
        FDragonRenderGateState State;
        TUniquePtr<FRenderCommandFence> Fence;
        double Started=0,CompletedAt=0;
        int32 PSOs=0,ShaderJobs=0,AssetJobs=0,Streaming=0;
        bool bDependenciesReady=false,bWarnedSlow=false,bWarmReentry=false,bForcedStreamInitial=false,bForcedStreamPostView=false;
    };
    int32 ActiveChapter=-1;
    TSet<FName> WarmedChapterScopes;
    TMap<FName,TSharedPtr<FGate>> Gates;
    void UpdateBatchMode();
};
