#include "DragonRenderReadiness.h"
#include "DragonGameInstance.h"
#include "AssetCompilingManager.h"
#include "ContentStreaming.h"
#include "DynamicRHI.h"
#include "HAL/IConsoleManager.h"
#include "PipelineStateCache.h"
#include "RHI.h"
#include "ShaderCompiler.h"
#include "ShaderPipelineCache.h"
#include "PSOPrecache.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Dom/JsonObject.h"

namespace
{
bool IsChapterReusableScope(FName Scope)
{
    return Scope==TEXT("Battle") || Scope==TEXT("Tactical");
}
}

void UDragonRenderReadiness::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);
    FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Background);
}
void UDragonRenderReadiness::NotifyChapterChanged(int32 Chapter)
{
    if(ActiveChapter!=Chapter)
    {
        ActiveChapter=Chapter;
        WarmedChapterScopes.Empty();
    }
}
void UDragonRenderReadiness::Begin(FName Scope)
{
    auto Gate=MakeShared<FGate>();
    Gate->Started=FPlatformTime::Seconds();
    Gate->bWarmReentry=IsChapterReusableScope(Scope)&&WarmedChapterScopes.Contains(Scope);
    Gates.Add(Scope,Gate);
    UpdateBatchMode();
}
bool UDragonRenderReadiness::Update(FName Scope,bool DependenciesReady)
{
    if(!Gates.Contains(Scope))Begin(Scope);
    auto& G=*Gates[Scope];if(G.State.bReady)return true;
    G.bDependenciesReady=DependenciesReady;
    G.PSOs=int32(FShaderPipelineCache::NumPrecompilesRemaining());
    G.ShaderJobs=GShaderCompilingManager?GShaderCompilingManager->GetNumRemainingJobs():0;
    // Shader jobs can be finished while game-thread shader maps / mesh builds
    // are still pending. Both queues are needed for the uncooked review client.
    G.AssetJobs=FAssetCompilingManager::Get().GetNumRemainingAssets();
    if(DependenciesReady&&!IStreamingManager::HasShutdown())
    {
        // Force unthrottled full-primitive UV mip evaluation (bypassing r.Streaming.FramesForFullUpdate=5)
        // both immediately and after RenderThread registers the new camera's FStreamingViewInfo.
        IStreamingManager::Get().UpdateResourceStreaming(0.0f,/*bProcessEverything=*/true);
        const int32 WantingBeforeForce=IStreamingManager::Get().GetNumWantingResources();
        const float StreamBudget=G.bWarmReentry?0.03f:0.08f;
        if(!G.bForcedStreamInitial)
        {
            G.bForcedStreamInitial=true;
            if(WantingBeforeForce>0)
            {
                IStreamingManager::Get().StreamAllResources(StreamBudget);
                IStreamingManager::Get().UpdateResourceStreaming(0.0f,/*bProcessEverything=*/true);
            }
        }
        else if(G.State.Frames>=2&&!G.bForcedStreamPostView)
        {
            G.bForcedStreamPostView=true;
            if(WantingBeforeForce>0)
            {
                IStreamingManager::Get().StreamAllResources(StreamBudget);
                IStreamingManager::Get().UpdateResourceStreaming(0.0f,/*bProcessEverything=*/true);
            }
        }
    }
    G.Streaming=IStreamingManager::Get().GetNumWantingResources();

    // Same-chapter return trips keep PSOs warmed and require >=6 quiet frames (exceeding
    // r.Streaming.FramesForFullUpdate=5) with G.Streaming==0 after unthrottled streaming updates,
    // eliminating 64x64 mip-tail background stone walls in standalone IoStore builds.
    const bool CoreCompileDone=DependenciesReady&&G.PSOs==0&&G.ShaderJobs==0&&G.AssetJobs==0;
    const bool Empty=CoreCompileDone&&G.Streaming==0;
    if(!Empty)G.Fence.Reset();
    else if(!G.Fence)
    {
        G.Fence=MakeUnique<FRenderCommandFence>();G.Fence->BeginFence();
    }
    const bool bFenceDone=G.Fence&&G.Fence->IsFenceComplete();
    const bool Ready=G.bWarmReentry
        ? G.State.ObserveWarmReentry(DependenciesReady,G.PSOs,G.ShaderJobs,G.AssetJobs,bFenceDone,G.Streaming)
        : G.State.Observe(DependenciesReady,G.PSOs,G.ShaderJobs,G.AssetJobs,G.Streaming,bFenceDone);
    if(Ready)
    {
        if(IsChapterReusableScope(Scope))WarmedChapterScopes.Add(Scope);
        G.CompletedAt=FPlatformTime::Seconds();UpdateBatchMode();
        if(auto* GI=Cast<UDragonGameInstance>(GetGameInstance()))
        {
            GI->NotifyRenderReadinessComplete(Scope);
        }
        UE_LOG(LogTemp,Display,TEXT("RenderReady %s (warm=%d): %.3fs, peak PSOs %d, %d frames; editor=%d component-precache=%d"),
            *Scope.ToString(),int32(G.bWarmReentry),G.CompletedAt-G.Started,G.State.PeakPSOs,G.State.Frames,int32(GIsEditor),int32(IsComponentPSOPrecachingEnabled()));
    }
    else if(!G.bWarnedSlow&&FPlatformTime::Seconds()-G.Started>30)
    {
        G.bWarnedSlow=true;
        UE_LOG(LogTemp,Warning,TEXT("RenderReady %s still waiting: PSOs=%d shaders=%d assets=%d streaming=%d dependencies=%d; no timeout bypass"),
            *Scope.ToString(),G.PSOs,G.ShaderJobs,G.AssetJobs,G.Streaming,int32(DependenciesReady));
    }
    return Ready;
}
void UDragonRenderReadiness::UpdateBatchMode()
{
    bool Active=false;for(const auto& P:Gates)Active|=!P.Value->State.bReady;
    FShaderPipelineCache::SetBatchMode(Active?FShaderPipelineCache::BatchMode::Fast:FShaderPipelineCache::BatchMode::Background);
    if(Active)FShaderPipelineCache::ResumeBatching();
}
void UDragonRenderReadiness::Release(FName Scope){Gates.Remove(Scope);UpdateBatchMode();}
void UDragonRenderReadiness::Deinitialize(){Gates.Empty();WarmedChapterScopes.Empty();ActiveChapter=-1;UpdateBatchMode();Super::Deinitialize();}
bool UDragonRenderReadiness::IsReady(FName Scope)const
{const auto* G=Gates.Find(Scope);return G&&(*G)->State.bReady;}
FString UDragonRenderReadiness::StatusText(FName Scope)const
{
    const auto* Found=Gates.Find(Scope);if(!Found)return TEXT("正在準備畫面……");const auto& G=**Found;
    if(G.State.bReady)return {};
    if(G.PSOs>0||G.ShaderJobs>0||G.AssetJobs>0)return TEXT("正在準備畫面，請稍候……");
    if(!G.bDependenciesReady||G.Streaming>0)return TEXT("正在載入……");
    return TEXT("正在準備畫面……");
}
TSharedRef<FJsonObject> UDragonRenderReadiness::Diagnostics()const
{
    auto Root=MakeShared<FJsonObject>();auto Scopes=MakeShared<FJsonObject>();
    Root->SetStringField(TEXT("adapter"),GRHIAdapterName);
    Root->SetStringField(TEXT("rhi"),GDynamicRHI?GDynamicRHI->GetName():TEXT("None"));
    Root->SetStringField(TEXT("shader_platform"),FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform).ToString());
    Root->SetBoolField(TEXT("editor"),GIsEditor);
    Root->SetBoolField(TEXT("editor_build"),WITH_EDITOR!=0);
    Root->SetBoolField(TEXT("automatic_pso_precaching"),PipelineStateCache::IsPSOPrecachingEnabled());
    Root->SetBoolField(TEXT("component_precaching"),IsComponentPSOPrecachingEnabled());
    Root->SetBoolField(TEXT("file_cache_supported"),GRHISupportsPipelineFileCache);
    Root->SetNumberField(TEXT("remaining_psos"),FShaderPipelineCache::NumPrecompilesRemaining());
    auto CVars=MakeShared<FJsonObject>();
    for(const TCHAR* Name:{TEXT("r.PSOPrecache.CustomDepth"),TEXT("r.PSOPrecache.ParticlePrecachingTime"),TEXT("r.PSOPrecache.NaniteProgrammableRasterRequired"),TEXT("r.PSOPrecache.NaniteLumenCardRequired"),
        TEXT("r.pso.PrecompileThreadPoolSizeMax"),TEXT("r.Metal.EnablePSOFileCacheWhenPrecachingActive"),TEXT("r.ShaderPipelineCache.LogPSO"),TEXT("r.ShaderPipelineCache.SaveUserCache"),
        TEXT("r.SparseVolumeTexture.Streaming.BandwidthLimit"),TEXT("r.SparseVolumeTexture.Streaming.RequestSize"),TEXT("r.SparseVolumeTexture.Streaming.MaxPendingRequests"),TEXT("r.SparseVolumeTexture.Streaming.DDCChunkSize"),TEXT("r.SparseVolumeTexture.Streaming.ForceBlockingRequests"),TEXT("r.AntiAliasingMethod"),TEXT("r.ScreenPercentage"),TEXT("r.Lumen.HardwareRayTracing"),TEXT("r.Lumen.DiffuseIndirect.Allow"),TEXT("r.Lumen.Reflections.Allow"),
        TEXT("r.Lumen.ScreenProbeGather.ScreenTraces"),TEXT("r.Lumen.ScreenTracingSource"),TEXT("r.Metal.Parallel"),TEXT("r.RDG.ParallelExecute"),TEXT("r.RDG.ParallelSetup"),TEXT("r.TSR.16BitVALU"),TEXT("r.TSR.WaveOps")})
        if(auto* V=IConsoleManager::Get().FindConsoleVariable(Name))CVars->SetStringField(Name,V->GetString());
    Root->SetObjectField(TEXT("cvars"),CVars);
    for(const auto& P:Gates)
    {
        const auto& G=*P.Value;auto O=MakeShared<FJsonObject>();
        O->SetBoolField(TEXT("ready"),G.State.bReady);O->SetBoolField(TEXT("dependencies_ready"),G.bDependenciesReady);
        O->SetBoolField(TEXT("warm_reentry"),G.bWarmReentry);
        O->SetNumberField(TEXT("frames"),G.State.Frames);O->SetNumberField(TEXT("quiet_frames"),G.State.QuietFrames);
        O->SetNumberField(TEXT("remaining_psos"),G.PSOs);O->SetNumberField(TEXT("peak_psos"),G.State.PeakPSOs);
        O->SetNumberField(TEXT("shader_jobs"),G.ShaderJobs);O->SetNumberField(TEXT("asset_jobs"),G.AssetJobs);O->SetNumberField(TEXT("streaming_resources"),G.Streaming);
        O->SetNumberField(TEXT("seconds"),(G.CompletedAt>0?G.CompletedAt:FPlatformTime::Seconds())-G.Started);
        O->SetBoolField(TEXT("slow"),G.bWarnedSlow);Scopes->SetObjectField(P.Key.ToString(),O);
    }
    Root->SetObjectField(TEXT("scopes"),Scopes);return Root;
}
