#include "DragonSpellVfx.h"
#include "SvtResidencyIdentity.h"
#include "DragonFireMapTimeline.h"
#include "SpellViewTop.h"
#include "BattleBodyAnchors.h"
#include "Components/DecalComponent.h"
#include "SpellWorldSpace.h"
#include "Components/PointLightComponent.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/MeshComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "LevelSequence.h"
#include "LevelSequenceActor.h"
#include "LevelSequencePlayer.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "NiagaraComponent.h"
#include "DragonNiagaraBinding.h"
#include "Engine/SkeletalMesh.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "NiagaraSystemInstanceController.h"
#include "MaterialShared.h"
#include "ShaderCompilerCore.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "SparseVolumeTexture/ISparseVolumeTextureStreamingManager.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "Dom/JsonObject.h"
#include "Misc/CoreDelegates.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "ContentStreaming.h"
#include "HAL/IConsoleManager.h"
#include "RHIGlobals.h"

struct FDragonSvtQuery
{
    TAtomic<bool> Done{false};
    bool Ready=false,BatchReady=false;
    float Minimum=0;
    int32 Frames=0;
    float RequestedBandwidth=0,BandwidthLimit=0,BandwidthScale=1;
    TArray<FString> Waiting;
    TMap<FName,TArray<float>> Residency;
};
namespace {
float StreamingMip(const UStreamableSparseVolumeTexture* Texture,const UHeterogeneousVolumeComponent* Volume)
{
    // Match UE 5.8's view-coverage rule. Its GetOptimalStreamingMipLevel method
    // has no ENGINE_API export in the installed binary engine.
    float Result=0;
    if(auto* Manager=IStreamingManager::Get_Concurrent())
    {
        if(Manager->GetNumViews()==0)return Texture->GetNumMipLevels()-1;
        Result=FLT_MAX;const auto& Bounds=Volume->Bounds;
        static IConsoleVariable* Bias=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.RequestMipBias"));
        for(int32 I=0;I<Manager->GetNumViews();++I)
        {
            const auto& View=Manager->GetViewInformation(I);const float PixelWidth=1.f/(View.FOVScreenSize*.5f);
            const float Distance=FMath::Max<float>(1.f,((View.ViewOrigin-Bounds.Origin).GetAbs()-Bounds.BoxExtent).Length());
            const float Coverage=(2.f*Bounds.BoxExtent.GetMax())/(Distance*PixelWidth);
            const float Mip=FMath::Log2(Texture->GetVolumeResolution().GetMin()/FMath::Max(.000001f,Coverage))+Volume->StreamingMipBias+(Bias?Bias->GetFloat():0);
            Result=FMath::Min(Result,FMath::Clamp(Mip,0.f,Texture->GetNumMipLevels()-1.f));
        }
    }
    return Result;
}
FVector Vector(const TSharedPtr<FJsonObject>& D,const TCHAR* Key)
{const auto& A=D->GetArrayField(Key);return FVector(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber());}
FMovieSceneObjectBindingID BindingID(const FGuid& Guid)
{return FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Guid));}
double Sample(const TArray<TSharedPtr<FJsonValue>>& Keys,double F,double Default)
{
    if(Keys.IsEmpty())return Default;
    const auto& First=Keys[0]->AsArray();if(F<=First[0]->AsNumber())return First[1]->AsNumber();
    for(int32 I=1;I<Keys.Num();++I)
    {
        const auto& A=Keys[I-1]->AsArray();const auto& B=Keys[I]->AsArray();
        if(F<=B[0]->AsNumber())return FMath::Lerp(A[1]->AsNumber(),B[1]->AsNumber(),
            (F-A[0]->AsNumber())/FMath::Max(.000001,B[0]->AsNumber()-A[0]->AsNumber()));
    }
    return Keys.Last()->AsArray()[1]->AsNumber();
}
int32 GActiveRdgSerialGuards=0;
int32 GSavedRdgParallelExecute=0;
// MaxPendingRequests is ECVF_ReadOnly and latched once in FStreamingManager::InitRHI (8).
// RequestSize (in KiB) is ECVF_RenderThreadSafe and read live each frame in FilterRequests().
// For ultra-dense SVTs where 8 whole frames exceed Metal's 2^27-voxel typed-buffer SRV cap
// (VDB_19: 27,167,824 voxels/frame), scoping RequestSize=8192 KiB bounds each range to <=6,768,055
// voxels so all 8 concurrent pending slots install <=54.1M < 134.2M voxels (OffsetInBytes == 0).
TArray<int32> GActiveSvtRequestSizesKiB;
int32 GSavedSvtRequestSizeKiB=-1;
void AcquireScopedSvtRequestSizeKiB(int32& InOutOwnedKiB,int32 KiB)
{
    if(KiB<=0)return;
    if(InOutOwnedKiB>0){GActiveSvtRequestSizesKiB.RemoveSingle(InOutOwnedKiB);InOutOwnedKiB=0;}
    auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.RequestSize"));
    if(GActiveSvtRequestSizesKiB.IsEmpty())GSavedSvtRequestSizeKiB=CVar?CVar->GetInt():-1;
    GActiveSvtRequestSizesKiB.Add(KiB);InOutOwnedKiB=KiB;
    int32 Effective=KiB;
    if(GSavedSvtRequestSizeKiB>0)Effective=FMath::Min(Effective,GSavedSvtRequestSizeKiB);
    for(int32 ActiveKiB:GActiveSvtRequestSizesKiB)Effective=FMath::Min(Effective,ActiveKiB);
    if(CVar)CVar->Set(Effective,ECVF_SetByCode);
}
void ReleaseScopedSvtRequestSizeKiB(int32& InOutOwnedKiB)
{
    if(InOutOwnedKiB<=0)return;
    GActiveSvtRequestSizesKiB.RemoveSingle(InOutOwnedKiB);InOutOwnedKiB=0;
    if(auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.RequestSize")))
    {
        if(GActiveSvtRequestSizesKiB.IsEmpty())
        {
            CVar->Set(GSavedSvtRequestSizeKiB,ECVF_SetByCode);
        }
        else
        {
            int32 Effective=GActiveSvtRequestSizesKiB[0];
            if(GSavedSvtRequestSizeKiB>0)Effective=FMath::Min(Effective,GSavedSvtRequestSizeKiB);
            for(int32 ActiveKiB:GActiveSvtRequestSizesKiB)Effective=FMath::Min(Effective,ActiveKiB);
            CVar->Set(Effective,ECVF_SetByCode);
        }
    }
}
}
bool UDragonSpellVfx::RequiresRdgSerialGuard(const TSharedPtr<FJsonObject>& Definition)
{
    if(!Definition)return false;
    int32 SpellId=-1;
    if(Definition->TryGetNumberField(TEXT("spell"),SpellId)&&(SpellId==15||SpellId==16))return true;
    FString SeqPath;
    if(Definition->TryGetStringField(TEXT("sequence"),SeqPath)&&(SeqPath.Contains(TEXT("/GS15/"))||SeqPath.Contains(TEXT("/GS16/"))))return true;
    return false;
}
void UDragonSpellVfx::AcquireScopedRdgSerialGuard(bool& bInOutOwned)
{
    if(bInOutOwned)return;
    if(GActiveRdgSerialGuards==0)
    {
        if(auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.ParallelExecute")))
        {
            const int32 Current=CVar->GetInt();
            GSavedRdgParallelExecute=Current;
            CVar->Set(0,ECVF_SetByCode);
        }
        else
        {
            GSavedRdgParallelExecute=0;
        }
    }
    ++GActiveRdgSerialGuards;
    bInOutOwned=true;
}
void UDragonSpellVfx::ReleaseScopedRdgSerialGuard(bool& bInOutOwned)
{
    if(!bInOutOwned)return;
    bInOutOwned=false;
    if(GActiveRdgSerialGuards>0 && --GActiveRdgSerialGuards==0)
    {
        if(auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("r.RDG.ParallelExecute")))
            CVar->Set(GSavedRdgParallelExecute,ECVF_SetByCode);
    }
}
int32 UDragonSpellVfx::ActiveRdgSerialGuardCount(){return GActiveRdgSerialGuards;}
UDragonSpellVfx::UDragonSpellVfx()
{
    PrimaryComponentTick.bCanEverTick=true;
    PrimaryComponentTick.TickGroup=TG_PostUpdateWork;
}
void UDragonSpellVfx::TickComponent(float Delta,ELevelTick TickType,FActorComponentTickFunction* ThisTick)
{
    Super::TickComponent(Delta,TickType,ThisTick);
    if(bStopped)return;
    if(!bPlaybackRequested)
    {
        // Keep the seeded static keys alive while other shader/PSO gates
        // finish; UE otherwise expires inactive streaming instances.
        if(bVolumeReady&&ClipPools.ContainsByPredicate([](const auto& P){return P.bNativePriorityPrefetch||P.WindowFrames>0;}))RequestClipFrames(ClipPreloadCursor);
        return;
    }
    RequestClipFrames();
    // The native volume tick must first update FrameTransform and its material.
    // It emits an unhinted request when Sequencer owns Frame (bPlaying=false).
    // UE's AddRequest replaces the estimated rate on *each* request; our final
    // request supplies the authored rate, avoiding 400+ FPS estimates caused by
    // repeated requests from the same manually driven component in one frame.
    for(auto& V:Volumes)if(V.Texture.IsValid()&&V.Component.IsValid())
    {
        V.RequestedMip=StreamingMip(V.Texture.Get(),V.Component.Get());
        auto Flags=UE::SVT::EStreamingRequestFlags::HasFrameRate;
        if(V.Component->bIssueBlockingRequests)Flags|=UE::SVT::EStreamingRequestFlags::Blocking;
        UE::SVT::GetStreamingManager().Request_GameThread(V.Texture.Get(),V.Key,V.RequestedRate,V.Component->Frame,V.RequestedMip,Flags);
    }
}
bool UDragonSpellVfx::Initialize(const TSharedPtr<FJsonObject>& Definition,ASkeletalMeshActor* InCaster,ASkeletalMeshActor* InTarget,
    ACineCameraActor* InCamera,const TSharedPtr<FJsonObject>& CasterArt,const TSharedPtr<FJsonObject>& TargetArt,FString& Error)
{
    Data=Definition;CasterDefinition=CasterArt;TargetDefinition=TargetArt;Caster=InCaster;Target=InTarget;Camera=InCamera;
    if(RequiresRdgSerialGuard(Data))AcquireScopedRdgSerialGuard(bOwnsRdgSerialGuard);
    bool bInitComplete=false;
    ON_SCOPE_EXIT{if(!bInitComplete)ReleaseScopedRdgSerialGuard(bOwnsRdgSerialGuard);};
    auto* Sequence=Cast<ULevelSequence>(FSoftObjectPath(Data->GetStringField(TEXT("sequence"))).ResolveObject());
    if(!Sequence){Error=TEXT("通用法術原生特效未完成預載");return false;}
    SourceCaster=Vector(Data,TEXT("source_caster"));SourceTarget=Vector(Data,TEXT("source_target"));
    FrozenCasterOrigin=InCaster->GetActorLocation();Data->TryGetBoolField(TEXT("freeze_caster_origin"),bFrozenCasterOrigin);
    FrozenTargetOrigin=InTarget->GetActorLocation();Data->TryGetBoolField(TEXT("freeze_target_origin"),bFrozenTargetOrigin);
    Data->TryGetNumberField(TEXT("sequence_start_frame"),NativeStartFrame);
    if(!MaterialClock.Read(Data,Error))return false;
    FVector Direction=(InTarget->GetActorLocation()-InCaster->GetActorLocation()).GetSafeNormal2D();
    if(Direction.IsNearlyZero())Direction=InCaster->GetActorQuat().RotateVector(FVector::RightVector).GetSafeNormal2D();
    const FVector SourceDirection=(SourceTarget-SourceCaster).GetSafeNormal2D();
    Rotation=FRotator(0.,FMath::RadiansToDegrees(FMath::Atan2(Direction.Y,Direction.X)-FMath::Atan2(SourceDirection.Y,SourceDirection.X)),0.).Quaternion();
    if(!PrepareCasterOutlet(Error)||!PrepareStorm(Error)||!PrepareHoly(Error))return false;
    FMovieSceneSequencePlaybackSettings Settings;Settings.bDisableCameraCuts=true;Settings.bPauseAtEnd=true;
    Settings.FinishCompletionStateOverride=EMovieSceneCompletionModeOverride::ForceRestoreState;
    ALevelSequenceActor* Owner=nullptr;
    Player=ULevelSequencePlayer::CreateLevelSequencePlayer(GetWorld(),Sequence,Settings,Owner);SequenceActor=Owner;
    if(!Player){Error=TEXT("通用法術序列無法建立");return false;}
    // Evaluation creates the accepted effect templates while loading is gated.
    // The player's autonomous clock stays stopped; only presentation time seeks it.
    Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(NativeStartFrame/24.),EUpdatePositionMethod::Jump));
    for(const auto& Value:Data->GetArrayField(TEXT("actors")))
    {
        FDragonSpellActor E;E.Definition=Value->AsObject();
        if(!FGuid::Parse(E.Definition->GetStringField(TEXT("binding")),E.Binding)){Error=TEXT("法術綁定識別碼無效");return false;}
        const auto Objects=Player->GetBoundObjects(BindingID(E.Binding));
        if(Objects.Num()!=1||!Cast<AActor>(Objects[0])){Error=TEXT("法術演員未生成：")+E.Definition->GetStringField(TEXT("label"));return false;}
        E.Actor=Cast<AActor>(Objects[0]);E.NativePose=E.Actor->GetActorTransform();E.bNativeHidden=E.Actor->IsHidden();
        if(!E.NativeNiagaraParameters.Bind(E.Actor.Get(),E.Definition,Rotation,Error))return false;
        const TSharedPtr<FJsonObject>* Attachment=nullptr;
        E.bAttached=E.Definition->TryGetObjectField(TEXT("attachment"),Attachment);
        if(E.bAttached)
        {
            const FString Role=(*Attachment)->GetStringField(TEXT("role"));
            E.bTarget=Role==TEXT("target");E.bEffectAttachment=Role==TEXT("effect");
            if(Role!=TEXT("caster")&&Role!=TEXT("target")&&!E.bEffectAttachment){Error=TEXT("法術掛接角色無效：")+Role;return false;}
            const FString SourceSocket=(*Attachment)->GetStringField(TEXT("socket"));FString Socket=SourceSocket;
            if(!E.bEffectAttachment)
            {
                const auto Art=E.bTarget?TargetArt:CasterArt;const TSharedPtr<FJsonObject>* Sockets=nullptr;
                if(E.bTarget)
                {
                    if(Art->TryGetObjectField(TEXT("target_vfx_sockets"),Sockets))(*Sockets)->TryGetStringField(SourceSocket,Socket);
                    else if(Art->TryGetObjectField(TEXT("vfx_sockets"),Sockets))
                    {
                        FString Candidate;
                        if((*Sockets)->TryGetStringField(SourceSocket,Candidate)&&Candidate!=TEXT("@cast_outlet"))Socket=Candidate;
                    }
                }
                else if(Art->TryGetObjectField(TEXT("vfx_sockets"),Sockets))
                {
                    (*Sockets)->TryGetStringField(SourceSocket,Socket);
                }
                auto* Mesh=(E.bTarget?InTarget:InCaster)->GetSkeletalMeshComponent();
                if(!Socket.IsEmpty()&&(E.bTarget||Socket!=TEXT("@cast_outlet"))&&!Mesh->DoesSocketExist(FName(*Socket))){Error=TEXT("法術掛點未映射：")+Socket;return false;}
                if(!E.bTarget&&Socket==TEXT("@cast_outlet")&&!CasterDefinition->HasField(TEXT("cast_outlet"))){Error=TEXT("施法道具出口曲線缺失");return false;}
            }
            E.Socket=FName(*Socket);
        }
        else
        {
            FString Anchor;
            E.bTarget=E.Definition->TryGetStringField(TEXT("anchor"),Anchor)?Anchor!=TEXT("caster")&&Anchor!=TEXT("caster_outlet"):
                !E.Definition->GetStringField(TEXT("label")).StartsWith(TEXT("GSFX_SeedUp"));
        }
        if(auto* Volume=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>())
        {
            // r02 properties are native template values, not guessed defaults.
            if(Volume->CastShadow||Volume->bIssueBlockingRequests){Error=TEXT("法術體積未套用已接受的 r02 設置");return false;}
#if !UE_BUILD_SHIPPING
            float AuditBias=0;
            if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&FParse::Value(FCommandLine::Get(),TEXT("DragonSvtMipBias="),AuditBias))
                Volume->StreamingMipBias+=FMath::Clamp(AuditBias,0.f,3.f);
#endif
            const TArray<TSharedPtr<FJsonValue>>* Range=nullptr;
            const bool HasRange=E.Definition->TryGetArrayField(TEXT("volume_frames"),Range);
            if(HasRange&&(Range->Num()!=2||(*Range)[0]->AsNumber()<0||(*Range)[1]->AsNumber()<(*Range)[0]->AsNumber()))
            {Error=TEXT("法術體積原生幀區間無效");return false;}
            if(!RegisterVolume(Volume,Error,HasRange?int32((*Range)[1]->AsNumber()):-1,HasRange?int32((*Range)[0]->AsNumber()):0))return false;
        }
        // Sequencer owns the effect's relative transform. Rebasing that same
        // transform after evaluation races its later world-tick evaluation.
        // A separate parent keeps the accepted tracks unchanged and gives both
        // Sequencer and Niagara the correct runtime coordinate space at all times.
        auto* Anchor=NewObject<USceneComponent>(GetOwner());
        Anchor->SetMobility(EComponentMobility::Movable);GetOwner()->AddInstanceComponent(Anchor);Anchor->RegisterComponent();
        E.Anchor=Anchor;E.Actor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
        if(!E.Actor->AttachToComponent(Anchor,FAttachmentTransformRules::KeepRelativeTransform))
        {Error=TEXT("法術執行掛點建立失敗：")+E.Definition->GetStringField(TEXT("label"));return false;}
        E.Actor->GetRootComponent()->SetRelativeTransform(E.NativePose);
        if(E.Definition->HasField(TEXT("world_position_parameters"))||E.Definition->HasField(TEXT("world_height_parameters"))||E.Definition->HasField(TEXT("world_to_source")))
        {
            auto* Decal=E.Actor->FindComponentByClass<UDecalComponent>();
            auto* Mesh=E.Actor->FindComponentByClass<UMeshComponent>();
            if(Decal)E.WorldMaterial=Decal->CreateDynamicMaterialInstance();
            else if(Mesh)E.WorldMaterial=Mesh->CreateDynamicMaterialInstance(0);
            if(!E.WorldMaterial.IsValid()){Error=TEXT("法術光池實例建立失敗");return false;}
            NativeMaterials.AddUnique(E.WorldMaterial.Get());if(Decal)Decal->PrecachePSOs();if(Mesh)Mesh->PrecachePSOs();
        }
        bool Surface=false;E.Definition->TryGetBoolField(TEXT("mesh_surface_sampling"),Surface);
        if(Surface)
        {
            auto* Mesh=(E.bTarget?InTarget:InCaster)->GetSkeletalMeshComponent();const auto* Render=Mesh->GetSkeletalMeshAsset()->GetResourceForRendering();
            if(!Render||Render->LODRenderData.IsEmpty()||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())
            {Error=TEXT("強化術貼身取樣需要共享角色網格CPU資料");return false;}
            auto* FX=E.Actor->FindComponentByClass<UNiagaraComponent>();if(!FX){Error=TEXT("原生強化氣場缺少Niagara組件");return false;}
            E.Anchor->AttachToComponent(Mesh,FAttachmentTransformRules::KeepWorldTransform);
            if(!DragonBindSkeletalSurface(FX,Mesh,Error))return false;
        }
        const TSharedPtr<FJsonObject>* Echo=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("pose_echo"),Echo))
        {
            auto* Material=Cast<UMaterialInterface>(FSoftObjectPath((*Echo)->GetStringField(TEXT("material"))).ResolveObject());
            if(!DragonConfigurePoseEcho(E.Actor->FindComponentByClass<USkeletalMeshComponent>(),InTarget->GetSkeletalMeshComponent(),Material,Error))return false;
            NativeMaterials.AddUnique(Material);
        }
        if(!MaterialClock.Bind(E.Actor.Get(),E.Definition,E.NativeMaterialBindings,Error))return false;
        for(const auto& B:E.NativeMaterialBindings)NativeMaterials.AddUnique(B.Material.Get());
        Effects.Add(E);
    }
    if(!PrepareEffectAttachments(Error))return false;
    auto* CC=InCamera->GetCineCameraComponent();OriginalPost=CC->PostProcessSettings;bHasPost=true;
    const auto Post=Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("post_process"));auto& PP=CC->PostProcessSettings;
    PP.bOverride_BloomIntensity=PP.bOverride_BloomThreshold=PP.bOverride_BloomSizeScale=PP.bOverride_VignetteIntensity=true;
    if(Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("curves"))->HasField(TEXT("PostProcessSettings.AutoExposureBias")))
        PP.bOverride_AutoExposureBias=true;
    PP.BloomThreshold=Post->GetNumberField(TEXT("bloom_threshold"));PP.BloomSizeScale=Post->GetNumberField(TEXT("bloom_size_scale"));
    for(const auto& V:Post->GetArrayField(TEXT("blendables")))
    {
        const auto B=V->AsObject();auto* Material=Cast<UMaterialInterface>(FSoftObjectPath(B->GetStringField(TEXT("asset"))).ResolveObject());
        if(!Material){Error=TEXT("法術後期材質未預載");return false;}
        const TSharedPtr<FJsonObject>* Controls=nullptr;
        if(B->TryGetObjectField(TEXT("controls"),Controls))
        {
            auto* MID=UMaterialInstanceDynamic::Create(Material,this);FDragonNativeSpellMaterial Binding;
            if(!MaterialClock.BindMaterial(MID,*Controls,Binding,Error))return false;
            PostClocks.Add(Binding);NativeMaterials.AddUnique(MID);Material=MID;
        }
        const float Weight=B->GetNumberField(TEXT("weight"));
        PP.WeightedBlendables.Array.Add(FWeightedBlendable(Weight,Material));
        bool IndependentBranchPost=false;Data->TryGetBoolField(TEXT("independent_branch_post"),IndependentBranchPost);
        if(IndependentBranchPost)
        {
            if(!Cast<UMaterialInstanceDynamic>(Material)){Error=TEXT("分支後期效果必須使用獨立材質實例");return false;}
            BranchPostWeights.Emplace(Material,Weight);
        }
    }
    for(auto* Actor:{InCaster,InTarget})if(Actor){Actor->GetSkeletalMeshComponent()->SetRenderCustomDepth(true);Actor->GetSkeletalMeshComponent()->SetCustomDepthStencilValue(1);}
    FString Overlay;
    if(Data->TryGetStringField(TEXT("target_overlay"),Overlay))
    {
        auto* Material=Cast<UMaterialInterface>(FSoftObjectPath(Overlay).ResolveObject());
        if(!Material){Error=TEXT("受術者柔光材質未完成預載");return false;}
        // UE otherwise silently removes an unsupported skeletal overlay from
        // the scene proxy even when the material object itself is loaded.
        if(!Material->CheckMaterialUsage_Concurrent(MATUSAGE_SkeletalMesh))
        {Error=TEXT("受術者柔光材質缺少骨骼網格用途");return false;}
        auto* Mesh=InTarget->GetSkeletalMeshComponent();OriginalTargetOverlay=Mesh->GetOverlayMaterial();
        TargetOverlay=Material;
        const TSharedPtr<FJsonObject>* Controls=nullptr;
        if(Data->TryGetObjectField(TEXT("target_overlay_controls"),Controls))
        {
            auto* MID=UMaterialInstanceDynamic::Create(Material,this);
            if(!MaterialClock.BindMaterial(MID,*Controls,OverlayClock,Error))return false;
            TargetOverlay=MID;
        }
        Mesh->SetOverlayMaterial(TargetOverlay);Mesh->PrecachePSOs();bHasTargetOverlay=true;
    }
    const TSharedPtr<FJsonObject>* Status=nullptr;
    if(Data->TryGetObjectField(TEXT("status_visual"),Status))
    {
        if(!StatusVisual.Initialize(*Status,InTarget->GetSkeletalMeshComponent(),InCaster->GetActorLocation(),InCamera->GetActorLocation(),Error))return false;
        bStatusVisual=true;
        for(auto& E:Effects)if(E.Actor.IsValid()&&E.Definition->GetStringField(TEXT("label")).Contains(TEXT("Para_")))
            StatusVisual.BindArcs(E.Actor->FindComponentByClass<UNiagaraComponent>());
        if(TargetOverlay)TargetOverlay=UMaterialInstanceDynamic::Create(TargetOverlay,this);
    }
    const TSharedPtr<FJsonObject>* Hostile=nullptr;
    if(Data->TryGetObjectField(TEXT("hostile_status"),Hostile))
    {
        bParalysisVisual=Data->GetIntegerField(TEXT("spell"))==27;bPoisonVisual=Data->GetIntegerField(TEXT("spell"))==26;bForbidVisual=!bParalysisVisual&&!bPoisonVisual;
        if(bParalysisVisual)
        {
            auto* OwnHurt=Cast<UAnimSequence>(FSoftObjectPath(TargetArt->GetObjectField(TEXT("clips"))->GetObjectField(TEXT("hurt"))->GetStringField(TEXT("asset"))).ResolveObject());
            if(!ParalysisVisual.Initialize(*Hostile,InTarget->GetSkeletalMeshComponent(),74,OwnHurt,Error))return false;
            for(auto& E:Effects)if(E.Actor.IsValid())ParalysisVisual.BindFX(E.Actor->FindComponentByClass<UNiagaraComponent>(),E.Definition->GetStringField(TEXT("label")));
        }
        else if(bPoisonVisual)
        {
            if(!PoisonVisual.Initialize(*Hostile,InTarget->GetSkeletalMeshComponent(),Error))return false;
            for(auto& E:Effects)if(E.Actor.IsValid())PoisonVisual.BindFX(E.Actor->FindComponentByClass<UNiagaraComponent>(),E.Definition->GetStringField(TEXT("label")));
        }
        else if(!ForbidVisual.Initialize(*Hostile,InTarget->GetSkeletalMeshComponent(),Error))return false;
    }
    const TSharedPtr<FJsonObject>* Variant=nullptr;
    if(Data->TryGetObjectField(TEXT("miss_variant"),Variant))
    {
        bVariantFamily=true;
        MissVariant=NewObject<UDragonSpellVfx>(GetOwner());GetOwner()->AddInstanceComponent(MissVariant);MissVariant->RegisterComponent();
        MissVariant->bVariantVisible=false;MissVariant->bVariantFamily=true;
        if(!MissVariant->Initialize(*Variant,InCaster,InTarget,InCamera,CasterArt,TargetArt,Error))return false;
    }
    if(Volumes.ContainsByPredicate([](const auto& V){return V.LastRequiredFrame>=0;})&&!PrepareWholeClipResidency(Error))return false;
    if(!PrepareEnvironment(Error))return false;
    Rebase(true);if(!UpdateHoly(true,Error))return false;
    bVolumeReady=Volumes.IsEmpty();bInitComplete=true;return true;
}
void UDragonSpellVfx::Rebase(bool bHit)
{
    UpdateEnvironment();
    for(const auto& B:PostClocks)MaterialClock.Apply(B,Frame+NativeStartFrame);
    if(Camera.IsValid())for(const auto& Owned:BranchPostWeights)
        for(auto& Blend:Camera->GetCineCameraComponent()->PostProcessSettings.WeightedBlendables.Array)
            if(Blend.Object==Owned.Key.Get())Blend.Weight=bVariantVisible?Owned.Value:0.f;
    if(Data->GetIntegerField(TEXT("spell"))==19&&Target.IsValid())TargetPoseHistory.Capture(Target->GetSkeletalMeshComponent(),Frame);
    // The accepted shared spell owns the recipient glow during this cast.
    // Character gesture updates can also assign an overlay; restore the
    // shared effect after them without cloning either material asset.
    bool OverlayHitOnly=false;Data->TryGetBoolField(TEXT("target_overlay_hit_only"),OverlayHitOnly);
    if(bHasTargetOverlay&&Target.IsValid())Target->GetSkeletalMeshComponent()->SetOverlayMaterial((bStatusVisual||OverlayHitOnly)&&!bHit?OriginalTargetOverlay:TargetOverlay);
    if(OverlayClock.Material.IsValid())MaterialClock.Apply(OverlayClock,Frame+NativeStartFrame);
    if(bStatusVisual)
    {
        if(StatusVisual.Spell==21)StatusVisual.Body(Frame,Data->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("release_body")),bHit);
        if(auto* MID=Cast<UMaterialInstanceDynamic>(TargetOverlay);MID&&StatusVisual.Spell==20)
        {
            const double U=FMath::Clamp((Frame-66)/30.,0.,1.);
            const double Glow=Frame<66?0:Frame<69?(Frame-66)/3:Frame<92?1:Frame<100?(100-Frame)/8:0;
            MID->SetScalarParameterValue(TEXT("CC_GS20Glow"),bHit?Glow:0);
            MID->SetScalarParameterValue(TEXT("CC_GS20X1"),FMath::Lerp(-20.,StatusVisual.Top+25,U));
            MID->SetScalarParameterValue(TEXT("Z0"),Target->GetActorLocation().Z);
            MID->SetScalarParameterValue(TEXT("BW"),22*StatusVisual.Top/186.6);
        }
    }
    if(bParalysisVisual&&bVariantVisible&&bHit)ParalysisVisual.Body(Frame,74,Target->GetActorLocation(),Caster->GetActorLocation());
    if(!bCapturedLaunch&&Frame>=Data->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("release"))&&Data->HasField(TEXT("seed_launch_source")))
    {
        LaunchOffset=CasterOutlet().GetLocation()-(Caster->GetActorLocation()+Rotation.RotateVector(Vector(Data,TEXT("seed_launch_source"))-SourceCaster));bCapturedLaunch=true;
    }
    for(const int32 EffectIndex:EffectOrder)
    {
        auto& E=Effects[EffectIndex];
        if(!E.Actor.IsValid()||!E.Anchor.IsValid())continue;FTransform AnchorPose;
        if(E.bEffectAttachment)
        {
            // This anchor is physically attached to the native parent socket.
            // Let the skeletal tick propagate the final bone pose, rather than
            // copying a pre-evaluation socket transform once per frame.
            AnchorPose=E.Anchor->GetComponentTransform();
        }
        else if(E.bAttached)
        {
            auto* Mesh=(E.bTarget?Target:Caster)->GetSkeletalMeshComponent();
            const auto Socket=E.Socket==TEXT("@cast_outlet")?CasterOutlet():Mesh->GetSocketTransform(E.Socket,RTS_World);
            const FVector SourceScale=Vector(E.Definition->GetObjectField(TEXT("attachment")),TEXT("source_socket_scale"));
            // Compensation uses the accepted source socket scale. It must not
            // inherit a new character's 1x/100x root-bone scale a second time.
            AnchorPose=FTransform(Socket.GetRotation(),Socket.GetLocation(),SourceScale);
        }
        else
        {
            const FVector Origin=bFrozenTargetOrigin&&E.bTarget?FrozenTargetOrigin:bFrozenCasterOrigin&&!E.bTarget?FrozenCasterOrigin:StormData&&E.bTarget?StormHome:(E.bTarget?Target:Caster)->GetActorLocation();
            FQuat EffectRotation=Rotation;
            bool CameraSpace=false;Data->TryGetBoolField(TEXT("target_camera_space"),CameraSpace);
            if(E.bTarget&&CameraSpace&&Camera.IsValid())
            {
                // A same-camp cast can travel along the source +X axis while
                // the gameplay camera views the opposite side. Wings, halo,
                // light sheets and their keyframes stay in the accepted camera
                // space: behind the recipient, independently of cast direction.
                const FVector SourceView=(Vector(Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("base")),TEXT("location"))-SourceTarget).GetSafeNormal2D();
                const FVector ActualView=(Camera->GetActorLocation()-Origin).GetSafeNormal2D();
                EffectRotation=FQuat::FindBetweenNormals(SourceView,ActualView);
            }
            AnchorPose=FTransform(EffectRotation,Origin-EffectRotation.RotateVector(E.bTarget?SourceTarget:SourceCaster));
            const TArray<TSharedPtr<FJsonValue>>* Keys=nullptr;
            if(E.Definition->TryGetArrayField(TEXT("source_anchor_curve"),Keys)&&!Keys->IsEmpty())
            {
                auto Read=[](const TArray<TSharedPtr<FJsonValue>>& K){return FVector(K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber());};
                FVector SourcePoint=Read(Keys->Last()->AsArray());
                for(int32 I=0;I<Keys->Num();++I)
                {
                    const auto& A=(*Keys)[I]->AsArray();
                    if(Frame<=A[0]->AsNumber()){SourcePoint=Read(A);break;}
                    if(I+1<Keys->Num()&&Frame<=(*Keys)[I+1]->AsArray()[0]->AsNumber())
                    {
                        const auto& B=(*Keys)[I+1]->AsArray();
                        SourcePoint=FMath::Lerp(Read(A),Read(B),(Frame-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()));break;
                    }
                }
                AnchorPose=FTransform(Rotation,CasterOutlet().GetLocation()-Rotation.RotateVector(SourcePoint));
            }
            // CC head/upper-back/chest effects share the accepted keyframes;
            // only their body-relative height follows a different recipient.
            // Ground pools and sky/beam coordinates retain their native anchor.
            const TSharedPtr<FJsonObject>* BodyAnchor=nullptr;
            if(E.bTarget&&E.Definition->TryGetObjectField(TEXT("body_anchor"),BodyAnchor))
            {
                const double SourceHeight=(*BodyAnchor)->GetNumberField(TEXT("source_height_cm"));
                const FVector Point=DragonBattleBodyPoint(Target.Get(),TargetDefinition,*(*BodyAnchor)->GetStringField(TEXT("point")),SourceHeight);
                AnchorPose.AddToTranslation(FVector(0,0,Point.Z-Origin.Z-SourceHeight));
            }
            const FString Label=E.Definition->GetStringField(TEXT("label"));
            bool Launch=false;E.Definition->TryGetBoolField(TEXT("use_launch_offset"),Launch);
            if(!E.bTarget&&bCapturedLaunch&&(Launch||Label.StartsWith(TEXT("GSFX_SeedUp"))||Label.StartsWith(TEXT("GSFX_CastUp"))))
                AnchorPose.AddToTranslation(LaunchOffset);
            const TArray<TSharedPtr<FJsonValue>>* Flight=nullptr;
            if(E.Definition->TryGetArrayField(TEXT("flight"),Flight))
            {
                double U=FMath::Clamp((Frame-(*Flight)[0]->AsNumber())/((*Flight)[1]->AsNumber()-(*Flight)[0]->AsNumber()),0.,1.);
                double Ease=.35;E.Definition->TryGetNumberField(TEXT("flight_ease_squared"),Ease);U=U*U*Ease+U*(1-Ease);
                // CC stores the hand centre separately from the accepted +Y6/Z4 orb offset.
                const FVector Start=Vector(Data,TEXT("seed_launch_source"))+FVector(0,6,4);
                const FVector End=Vector(E.Definition,TEXT("flight_end_source"));
                const FVector ActualStart=Caster->GetActorLocation()+Rotation.RotateVector(Start-SourceCaster)+LaunchOffset;
                const FVector ActualEnd=Target->GetActorLocation()+Rotation.RotateVector(End-SourceTarget);
                const FVector Correction=ActualEnd-ActualStart-Rotation.RotateVector(End-Start);
                AnchorPose=FTransform(Rotation,ActualStart-Rotation.RotateVector(Start)+U*Correction);
                const TArray<TSharedPtr<FJsonValue>>* Path=nullptr;
                if(E.Definition->TryGetArrayField(TEXT("flight_path"),Path))
                {
                    const double First=(*Flight)[0]->AsNumber(),Last=(*Flight)[1]->AsNumber();
                    auto At=[&](double T)
                    {
                        T=FMath::Clamp(T,First,Last);
                        auto Read=[](const auto& K){return FVector(K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber());};
                        const auto* Previous=&(*Path)[0]->AsArray();FVector P=Read(Path->Last()->AsArray());
                        for(int32 I=1;I<Path->Num();++I)
                        {
                            const auto& Next=(*Path)[I]->AsArray();
                            if(T<=Next[0]->AsNumber())
                            {P=FMath::Lerp(Read(*Previous),Read(Next),(T-(*Previous)[0]->AsNumber())/(Next[0]->AsNumber()-(*Previous)[0]->AsNumber()));break;}
                            Previous=&Next;
                        }
                        double Along=(T-First)/(Last-First);Along=Along*Along*Ease+Along*(1-Ease);
                        return ActualStart+Rotation.RotateVector(P-Start)+Along*Correction;
                    };
                    const FVector Head=At(Frame),Tail=At(Frame-E.Definition->GetNumberField(TEXT("flight_tail"))),Delta=Head-Tail;
                    const double Length=Delta.Length();AnchorPose=FTransform::Identity;
                    if(Frame<First||Frame>Last||Length<=2)E.Actor->GetRootComponent()->SetRelativeScale3D(FVector(.001,1,.001));
                    else
                    {
                        const FVector Axis=Delta/Length,View=Camera->GetActorLocation()-(Head+Tail)*.5;
                        E.Actor->GetRootComponent()->SetRelativeTransform(FTransform(FRotationMatrix::MakeFromXY(Axis,View-Axis*FVector::DotProduct(View,Axis)).ToQuat(),Tail,FVector(Length/100*1.1,1,E.Definition->GetNumberField(TEXT("flight_width"))/100)));
                    }
                }
            }
        }
        bool Charge=false;E.Definition->TryGetBoolField(TEXT("dragon_charge"),Charge);
        if(Charge)
        {
            const auto D=Data->GetObjectField(TEXT("dragon_charge"));
            const double First=D->GetNumberField(TEXT("flight_first")),Last=D->GetNumberField(TEXT("flight_last"));
            const auto& Keys=D->GetArrayField(TEXT("source_tip"));
            auto Read=[](const auto& K){return FVector(K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber());};
            const double At=FMath::Min(Frame,First);FVector Tip=Read(Keys.Last()->AsArray());
            for(int32 I=0;I<Keys.Num();++I)
            {
                const auto& A=Keys[I]->AsArray();
                if(At<=A[0]->AsNumber()){Tip=Read(A);break;}
                if(I+1<Keys.Num()&&At<=Keys[I+1]->AsArray()[0]->AsNumber())
                {const auto& B=Keys[I+1]->AsArray();Tip=FMath::Lerp(Read(A),Read(B),(At-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()));break;}
            }
            if(!bDragonChargeCaptured)
            {
                DragonChargeOffset=CasterOutlet().GetLocation()-AnchorPose.TransformPosition(Tip);
                if(Frame>=First)bDragonChargeCaptured=true;
            }
            const double T=FMath::Clamp((Frame-First)/(Last-First),0.,1.);
            AnchorPose.AddToTranslation(DragonChargeOffset*(1-T*T*(3-2*T)));
        }
        double RockPath=0;
        if(E.Definition->TryGetNumberField(TEXT("rock_path_fraction"),RockPath))
        {
            const FVector Home=bFrozenTargetOrigin?FrozenTargetOrigin:Target->GetActorLocation();
            const FVector Separation=Caster->GetActorLocation()-Home-Rotation.RotateVector(SourceCaster-SourceTarget);
            AnchorPose.AddToTranslation(Separation*(1-RockPath));
        }
        if(!E.bEffectAttachment)E.Anchor->SetWorldTransform(AnchorPose,false,nullptr,ETeleportType::TeleportPhysics);
        for(const auto& B:E.NativeMaterialBindings)MaterialClock.Apply(B,Frame+NativeStartFrame);
        DragonSpellWorldSpace(E.WorldMaterial.Get(),AnchorPose,E.Definition,Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector);
        if(E.WorldMaterial.IsValid()&&E.Definition->HasField(TEXT("world_position_parameters")))for(const auto& V:E.Definition->GetArrayField(TEXT("world_position_parameters")))
        {
            const auto Parameter=V->AsObject();const FVector Position=AnchorPose.TransformPosition(Vector(Parameter,TEXT("source")));
            E.WorldMaterial->SetVectorParameterValue(FName(*Parameter->GetStringField(TEXT("name"))),FLinearColor(Position.X,Position.Y,Position.Z));
        }
        if(E.WorldMaterial.IsValid()&&E.Definition->HasField(TEXT("world_height_parameters")))for(const auto& V:E.Definition->GetArrayField(TEXT("world_height_parameters")))
        {
            const auto P=V->AsObject();E.WorldMaterial->SetScalarParameterValue(FName(*P->GetStringField(TEXT("name"))),P->GetNumberField(TEXT("source"))+AnchorPose.GetLocation().Z);
        }
        const TSharedPtr<FJsonObject>* Dart=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("buff_dart"),Dart))
        {
            const double StartFrame=(*Dart)->GetNumberField(TEXT("start")),EndFrame=(*Dart)->GetNumberField(TEXT("end"));
            const FVector Start=Caster->GetActorLocation()+Rotation.RotateVector(Vector(Data,TEXT("seed_launch_source"))+FVector(0,6,4)-SourceCaster)+LaunchOffset;
            const FVector End=Target->GetActorLocation()+Rotation.RotateVector(Vector(*Dart,TEXT("source_end"))-SourceTarget);
            auto At=[&](double F){double T=FMath::Pow(FMath::Clamp((F-StartFrame)/(EndFrame-StartFrame),0.,1.),.7);T=T*T*(3-2*T);return FMath::Lerp(Start,End,T);};
            const FVector Tip=At(Frame),Base=FMath::Lerp(Tip,At(Frame-1),.45),D=Tip-Base;
            const auto Native=E.Actor->GetRootComponent()->GetRelativeTransform();
            E.Actor->SetActorHiddenInGame(Frame<StartFrame||Frame>EndFrame||D.IsNearlyZero());
            if(!D.IsNearlyZero())
            {
                const FTransform Desired(FRotationMatrix::MakeFromXY(D.GetSafeNormal(),Camera->GetActorLocation()-(Tip+Base)*.5).ToQuat(),Base,FVector(D.Length()/100*1.04,1,(*Dart)->GetNumberField(TEXT("width"))/100));
                E.Anchor->SetWorldTransform(Native.Inverse()*Desired);
            }
        }
        const TSharedPtr<FJsonObject>* Echo=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("pose_echo"),Echo))
        {
            auto* Mesh=E.Actor->FindComponentByClass<USkeletalMeshComponent>();
            const auto Native=E.Actor->GetRootComponent()->GetRelativeTransform();
            const FVector NativeR=Vector(Data->GetObjectField(TEXT("target_reference"))->GetObjectField(TEXT("transform")),TEXT("rotation"));
            const FQuat NativeFacing=FRotator(NativeR.Y,NativeR.Z,NativeR.X).Quaternion();
            const FQuat Tilt=Native.GetRotation()*NativeFacing.Inverse();
            const FTransform Live=Target->GetSkeletalMeshComponent()->GetComponentTransform();
            const FQuat EchoRotation=AnchorPose.GetRotation();
            const FTransform Desired(EchoRotation*Tilt*EchoRotation.Inverse()*Live.GetRotation(),Live.GetLocation()+EchoRotation.RotateVector(Native.GetLocation()-SourceTarget),Live.GetScale3D());
            E.Anchor->SetWorldTransform(Native.Inverse()*Desired);
            DragonUpdatePoseEcho(Mesh,TargetPoseHistory,Frame-(*Echo)->GetNumberField(TEXT("lag_frames")));
        }
        if(bStatusVisual)
        {
            const FVector Start=Caster->GetActorLocation()+Rotation.RotateVector(Vector(Data,TEXT("seed_launch_source"))+FVector(0,6,4)-SourceCaster)+LaunchOffset;
            StatusVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,Frame,Start,Target->GetActorLocation(),Camera->GetActorLocation(),Rotation);
            if(E.Definition->GetBoolField(TEXT("hit_only")))
            {
                TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* Component:Components)Component->SetVisibility(bHit,true);
            }
        }
        if(bForbidVisual||bParalysisVisual||bPoisonVisual)
        {
            if(bParalysisVisual)
            {
                const FVector Start=Caster->GetActorLocation()+Rotation.RotateVector(Vector(Data,TEXT("seed_launch_source"))+FVector(0,6,4)-SourceCaster)+LaunchOffset;
                ParalysisVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,Frame,Start,Target->GetActorLocation(),Camera->GetActorLocation());
            }
            else if(bPoisonVisual)
            {
                const FVector Start=Caster->GetActorLocation()+Rotation.RotateVector(Vector(Data,TEXT("seed_launch_source"))+FVector(0,6,4)-SourceCaster)+LaunchOffset;
                PoisonVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,Frame,Start,Target->GetActorLocation(),Camera->GetActorLocation());
            }
            else ForbidVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,Frame,Target->GetActorLocation(),Camera->GetActorLocation());
        }
        if(bVariantFamily||bForbidVisual||bParalysisVisual||bPoisonVisual)
        {
            TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());
            for(auto* Component:Components)Component->SetVisibility(bVariantVisible,true);
        }
        if(E.Definition->GetBoolField(TEXT("hit_only")))E.Actor->SetActorHiddenInGame(E.bNativeHidden||!bHit);
    }
    if(Camera.IsValid()&&bVariantVisible)
    {
        auto& PP=Camera->GetCineCameraComponent()->PostProcessSettings;
        PP.BloomIntensity=Curve(TEXT("PostProcessSettings.BloomIntensity"));PP.VignetteIntensity=Curve(TEXT("PostProcessSettings.VignetteIntensity"));
        if(Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("curves"))->HasField(TEXT("PostProcessSettings.AutoExposureBias")))
            PP.AutoExposureBias=Curve(TEXT("PostProcessSettings.AutoExposureBias"),OriginalPost.AutoExposureBias);
    }
}
bool UDragonSpellVfx::UpdateCameraProjection(FString& Error)
{
    if(!Camera.IsValid())return true;
    for(auto& E:Effects)
    {
        const TSharedPtr<FJsonObject>* Top=nullptr;
        if(!E.Actor.IsValid()||!E.Anchor.IsValid()||!E.Definition->TryGetObjectField(TEXT("view_top"),Top))continue;
        const double First=(*Top)->GetNumberField(TEXT("first")),Last=(*Top)->GetNumberField(TEXT("last"));
        const auto Base=E.Anchor->GetComponentTransform();
        double Offset=E.ViewTopOffset;
        if(!E.bViewTopCaptured)
        {
            const FVector Start=Base.TransformPosition(Vector(*Top,TEXT("native_start")));
            double Z=0;const double Fov=Camera->GetCineCameraComponent()->GetVerticalFieldOfView();
            if(!DragonSpellViewTop(Camera->GetActorLocation(),Camera->GetActorQuat(),Fov,Start,(*Top)->GetNumberField(TEXT("margin_cm")),Z))
            {Error=TEXT("落火起點無法落在當前鏡頭內");return false;}
            Offset=Z-Start.Z;
            if(Frame>=First)
            {
                E.bViewTopCaptured=true;E.ViewTopOffset=Offset;E.ViewTopCaptureFrame=Frame;
                E.ViewTopStart=FVector(Start.X,Start.Y,Z);E.ViewTopCamera=Camera->GetActorLocation();
                E.ViewTopRotation=Camera->GetActorRotation();E.ViewTopFov=Fov;
            }
        }
        const double Weight=(*Top)->GetBoolField(TEXT("fall"))?1-FMath::Clamp((Frame-First)/(Last-First),0.,1.):1.;
        // Rebase has restored the authored anchor this frame. Only start height
        // changes; the source landing point, seven-frame fall and five timings stay.
        E.Anchor->SetWorldLocation(Base.GetLocation()+FVector(0,0,Offset*Weight));
    }
    UpdateStorm(bStormHit);
    if(!UpdateHoly(bHolyHit,Error))return false;
    // The director applies its final composition and camera motion after
    // Update/Rebase. Refresh camera-dependent shaders in this existing post-
    // camera phase, using the final per-effect anchor and current camera.
    for(auto& E:Effects)if(E.WorldMaterial.IsValid()&&E.Anchor.IsValid())
        DragonSpellWorldSpace(E.WorldMaterial.Get(),E.Anchor->GetComponentTransform(),E.Definition,Camera->GetActorLocation());
    return true;
}
bool UDragonSpellVfx::CharacterCastOutlet(FTransform& Out)const
{
    const TArray<TSharedPtr<FJsonValue>>* Points=nullptr;
    if(!CasterDefinition||!CasterDefinition->TryGetArrayField(TEXT("cast_outlet"),Points)||Points->IsEmpty())return false;
    FVector Position=FVector::ZeroVector,Axis=FVector::UpVector;
    auto Read=[](const TArray<TSharedPtr<FJsonValue>>& P,int32 Index){const auto& V=P[Index]->AsArray();return FVector(V[0]->AsNumber(),V[1]->AsNumber(),V[2]->AsNumber());};
    for(int32 I=0;I<Points->Num();++I)
    {
        const auto& A=(*Points)[I]->AsArray();Position=Read(A,1);Axis=Read(A,2);
        if(I+1<Points->Num()&&CasterBodyTime<=(*Points)[I+1]->AsArray()[0]->AsNumber())
        {
            const auto& B=(*Points)[I+1]->AsArray();const double T=FMath::Clamp((CasterBodyTime-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()),0.,1.);
            Position=FMath::Lerp(Position,Read(B,1),T);Axis=FMath::Lerp(Axis,Read(B,2),T);break;
        }
    }
    // Existing curves use the shared spell's source coordinates. Curves
    // exported from the character itself must follow its facing, including
    // enemy-right casts, independently of the target's diagonal offset.
    FString Space;CasterDefinition->TryGetStringField(TEXT("cast_outlet_space"),Space);
    const FQuat OutletRotation=Space==TEXT("character")?Caster->GetActorQuat():Rotation;
    const FVector ScaledPosition=Space==TEXT("character")?Position*Caster->GetActorScale3D():Position;
    Out=FTransform(OutletRotation*FQuat::FindBetweenNormals(FVector::UpVector,Axis.GetSafeNormal()),Caster->GetActorLocation()+OutletRotation.RotateVector(ScaledPosition),FVector::OneVector);
    return true;
}
FTransform UDragonSpellVfx::CasterOutlet()const
{
    if(NativeCasterOutletData)
    {
        auto* Mesh=Caster->GetSkeletalMeshComponent();const auto& D=NativeCasterOutletData;
        const auto Socket=Mesh->GetSocketTransform(FName(*D->GetStringField(TEXT("bone"))),RTS_World);
        const auto Point=Vector(D,TEXT("offset"));
        const FVector Position=D->GetStringField(TEXT("space"))==TEXT("bone")?Socket.TransformPosition(Point):Socket.GetLocation()+Mesh->GetComponentTransform().TransformVector(Point);
        return FTransform(Socket.GetRotation(),Position,FVector::OneVector);
    }
    if(HolyData)return HolyOutlet();
    FTransform Authored;
    if(CharacterCastOutlet(Authored))return Authored;
    return Caster->GetSkeletalMeshComponent()->GetSocketTransform(TEXT("hand_r"),RTS_World);
}
bool UDragonSpellVfx::Update(double Seconds,bool bHit,FString& Error)
{
    if(bStopped||!Player)return false;
    if(MissVariant)
    {
        bVariantVisible=bHit;MissVariant->bVariantVisible=!bHit;MissVariant->SetCasterBodyTime(CasterBodyTime);
        if(!MissVariant->Update(Seconds,bHit,Error))return false;
    }
    const double PreviousTime=Frame/Data->GetNumberField(TEXT("fps"));
    Frame=FMath::Clamp(Seconds*Data->GetNumberField(TEXT("fps")),0.,Data->GetNumberField(TEXT("frames"))-1.000001);
    Rebase(bHit);
    if(!UpdateHoly(bHit,Error))return false;
    Player->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float((Frame+NativeStartFrame)/Data->GetNumberField(TEXT("fps"))),EUpdatePositionMethod::Play));
    for(auto& E:Effects)
    {
        if(!E.Actor.IsValid()){Error=TEXT("法術演員提前失效");return false;}
        E.NativePose=E.Actor->GetRootComponent()->GetRelativeTransform();
        if(bStatusVisual||!E.Definition->GetBoolField(TEXT("hit_only")))E.bNativeHidden=E.Actor->IsHidden();
    }
    Rebase(bHit);
    UpdateStorm(bHit);
    if(!UpdateHoly(bHit,Error))return false;
    UpdateVolumeStreaming(Frame/Data->GetNumberField(TEXT("fps"))-PreviousTime);
    return true;
}
bool UDragonSpellVfx::RegisterVolume(UHeterogeneousVolumeComponent* Volume,FString& Error,int32 LastRequiredFrame,int32 FirstRequiredFrame)
{
    if(!Volume){Error=TEXT("體積特效組件不存在");return false;}
    UMaterialInterface* Material=Volume->GetMaterial(0);TArray<FMaterialParameterInfo> Infos;TArray<FGuid> Ids;
    if(Material)Material->GetAllSparseVolumeTextureParameterInfo(Infos,Ids);
    bool Found=false;
    for(const auto& Info:Infos)
    {
        USparseVolumeTexture* Texture=nullptr;Material->GetSparseVolumeTextureParameterValue(FHashedMaterialParameterInfo(Info),Texture);
        auto* Streamable=Cast<UStreamableSparseVolumeTexture>(Texture);if(!Streamable)continue;Found=true;
        if(Volumes.ContainsByPredicate([&](const auto& V){return V.Component==Volume&&V.Texture==Streamable;}))continue;
        FDragonSpellVolume V;V.Texture=Streamable;V.Component=Volume;V.FirstFrame=V.PreviousFrame=Volume->Frame;V.Key=GetTypeHash(Volume);V.FirstRequiredFrame=FirstRequiredFrame;V.LastRequiredFrame=LastRequiredFrame;Volumes.Add(V);
    }
    if(!Found){Error=TEXT("體積特效缺少已載入的 SVT");return false;}
    AddTickPrerequisiteComponent(Volume);bVolumeReady=false;return true;
}
bool UDragonSpellVfx::PrepareWholeClipResidency(FString& Error)
{
    if(!ClipPools.IsEmpty())return true;
    TArray<FDragonSvtClipPool> Wanted;uint64 Total=0;
    double Window=0;if(Data)Data->TryGetNumberField(TEXT("volume_window_frames"),Window);
    const int32 WindowFrames=FMath::Clamp(int32(Window),0,120);
    int32 MaximumSpread=0;if(Data)Data->TryGetNumberField(TEXT("volume_max_frame_spread"),MaximumSpread);
    if(MaximumSpread<0||MaximumSpread>144){Error=TEXT("體積多實例幀差上界無效");return false;}
    for(const auto& V:Volumes)if(V.Texture.IsValid()&&V.LastRequiredFrame>=0)
    {
        auto* P=Wanted.FindByPredicate([&](const auto& X){return X.Texture==V.Texture;});
        if(!P){FDragonSvtClipPool N;N.Texture=V.Texture;P=&Wanted.Add_GetRef(N);}
        P->FirstFrame=FMath::Min(P->FirstFrame,FMath::Clamp(V.FirstRequiredFrame,0,V.Texture->GetNumFrames()-1));
        P->LastFrame=FMath::Max(P->LastFrame,FMath::Clamp(V.LastRequiredFrame,0,V.Texture->GetNumFrames()-1));
    }
    for(auto& P:Wanted)
    {
        auto* T=P.Texture.Get();uint64 Tiles=0,Maximum=1,MaxFrameChannelVoxels=0;int32 Roots=0;
        const uint64 ABytes=GPixelFormats[T->FormatA].BlockBytes,BBytes=GPixelFormats[T->FormatB].BlockBytes;
        const uint64 PaddedVoxels=SPARSE_VOLUME_TILE_RES_PADDED*SPARSE_VOLUME_TILE_RES_PADDED*SPARSE_VOLUME_TILE_RES_PADDED;
        const uint64 OccupancyBytes=((PaddedVoxels+31)/32)*4*((ABytes>0)+(BBytes>0));
        for(int32 F=0;F<T->GetNumFrames();++F)
        {
            const auto* R=T->GetFrame(F)->GetResources();const uint64 N=R->StreamingMetaData.GetNumTiles();Maximum=FMath::Max(Maximum,N);
            if(F>=P.FirstFrame&&F<=P.LastFrame)
            {
                Tiles+=N;
                uint64 FrameA=0,FrameB=0;
                for(uint32 Tile=0;Tile<N;++Tile)
                {
                    const uint64 TileBytes=uint64(R->StreamingMetaData.TileDataOffsets[Tile+1])-R->StreamingMetaData.TileDataOffsets[Tile];
                    const uint64 VA=R->StreamingMetaData.NumVoxelsA[Tile];
                    const uint64 VB=BBytes?(TileBytes-OccupancyBytes-VA*ABytes)/BBytes:0;
                    FrameA+=VA;FrameB+=VB;
                }
                MaxFrameChannelVoxels=FMath::Max(MaxFrameChannelVoxels,FMath::Max(FrameA,FrameB));
            }
            if(!R->Topology.MipInfo.IsEmpty()&&R->Topology.MipInfo.Last().PageCount>0)++Roots;
        }
        constexpr uint64 NativeBatchLimit=1ull<<27;
        P.MaxSafePendingFrames=MaxFrameChannelVoxels>0?FMath::Clamp(int32((NativeBatchLimit-1)/MaxFrameChannelVoxels),1,8):8;
        int32 Instances=0;for(const auto& V:Volumes)if(V.Texture==P.Texture)++Instances;
        P.WindowFrames=WindowFrames;P.MaximumFrameSpread=Instances>1?MaximumSpread:0;
        int32 SpellId=-1;if(Data)Data->TryGetNumberField(TEXT("spell"),SpellId);
        P.bNativePriorityPrefetch=WindowFrames>0&&SpellId==2;
        if(P.WindowFrames>0)
        {
            // Capacity includes a full lookahead, two preceding frames and
            // in-flight uploads. Size the worst interval, not average density.
            uint64 PeakTiles=0,Running=0;TArray<uint64> Counts;
            for(int32 F=P.FirstFrame;F<=P.LastFrame;++F)Counts.Add(T->GetFrame(F)->GetResources()->StreamingMetaData.GetNumTiles());
            const int32 CapacityFrames=P.WindowFrames+P.MaximumFrameSpread+8;
            for(int32 I=0;I<Counts.Num();++I)
            {Running+=Counts[I];if(I>=CapacityFrames)Running-=Counts[I-CapacityFrames];PeakTiles=FMath::Max(PeakTiles,Running);}
            Tiles=PeakTiles;
            const TSharedPtr<FJsonObject>* Plans=nullptr;const TArray<TSharedPtr<FJsonValue>>* Cases=nullptr;
            if(Data&&Data->TryGetObjectField(TEXT("volume_disjoint_reservations"),Plans)&&(*Plans)->TryGetArrayField(T->GetPathName(),Cases))
            {
                uint64 UnionPeak=0;
                if(Cases->IsEmpty()){Error=TEXT("體積離散預載計畫缺失");return false;}
                for(const auto& Case:*Cases)
                {
                    TSet<int32> Frames;
                    for(const auto& Row:Case->AsArray())
                    {
                        const auto& Range=Row->AsArray();
                        if(Range.Num()!=2||Range[0]->AsNumber()<P.FirstFrame||Range[1]->AsNumber()>P.LastFrame||Range[1]->AsNumber()<Range[0]->AsNumber())
                        {Error=TEXT("體積離散預載範圍無效");return false;}
                        for(int32 F=Range[0]->AsNumber();F<=Range[1]->AsNumber();++F)Frames.Add(F);
                    }
                    uint64 Sum=0;for(int32 F:Frames)Sum+=Counts[F-P.FirstFrame];UnionPeak=FMath::Max(UnionPeak,Sum);
                }
                Tiles=UnionPeak;P.bDisjointWindows=true;P.ReservationCases=Cases->Num();
            }
        }
        if(P.bNativePriorityPrefetch)
        {
            // Native prefetch wraps at the asset boundary. Account for that
            // before setting the same platform-capped pool, never assume the
            // authored last frame also ends the underlying texture.
            if(!P.bDisjointWindows)
            {
                const int32 Capacity=FMath::Min(T->GetNumFrames(),P.WindowFrames+P.MaximumFrameSpread+8);
                uint64 Peak=0,Running=0;TArray<uint64> All;
                for(int32 F=0;F<T->GetNumFrames();++F)All.Add(T->GetFrame(F)->GetResources()->StreamingMetaData.GetNumTiles());
                for(int32 I=0;I<All.Num()+Capacity-1;++I)
                {Running+=All[I%All.Num()];if(I>=Capacity)Running-=All[(I-Capacity)%All.Num()];Peak=FMath::Max(Peak,Running);}
                Tiles=FMath::Max(Tiles,Peak);
            }
            else
            {
                TSet<int32> Outside;
                for(int32 I=1;I<P.WindowFrames;++I)
                {const int32 F=(P.LastFrame+I)%T->GetNumFrames();if(F<P.FirstFrame||F>P.LastFrame)Outside.Add(F);}
                for(int32 F:Outside)Tiles+=T->GetFrame(F)->GetResources()->StreamingMetaData.GetNumTiles();
            }
        }
        P.OriginalFactor=T->StreamingPoolSizeFactor;
        P.OriginalPrefetchFrames=T->NumberOfPrefetchFrames;P.RequiredTiles=Tiles;
        P.OriginalPrefetchStep=T->PrefetchPercentageStepSize;P.OriginalPrefetchBias=T->PrefetchPercentageBias;
        P.RequiredFactor=FMath::Max(P.OriginalFactor,float(double(Tiles+Maximum)/Maximum));
        P.RequiredFactor=FMath::Min(P.RequiredFactor,float(T->GetNumFrames()));
        const uint64 Capacity=Roots+FMath::CeilToInt64(double(Maximum)*P.RequiredFactor);
        // Engine rounds its physical tile atlas to a trimmed cube. A whole
        // cube is a conservative memory bound, including padded 18^3 tiles.
        uint64 Side=1;while(Side*Side*Side<Capacity)++Side;
        // Mirror the installed UE atlas bounds before enqueueing requests.
        // A clamped pool can otherwise wait forever for evicted early frames.
        uint64 X=Side,Y=Side,Z=Side;
        while(X*Y*(Z-1)>Capacity)--Z;
        while(X*(Y-1)*Z>Capacity)--Y;
        while((X-1)*Y*Z>Capacity)--X;
        const uint64 MaxVoxelBytes=FMath::Max(GPixelFormats[T->FormatA].BlockBytes,GPixelFormats[T->FormatB].BlockBytes);
        const uint64 TileVoxels=SPARSE_VOLUME_TILE_RES_PADDED*SPARSE_VOLUME_TILE_RES_PADDED*SPARSE_VOLUME_TILE_RES_PADDED;
        const auto* Reserved=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.UseReservedResources"));
        const bool HasReserved=GRHIGlobals.ReservedResources.SupportsVolumeTextures&&Reserved&&Reserved->GetInt()!=0;
        uint64 MaxBytes=HasReserved?2048ull*2048*2048*MaxVoxelBytes:2048ull*1024*1024;
        const auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.ReservedResourcesMemoryLimit"));
        if(HasReserved&&Limit&&Limit->GetInt()>0)MaxBytes=FMath::Min(MaxBytes,uint64(Limit->GetInt())*1024*1024);
        if(X*SPARSE_VOLUME_TILE_RES_PADDED>2048||Y*SPARSE_VOLUME_TILE_RES_PADDED>2048||Z*SPARSE_VOLUME_TILE_RES_PADDED>2048||X*Y*Z*TileVoxels*MaxVoxelBytes>MaxBytes)
        {Error=FString::Printf(TEXT("%s 的實際幀區間 %d–%d 超過本機單一體積紋理池容量"),*T->GetName(),P.FirstFrame,P.LastFrame);return false;}
        const uint64 VoxelBytes=GPixelFormats[T->FormatA].BlockBytes+GPixelFormats[T->FormatB].BlockBytes;
        P.Bytes=Side*Side*Side*uint64(SPARSE_VOLUME_TILE_RES_PADDED*SPARSE_VOLUME_TILE_RES_PADDED*SPARSE_VOLUME_TILE_RES_PADDED)*VoxelBytes;Total+=P.Bytes;
    }
    const uint64 Budget=FMath::Min<uint64>(8ull*1024*1024*1024,FPlatformMemory::GetConstants().TotalPhysical/8);
    if(Total>Budget){Error=FString::Printf(TEXT("完整體積特效預載需要 %.0f MiB，超過本機 %.0f MiB 預算"),double(Total)/(1024*1024),double(Budget)/(1024*1024));return false;}
    ClipPools=MoveTemp(Wanted);ClipPoolBytes=Total;
    int32 MinSafePending=8;
    bool bHasNativePriorityPrefetch=false;
    for(const auto& P:ClipPools)
    {
        MinSafePending=FMath::Min(MinSafePending,P.MaxSafePendingFrames);
        bHasNativePriorityPrefetch|=P.bNativePriorityPrefetch;
    }
    bStrictSvtPendingCap=(MinSafePending<8);
    // Batch 208/209: Scope 8 MiB SVT IO chunk size for ultra-dense SVTs (2^27 voxel SRV cap)
    // and ALL windowed VDB spells/skills (including GS02 fire) so RenderThread tile installs
    // stay bounded (~30-60 MiB instead of 150-270 MiB bursts) while preserving 100% Mip0 residency.
    if(bStrictSvtPendingCap||WindowFrames>0)
        AcquireScopedSvtRequestSizeKiB(OwnedSvtPendingCap,8192);
    if(WindowFrames>0)
    {
        // UE's bandwidth setting chooses lower mips before any actual IO.
        // This bounded cache requests exact frames asynchronously; disabling
        // that quality heuristic here does not bypass the platform pool cap.
        auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.BandwidthLimit"));
        if(!Limit){Error=TEXT("找不到體積流送頻寬設定");return false;}
        OriginalSvtBandwidthLimit=Limit->GetInt();Limit->Set(0,ECVF_SetByCode);
    }
    for(auto& P:ClipPools)
    {
        auto* T=P.Texture.Get();T->StreamingPoolSizeFactor=P.RequiredFactor;
        // Exact authored-frame preload owns lookahead for this short clip.
        // Fresh static UE instances otherwise prefetch forward three frames,
        // including unused frames beyond LastFrame that can evict early tiles.
        T->NumberOfPrefetchFrames=P.bNativePriorityPrefetch?P.WindowFrames-1:0;
        if(P.bNativePriorityPrefetch){T->PrefetchPercentageStepSize=0;T->PrefetchPercentageBias=0;}
        UE::SVT::GetStreamingManager().Remove_GameThread(T);UE::SVT::GetStreamingManager().Add_GameThread(T);
    }
    // The loading gate requests every authored frame asynchronously first.
    // During playback the native blocking flag is then a residency guarantee:
    // all these frames are already present, with no new disk load or mip drop.
    bool PreserveNonBlocking=false;if(Data)Data->TryGetBoolField(TEXT("preserve_volume_nonblocking"),PreserveNonBlocking);
    if(!PreserveNonBlocking)for(auto& V:Volumes)if(V.Component.IsValid()&&V.LastRequiredFrame>=0)V.Component->bIssueBlockingRequests=true;
    return true;
}
void UDragonSpellVfx::RequestClipFrames(int32 Count)
{
    // Native whole-frame reads have equal priority when prefetch is disabled.
    // Do not enqueue the entire missing window: the native unstable tile sort
    // can select distant frames repeatedly while a current frame remains absent.
    // Keep every resident frame alive and hold a bounded, persistent set of
    // nearest missing frames until their completion is observed on the render
    // thread. The ledger also covers the one-frame delay in that observation.
    // A static instance's first request assumes forward playback. Seed
    // all GS02 frame keys at the resident root mip and refresh them each
    // update. Root requests have no streaming IO; subsequent full-mip
    // keepalive requests on the same fixed key no longer extend prefetch.
    for(const auto& P:ClipPools)if(P.bNativePriorityPrefetch)if(auto* T=P.Texture.Get())
    {
        const float RootMip=FMath::Max(0,T->GetNumMipLevels()-1);
        for(int32 F=0;F<T->GetNumFrames();++F)
        {
            if(T->GetFrame(F)->GetResources()->StreamingMetaData.GetNumTiles()==0)continue;
            const uint32 Key=HashCombine(GetTypeHash(T),uint32(F)^0x505245u);
            UE::SVT::GetStreamingManager().Request_GameThread(T,Key,0.f,float(F),RootMip,UE::SVT::EStreamingRequestFlags::HasFrameRate);
        }
    }
    bool Ordered=bVolumeReady&&bPlaybackRequested;
    for(const auto& P:ClipPools)if(P.WindowFrames>0&&P.Texture.IsValid()&&!CachedFrameResidency.Contains(FName(*P.Texture->GetPathName())))Ordered=false;
    struct FCandidate {int32 Pool,Frame,Distance;};TArray<FCandidate> Candidates;
    PendingSvtFrames=DeferredSvtFrames=0;
    const auto Send=[](UStreamableSparseVolumeTexture* T,int32 F,UE::SVT::EStreamingRequestFlags Flags)
    {
        const uint32 Key=HashCombine(GetTypeHash(T),uint32(F)^0x505245u);
        UE::SVT::GetStreamingManager().Request_GameThread(T,Key,0.f,float(F),0.f,Flags);
    };
    for(int32 PoolIndex=0;PoolIndex<ClipPools.Num();++PoolIndex)
    {
        auto& P=ClipPools[PoolIndex];auto* T=P.Texture.Get();if(!T)continue;
        int32 First=P.FirstFrame,Last=P.LastFrame;
        if(P.WindowFrames>0)
        {
            int32 Earliest=P.LastFrame,Latest=P.FirstFrame;bool Found=false;
            if(bPlaybackRequested)for(const auto& V:Volumes)if(V.Texture==P.Texture&&V.Component.IsValid())
            {
                const int32 Current=FMath::Clamp(FMath::FloorToInt(V.Component->Frame),P.FirstFrame,P.LastFrame);
                Earliest=FMath::Min(Earliest,Current);Latest=FMath::Max(Latest,Current);Found=true;
            }
            if(!Found)Earliest=Latest=P.FirstFrame;
            // Include hidden windup instances so their first visible frame is ready.
            First=FMath::Max(P.FirstFrame,Earliest-2);Last=FMath::Min(P.LastFrame,Latest+P.WindowFrames-1);
        }
        TSet<int32> FrameSet;
        if(P.bDisjointWindows&&bPlaybackRequested)
        {
            for(const auto& V:Volumes)if(V.Texture==P.Texture&&V.Component.IsValid())
            {
                const int32 Current=FMath::Clamp(FMath::FloorToInt(V.Component->Frame),P.FirstFrame,P.LastFrame);
                for(int32 F=FMath::Max(P.FirstFrame,Current-2);F<=FMath::Min(P.LastFrame,Current+P.WindowFrames-1);++F)FrameSet.Add(F);
            }
        }
        else for(int32 F=First;F<=Last;++F)FrameSet.Add(F);
        const auto* Residency=CachedFrameResidency.Find(FName(*T->GetPathName()));
        const auto Resident=[&](int32 F){return Residency&&Residency->IsValidIndex(F)&&(*Residency)[F]>=.99999f;};
        if(Ordered&&P.WindowFrames>0)
        {
            for(auto It=P.PendingFrames.CreateIterator();It;++It)
                if(!FrameSet.Contains(*It)||Resident(*It))It.RemoveCurrent();
            PendingSvtFrames+=P.PendingFrames.Num();
        }
        TArray<int32> FrameList=FrameSet.Array();FrameList.Sort();
        for(int32 F:FrameList)
        {
            if(T->GetFrame(F)->GetResources()->StreamingMetaData.GetNumTiles()==0)continue;
            if(Count--<=0)return;
            auto Flags=UE::SVT::EStreamingRequestFlags::HasFrameRate;
            if(P.WindowFrames==0)Flags|=UE::SVT::EStreamingRequestFlags::Blocking;
            if(P.bNativePriorityPrefetch&&bVolumeReady&&bPlaybackRequested)
            {
                // The primed fixed-frame keys preserve all resident lookahead
                // without recursively prefetching a second window. Missing
                // future frames retain the real component's distance priority.
                if(Resident(F))Send(T,F,Flags);
                continue;
            }
            if(!Ordered||P.WindowFrames==0||Resident(F)||P.PendingFrames.Contains(F))
            {Send(T,F,Flags);continue;}
            int32 Distance=MAX_int32;
            for(const auto& V:Volumes)if(V.Texture==P.Texture&&V.Component.IsValid())
            {
                const int32 Current=FMath::Clamp(FMath::FloorToInt(V.Component->Frame),P.FirstFrame,P.LastFrame);
                if(F>=Current)Distance=FMath::Min(Distance,F-Current);
            }
            // Missing obsolete history must not compete with future playback.
            if(Distance!=MAX_int32)Candidates.Add({PoolIndex,F,Distance});
        }
    }
    if(Ordered)
    {
        Candidates.StableSort([](const auto& A,const auto& B){return A.Distance<B.Distance;});
        static const IConsoleVariable* Slots=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.MaxPendingRequests"));
        const int32 Capacity=bStrictSvtPendingCap?2:FMath::Clamp((Slots?Slots->GetInt():8)-2,1,6);
        for(const auto& C:Candidates)
        {
            auto& P=ClipPools[C.Pool];
            const int32 PoolCapacity=P.MaxSafePendingFrames<8?2:Capacity;
            if(PendingSvtFrames>=Capacity||P.PendingFrames.Num()>=PoolCapacity){++DeferredSvtFrames;continue;}
            P.PendingFrames.Add(C.Frame);++PendingSvtFrames;
            Send(P.Texture.Get(),C.Frame,UE::SVT::EStreamingRequestFlags::HasFrameRate);
        }
    }
}
void UDragonSpellVfx::PollVolumeResidency()
{
    if(RuntimeVolumeQuery&&RuntimeVolumeQuery->Done.Load())
    {
        RuntimeVolumeResidency=RuntimeVolumeQuery->Minimum;RequestedSvtBandwidth=RuntimeVolumeQuery->RequestedBandwidth;
        SvtBandwidthLimit=RuntimeVolumeQuery->BandwidthLimit;SvtBandwidthScale=RuntimeVolumeQuery->BandwidthScale;
        for(auto& Pair:RuntimeVolumeQuery->Residency)CachedFrameResidency.Add(Pair.Key,MoveTemp(Pair.Value));
        RuntimeVolumeQuery.Reset();
    }
}
bool UDragonSpellVfx::CanAdvanceSpell(double Seconds,double Delta)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=2)return true;
    TMap<UHeterogeneousVolumeComponent*,float> Frames;
    const double Native=FMath::Clamp(Seconds*Data->GetNumberField(TEXT("fps")),0.,Data->GetNumberField(TEXT("frames"))-1.000001)+NativeStartFrame;
    for(const auto& E:Effects)if(E.Actor.IsValid())
        if(auto* V=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>())
            Frames.Add(V,FDragonFireMapTimeline::BattleVolumeFrame(E.Definition->GetStringField(TEXT("label"))==TEXT("GSFX_PV_Breath"),Native));
    return CanAdvanceVolumes(Frames,Delta);
}
bool UDragonSpellVfx::CanAdvanceVolumes(const TMap<UHeterogeneousVolumeComponent*,float>& Frames,double Delta)
{
    if(!ClipPools.ContainsByPredicate([](const auto& P){return P.bNativePriorityPrefetch;}))return true;
    PollVolumeResidency();bool Ready=true;
    for(auto& V:Volumes)if(V.Texture.IsValid()&&V.Component.IsValid())
    {
        const float* Next=Frames.Find(V.Component.Get());
        if(!Next){Ready=false;continue;}
        auto* T=V.Texture.Get();const auto* Residency=CachedFrameResidency.Find(FName(*T->GetPathName()));
        // Cover both sides of float/Sequencer tick rounding. These are exact
        // primed keys: no second prefetch window and no blocking IO request.
        const int32 First=FMath::Clamp(FMath::FloorToInt(*Next),0,T->GetNumFrames()-1);
        const int32 Last=FMath::Clamp(FMath::CeilToInt(*Next),0,T->GetNumFrames()-1);
        for(int32 F=First;F<=Last;++F)
        {
            if(T->GetFrame(F)->GetResources()->StreamingMetaData.GetNumTiles()==0)continue;
            const uint32 Key=HashCombine(GetTypeHash(T),uint32(F)^0x505245u);
            UE::SVT::GetStreamingManager().Request_GameThread(T,Key,0.f,float(F),0.f,UE::SVT::EStreamingRequestFlags::HasFrameRate);
            Ready&=Residency&&Residency->IsValidIndex(F)&&(*Residency)[F]>=.99999f;
        }
    }
    bPlaybackWaiting=!Ready;
    if(Ready)
    {
        for(auto& V:Volumes)if(const float* Next=Frames.Find(V.Component.Get()))V.AdmittedFrame=*Next;
    }
    else
    {
        ++PlaybackWaitTicks;PlaybackWaitSeconds+=Delta;
        // Keep rendering the last complete pose and polling async completion.
        // The caller holds its one presentation clock, including its audio.
        UpdateVolumeStreaming(0.);
    }
    return Ready;
}
void UDragonSpellVfx::UpdateVolumeStreaming(double Delta)
{
    // Hidden volume components do not request their SVT frames. Keep the real
    // playback instance alive throughout windup, then let its normal prefetch
    // follow the authored Frame curve. Use the same component key to avoid
    // multiplying the streaming manager's bandwidth estimate.
    const bool Trace=FParse::Param(FCommandLine::Get(),TEXT("DragonSvtTrace"));
    struct FWanted {FName Name,Identity;int32 Frame,NumFrames;uint32 Key;bool Visible;};TArray<FWanted> Wanted;
    for(auto& V:Volumes)if(V.Texture.IsValid()&&V.Component.IsValid())
    {
        auto* Texture=V.Texture.Get();const float At=V.Component->Frame;
        if(V.AdmittedFrame>=0&&!FMath::IsNearlyEqual(At,V.AdmittedFrame,.001f))
        {
            ++PlaybackPredictionErrors;
            UE_LOG(LogTemp,Error,TEXT("GS02 native volume differs from admitted frame: actual=%.6f admitted=%.6f"),At,V.AdmittedFrame);
        }
        const float Rate=Delta>UE_SMALL_NUMBER?FMath::Abs(At-V.PreviousFrame)/Delta:0.f;V.PreviousFrame=At;
        V.RequestedMip=StreamingMip(Texture,V.Component.Get());V.RequestedRate=Rate;
        const int32 Index=FMath::Clamp(FMath::FloorToInt(At),0,Texture->GetNumFrames()-1);
        const bool Visible=V.Component->IsVisible()&&!V.Component->GetOwner()->IsHidden()&&Texture->GetFrame(Index)->GetResources()->StreamingMetaData.GetNumTiles()>0;
        Wanted.Add({Texture->GetFName(),FName(*Texture->GetPathName()),Index,Texture->GetNumFrames(),V.Key,Visible});
    }
    bPlaybackRequested=true;
    PollVolumeResidency();
    if(!RuntimeVolumeQuery)
    {
        RuntimeVolumeQuery=MakeShared<FDragonSvtQuery,ESPMode::ThreadSafe>();auto Query=RuntimeVolumeQuery;
        ENQUEUE_RENDER_COMMAND(DragonSpellSvtPlayback)([Query,Wanted=MoveTemp(Wanted),Trace](FRHICommandListImmediate& RHICmdList)
        {
            FRDGBuilder Graph(RHICmdList);const auto* Info=UE::SVT::GetStreamingManager().GetStreamingDebugInfo(Graph);
            float Minimum=1;
            for(const auto& W:Wanted)
            {
                float Resident=0;
                for(int32 I=0;I<Info->NumSVTs;++I)
                {
                    const auto& S=Info->SVTs[I];
                    if(!DragonSvtMatches(S,W.Name,W.NumFrames,W.Key)||W.Frame>=S.NumFrames)continue;
                    Resident=S.FrameResidencyPercentages[W.Frame];
                    if(!Query->Residency.Contains(W.Identity))Query->Residency.Add(W.Identity).Append(S.FrameResidencyPercentages,S.NumFrames);
                    if(Trace&&W.Visible&&Resident<.99999f)
                    {
                        FString Window;
                        for(int32 F=FMath::Max(0,W.Frame-8);F<FMath::Min(S.NumFrames,W.Frame+24);++F)
                            Window+=FString::Printf(TEXT(" %d:%.6f/%.6f"),F,S.FrameResidencyPercentages[F],S.FrameStreamingPercentages[F]);
                        UE_LOG(LogTemp,Warning,TEXT("DragonSvtTrace name=%s frames=%d key=%u wanted=%d resident=%.6f window resident/requested:%s"),*W.Name.ToString(),W.NumFrames,W.Key,W.Frame,Resident,*Window);
                    }
                    break;
                }
                if(W.Visible)Minimum=FMath::Min(Minimum,Resident);
            }
            Query->Minimum=Minimum;Query->RequestedBandwidth=Info->RequestedBandwidth;
            Query->BandwidthLimit=Info->BandwidthLimit;Query->BandwidthScale=Info->BandwidthScale;
            Graph.Execute();Query->Done.Store(true);
            if(Trace&&Minimum<.99999f)
            {
                // Diagnostic only: preserve the original pre-update result.
                // Compare the same requested frame after this render frame's
                // SVT upload and heterogeneous-volume rendering have executed.
                auto Handle=MakeShared<FDelegateHandle,ESPMode::ThreadSafe>();
                const uint32 BeforeFrame=GFrameNumberRenderThread;
                *Handle=FCoreDelegates::OnEndFrameRT.AddLambda([Handle,Wanted,Minimum,BeforeFrame]()
                {
                    FRDGBuilder AfterGraph(FRHICommandListExecutor::GetImmediateCommandList());
                    const auto* After=UE::SVT::GetStreamingManager().GetStreamingDebugInfo(AfterGraph);
                    float AfterMinimum=1;
                    for(const auto& W:Wanted)if(W.Visible)
                    {
                        float Resident=0;
                        for(int32 I=0;I<After->NumSVTs;++I)
                        {
                            const auto& S=After->SVTs[I];
                            if(!DragonSvtMatches(S,W.Name,W.NumFrames,W.Key)||W.Frame>=S.NumFrames)continue;
                            Resident=S.FrameResidencyPercentages[W.Frame];break;
                        }
                        AfterMinimum=FMath::Min(AfterMinimum,Resident);
                        UE_LOG(LogTemp,Warning,TEXT("DragonSvtAfterTrace name=%s frames=%d key=%u wanted=%d resident=%.6f before_min=%.6f before_render_frame=%u after_render_frame=%u"),*W.Name.ToString(),W.NumFrames,W.Key,W.Frame,Resident,Minimum,BeforeFrame,GFrameNumberRenderThread);
                    }
                    AfterGraph.Execute();
                    UE_LOG(LogTemp,Warning,TEXT("DragonSvtTiming before=%.6f after=%.6f render_frame=%u same_frame=%d"),Minimum,AfterMinimum,BeforeFrame,int32(BeforeFrame==GFrameNumberRenderThread));
                    FCoreDelegates::OnEndFrameRT.Remove(*Handle);
                });
            }
        });
    }
}
bool UDragonSpellVfx::WarmupNativeReady()
{
    NiagaraReady=NiagaraPending=PendingNativePSOs=PendingMaterialShaders=0;
    TSet<UNiagaraSystem*> Checked;
    for(const auto& E:Effects)if(E.Actor.IsValid())
    {
        if(auto* Decal=E.Actor->FindComponentByClass<UDecalComponent>())
        {Decal->PrecachePSOs();PendingNativePSOs+=Decal->GetPSOPrecacheComponentData().IsPSOPrecaching();}
        TInlineComponentArray<UPrimitiveComponent*> Primitives(E.Actor.Get());
        for(auto* Primitive:Primitives)
        {
            if(auto* FX=Cast<UNiagaraComponent>(Primitive))
            {
                auto* Asset=FX->GetAsset();
                if(!Asset){++NiagaraPending;continue;}
                if(!Checked.Contains(Asset))
                {
                    Checked.Add(Asset);
#if WITH_EDITORONLY_DATA
                    // Exercise an unfinished native compilation without deleting
                    // the user's DDC or changing the accepted effect assets.
                    if(FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit"))&&
                        FParse::Param(FCommandLine::Get(),TEXT("DragonNiagaraCompileAudit"))&&
                        !AuditCompiledSystems.Contains(Asset))
                    {AuditCompiledSystems.Add(Asset);Asset->RequestCompile(true);}
                    else if(Asset->NeedsRequestCompile())Asset->RequestCompile(false);
                    Asset->PollForCompilationComplete();
                    const bool Compiled=!Asset->HasOutstandingCompilationRequests(true);
#else
                    const bool Compiled=true;
#endif
                    if(Compiled&&Asset->IsReadyToRun())++NiagaraReady;else ++NiagaraPending;
#if WITH_EDITOR
                    if(Asset->IsReadyToRun())for(const auto& Handle:Asset->GetEmitterHandles())
                        if(const auto* Emitter=Handle.GetInstance().GetEmitterData())for(auto* Renderer:Emitter->GetRenderers())
                        {
                            TArray<UMaterialInterface*> Used;Renderer->GetUsedMaterials(nullptr,Used);
                            for(auto* Material:Used)if(Material)NativeMaterials.AddUnique(Material);
                        }
#endif
                }
            }
            else for(int32 I=0;I<Primitive->GetNumMaterials();++I)
                if(auto* Material=Primitive->GetMaterial(I))NativeMaterials.AddUnique(Material);
            Primitive->PrecachePSOs();PendingNativePSOs+=Primitive->IsPSOPrecaching();
        }
    }
    if(TargetOverlay)
    {
        NativeMaterials.AddUnique(TargetOverlay);
        if(Target.IsValid())
        {auto* Mesh=Target->GetSkeletalMeshComponent();Mesh->PrecachePSOs();PendingNativePSOs+=Mesh->IsPSOPrecaching();}
    }
#if WITH_EDITOR
    for(UMaterialInterface* Material:NativeMaterials)
    {
        auto* Resource=Material->GetMaterialResource(GMaxRHIShaderPlatform);
        if(!Resource||!Resource->IsGameThreadShaderMapComplete())
        {
            ++PendingMaterialShaders;
            if(Resource&&!RequestedMaterialShaders.Contains(Material))
            {
                RequestedMaterialShaders.Add(Material);
                Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
            }
        }
    }
#endif
    PeakNiagaraPending=FMath::Max(PeakNiagaraPending,NiagaraPending);
    bNativeReady=NiagaraPending==0&&PendingNativePSOs==0&&PendingMaterialShaders==0;
    return bNativeReady;
}
bool UDragonSpellVfx::WarmupReady()
{
    const bool VariantReady=!MissVariant||MissVariant->WarmupReady();
    const bool NativeReady=WarmupNativeReady()&&VariantReady;
    if(bVolumeReady)return NativeReady;
    struct FWanted {FName Name;int32 Frame,NumFrames;UStreamableSparseVolumeTexture* Texture;uint32 Key;};TArray<FWanted> Wanted;
    TSet<FString> Requested;
    for(const auto& V:Volumes)if(auto* Texture=V.Texture.Get())
    {
        const auto* Pool=ClipPools.FindByPredicate([&](const auto& P){return P.Texture==V.Texture;});
        const int32 First=Pool?Pool->FirstFrame:FMath::FloorToInt(V.FirstFrame);
        const int32 Last=Pool?(Pool->WindowFrames>0?FMath::Min(Pool->LastFrame,First+Pool->WindowFrames-1):Pool->LastFrame):First+2;
        for(int32 I=First;I<=Last;++I)
        {
            const int32 Index=FMath::Clamp(I,0,Texture->GetNumFrames()-1);
            if(Texture->GetFrame(Index)->GetResources()->StreamingMetaData.GetNumTiles()==0)continue;
            const FString Identity=Texture->GetPathName()+FString::Printf(TEXT(":%d"),Index);
            if(Requested.Contains(Identity))continue;Requested.Add(Identity);
            // Preload holds static frames. Several effect actors may share one
            // texture/frame: request it once with an explicit zero playback
            // rate, rather than multiplying bandwidth estimates per actor.
            Wanted.Add({Texture->GetFName(),Index,Texture->GetNumFrames(),Texture,HashCombine(GetTypeHash(Texture),uint32(Index)^0x505245u)});
        }
    }
    if(Wanted.IsEmpty()){bVolumeReady=true;return NativeReady;}
    // Keep completed batches requested while loading later batches. Their
    // tiles are already resident, so this incurs no disk read and no async
    // bandwidth estimate; it prevents the allocator treating them as stale.
    RequestClipFrames(ClipPreloadCursor);
    // UE budgets even a static frame as at least one frame per second. Asking
    // for the whole clip simultaneously would permanently downscale every
    // request. Load eight frames at a time under the unchanged IO budget;
    // the scoped pool holds earlier batches until the entire clip is resident.
    int32 BatchStep=8;
    for(const auto& P:ClipPools)BatchStep=FMath::Min(BatchStep,P.MaxSafePendingFrames<8?2:FMath::Max(1,P.MaxSafePendingFrames));
    const int32 BatchFirst=ClipPools.IsEmpty()?0:ClipPreloadCursor;
    const int32 BatchLast=ClipPools.IsEmpty()?Wanted.Num():FMath::Min(BatchFirst+BatchStep,Wanted.Num());
    for(int32 I=BatchFirst;I<BatchLast;++I)
    {
        const auto& W=Wanted[I];const uint32 Key=HashCombine(GetTypeHash(W.Texture),uint32(W.Frame)^0x505245u);
        UE::SVT::GetStreamingManager().Request_GameThread(W.Texture,Key,0.f,float(W.Frame),0.f,UE::SVT::EStreamingRequestFlags::HasFrameRate);
    }
    if(VolumeQuery&&VolumeQuery->Done.Load())
    {
        VolumeResidency=VolumeQuery->Minimum;VolumeFrames=VolumeQuery->Frames;
        RequestedSvtBandwidth=VolumeQuery->RequestedBandwidth;SvtBandwidthLimit=VolumeQuery->BandwidthLimit;
        SvtBandwidthScale=VolumeQuery->BandwidthScale;VolumeWaiting=VolumeQuery->Waiting;
        bVolumeReady=VolumeQuery->Ready;
        if(VolumeQuery->BatchReady&&!ClipPools.IsEmpty())ClipPreloadCursor=FMath::Min(ClipPreloadCursor+BatchStep,Wanted.Num());
        if(bVolumeReady)CachedFrameResidency=MoveTemp(VolumeQuery->Residency);
        VolumeQuery.Reset();if(bVolumeReady)return NativeReady;
    }
    if(!VolumeQuery)
    {
        VolumeQuery=MakeShared<FDragonSvtQuery,ESPMode::ThreadSafe>();auto Query=VolumeQuery;
        // A completed query can advance the cursor above. Inspect that new
        // batch, never enqueue another success for the previous batch.
        const int32 InspectFirst=ClipPools.IsEmpty()?0:ClipPreloadCursor;
        const int32 InspectLast=ClipPools.IsEmpty()?Wanted.Num():FMath::Min(InspectFirst+BatchStep,Wanted.Num());
        ENQUEUE_RENDER_COMMAND(DragonSpellSvtReadiness)([Query,Wanted=MoveTemp(Wanted),InspectFirst,InspectLast](FRHICommandListImmediate& RHICmdList)
        {
            FRDGBuilder Graph(RHICmdList);const auto* Info=UE::SVT::GetStreamingManager().GetStreamingDebugInfo(Graph);
            float Minimum=1;int32 Found=0;bool BatchReady=true;
            for(int32 Index=0;Index<Wanted.Num();++Index)
            {
                const auto& W=Wanted[Index];
                float Resident=0;
                for(int32 I=0;I<Info->NumSVTs;++I)
                {
                    const auto& S=Info->SVTs[I];if(!DragonSvtMatches(S,W.Name,W.NumFrames,W.Key)||W.Frame>=S.NumFrames)continue;
                    Resident=S.FrameResidencyPercentages[W.Frame];++Found;
                    const FName Identity(*W.Texture->GetPathName());
                    if(!Query->Residency.Contains(Identity))Query->Residency.Add(Identity).Append(S.FrameResidencyPercentages,S.NumFrames);
                    break;
                }
                Minimum=FMath::Min(Minimum,Resident);
                if(Index>=InspectFirst&&Index<InspectLast&&Resident<.99999f)BatchReady=false;
                if(Resident<.99999f)Query->Waiting.Add(FString::Printf(TEXT("%s frame %d: %.8f"),*W.Name.ToString(),W.Frame,Resident));
            }
            Query->RequestedBandwidth=Info->RequestedBandwidth;Query->BandwidthLimit=Info->BandwidthLimit;Query->BandwidthScale=Info->BandwidthScale;
            Graph.Execute();Query->Frames=Found;Query->Minimum=Minimum;
            Query->Ready=Found==Wanted.Num()&&Minimum>=.99999f;Query->BatchReady=BatchReady;Query->Done.Store(true);
        });
    }
    return false;
}
double UDragonSpellVfx::Curve(const FString& Name,double Default)const
{
    const TArray<TSharedPtr<FJsonValue>>* Keys=nullptr;
    return Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("curves"))->TryGetArrayField(Name,Keys)?Sample(*Keys,Frame+NativeStartFrame,Default):Default;
}
FRotator UDragonSpellVfx::Shake()const
{
    if(MissVariant&&!bVariantVisible)return MissVariant->Shake();
    const FVector Base=Vector(Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("base")),TEXT("rotation"));
    return FRotator(Curve(TEXT("Rotation.Y"),Base.Y)-Base.Y,Curve(TEXT("Rotation.Z"),Base.Z)-Base.Z,Curve(TEXT("Rotation.X"),Base.X)-Base.X);
}
double UDragonSpellVfx::CameraBob()const
{
    if(MissVariant&&!bVariantVisible)return MissVariant->CameraBob();
    const FVector Base=Vector(Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("base")),TEXT("location"));
    return Curve(TEXT("Location.Z"),Base.Z)-Base.Z;
}
double UDragonSpellVfx::CameraFocalScale()const
{
    if(MissVariant&&!bVariantVisible)return MissVariant->CameraFocalScale();
    const TArray<TSharedPtr<FJsonValue>>* Keys=nullptr;
    if(!Data->GetObjectField(TEXT("camera"))->GetObjectField(TEXT("curves"))->TryGetArrayField(TEXT("CurrentFocalLength"),Keys)||Keys->IsEmpty())return 1.;
    return Curve(TEXT("CurrentFocalLength"),(*Keys)[0]->AsArray()[1]->AsNumber())/FMath::Max(.001,(*Keys)[0]->AsArray()[1]->AsNumber());
}
bool UDragonSpellVfx::EvaluateAuthoredCamera(FVector& OutLocation,FRotator& OutRotation,float& OutFocalLength)const
{
    if(!Data||!Data->HasField(TEXT("camera"))||!Caster.IsValid())return false;
    const auto Cam=Data->GetObjectField(TEXT("camera"));
    const auto Base=Cam->GetObjectField(TEXT("base"));
    const FVector BaseLoc=Vector(Base,TEXT("location"));
    const FVector BaseRot=Vector(Base,TEXT("rotation"));
    const FVector SampledLoc(Curve(TEXT("Location.X"),BaseLoc.X),Curve(TEXT("Location.Y"),BaseLoc.Y),Curve(TEXT("Location.Z"),BaseLoc.Z));
    const FVector SampledRot(Curve(TEXT("Rotation.X"),BaseRot.X),Curve(TEXT("Rotation.Y"),BaseRot.Y),Curve(TEXT("Rotation.Z"),BaseRot.Z));
    const FVector Origin=bFrozenCasterOrigin?FrozenCasterOrigin:Caster->GetActorLocation();
    OutLocation=Origin+Rotation.RotateVector(SampledLoc-SourceCaster);
    OutRotation=(Rotation*FRotator(SampledRot.Y,SampledRot.Z,SampledRot.X).Quaternion()).Rotator();
    double BaseFocal=35.,SourceSensorWidth=36.;
    Cam->TryGetNumberField(TEXT("source_focal_mm"),BaseFocal);
    Cam->TryGetNumberField(TEXT("source_sensor_width"),SourceSensorWidth);
    const double SampledFocal=Curve(TEXT("CurrentFocalLength"),BaseFocal);
    const double ActualSensorWidth=Camera.IsValid()?Camera->GetCineCameraComponent()->Filmback.SensorWidth:SourceSensorWidth;
    OutFocalLength=float(SampledFocal*(ActualSensorWidth/FMath::Max(.001,SourceSensorWidth)));
    return true;
}
void UDragonSpellVfx::Stop()
{
    ReleaseScopedRdgSerialGuard(bOwnsRdgSerialGuard);
    if(bStatusVisual)StatusVisual.Restore();
    if(bForbidVisual)ForbidVisual.Restore();
    if(bParalysisVisual)ParalysisVisual.Restore();
    if(bPoisonVisual)PoisonVisual.Restore();
    if(MissVariant)MissVariant->Stop();
    if(bStopped)return;bStopped=true;
    RestoreEnvironment();
    bPlaybackRequested=false;SetComponentTickEnabled(false);CachedFrameResidency.Empty();
    // Stop already restores ForceRestoreState, including manually evaluated
    // stopped players. ALevelSequenceActor may have stopped/torn down its
    // player earlier in UWorld::EndPlay; RestoreState has no validity guard
    // and asserts on that destroyed shared playback context in cooked games.
    if(IsValid(Player))Player->Stop();
    for(auto& V:Volumes)if(V.Component.IsValid())RemoveTickPrerequisiteComponent(V.Component.Get());
    Volumes.Empty();
    for(auto& P:ClipPools)if(auto* T=P.Texture.Get())
    {
        T->StreamingPoolSizeFactor=P.OriginalFactor;
        T->NumberOfPrefetchFrames=P.OriginalPrefetchFrames;
        T->PrefetchPercentageStepSize=P.OriginalPrefetchStep;T->PrefetchPercentageBias=P.OriginalPrefetchBias;
        UE::SVT::GetStreamingManager().Remove_GameThread(T);UE::SVT::GetStreamingManager().Add_GameThread(T);
    }
    ClipPools.Empty();
    bStrictSvtPendingCap=false;
    ReleaseScopedSvtRequestSizeKiB(OwnedSvtPendingCap);
    if(OriginalSvtBandwidthLimit>=0)
    {if(auto* Limit=IConsoleManager::Get().FindConsoleVariable(TEXT("r.SparseVolumeTexture.Streaming.BandwidthLimit")))Limit->Set(OriginalSvtBandwidthLimit,ECVF_SetByCode);OriginalSvtBandwidthLimit=-1;}
    for(auto& E:Effects)
    {
        if(E.Actor.IsValid())E.Actor->Destroy();
        if(E.Anchor.IsValid())E.Anchor->DestroyComponent();
    }
    Effects.Empty();
    if(bHasTargetOverlay&&Target.IsValid())Target->GetSkeletalMeshComponent()->SetOverlayMaterial(OriginalTargetOverlay);
    if(SequenceActor)SequenceActor->Destroy();
    if(bHasPost&&Camera.IsValid())Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
}
void UDragonSpellVfx::EndPlay(const EEndPlayReason::Type Reason){Stop();Super::EndPlay(Reason);}
void UDragonSpellVfx::BeginDestroy(){bStrictSvtPendingCap=false;ReleaseScopedSvtRequestSizeKiB(OwnedSvtPendingCap);ReleaseScopedRdgSerialGuard(bOwnsRdgSerialGuard);Super::BeginDestroy();}
TSharedRef<FJsonObject> UDragonSpellVfx::Diagnostics()const
{
    auto D=MakeShared<FJsonObject>();
    D->SetBoolField(TEXT("rdg_serial_guard_active"),bOwnsRdgSerialGuard);
    D->SetBoolField(TEXT("variant_visible"),bVariantVisible);D->SetBoolField(TEXT("variant_family"),bVariantFamily);
    TArray<TSharedPtr<FJsonValue>> BranchWeights;
    if(Camera.IsValid())for(const auto& Owned:BranchPostWeights)
        for(const auto& Blend:Camera->GetCineCameraComponent()->PostProcessSettings.WeightedBlendables.Array)
            if(Blend.Object==Owned.Key.Get())BranchWeights.Add(MakeShared<FJsonValueNumber>(Blend.Weight));
    D->SetArrayField(TEXT("branch_post_weights"),BranchWeights);
    D->SetObjectField(TEXT("effect_attachments"),EffectAttachmentDiagnostics());
    if(StormData)D->SetObjectField(TEXT("storm"),StormDiagnostics());
    if(HolyData)D->SetObjectField(TEXT("holy"),HolyDiagnostics());
    if(!PostClocks.IsEmpty())D->SetObjectField(TEXT("post_material_controls"),MaterialClock.Inspect(PostClocks,Frame+NativeStartFrame));
    if(!EnvironmentLights.IsEmpty())D->SetObjectField(TEXT("environment"),EnvironmentDiagnostics());
    if(bForbidVisual||bParalysisVisual||bPoisonVisual){D->SetObjectField(TEXT("hostile_status"),bPoisonVisual?PoisonVisual.Diagnostics():bParalysisVisual?ParalysisVisual.Diagnostics():ForbidVisual.Diagnostics());D->SetBoolField(TEXT("variant_visible"),bVariantVisible);}
    if(MissVariant)D->SetObjectField(TEXT("miss_variant"),MissVariant->Diagnostics());
    int32 DiagSpellId=-1;if(Data)Data->TryGetNumberField(TEXT("spell"),DiagSpellId);
    if(bStatusVisual)D->SetObjectField(TEXT("status_visual"),StatusVisual.Diagnostics());D->SetNumberField(TEXT("spell"),DiagSpellId);
    if(Camera.IsValid())
    {
        const auto& PP=Camera->GetCineCameraComponent()->PostProcessSettings;
        D->SetBoolField(TEXT("gi_screen_traces_enabled"),PP.LumenFinalGatherScreenTraces);
        D->SetBoolField(TEXT("gi_screen_traces_override"),PP.bOverride_LumenFinalGatherScreenTraces);
        D->SetBoolField(TEXT("original_gi_screen_traces_enabled"),OriginalPost.LumenFinalGatherScreenTraces);
        D->SetBoolField(TEXT("original_gi_screen_traces_override"),OriginalPost.bOverride_LumenFinalGatherScreenTraces);
    }
    D->SetNumberField(TEXT("frame"),Frame);D->SetNumberField(TEXT("actors"),Effects.Num());
    D->SetNumberField(TEXT("native_frame"),Frame+NativeStartFrame);
    D->SetNumberField(TEXT("native_material_curves"),MaterialClock.Curves.Num());
    if(OverlayClock.Material.IsValid())D->SetObjectField(TEXT("overlay_clock"),MaterialClock.Inspect({OverlayClock},Frame+NativeStartFrame));
    D->SetBoolField(TEXT("native_ready"),bNativeReady);
    D->SetNumberField(TEXT("niagara_ready"),NiagaraReady);D->SetNumberField(TEXT("niagara_pending"),NiagaraPending);
    D->SetNumberField(TEXT("peak_niagara_pending"),PeakNiagaraPending);
    D->SetNumberField(TEXT("audit_compiled_systems"),AuditCompiledSystems.Num());
    D->SetNumberField(TEXT("pending_native_psos"),PendingNativePSOs);D->SetNumberField(TEXT("pending_material_shaders"),PendingMaterialShaders);
    D->SetNumberField(TEXT("registered_volume_count"),Volumes.Num());
    const bool Windowed=ClipPools.ContainsByPredicate([](const auto& P){return P.WindowFrames>0;});
    D->SetBoolField(TEXT("whole_clip_preloaded"),!ClipPools.IsEmpty()&&!Windowed&&bVolumeReady);
    D->SetBoolField(TEXT("bounded_window_preloaded"),Windowed&&bVolumeReady);
    D->SetNumberField(TEXT("original_svt_bandwidth_limit"),OriginalSvtBandwidthLimit);D->SetNumberField(TEXT("clip_pool_bound_mib"),double(ClipPoolBytes)/(1024*1024));
    D->SetNumberField(TEXT("clip_preload_cursor"),ClipPreloadCursor);
    TArray<TSharedPtr<FJsonValue>> PoolDetails;
    for(const auto& P:ClipPools)if(auto* T=P.Texture.Get())
    {
        auto Item=MakeShared<FJsonObject>();Item->SetStringField(TEXT("texture"),T->GetPathName());
        Item->SetNumberField(TEXT("window_frames"),P.WindowFrames);Item->SetBoolField(TEXT("disjoint_windows"),P.bDisjointWindows);Item->SetNumberField(TEXT("reservation_time_cells"),P.ReservationCases);Item->SetNumberField(TEXT("maximum_frame_spread"),P.MaximumFrameSpread);
        Item->SetNumberField(TEXT("first_frame"),P.FirstFrame);Item->SetNumberField(TEXT("last_frame"),P.LastFrame);Item->SetNumberField(TEXT("required_tiles"),double(P.RequiredTiles));
        Item->SetNumberField(TEXT("bound_mib"),double(P.Bytes)/(1024*1024));Item->SetNumberField(TEXT("pool_factor"),P.RequiredFactor);
        Item->SetNumberField(TEXT("prefetch_frames"),T->NumberOfPrefetchFrames);Item->SetNumberField(TEXT("original_prefetch_frames"),P.OriginalPrefetchFrames);Item->SetNumberField(TEXT("max_safe_pending_frames"),P.MaxSafePendingFrames);
        PoolDetails.Add(MakeShared<FJsonValueObject>(Item));
    }
    D->SetArrayField(TEXT("clip_pools"),PoolDetails);
    TArray<TSharedPtr<FJsonValue>> Waiting;for(const auto& S:VolumeWaiting)Waiting.Add(MakeShared<FJsonValueString>(S));D->SetArrayField(TEXT("svt_waiting"),Waiting);
    D->SetBoolField(TEXT("svt_ready"),bVolumeReady);D->SetNumberField(TEXT("svt_first_frames"),VolumeFrames);D->SetNumberField(TEXT("svt_min_residency"),VolumeResidency);
    D->SetBoolField(TEXT("svt_native_priority_prefetch"),ClipPools.ContainsByPredicate([](const auto& P){return P.bNativePriorityPrefetch;}));
    D->SetNumberField(TEXT("svt_playback_wait_ticks"),PlaybackWaitTicks);
    D->SetNumberField(TEXT("svt_playback_wait_seconds"),PlaybackWaitSeconds);
    D->SetBoolField(TEXT("svt_playback_waiting"),bPlaybackWaiting);
    D->SetNumberField(TEXT("svt_clock_prediction_errors"),PlaybackPredictionErrors);
    D->SetNumberField(TEXT("svt_pending_frames"),PendingSvtFrames);D->SetNumberField(TEXT("svt_deferred_frames"),DeferredSvtFrames);
    D->SetNumberField(TEXT("svt_playback_residency"),RuntimeVolumeResidency);D->SetNumberField(TEXT("svt_requested_mib_s"),RequestedSvtBandwidth);
    D->SetNumberField(TEXT("svt_bandwidth_limit_mib_s"),SvtBandwidthLimit);D->SetNumberField(TEXT("svt_bandwidth_scale"),SvtBandwidthScale);
    int32 Niagara=0,Volume=0,Visible=0;TArray<TSharedPtr<FJsonValue>> ActorData;
    for(const auto& E:Effects)if(E.Actor.IsValid())
    {
        Visible+=!E.Actor->IsHidden();Niagara+=E.Actor->FindComponentByClass<UNiagaraComponent>()!=nullptr;Volume+=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>()!=nullptr;
        auto A=MakeShared<FJsonObject>();A->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));
        if(E.bTarget&&Target.IsValid()&&Camera.IsValid())
            A->SetNumberField(TEXT("target_view_depth_cm"),FVector::DotProduct(E.Actor->GetActorLocation()-Target->GetActorLocation(),(Camera->GetActorLocation()-Target->GetActorLocation()).GetSafeNormal2D()));
        A->SetStringField(TEXT("native_location"),E.NativePose.GetLocation().ToString());A->SetStringField(TEXT("native_rotation"),E.NativePose.Rotator().ToString());A->SetStringField(TEXT("native_scale"),E.NativePose.GetScale3D().ToString());
        A->SetStringField(TEXT("location"),E.Actor->GetActorLocation().ToString());A->SetBoolField(TEXT("hidden"),E.Actor->IsHidden());
        if(!E.NativeMaterialBindings.IsEmpty())A->SetObjectField(TEXT("native_material_clock"),MaterialClock.Inspect(E.NativeMaterialBindings,Frame+NativeStartFrame));
        if(E.NativeNiagaraParameters.Component.IsValid())A->SetObjectField(TEXT("native_niagara_parameters"),E.NativeNiagaraParameters.Inspect());
        if(E.Definition->HasField(TEXT("world_to_source"))&&E.Anchor.IsValid())
            A->SetObjectField(TEXT("native_world_space"),DragonSpellWorldSpaceDiagnostics(E.WorldMaterial.Get(),E.Anchor->GetComponentTransform(),E.Definition,Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector));
        A->SetStringField(TEXT("rotation"),E.Actor->GetActorRotation().ToString());A->SetStringField(TEXT("scale"),E.Actor->GetActorScale3D().ToString());
        A->SetBoolField(TEXT("runtime_anchor"),E.Anchor.IsValid()&&E.Actor->GetRootComponent()->GetAttachParent()==E.Anchor.Get());
        if(E.Definition->HasField(TEXT("view_top")))
        {
            A->SetBoolField(TEXT("view_top_captured"),E.bViewTopCaptured);
            A->SetNumberField(TEXT("view_top_frame"),E.ViewTopCaptureFrame);
            A->SetNumberField(TEXT("view_top_offset"),E.ViewTopOffset);
            A->SetNumberField(TEXT("view_top_fov"),E.ViewTopFov);
            A->SetStringField(TEXT("view_top_start"),E.ViewTopStart.ToString());
            A->SetStringField(TEXT("view_top_camera"),E.ViewTopCamera.ToString());
            A->SetStringField(TEXT("view_top_rotation"),E.ViewTopRotation.ToString());
        }
        const TSharedPtr<FJsonObject>* Echo=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("pose_echo"),Echo)&&Target.IsValid())
        {
            auto* Ghost=E.Actor->FindComponentByClass<USkeletalMeshComponent>();auto* Live=Target->GetSkeletalMeshComponent();
            A->SetStringField(TEXT("pose_echo_mesh"),GetPathNameSafe(Ghost?Ghost->GetSkeletalMeshAsset():nullptr));
            A->SetBoolField(TEXT("pose_echo_shared_mesh"),Ghost&&Ghost->GetSkeletalMeshAsset()==Live->GetSkeletalMeshAsset());
            A->SetNumberField(TEXT("pose_history_samples"),TargetPoseHistory.Samples.Num());
            const auto Expected=TargetPoseHistory.At(Frame-(*Echo)->GetNumberField(TEXT("lag_frames")));
            const auto& Actual=Ghost->GetBoneSpaceTransforms();double MaxPosition=0,MaxAngle=0;
            for(int32 I=0;I<FMath::Min(Expected.Num(),Actual.Num());++I)
            {MaxPosition=FMath::Max(MaxPosition,FVector::Dist(Expected[I].GetTranslation(),Actual[I].GetTranslation()));MaxAngle=FMath::Max(MaxAngle,Expected[I].GetRotation().AngularDistance(Actual[I].GetRotation()));}
            A->SetNumberField(TEXT("echo_pose_bones"),Actual.Num());A->SetNumberField(TEXT("echo_pose_position_error"),MaxPosition);A->SetNumberField(TEXT("echo_pose_angle_error"),MaxAngle);
        }
        if(auto* Light=E.Actor->FindComponentByClass<UPointLightComponent>())
        {
            A->SetStringField(TEXT("light_color"),Light->GetLightColor().ToString());
            A->SetNumberField(TEXT("light_intensity"),Light->Intensity);
            A->SetBoolField(TEXT("light_visible"),Light->IsVisible());
        }
        if(auto* V=E.Actor->FindComponentByClass<UHeterogeneousVolumeComponent>())
        {
            A->SetBoolField(TEXT("volume_blocking_requests"),V->bIssueBlockingRequests);
            A->SetNumberField(TEXT("volume_frame"),V->Frame);A->SetBoolField(TEXT("component_visible"),V->IsVisible());A->SetStringField(TEXT("volume_frame_transform"),V->FrameTransform.ToString());
            A->SetStringField(TEXT("volume_resolution"),V->VolumeResolution.ToString());A->SetStringField(TEXT("bounds"),V->Bounds.ToString());
            A->SetBoolField(TEXT("pivot_at_centroid"),V->bPivotAtCentroid);A->SetBoolField(TEXT("render_state"),V->IsRenderStateCreated());A->SetBoolField(TEXT("should_render"),V->ShouldRender());
            for(const auto& Request:Volumes)if(Request.Component.Get()==V){A->SetNumberField(TEXT("requested_svt_mip"),Request.RequestedMip);A->SetNumberField(TEXT("requested_svt_rate"),Request.RequestedRate);}
            A->SetStringField(TEXT("material"),GetPathNameSafe(V->GetMaterial(0)));A->SetStringField(TEXT("dynamic_material"),GetPathNameSafe(V->MaterialInstanceDynamic));
            if(V->MaterialInstanceDynamic)
            {
                TArray<FMaterialParameterInfo> Infos;TArray<FGuid> Ids;V->MaterialInstanceDynamic->GetAllSparseVolumeTextureParameterInfo(Infos,Ids);
                for(const auto& Info:Infos){USparseVolumeTexture* SVT=nullptr;V->MaterialInstanceDynamic->GetSparseVolumeTextureParameterValue(FHashedMaterialParameterInfo(Info),SVT);A->SetStringField(TEXT("sampled_svt"),GetPathNameSafe(SVT));}
            }
        }
        if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
        {
            A->SetBoolField(TEXT("active"),N->IsActive());A->SetNumberField(TEXT("desired_age"),N->GetDesiredAge());
            const auto Instance=N->GetSystemInstanceController();const bool Valid=Instance.IsValid()&&Instance->IsValid();
            A->SetBoolField(TEXT("system_instance"),Valid);
            if(Valid)
            {A->SetNumberField(TEXT("simulation_age"),Instance->GetAge());A->SetBoolField(TEXT("complete"),Instance->IsComplete());}
        }
        ActorData.Add(MakeShared<FJsonValueObject>(A));
    }
    D->SetNumberField(TEXT("niagara"),Niagara);D->SetNumberField(TEXT("volumes"),Volume);D->SetNumberField(TEXT("visible_actors"),Visible);
    D->SetArrayField(TEXT("effect_state"),ActorData);
    TArray<TSharedPtr<FJsonValue>> Lights;
    for(TActorIterator<AActor> It(GetWorld());It;++It)
    {
        TArray<UPointLightComponent*> Components;It->GetComponents(Components);
        for(auto* Light:Components)if(Light->IsVisible()&&Light->Intensity>0)
        {
            auto Item=MakeShared<FJsonObject>();Item->SetStringField(TEXT("component"),Light->GetPathName());
            Item->SetStringField(TEXT("color"),Light->GetLightColor().ToString());
            Item->SetStringField(TEXT("colored_brightness"),Light->GetColoredLightBrightness().ToString());
            Item->SetBoolField(TEXT("use_temperature"),Light->bUseTemperature);
            Item->SetNumberField(TEXT("temperature"),Light->Temperature);
            Item->SetNumberField(TEXT("indirect_intensity"),Light->IndirectLightingIntensity);
            Item->SetBoolField(TEXT("actor_hidden"),It->IsHidden());
            Item->SetStringField(TEXT("location"),Light->GetComponentLocation().ToString());
            Item->SetNumberField(TEXT("intensity"),Light->Intensity);
            Item->SetNumberField(TEXT("radius"),Light->AttenuationRadius);
            Lights.Add(MakeShared<FJsonValueObject>(Item));
        }
    }
    D->SetArrayField(TEXT("world_point_lights"),Lights);
    D->SetBoolField(TEXT("source_only_damage"),true);return D;
}
