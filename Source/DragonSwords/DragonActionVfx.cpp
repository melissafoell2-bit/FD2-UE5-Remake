#include "DragonActionVfx.h"
#include "BattleBodyAnchors.h"
#include "AuthoredReleaseClock.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "AuthoredProjectileMotion.h"
#include "AuthoredScalarCurve.h"
#include "WindStageMotion.h"
#include "DragonSpellVfx.h"
#include "HeroMoonMotion.h"
#include "Animation/SkeletalMeshActor.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "EngineUtils.h"
#include "Components/DecalComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Dom/JsonObject.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/Material.h"
#include "MaterialShared.h"
#include "ProceduralMeshComponent.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraRendererProperties.h"
#include "ShaderCompilerCore.h"
#include "NiagaraSystemInstanceController.h"
#include "NiagaraDataInterfaceSkeletalMesh.h"
#include "NiagaraFunctionLibrary.h"
#include "Components/PostProcessComponent.h"
#include "Components/PoseableMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Camera/CameraComponent.h"
#include "UObject/UObjectHash.h"
#include "Math/RotationMatrix.h"

namespace {
// UE5.8 IsFullyStreamedIn() emits an advisory ensure at the transient
// non-optional mip boundary, even when the optional bulk is mounted and the
// next request reaches full resolution. Poll the same completion predicate
// without that diagnostic side effect. Keep the existing full-resolution gate;
// do not accept NumNonOptionalLODs or the streaming budget as the target.
bool HasAllPropTextureMips(const UTexture2D* Texture)
{
    const auto& State=Texture->GetStreamableResourceState();
    return !State.IsValid()||!State.bSupportsStreaming||
        int32(State.NumResidentLODs)>=int32(State.MaxNumLODs)-Texture->NumCinematicMipLevels;
}
FVector Vec(const TArray<TSharedPtr<FJsonValue>>& A){return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
FVector Vec(const TSharedPtr<FJsonValue>& V){return Vec(V->AsArray());}
double Curve(const TArray<TSharedPtr<FJsonValue>>& Points,double T)
{return FDragonAuthoredScalarCurve::Sample(Points,T);}
FTransform BoneCurvePose(const TArray<TSharedPtr<FJsonValue>>& Keys,double Frame,double Rate)
{
    const double Index=FMath::Clamp(Frame*Rate,0.,double(Keys.Num()-1));const int32 I=FMath::FloorToInt(Index);
    auto Read=[](const TArray<TSharedPtr<FJsonValue>>& P)
    {return FTransform(FQuat(P[4]->AsNumber(),P[5]->AsNumber(),P[6]->AsNumber(),P[7]->AsNumber()).GetNormalized(),
        FVector(P[1]->AsNumber(),P[2]->AsNumber(),P[3]->AsNumber()),FVector(P[8]->AsNumber(),P[9]->AsNumber(),P[10]->AsNumber()));};
    FTransform T;T.Blend(Read(Keys[I]->AsArray()),Read(Keys[FMath::Min(I+1,Keys.Num()-1)]->AsArray()),Index-I);return T;
}
bool VisibleAt(const TArray<TSharedPtr<FJsonValue>>& Points,double T)
{bool Result=false;for(const auto& P:Points){const auto& K=P->AsArray();if(K[0]->AsNumber()>T)break;Result=K[1]->AsBool();}return Result;}
FVector VectorCurve(const TArray<TSharedPtr<FJsonValue>>& P,double F)
{
    auto Position=[](const TArray<TSharedPtr<FJsonValue>>& A){return FVector(A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber());};
    if(P.IsEmpty())return FVector::ZeroVector;
    if(F<=P[0]->AsArray()[0]->AsNumber())return Position(P[0]->AsArray());
    for(int32 I=1;I<P.Num();++I)if(F<=P[I]->AsArray()[0]->AsNumber())
    {const auto& A=P[I-1]->AsArray();const auto& B=P[I]->AsArray();return FMath::Lerp(Position(A),Position(B),(F-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()));}
    return Position(P.Last()->AsArray());
}
FTransform PoseTransform(const TSharedPtr<FJsonObject>& D)
{
    const auto& Q=D->GetArrayField(TEXT("rotation"));
    return FTransform(FQuat(Q[0]->AsNumber(),Q[1]->AsNumber(),Q[2]->AsNumber(),Q[3]->AsNumber()).GetNormalized(),Vec(D->GetArrayField(TEXT("position"))),Vec(D->GetArrayField(TEXT("scale"))));
}
void TransformCurve(const TArray<TSharedPtr<FJsonValue>>& Points,double T,FVector& Location,FVector& Scale)
{
    if(Points.IsEmpty())return;
    const auto* A=&Points[0]->AsArray();const auto* B=A;
    for(int32 I=1;I<Points.Num();++I){A=&Points[I-1]->AsArray();B=&Points[I]->AsArray();if(T<=(*B)[0]->AsNumber())break;}
    const double Span=(*B)[0]->AsNumber()-(*A)[0]->AsNumber();
    const double K=Span>0?FMath::Clamp((T-(*A)[0]->AsNumber())/Span,0.,1.):1.;
    Location=FMath::Lerp(Vec((*A)[1]),Vec((*B)[1]),K);Scale=FMath::Lerp(Vec((*A)[2]),Vec((*B)[2]),K);
}
}

UMaterialInstanceDynamic* UDragonActionVfx::MakeMaterial(const TSharedPtr<FJsonObject>& Def,FString& Error)
{
    auto* Source=Cast<UMaterialInterface>(FSoftObjectPath(Def->GetStringField(TEXT("asset"))).ResolveObject());
    if(!Source){Error=TEXT("動作特效材質未完成預載：")+Def->GetStringField(TEXT("asset"));return nullptr;}
    // An opaque prop can also be waiting for an on-demand shader map.
    // Register its real source permutation just like Niagara materials;
    // empty global compile queues do not establish that this material exists.
    ParticleMaterials.AddUnique(Source);
    auto* M=UMaterialInstanceDynamic::Create(Source,this);Materials.Add(M);return M;
}
bool UDragonActionVfx::Initialize(const TSharedPtr<FJsonObject>& Definition,ASkeletalMeshActor* InCaster,ASkeletalMeshActor* InTarget,FString& Error)
{
    Data=Definition;Caster=InCaster;Target=InTarget;
    TMap<FString,UInstancedStaticMeshComponent*> ReleasedPools;
    const TSharedPtr<FJsonObject>* Bones=nullptr;
    if(Data->TryGetObjectField(TEXT("pose_anchor_bones"),Bones))for(const auto& Pair:(*Bones)->Values)
        if(DragonResolveBodySocketMesh(InCaster,FName(*Pair.Key))->GetBoneIndex(FName(*Pair.Key))==INDEX_NONE||Pair.Value->AsArray().IsEmpty())
        {Error=TEXT("動作特效缺少來源骨骼：")+FString(*Pair.Key);return false;}
    for(const auto& V:Data->GetArrayField(TEXT("actors")))
    {
        const auto D=V->AsObject();const bool Native=D->GetStringField(TEXT("kind"))==TEXT("niagara");
        const TSharedPtr<FJsonObject>* RibbonDefinition=nullptr;
        if(D->TryGetObjectField(TEXT("ribbon"),RibbonDefinition))
        {
            double Reference=12.;(*RibbonDefinition)->TryGetNumberField(TEXT("speed_reference_m_s"),Reference);
            if(!FMath::IsFinite(Reference)||Reference<=0){Error=TEXT("尾跡速度基準無效");return false;}
        }
        // Each authored activation range has its own instance, so the previous
        // range's natural particle tail cannot restart during a later segment.
        const int32 Count=Native?D->GetArrayField(TEXT("ranges")).Num():1;
        for(int32 Range=0;Range<Count;++Range)
        {
        FDragonVfxElement E;E.Data=D;E.bHitOnly=D->GetBoolField(TEXT("hit_only"));E.RangeIndex=Native?Range:INDEX_NONE;
        const FString Kind=D->GetStringField(TEXT("kind"));USceneComponent* C=nullptr;
        if(Native)
        {
            auto* Asset=Cast<UNiagaraSystem>(FSoftObjectPath(D->GetStringField(TEXT("system"))).ResolveObject());
            if(!Asset){Error=TEXT("動作粒子系統未完成預載：")+D->GetStringField(TEXT("system"));return false;}
            auto* FX=NewObject<UNiagaraComponent>(GetOwner());C=FX;FX->SetAutoActivate(false);FX->SetAutoDestroy(false);FX->SetAsset(Asset);
            FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);FX->SetSeekDelta(1.f/Data->GetNumberField(TEXT("fps")));
            FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);FX->SetCanRenderWhileSeeking(true);FX->SetRandomSeedOffset(D->GetIntegerField(TEXT("seed")));
            for(const auto& P:D->GetObjectField(TEXT("user_colors"))->Values)
            {const auto& A=P.Value->AsArray();FX->SetVariableLinearColor(FName(*P.Key),FLinearColor(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber()));}
            const TSharedPtr<FJsonObject>* Parameters=nullptr;
            if(D->TryGetObjectField(TEXT("user_parameters"),Parameters))for(const auto& P:(*Parameters)->Values)
            {
                const auto Parameter=P.Value->AsObject();const FString Type=Parameter->GetStringField(TEXT("kind"));const FName Name(*P.Key);
                if(Type==TEXT("float"))FX->SetVariableFloat(Name,Parameter->GetNumberField(TEXT("value")));
                else if(Type==TEXT("bool"))FX->SetVariableBool(Name,Parameter->GetBoolField(TEXT("value")));
                else if(Type==TEXT("vec3"))FX->SetVariableVec3(Name,Vec(Parameter->GetArrayField(TEXT("value"))));
                else if(Type==TEXT("position"))FX->SetVariablePosition(Name,Vec(Parameter->GetArrayField(TEXT("value"))));
                else if(Type==TEXT("color"))
                {const auto& A=Parameter->GetArrayField(TEXT("value"));FX->SetVariableLinearColor(Name,FLinearColor(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber()));}
                else {Error=TEXT("未識別的 CC 粒子參數型別：")+Type;return false;}
            }
        }
        else if(Kind==TEXT("volume"))
        {
            auto* Volume=NewObject<UHeterogeneousVolumeComponent>(GetOwner());C=Volume;
            const auto Settings=D->GetObjectField(TEXT("volume"));
            E.Material=MakeMaterial(D->GetObjectField(TEXT("material")),Error);if(!E.Material.IsValid())return false;
            Volume->SetMaterial(0,E.Material.Get());Volume->bPlaying=false;Volume->bLooping=false;
            Volume->Frame=Settings->GetNumberField(TEXT("frame"));Volume->FrameRate=Settings->GetNumberField(TEXT("frame_rate"));
            Volume->bPivotAtCentroid=Settings->GetBoolField(TEXT("pivot_at_centroid"));
            Volume->StepFactor=Settings->GetNumberField(TEXT("step_factor"));Volume->ShadowStepFactor=Settings->GetNumberField(TEXT("shadow_step_factor"));
            Volume->LightingDownsampleFactor=Settings->GetNumberField(TEXT("lighting_downsample_factor"));
            Volume->SetCastShadow(D->GetBoolField(TEXT("cast_shadow")));Volume->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            // Replace per-frame blocking requests with the already tested SVT
            // residency gate and authored-rate hint. Source render quality,
            // shadows, pivot and uniform transform curves remain unchanged.
            Volume->bIssueBlockingRequests=false;
            ParticleMaterials.AddUnique(E.Material.Get());
            if(!VolumeStreaming)
            {VolumeStreaming=NewObject<UDragonSpellVfx>(GetOwner());GetOwner()->AddInstanceComponent(VolumeStreaming);VolumeStreaming->RegisterComponent();VolumeStreaming->ConfigureVolumeStreaming(Data);}
        }
        else if(Kind==TEXT("light"))
        {
            auto* Light=NewObject<UPointLightComponent>(GetOwner());C=Light;
            const FVector Color=Vec(D->GetArrayField(TEXT("color")));
            Light->SetLightColor(FLinearColor(Color.X,Color.Y,Color.Z));Light->SetIntensityUnits(ELightUnits::Candelas);
            Light->SetSourceRadius(D->GetNumberField(TEXT("radius")));Light->SetAttenuationRadius(D->GetNumberField(TEXT("attenuation")));
            bool CastShadows=false;D->TryGetBoolField(TEXT("cast_shadows"),CastShadows);
            Light->SetCastShadows(CastShadows);Light->SetIntensity(0);
            double Specular=1.;D->TryGetNumberField(TEXT("specular_scale"),Specular);
            Light->SetSpecularScale(Specular);
        }
        else if(Kind==TEXT("postprocess"))
        {
            auto* Post=NewObject<UPostProcessComponent>(GetOwner());C=Post;Post->bUnbound=true;Post->bEnabled=false;
            Post->Priority=D->GetNumberField(TEXT("post_priority"));Post->BlendWeight=1;
            E.Material=MakeMaterial(D->GetObjectField(TEXT("material")),Error);if(!E.Material.IsValid())return false;
            Post->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1,E.Material.Get()));
        }
        else if(Kind==TEXT("depth_proxy"))
        {
            // CC's crystal thickness pass follows the same game mesh and bone
            // palette. It has no separately imported mesh, animation or gold body.
            auto* Body=InCaster->GetSkeletalMeshComponent();
            auto* Proxy=NewObject<USkeletalMeshComponent>(GetOwner());C=Proxy;
            Proxy->SetSkeletalMeshAsset(Body->GetSkeletalMeshAsset());
            Proxy->SetLeaderPoseComponent(Body,true,false);
            Proxy->SetupAttachment(Body);
            const auto Slots=D->GetObjectField(TEXT("materials"));
            if(Slots->Values.Num()!=Body->GetNumMaterials()){Error=TEXT("水晶深度代理材質槽不完整");return false;}
            for(const auto& Pair:Slots->Values)
            {
                const int32 Index=Body->GetMaterialIndex(FName(*Pair.Key));
                auto* Material=Cast<UMaterialInterface>(FSoftObjectPath(Pair.Value->AsString()).ResolveObject());
                if(Index==INDEX_NONE||!Material){Error=TEXT("水晶深度代理材質未完成預載");return false;}
                Proxy->SetMaterial(Index,Material);ParticleMaterials.AddUnique(Material);
            }
            for(int32 I=0;I<Body->GetNumMaterials();++I)if(auto* Material=Body->GetMaterial(I))ParticleMaterials.AddUnique(Material);
            Proxy->SetCollisionEnabled(ECollisionEnabled::NoCollision);Proxy->SetCastShadow(false);
            Proxy->SetReceivesDecals(false);Proxy->SetRenderInMainPass(false);Proxy->SetRenderInDepthPass(false);
            Proxy->SetRenderCustomDepth(true);Proxy->bVisibleInReflectionCaptures=false;Proxy->SetVisibleInRayTracing(false);
            Proxy->bAffectDynamicIndirectLighting=false;Proxy->bAffectDistanceFieldLighting=false;
            Proxy->SetLightingChannels(true,true,false);
        }
        else if(Kind==TEXT("released_mesh"))
        {
            const auto M=D->GetObjectField(TEXT("material"));
            const FName ReleaseBone(*D->GetStringField(TEXT("release_bone")));
            if(!M->GetObjectField(TEXT("controls"))->Values.IsEmpty()||
               DragonResolveBodySocketMesh(InCaster,ReleaseBone)->GetBoneIndex(ReleaseBone)==INDEX_NONE)
            {Error=TEXT("離體特效需要靜態材質和有效骨骼錨點");return false;}
            const FString Key=D->GetStringField(TEXT("mesh"))+TEXT("|")+M->GetStringField(TEXT("asset"));
            auto*& Pool=ReleasedPools.FindOrAdd(Key);
            if(!Pool)
            {
                auto* Asset=Cast<UStaticMesh>(FSoftObjectPath(D->GetStringField(TEXT("mesh"))).ResolveObject());
                if(!Asset){Error=TEXT("離體特效網格未完成預載");return false;}
                E.Material=MakeMaterial(M,Error);if(!E.Material.IsValid())return false;
                Pool=NewObject<UInstancedStaticMeshComponent>(GetOwner());Pool->SetStaticMesh(Asset);
                for(int32 I=0;I<FMath::Max(1,Pool->GetNumMaterials());++I)Pool->SetMaterial(I,E.Material.Get());
                Pool->SetCastShadow(D->GetBoolField(TEXT("cast_shadow")));Pool->SetReceivesDecals(false);
                Pool->SetCollisionEnabled(ECollisionEnabled::NoCollision);
                Pool->SetTranslucentSortPriority(D->GetIntegerField(TEXT("priority")));
                Pool->SetCanEverAffectNavigation(false);
            }
            else E.Material=CastChecked<UMaterialInstanceDynamic>(Pool->GetMaterial(0));
            C=Pool;
        }
        else if(Kind==TEXT("decal"))
        {
            auto* Decal=NewObject<UDecalComponent>(GetOwner());C=Decal;
            E.Material=MakeMaterial(D->GetObjectField(TEXT("material")),Error);if(!E.Material.IsValid())return false;
            Decal->SetDecalMaterial(E.Material.Get());Decal->DecalSize=Vec(D->GetArrayField(TEXT("decal_size")));
            Decal->SetFadeScreenSize(D->GetNumberField(TEXT("fade_screen_size")));Decal->SetSortOrder(D->GetIntegerField(TEXT("sort_order")));
        }
        else
        {
            UMeshComponent* Mesh=nullptr;
            if(Kind==TEXT("ribbon")||Kind==TEXT("geometry"))
            {
                auto* Ribbon=NewObject<UProceduralMeshComponent>(GetOwner());Ribbon->bUseAsyncCooking=false;Mesh=Ribbon;
            }
            else if(Kind==TEXT("ghost"))
            {
                auto* Ghost=NewObject<UPoseableMeshComponent>(GetOwner());Mesh=Ghost;
                Ghost->SetSkinnedAssetAndUpdate(InCaster->GetSkeletalMeshComponent()->GetSkeletalMeshAsset());
                Ghost->SetBoundsScale(8);
                Ghost->SetComponentTickEnabled(false);
            }
            else if(Kind==TEXT("skeletal"))
            {
                auto* Skel=NewObject<USkeletalMeshComponent>(GetOwner());Mesh=Skel;
                auto* Asset=Cast<USkeletalMesh>(FSoftObjectPath(D->GetStringField(TEXT("mesh"))).ResolveObject());
                auto* Anim=Cast<UAnimSequence>(FSoftObjectPath(D->GetStringField(TEXT("animation"))).ResolveObject());
                if(!Asset||!Anim){Error=TEXT("動作特效骨架網格或動畫未完成預載");return false;}
                Skel->SetSkeletalMeshAsset(Asset);
                Skel->SetAnimationMode(EAnimationMode::AnimationSingleNode);
                Skel->SetBoundsScale(8);
            }
            else
            {
                auto* Static=NewObject<UStaticMeshComponent>(GetOwner());Mesh=Static;
                auto* Asset=Cast<UStaticMesh>(FSoftObjectPath(D->GetStringField(TEXT("mesh"))).ResolveObject());
                if(!Asset){Error=TEXT("動作特效網格未完成預載");return false;}Static->SetStaticMesh(Asset);
            }
            E.Material=MakeMaterial(D->GetObjectField(TEXT("material")),Error);if(!E.Material.IsValid())return false;
            for(int32 I=0;I<FMath::Max(1,Mesh->GetNumMaterials());++I)Mesh->SetMaterial(I,E.Material.Get());
            const TArray<TSharedPtr<FJsonValue>>* Slots=nullptr;
            if(D->TryGetArrayField(TEXT("slot_materials"),Slots))
            {
                if(Slots->Num()!=Mesh->GetNumMaterials()){Error=TEXT("動作特效原生材質槽數量不符");return false;}
                for(int32 I=0;I<Slots->Num();++I)
                {
                    auto* M=I==0?E.Material.Get():MakeMaterial((*Slots)[I]->AsObject(),Error);
                    if(!M)return false;Mesh->SetMaterial(I,M);E.SlotMaterials.Add(M);
                }
            }
            bool Shadow=false;D->TryGetBoolField(TEXT("cast_shadow"),Shadow);
            Mesh->SetCastShadow(Shadow);Mesh->SetReceivesDecals(false);Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            Mesh->SetTranslucentSortPriority(D->GetIntegerField(TEXT("priority")));C=Mesh;
        }
        if(auto* Primitive=Cast<UPrimitiveComponent>(C))
        {
            // Preserve authored per-effect lighting participation before the
            // render proxy is registered. A glowing, zero-scale VFX mesh must
            // not inherit different Lumen/distance-field defaults at runtime.
            bool LightingFlag=false;
            if(D->TryGetBoolField(TEXT("affect_dynamic_indirect_lighting"),LightingFlag))Primitive->SetAffectDynamicIndirectLighting(LightingFlag);
            if(D->TryGetBoolField(TEXT("affect_distance_field_lighting"),LightingFlag))Primitive->SetAffectDistanceFieldLighting(LightingFlag);
            if(D->TryGetBoolField(TEXT("affect_indirect_lighting_while_hidden"),LightingFlag))Primitive->SetAffectIndirectLightingWhileHidden(LightingFlag);
        }
        if(!C->IsRegistered()){C->SetMobility(EComponentMobility::Movable);C->SetVisibility(false);GetOwner()->AddInstanceComponent(C);C->RegisterComponent();}
        if(Kind==TEXT("skeletal"))
        {
            auto* Skel=CastChecked<USkeletalMeshComponent>(C);
            auto* Anim=CastChecked<UAnimSequence>(FSoftObjectPath(D->GetStringField(TEXT("animation"))).ResolveObject());
            Skel->SetAnimation(Anim);Skel->SetPlayRate(0.f);Skel->SetPosition(0.f,false);
        }
        if(auto* Primitive=Cast<UPrimitiveComponent>(C))
        {
            double Bounds=0,Priority=0,Stencil=0;
            if(D->TryGetNumberField(TEXT("bounds_scale"),Bounds))Primitive->SetBoundsScale(Bounds);
            if(D->TryGetNumberField(TEXT("priority"),Priority))Primitive->SetTranslucentSortPriority(FMath::RoundToInt(Priority));
            if(D->TryGetNumberField(TEXT("custom_depth_stencil"),Stencil))
            {Primitive->SetRenderCustomDepth(true);Primitive->SetCustomDepthStencilValue(FMath::RoundToInt(Stencil));}
        }
        if(auto* Volume=Cast<UHeterogeneousVolumeComponent>(C))
        {
            const auto& Keys=D->GetObjectField(TEXT("tracks"))->GetArrayField(TEXT("volume_frame"));
            double First=Keys.IsEmpty()?Volume->Frame:Keys[0]->AsArray()[1]->AsNumber(),Last=First;
            for(const auto& Key:Keys)
            {
                const double VolumeFrame=Key->AsArray()[1]->AsNumber();
                First=FMath::Min(First,VolumeFrame);Last=FMath::Max(Last,VolumeFrame);
            }
            if(!Keys.IsEmpty())Volume->SetFrame(First);
            // Some accepted effects deliberately begin midway through an SVT.
            // Retain the full-resolution authored interval and interpolation
            // guard without pinning earlier frames that can never be sampled.
            if(!VolumeStreaming->RegisterVolume(Volume,Error,FMath::CeilToInt(Last)+1,FMath::FloorToInt(First)))return false;
        }
        const TSharedPtr<FJsonObject>* Socket=nullptr;
        if(D->TryGetObjectField(TEXT("socket"),Socket))
        {
            FString Owner;(*Socket)->TryGetStringField(TEXT("owner"),Owner);
            const FName Name(*(*Socket)->GetStringField(TEXT("name")));
            auto* Mesh=DragonResolveBodySocketMesh(Owner==TEXT("target")?InTarget:InCaster,Name);
            if(!Mesh||(!Name.IsNone()&&!Mesh->DoesSocketExist(Name))||!C->AttachToComponent(Mesh,FAttachmentTransformRules::KeepRelativeTransform,Name))
            {Error=TEXT("動作特效掛點不存在：")+Name.ToString();return false;}
            const FVector R=Vec((*Socket)->GetArrayField(TEXT("rotation")));
            C->SetRelativeTransform(FTransform(FRotator(R.Y,R.Z,R.X),Vec((*Socket)->GetArrayField(TEXT("location"))),Vec((*Socket)->GetArrayField(TEXT("scale")))));
            ++SocketBindings;
        }
        bool BindMesh=false;D->TryGetBoolField(TEXT("skeletal_mesh_binding_required"),BindMesh);
        if(BindMesh)
        {
            auto* FX=CastChecked<UNiagaraComponent>(C);TArray<FNiagaraVariable> Variables;FX->GetOverrideParameters().GetParameters(Variables);
            FString Owner;D->TryGetStringField(TEXT("mesh_owner"),Owner);
            auto* BoundMesh=Cast<USkeletalMeshComponent>(FX->GetAttachParent());
            if(!BoundMesh)BoundMesh=(Owner==TEXT("target")?InTarget:InCaster)->GetSkeletalMeshComponent();
            int32 Bound=0;
            for(const auto& Variable:Variables)
            {
                if(!Variable.GetType().IsDataInterface())continue;
                auto* DI=Cast<UNiagaraDataInterfaceSkeletalMesh>(FX->GetOverrideParameters().GetDataInterface(Variable));if(!DI)continue;
                if(!DI->IsIn(FX)){Error=TEXT("骨架粒子介面不是獨立實例");return false;}
                UNiagaraFunctionLibrary::OverrideSystemUserVariableSkeletalMeshComponent(FX,Variable.GetName().ToString(),BoundMesh);
                if(DI->GetSourceComponent()!=BoundMesh){Error=TEXT("骨架粒子未綁定當前角色");return false;}
                ++Bound;++SkeletalBindings;
            }
            bool AttachReader=false;D->TryGetBoolField(TEXT("skeletal_mesh_attachment_reader"),AttachReader);
            if(AttachReader)
            {
                if(FX->GetAttachParent()!=BoundMesh){Error=TEXT("骨架粒子附著對象錯誤");return false;}
                bool Invalid=false;int32 Readers=0;
                ForEachObjectWithOuter(FX->GetAsset(),[&](UObject* Object)
                {
                    auto* DI=Cast<UNiagaraDataInterfaceSkeletalMesh>(Object);if(!DI)return;++Readers;
                    if(DI->DefaultMesh||(DI->SourceMode!=ENDISkeletalMesh_SourceMode::Default&&DI->SourceMode!=ENDISkeletalMesh_SourceMode::AttachParent))Invalid=true;
                    if(DI->MeshUserParameter.Parameter.IsValid())FX->SetVariableObject(DI->MeshUserParameter.Parameter.GetName(),BoundMesh);
                },true);
                if(Invalid||Readers==0){Error=TEXT("CC 骨架粒子讀取器不支持當前附著網格");return false;}
                ++Bound;++SkeletalBindings;
            }
            if(!Bound){Error=TEXT("附魔缺少原生骨架粒子介面");return false;}
        }
        if(auto* Ghost=Cast<UPoseableMeshComponent>(C))
        {
            const auto& Ref=Ghost->GetSkinnedAsset()->GetRefSkeleton();const int32 BoneCount=Ref.GetNum();
            const auto Begin=D->GetObjectField(TEXT("ghost_pose"))->GetObjectField(TEXT("bones"));
            const auto End=D->GetObjectField(TEXT("ghost_pose"))->GetObjectField(TEXT("bones_end"));
            TArray<FTransform> B,A;B.SetNum(BoneCount);A.SetNum(BoneCount);E.GhostStart.SetNum(BoneCount);E.GhostEnd.SetNum(BoneCount);
            if(Ghost->BoneSpaceTransforms.Num()!=BoneCount){Error=TEXT("殘影共用骨架數量不符");return false;}
            for(int32 I=0;I<BoneCount;++I)
            {
                const FString Name=Ref.GetBoneName(I).ToString();const TSharedPtr<FJsonObject>* BP=nullptr,*AP=nullptr;
                if(!Begin->TryGetObjectField(Name,BP)||!End->TryGetObjectField(Name,AP)){Error=TEXT("殘影原姿勢缺骨：")+Name;return false;}
                B[I]=PoseTransform(*BP);A[I]=PoseTransform(*AP);
            }
            for(int32 I=0;I<BoneCount;++I)
            {
                const int32 Parent=Ref.GetParentIndex(I);
                E.GhostStart[I]=Parent>=0?B[I].GetRelativeTransform(B[Parent]):B[I];
                E.GhostEnd[I]=Parent>=0?A[I].GetRelativeTransform(A[Parent]):A[I];
                Ghost->BoneSpaceTransforms[I]=E.GhostStart[I];
            }
            Ghost->RefreshBoneTransforms();
        }
        Components.AddUnique(C);E.Component=C;Elements.Add(E);
        if(auto* FX=Cast<UNiagaraComponent>(C))FX->PrecachePSOs();
        }
    }
    const auto O=Data->GetObjectField(TEXT("overlays"));const TSharedPtr<FJsonObject>* Def=nullptr;
    if(O->TryGetObjectField(TEXT("caster"),Def)){CasterOverlay=MakeMaterial(*Def,Error);if(!CasterOverlay)return false;}
    if(O->TryGetObjectField(TEXT("target"),Def)){TargetOverlay=MakeMaterial(*Def,Error);if(!TargetOverlay)return false;}
    // Warm both skinned overlay permutations before the Battle readiness gate.
    if(CasterOverlay&&Caster.IsValid())
        DragonForEachBodyMesh(Caster.Get(),[&](USkeletalMeshComponent* M){M->SetOverlayMaterial(CasterOverlay);M->PrecachePSOs();M->SetOverlayMaterial(nullptr);});
    if(TargetOverlay&&Target.IsValid())
        DragonForEachBodyMesh(Target.Get(),[&](USkeletalMeshComponent* M){M->SetOverlayMaterial(TargetOverlay);M->PrecachePSOs();M->SetOverlayMaterial(nullptr);});
    if(Data->HasField(TEXT("body_material_controls"))&&Caster.IsValid())
    {
        auto* Mesh=Caster->GetSkeletalMeshComponent();
        for(int32 I=0;I<Mesh->GetNumMaterials();++I)
        {
            auto* Original=Mesh->GetMaterial(I);BodyOriginals.Add(Original);
            BodyMaterials.Add(Original?UMaterialInstanceDynamic::Create(Original,this):nullptr);
        }
    }
    if(VolumeStreaming&&!VolumeStreaming->PrepareWholeClipResidency(Error))return false;
    return true;
}
void UDragonActionVfx::GatherPropTextures()
{
    // Hidden props do not yet express screen-size demand to the streamer.
    // Resolve their real material parameters, even if the global queue is empty.
    TArray<UMaterialInterface*> Sources;
    for(const auto& E:Elements)
    {
        if(E.Material.IsValid()&&(Cast<UStaticMeshComponent>(E.Component.Get())||Cast<USkeletalMeshComponent>(E.Component.Get())))Sources.AddUnique(E.Material.Get());
        for(const auto& SM:E.SlotMaterials)if(SM.IsValid())Sources.AddUnique(SM.Get());
        if(E.Data->GetStringField(TEXT("kind"))==TEXT("depth_proxy"))
        {
            for(auto* Mesh:{Cast<USkeletalMeshComponent>(E.Component.Get()),Caster.IsValid()?Caster->GetSkeletalMeshComponent():nullptr})
                if(Mesh)for(int32 I=0;I<Mesh->GetNumMaterials();++I)if(auto* M=Mesh->GetMaterial(I))Sources.AddUnique(M);
        }
    }
    for(auto* M:Sources)
    {
        auto* Dynamic=Cast<UMaterialInstanceDynamic>(M);auto* Source=Dynamic?Dynamic->Parent.Get():M;
        if(!Source||InspectedPropMaterials.Contains(Source))continue;
        const auto* Resource=M->GetMaterialResource(GMaxRHIShaderPlatform);
        if(!Resource||!Resource->IsGameThreadShaderMapComplete())continue;
        TArray<UTexture*> Used;M->GetUsedTextures(Used);
        TArray<FMaterialParameterInfo> Infos;TArray<FGuid> Ids;M->GetAllTextureParameterInfo(Infos,Ids);
        for(const auto& Info:Infos)
        {UTexture* T=nullptr;if(M->GetTextureParameterValue(Info,T)&&T)Used.AddUnique(T);}
        for(auto* T:Used)if(auto* T2=Cast<UTexture2D>(T);T2&&!PropTextures.Contains(T2))
        {
            PropTextures.Add(T2);InitialPropTextureMips.Add(T2,T2->GetNumResidentMips());
            UE_LOG(LogTemp,Display,TEXT("ActionVfx prop texture prestream: %s resident=%d max=%d"),
                *T2->GetPathName(),T2->GetNumResidentMips(),int32(T2->GetStreamableResourceState().MaxNumLODs));
        }
        InspectedPropMaterials.Add(Source);
    }
}
bool UDragonActionVfx::RefreshPropTextureResidency()
{
    PendingPropTextures=0;
    for(UTexture2D* T:PropTextures)
    {
        // A short renewable lease covers playback without a permanent global
        // streaming override. It expires after this component stops using it.
        T->SetForceMipLevelsToBeResident(30.f);
        if(!HasAllPropTextureMips(T))++PendingPropTextures;
    }
    return PendingPropTextures==0;
}
bool UDragonActionVfx::HasRegisteredVolumes()const
{
    return VolumeStreaming&&VolumeStreaming->HasRegisteredVolumes();
}
bool UDragonActionVfx::WarmupReady()
{
    bool Ready=true;TSet<UNiagaraSystem*> Checked;
    if(VolumeStreaming)
    {
        Ready&=VolumeStreaming->WarmupReady();
        for(const auto& E:Elements)if(auto* V=Cast<UHeterogeneousVolumeComponent>(E.Component.Get()))
        {V->PrecachePSOs();Ready&=!V->IsPSOPrecaching();}
    }
    for(const auto& E:Elements)
        if(auto* Primitive=Cast<UPrimitiveComponent>(E.Component.Get());Primitive&&!Primitive->IsA<UNiagaraComponent>()&&!Primitive->IsA<UHeterogeneousVolumeComponent>())
        {Primitive->PrecachePSOs();Ready&=!Primitive->IsPSOPrecaching();}
    for(const auto& E:Elements)if(E.Data->GetStringField(TEXT("kind"))==TEXT("depth_proxy")&&Caster.IsValid())
    {auto* Body=Caster->GetSkeletalMeshComponent();Body->PrecachePSOs();Ready&=!Body->IsPSOPrecaching();break;}
    for(const auto& E:Elements)if(auto* FX=Cast<UNiagaraComponent>(E.Component.Get()))
    {
        auto* Asset=FX->GetAsset();if(!Asset){Ready=false;continue;}
        if(!Checked.Contains(Asset))
        {
            Checked.Add(Asset);
#if WITH_EDITORONLY_DATA
            if(Asset->NeedsRequestCompile())Asset->RequestCompile(false);
            Asset->PollForCompilationComplete();Ready&=!Asset->HasOutstandingCompilationRequests(true);
#endif
            Ready&=Asset->IsReadyToRun();
#if WITH_EDITOR
            // UE's on-demand path may leave renderer materials without a
            // complete shader map while every global queue is empty. Inspect
            // the authored renderer, including its explicit mesh overrides;
            // an inactive component has no instance from which to query them.
            if(Asset->IsReadyToRun())for(const auto& Handle:Asset->GetEmitterHandles())
                if(const auto* Emitter=Handle.GetInstance().GetEmitterData())for(auto* Renderer:Emitter->GetRenderers())
                {
                    TArray<UMaterialInterface*> Used;Renderer->GetUsedMaterials(nullptr,Used);
                    for(auto* M:Used)if(M)ParticleMaterials.AddUnique(M);
                }
#endif
        }
        FX->PrecachePSOs();Ready&=!FX->IsPSOPrecaching();
    }
#if WITH_EDITOR
    PendingMaterialShaders=0;
    for(UMaterialInterface* M:ParticleMaterials)
    {
        auto* Resource=M->GetMaterialResource(GMaxRHIShaderPlatform);
        if(!Resource||!Resource->IsGameThreadShaderMapComplete())
        {
            ++PendingMaterialShaders;Ready=false;
            if(Resource&&!RequestedMaterialShaders.Contains(M))
            {
                RequestedMaterialShaders.Add(M);
                UE_LOG(LogTemp,Display,TEXT("ActionVfx requests missing material shader map: %s"),*M->GetPathName());
                Resource->SubmitCompileJobs_GameThread(EShaderCompileJobPriority::High);
            }
        }
    }
#endif
    GatherPropTextures();Ready&=RefreshPropTextureResidency();
    return Ready;
}
void UDragonActionVfx::SetAnchors(FVector InHome,FVector InAttack,FVector InAttackEnd,FRotator Facing,bool bSourceHit,double ForwardScale)
{
    // Geometry is baked before the first Update. Its path must use this
    // action's original hit receipt, never the previous action/default value.
    bHit=bSourceHit;bActive=false;CurrentClip.Empty();
    Home=InHome;Attack=InAttack;AttackEnd=InAttackEnd;
    AttackForwardScale=ForwardScale;
    Rotation=Facing.Quaternion()*FRotator(0,Data->GetObjectField(TEXT("anchors"))->GetNumberField(TEXT("yaw")),0).Quaternion().Inverse();
    TargetHome=Target.IsValid()?Target->GetActorLocation():InAttack;
    ConfigureSpatialEffects();
    ConfigureAuthoredArrow(Facing);
    BuildRibbons();
}
FTransform UDragonActionVfx::NockedArrowPose(double Seconds)const
{
    const auto& Keys=Data->GetObjectField(TEXT("authored_arrow"))->GetArrayField(TEXT("nocked"));
    auto Pose=[](const TArray<TSharedPtr<FJsonValue>>& K)
    {return FTransform(FQuat(K[4]->AsNumber(),K[5]->AsNumber(),K[6]->AsNumber(),K[7]->AsNumber()).GetNormalized(),FVector(K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber()));};
    for(int32 I=1;I<Keys.Num();++I)if(Seconds<=Keys[I]->AsArray()[0]->AsNumber())
    {
        const auto& A=Keys[I-1]->AsArray();const auto& B=Keys[I]->AsArray();FTransform T;
        T.Blend(Pose(A),Pose(B),FMath::Clamp((Seconds-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()),0.,1.));return T;
    }
    return Pose(Keys.Last()->AsArray());
}
void UDragonActionVfx::ConfigureAuthoredArrow(FRotator Facing)
{
    ArrowMotion=FDragonAuthoredArrowMotion();ArrowImpactFrameOffset=0;ArrowTargetAnchor.Empty();
    const TSharedPtr<FJsonObject>* Definition=nullptr;
    if(!Data->TryGetObjectField(TEXT("authored_arrow"),Definition)||!Caster.IsValid()||!Target.IsValid())return;
    const auto A=*Definition;ArrowFacing=Facing.Quaternion();
    const double Release=A->GetNumberField(TEXT("release_seconds"));
    const FVector Nock=Home+ArrowFacing.RotateVector(NockedArrowPose(Release).GetLocation());
    const FString AuthoredBone=A->GetStringField(TEXT("target_bone"));
    FName Bone(*AuthoredBone);
    auto* Mesh=DragonResolveBodySocketMesh(Target.Get(),Bone);
    // FBX imports sanitize ARP's dots/dashes. Resolve the real imported chest
    // before using a non-humanoid fallback; otherwise humanoid shots hit waist.
    if(!Mesh->DoesSocketExist(Bone))
    {
        Bone=FName(*AuthoredBone.Replace(TEXT("."),TEXT("_")).Replace(TEXT("-"),TEXT("_")));
        Mesh=DragonResolveBodySocketMesh(Target.Get(),Bone);
    }
    const bool HasBone=Mesh->DoesSocketExist(Bone);
    // Humanoid accepted rigs share the chest bone. Non-humanoid rigs use their
    // actual posed bounds centre; the chosen route is exposed in diagnostics.
    const FVector Chest=HasBone?Mesh->GetSocketLocation(Bone):Mesh->Bounds.Origin;
    ArrowTargetAnchor=HasBone?Bone.ToString():TEXT("posed_bounds_center");
    const FVector Contact=Chest+(Nock-Chest).GetSafeNormal2D()*A->GetNumberField(TEXT("target_surface_offset_cm"));
    if(ArrowMotion.Build(Nock,Contact,Release,A->GetNumberField(TEXT("length_cm")),A->GetNumberField(TEXT("speed_cm_s"))))
    {
        ArrowImpactFrameOffset=(ArrowMotion.Arrival-A->GetNumberField(TEXT("source_impact_seconds")))*Data->GetNumberField(TEXT("fps"));
        ArrowEffectRotation=FQuat::FindBetweenNormals(Rotation.RotateVector(Vec(A->GetArrayField(TEXT("source_direction")))).GetSafeNormal(),ArrowMotion.Direction)*Rotation;
    }
}
bool UDragonActionVfx::AuthoredArrowContact(double& Seconds,FString& Error)const
{
    if(!Data->HasField(TEXT("authored_arrow")))return true;
    if(!ArrowMotion.bValid){Error=TEXT("弓箭的實際距離或原譜參數無效");return false;}
    Seconds=ArrowMotion.Arrival;return true;
}
FVector UDragonActionVfx::EffectSpanPoint(FVector Source)const
{
    const double Along=FVector::DotProduct(Source-SpanSource,SpanDelta)/FMath::Max(.001,SpanDelta.SizeSquared());
    return SpanRuntime+Rotation.RotateVector(Source-SpanSource)+Along*SpanCorrection;
}
void UDragonActionVfx::ConfigureSpatialEffects()
{
    const TSharedPtr<FJsonObject>* Span=nullptr;
    if(!Data->TryGetObjectField(TEXT("effect_span"),Span))return;
    SpanSource=Vec((*Span)->GetArrayField(TEXT("origin")));
    SpanRuntime=RebasePath(SpanSource,(*Span)->GetNumberField(TEXT("frame")));
    FVector ST=Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("target")));ST.Z=SpanSource.Z;
    FVector End=TargetHome;End.Z=Home.Z;
    SpanDelta=ST-SpanSource;SpanCorrection=End-SpanRuntime-Rotation.RotateVector(SpanDelta);
    // Exact inverse of the ground affine map. CC's original world-position
    // shader then computes its trench mask in its unchanged authored space.
    const FVector Origin=EffectSpanPoint(FVector::ZeroVector);
    const FVector X=EffectSpanPoint(FVector::ForwardVector)-Origin,Y=EffectSpanPoint(FVector::RightVector)-Origin,Z=EffectSpanPoint(FVector::UpVector)-Origin;
    const double Determinant=FVector::DotProduct(X,FVector::CrossProduct(Y,Z));
    check(FMath::Abs(Determinant)>.000001);
    const FVector Rows[]={FVector::CrossProduct(Y,Z)/Determinant,FVector::CrossProduct(Z,X)/Determinant,FVector::CrossProduct(X,Y)/Determinant};
    for(auto& E:Elements)if(E.Material.IsValid()&&E.Data->GetStringField(TEXT("kind"))==TEXT("decal"))
        for(int32 I=0;I<3;++I)E.Material->SetVectorParameterValue(FName(*FString::Printf(TEXT("CC_WorldToSource%c"),'X'+I)),
            FLinearColor(Rows[I].X,Rows[I].Y,Rows[I].Z,-FVector::DotProduct(Rows[I],Origin)));
    const TSharedPtr<FJsonObject>* Moon=nullptr;
    if(Data->TryGetObjectField(TEXT("moon"),Moon))
    {
        const auto M=*Moon;const double Dt=(M->GetNumberField(TEXT("hit_frame"))-M->GetNumberField(TEXT("frame")))/Data->GetNumberField(TEXT("fps"));
        const double Scale=FDragonMoonMotion::Growth(Dt,M->GetNumberField(TEXT("lifetime")));
        const double Drag=M->GetNumberField(TEXT("drag")),Integral=FDragonMoonMotion::Integral(Dt,Drag);
        const FVector Launch=RebasePath(Vec(M->GetArrayField(TEXT("source_origin"))),M->GetNumberField(TEXT("frame")));
        MoonGap=FVector::Dist2D(TargetHome,Launch);
        MoonVelocity=FMath::Max(M->GetNumberField(TEXT("minimum_speed_cm_s")),(MoonGap-M->GetNumberField(TEXT("lead_cm"))*Scale)/Integral);
        MoonArrivalError=MoonVelocity*Integral+M->GetNumberField(TEXT("lead_cm"))*Scale-MoonGap;
        for(auto& E:Elements)if(E.Data->HasField(TEXT("projectile")))if(auto* FX=Cast<UNiagaraComponent>(E.Component.Get()))
        {FX->SetVariableFloat(TEXT("User.Velocity_Projectile"),MoonVelocity);FX->SetVariableFloat(TEXT("User.Lifetime_Projectile"),M->GetNumberField(TEXT("lifetime")));}
        // Keep CC's half-frame pass lookup and authored per-piece jitter. Only
        // the pass time changes when a shorter flight requires a lower speed.
        const auto& NativeFront=Data->GetObjectField(TEXT("controls"))->GetArrayField(TEXT("GbCrack2"));
        for(auto& E:Elements)
        {
            E.GroundTimeOffset=0;double Passage=0;if(!E.Data->TryGetNumberField(TEXT("ground_pass_source_cm"),Passage))continue;
            double Original=M->GetNumberField(TEXT("hit_frame"));
            for(const auto& P:NativeFront)if(P->AsArray()[0]->AsNumber()>=M->GetNumberField(TEXT("frame"))&&P->AsArray()[1]->AsNumber()*100>=Passage)
            {Original=P->AsArray()[0]->AsNumber();break;}
            double Actual=M->GetNumberField(TEXT("hit_frame"))+3;
            for(double F=M->GetNumberField(TEXT("frame"));F<=Actual;F+=.5)if(MoonGroundAt(F)*100>=Passage)
            {Actual=F;break;}
            E.GroundTimeOffset=Actual-Original;
        }
    }
}
double UDragonActionVfx::RetreatAt(double Seconds)const
{
    const TArray<TSharedPtr<FJsonValue>>* Progress=nullptr;
    if(!Data->TryGetArrayField(TEXT("retreat_progress"),Progress))return 0.;
    const double P=Curve(*Progress,Seconds);
    bool Anticipation=false;Data->TryGetBoolField(TEXT("allow_retreat_anticipation"),Anticipation);
    return Anticipation?P:FMath::Clamp(P,0.,1.);
}
FVector UDragonActionVfx::Rebase(FVector Source,double AtFrame)const
{
    const auto Anchors=Data->GetObjectField(TEXT("anchors"));const FVector SA=Vec(Anchors->GetArrayField(TEXT("attack"))),SH=Vec(Anchors->GetArrayField(TEXT("home")));
    const auto Segments=Data->GetObjectField(TEXT("segments"));const TSharedPtr<FJsonObject>* R=nullptr;double Progress=0;
    if(CurrentClip!=TEXT("attack")&&CurrentClip!=TEXT("approach")&&CurrentClip!=TEXT("retreat")&&CurrentClip!=TEXT("cast")&&bActive)
        return Home+Rotation.RotateVector(Source-SH);
    if(Segments->TryGetObjectField(TEXT("retreat"),R)&&AtFrame>=(*R)->GetNumberField(TEXT("start")))
    {
        Progress=RetreatAt((AtFrame-(*R)->GetNumberField(TEXT("start")))/Data->GetNumberField(TEXT("fps")));
        const TArray<TSharedPtr<FJsonValue>>* End=nullptr;const FVector SE=Anchors->TryGetArrayField(TEXT("attack_end"),End)?Vec(*End):SA;
        return FMath::Lerp(AttackEnd,Home,Progress)+Rotation.RotateVector(Source-FMath::Lerp(SE,SH,Progress));
    }
    return Attack+Rotation.RotateVector(Source-SA);
}
FTransform UDragonActionVfx::UniformSpan(const FDragonVfxElement& E)const
{
    const auto S=Data->GetArrayField(TEXT("uniform_spans"))[E.Data->GetIntegerField(TEXT("uniform_span"))]->AsObject();
    const FVector Origin=Vec(S->GetArrayField(TEXT("origin"))),End=Vec(S->GetArrayField(TEXT("target")));
    const FVector ActualOrigin=RebasePath(Origin,S->GetNumberField(TEXT("frame")));
    const FVector ActualEnd=TargetHome+Rotation.RotateVector(End-Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("target"))));
    const FVector SourceAxis=Rotation.RotateVector(End-Origin),ActualAxis=ActualEnd-ActualOrigin;
    const double Scale=ActualAxis.Size()/FMath::Max(.001,SourceAxis.Size());
    const FQuat Q=FQuat::FindBetweenNormals(SourceAxis.GetSafeNormal(),ActualAxis.GetSafeNormal())*Rotation;
    // One rigid rotation and uniform scale for the flame, its wrapped bolts
    // and light. The accepted muzzle and endpoint move together; SVT axes
    // are never stretched independently.
    return FTransform(Q,ActualOrigin-Q.RotateVector(Origin)*Scale,FVector(Scale));
}
FVector UDragonActionVfx::ProjectileCorrection(const FDragonVfxElement& E)const
{
    const auto A=Data->GetObjectField(TEXT("anchors"));bool Ground=false;
    E.Data->TryGetBoolField(TEXT("projectile_target_home"),Ground);
    const FVector Endpoint=Ground?TargetHome:Target.IsValid()?Target->GetActorLocation():Attack;
    return Endpoint-Home-Rotation.RotateVector(Vec(A->GetArrayField(TEXT("target")))-Vec(A->GetArrayField(TEXT("home"))));
}
FVector UDragonActionVfx::WindPoint(FVector Source)const
{
    const auto A=Data->GetObjectField(TEXT("anchors"));const auto Fit=Data->GetObjectField(TEXT("wind_stage_fit"));
    const FVector SH=Vec(A->GetArrayField(TEXT("home")));
    const FVector Forward=FRotator(0,A->GetNumberField(TEXT("yaw")),0).RotateVector(FVector::RightVector);
    const double Gap=FVector::DotProduct(TargetHome-Home,Rotation.RotateVector(Forward));
    const FVector D=FDragonWindStageMotion::Offset(Source-SH,Forward,Fit->GetNumberField(TEXT("source_gap_cm")),Gap,Fit->GetNumberField(TEXT("near_cm")),Fit->GetNumberField(TEXT("finish_gap_cm")));
    return Home+Rotation.RotateVector(D);
}
FTransform UDragonActionVfx::PoseAnchored(const FDragonVfxElement& E,const FTransform& Source)const
{
    const FString Name=E.Data->GetStringField(TEXT("pose_anchor"));
    const FTransform* Authored=SourceBonePoses.Find(Name),*Live=LiveBonePoses.Find(Name);
    check(Authored&&Live);
    bool PositionOnly=false;E.Data->TryGetBoolField(TEXT("pose_anchor_position_only"),PositionOnly);
    if(PositionOnly)
    {
        FVector SourcePoint=Authored->GetLocation(),LivePoint=Live->GetLocation();
        const TSharedPtr<FJsonObject>* Blend=nullptr;
        if(E.Data->TryGetObjectField(TEXT("pose_anchor_blend"),Blend))
        {
            const FString Other=(*Blend)->GetStringField(TEXT("bone"));
            const FTransform* SourceOther=SourceBonePoses.Find(Other),*LiveOther=LiveBonePoses.Find(Other);
            check(SourceOther&&LiveOther);
            const double Weight=(*Blend)->GetNumberField(TEXT("weight"));
            SourcePoint=FMath::Lerp(SourcePoint,SourceOther->GetLocation(),Weight);
            LivePoint=FMath::Lerp(LivePoint,LiveOther->GetLocation(),Weight);
        }
        // CC's shoulder/wrist flames translate with the body while remaining
        // upright. The forearm/hand blend is the authored 35%/65% position.
        return FTransform(Rotation*Source.GetRotation(),LivePoint+Rotation.RotateVector(Source.GetLocation()-SourcePoint),Source.GetScale3D());
    }
    return Source.GetRelativeTransform(*Authored)*(*Live);
}
FVector UDragonActionVfx::RebaseElement(const FDragonVfxElement& E,FVector Source)const
{
    FString Space;
    if(!E.Data->TryGetStringField(TEXT("space"),Space))return Rebase(Source,E.Data->GetNumberField(TEXT("anchor_frame")));
    if(Space==TEXT("arrow_impact"))return ArrowMotion.Contact+ArrowEffectRotation.RotateVector(Source-Vec(Data->GetObjectField(TEXT("authored_arrow"))->GetArrayField(TEXT("source_impact_cm"))));
    if(Space==TEXT("uniform_span"))return UniformSpan(E).TransformPosition(Source);
    if(Space==TEXT("wind_travel"))return WindPoint(Source);
    if(Space==TEXT("wind_finish"))
    {
        const auto Fit=Data->GetObjectField(TEXT("wind_stage_fit"));const FVector Anchor=SourceRootAt(Fit->GetNumberField(TEXT("finish_source_frame")));
        return WindPoint(Anchor)+Rotation.RotateVector(Source-Anchor);
    }
    if(Space==TEXT("clip_home"))
    {
        const TSharedPtr<FJsonObject>* Anchors=nullptr;const TArray<TSharedPtr<FJsonValue>>* A=nullptr;
        if(Data->TryGetObjectField(TEXT("clip_anchors"),Anchors)&&(*Anchors)->TryGetArrayField(CurrentClip,A))return Home+Rotation.RotateVector(Source-Vec(*A));
        return Home+Rotation.RotateVector(Source-Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("home"))));
    }
    const auto Anchors=Data->GetObjectField(TEXT("anchors"));const FVector SH=Vec(Anchors->GetArrayField(TEXT("home"))),ST=Vec(Anchors->GetArrayField(TEXT("target")));
    const FVector TargetLocation=Target.IsValid()?Target->GetActorLocation():Attack;
    if(Space==TEXT("effect_span"))
    {
        double Birth=0;
        if(E.Data->TryGetNumberField(TEXT("ground_front_birth_frame"),Birth))
        {
            const double Delta=MoonGroundAt(Birth)*100-E.Data->GetNumberField(TEXT("ground_front_birth_source_cm"));
            Source+=FRotator(0,Data->GetObjectField(TEXT("moon"))->GetNumberField(TEXT("source_yaw")),0).Vector()*Delta;
        }
        return EffectSpanPoint(Source);
    }
    if(Space==TEXT("actor_path"))
    {
        const bool Follow=E.Data->GetBoolField(TEXT("follow_frame"));
        const double F=Follow?Frame:E.RangeIndex!=INDEX_NONE?E.Data->GetArrayField(TEXT("ranges"))[E.RangeIndex]->AsArray()[0]->AsNumber():E.Data->GetNumberField(TEXT("anchor_frame"));
        const FVector Root=Follow&&Caster.IsValid()?Caster->GetActorLocation():RuntimeRootAt(F);
        return Root+Rotation.RotateVector(Source-SourceRootAt(F));
    }
    if(Space==TEXT("target"))return TargetLocation+Rotation.RotateVector(Source-ST);
    if(Space==TEXT("target_home"))return TargetHome+Rotation.RotateVector(Source-ST);
    FVector Result=Home+Rotation.RotateVector(Source-SH);
    if(Space==TEXT("span"))
    {
        const FVector Delta=ST-SH;const double Along=FVector::DotProduct(Source-SH,Delta)/FMath::Max(.001,Delta.SizeSquared());
        return Result+Along*(TargetLocation-Home-Rotation.RotateVector(Delta));
    }
    if(Space==TEXT("projectile"))
    {
        const TArray<TSharedPtr<FJsonValue>>* OwnFlight=nullptr;
        const auto& Flight=E.Data->TryGetArrayField(TEXT("projectile_flight_frames"),OwnFlight)?*OwnFlight:Data->GetArrayField(TEXT("projectile_flight_frames"));
        const TArray<TSharedPtr<FJsonValue>>* Progress=nullptr;
        if(E.Data->TryGetArrayField(TEXT("projectile_progress"),Progress))
            Result+=ProjectileCorrection(E)*Curve(*Progress,Frame);
        else Result+=FDragonAuthoredProjectileMotion::Offset(Frame,Flight[0]->AsNumber(),Flight[1]->AsNumber(),ProjectileCorrection(E));
    }
    return Result;
}
FVector UDragonActionVfx::SourceRootAt(double F)const
{
    const auto& P=Data->GetArrayField(TEXT("source_root_curve"));
    auto Position=[](const TArray<TSharedPtr<FJsonValue>>& A){return FVector(A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber());};
    if(F<=P[0]->AsArray()[0]->AsNumber())return Position(P[0]->AsArray());
    for(int32 I=1;I<P.Num();++I)if(F<=P[I]->AsArray()[0]->AsNumber())
    {const auto& A=P[I-1]->AsArray();const auto& B=P[I]->AsArray();return FMath::Lerp(Position(A),Position(B),(F-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()));}
    return Position(P.Last()->AsArray());
}
FVector UDragonActionVfx::RuntimeRootAt(double F)const
{
    const TArray<TSharedPtr<FJsonValue>>* Runtime=nullptr;
    if(Data->TryGetArrayField(TEXT("runtime_root_curve"),Runtime))
    {
        FVector D=VectorCurve(*Runtime,F);const auto A=Data->GetObjectField(TEXT("anchors"));
        const auto& Range=Data->GetArrayField(TEXT("forward_fit_frame_range"));
        if(F>=Range[0]->AsNumber()&&F<=Range[1]->AsNumber())
        {
            const FVector Forward=FRotator(0,A->GetNumberField(TEXT("yaw")),0).RotateVector(FVector::RightVector);
            const FVector RunForward=Rotation.RotateVector(Forward);
            const double Original=FVector::DotProduct(Vec(Data->GetArrayField(TEXT("runtime_attack_end_offset"))),Forward);
            const double Factor=Original>.001?FVector::DotProduct(AttackEnd-Home,RunForward)/Original:1.;
            D+=Forward*FVector::DotProduct(D,Forward)*(Factor-1);
        }
        return Home+Rotation.RotateVector(D);
    }
    bool Fit=false;Data->TryGetBoolField(TEXT("forward_fit_required"),Fit);
    if(Fit)
    {
        const auto A=Data->GetObjectField(TEXT("anchors"));const auto S=Data->GetObjectField(TEXT("segments"));
        const FVector SH=Vec(A->GetArrayField(TEXT("home"))),SE=Vec(A->GetArrayField(TEXT("attack_end")));
        const FVector Forward=FRotator(0,A->GetNumberField(TEXT("yaw")),0).RotateVector(FVector::RightVector);
        const FVector D=SourceRootAt(F)-SH,End=SE-SH;
        const double Denom=FMath::Max(.001,FVector::DotProduct(End,Forward));
        // Reactions occur at home and have their own accepted root path.
        if(CurrentClip!=TEXT("attack")&&CurrentClip!=TEXT("retreat")&&bActive)
            return Home+Rotation.RotateVector(D);
        const double K=FVector::DotProduct(D,Forward)/Denom;
        const FVector RunForward=Rotation.RotateVector(Forward);
        return Home+Rotation.RotateVector(D)+RunForward*(FVector::DotProduct(AttackEnd-Home,RunForward)-Denom)*K;
    }
    const auto Segments=Data->GetObjectField(TEXT("segments"));const auto A=Segments->GetObjectField(TEXT("attack"));
    const double Start=A->GetNumberField(TEXT("start")),End=Start+A->GetNumberField(TEXT("duration"))*Data->GetNumberField(TEXT("fps"));
    const FVector Root=SourceRootAt(F),SA=SourceRootAt(Start);
    // Reactions (hurt/heavy_hurt/guard/evade/defeat) occur at home and must not
    // fall through into attack/glide retreat evaluation (78 forms have no glide segment).
    if(CurrentClip!=TEXT("attack")&&CurrentClip!=TEXT("approach")&&CurrentClip!=TEXT("retreat")&&CurrentClip!=TEXT("cast")&&bActive)
    {
        const FVector SH=Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("home")));
        return Home+Rotation.RotateVector(Root-SH);
    }
    if(F<Start)
    {
        const FVector SH=Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("home"))),D=SA-SH;
        return FMath::Lerp(Home,Attack,FMath::Clamp(FVector::DotProduct(Root-SH,D)/FMath::Max(.001,D.SizeSquared()),0.,1.));
    }
    const TSharedPtr<FJsonObject>* GlideOrRetreat=nullptr;
    if(!Segments->TryGetObjectField(TEXT("glide"),GlideOrRetreat))
        Segments->TryGetObjectField(TEXT("retreat"),GlideOrRetreat);
    bool HoldUsesAttackRoot=false;Data->TryGetBoolField(TEXT("hold_uses_attack_root"),HoldUsesAttackRoot);
    const double RootEnd=(HoldUsesAttackRoot&&GlideOrRetreat)?(*GlideOrRetreat)->GetNumberField(TEXT("start")):End;
    if(F<=RootEnd)
    {
        const TArray<TSharedPtr<FJsonValue>>* Adapted=nullptr;
        const FVector D=Data->TryGetArrayField(TEXT("attack_runtime_root_curve"),Adapted)?VectorCurve(*Adapted,F):Root-SA;
        FVector Offset=D-(bHit?FVector::ZeroVector:SourceTargetOffsetAt(F));
        const FVector Forward=FRotator(0,Data->GetObjectField(TEXT("anchors"))->GetNumberField(TEXT("yaw")),0).RotateVector(FVector::RightVector);
        Offset+=Forward*FVector::DotProduct(Offset,Forward)*(AttackForwardScale-1.);
        bool ReturnsHome=false;
        if(Data->TryGetBoolField(TEXT("attack_returns_to_home"),ReturnsHome)&&ReturnsHome)
        {
            const FVector SH=Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("home"))),Back=SH-SA;
            const double K=FVector::DotProduct(Offset,Back)/FMath::Max(1.,Back.SizeSquared());
            if(K>0.)return FMath::Lerp(Attack,Home,FMath::Min(1.,K))+Rotation.RotateVector(Offset-Back*K);
        }
        return Attack+Rotation.RotateVector(Offset);
    }
    if(!GlideOrRetreat)return AttackEnd;
    const double T=(F-(*GlideOrRetreat)->GetNumberField(TEXT("start")))/Data->GetNumberField(TEXT("fps"));
    const TArray<TSharedPtr<FJsonValue>>* Lateral=nullptr;
    const double Side=Data->TryGetArrayField(TEXT("retreat_lateral_cm"),Lateral)?Curve(*Lateral,T):0.;
    const FVector Local=FRotator(0,Data->GetObjectField(TEXT("anchors"))->GetNumberField(TEXT("yaw")),0).RotateVector(FVector(Side,0,0));
    return FMath::Lerp(AttackEnd,Home,RetreatAt(T))+Rotation.RotateVector(Local);
}
FVector UDragonActionVfx::RebasePath(FVector Source,double F)const
{return RuntimeRootAt(F)+Rotation.RotateVector(Source-SourceRootAt(F));}
FVector UDragonActionVfx::SourceTargetOffsetAt(double F)const
{
    const TArray<TSharedPtr<FJsonValue>>* Points=nullptr;
    if(!Data->TryGetArrayField(TEXT("source_target_offset_curve"),Points)||Points->IsEmpty())return FVector::ZeroVector;
    const auto& P=*Points;auto Position=[](const TArray<TSharedPtr<FJsonValue>>& A){return FVector(A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber());};
    if(F<=P[0]->AsArray()[0]->AsNumber())return Position(P[0]->AsArray());
    for(int32 I=1;I<P.Num();++I)if(F<=P[I]->AsArray()[0]->AsNumber())
    {const auto& A=P[I-1]->AsArray();const auto& B=P[I]->AsArray();return FMath::Lerp(Position(A),Position(B),(F-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()));}
    return Position(P.Last()->AsArray());
}
void UDragonActionVfx::BuildRibbons()
{
    bGeometryHit=bHit;
    for(auto& E:Elements)
    {
        auto* Mesh=Cast<UProceduralMeshComponent>(E.Component.Get());if(!Mesh)continue;
        bool ArrowTrail=false;E.Data->TryGetBoolField(TEXT("arrow_trail"),ArrowTrail);
        if(ArrowTrail)
        {
            if(!ArrowMotion.bValid)continue;
            TArray<FVector> V,Normals;TArray<int32> Tri;TArray<FVector2D> U0,U1,Empty;
            TArray<FLinearColor> Colors;TArray<FProcMeshTangent> Tangents;
            const FVector Up=(FVector::UpVector-ArrowMotion.Direction*ArrowMotion.Direction.Z).GetSafeNormal();
            const auto A=Data->GetObjectField(TEXT("authored_arrow"));const double Start=A->GetNumberField(TEXT("source_release_frame"));
            double HalfWidth=3.;A->TryGetNumberField(TEXT("ribbon_half_width_cm"),HalfWidth);
            // Same half-frame samples and 3 cm outer-tip extension as CC's
            // arrow-tip ribbon exporter. UV0 stores ACTUAL emission time.
            for(int32 I=0;ArrowMotion.Release+I/48.<=ArrowMotion.Arrival;++I)
            {
                const double T=ArrowMotion.Release+I/48.;const FVector Tip=ArrowMotion.Tip(T);
                V.Add(Tip-Up*HalfWidth);V.Add(Tip+Up*(HalfWidth+3.));
                const double F=Start+1+I*.5;U0.Add({F/1000.,0});U0.Add({F/1000.,1});
                U1.Add({FMath::Min(1.,ArrowMotion.Speed/1200.),0});U1.Add({FMath::Min(1.,ArrowMotion.Speed/1200.),0});
                if(I){const int32 K=V.Num()-4;Tri.Append({K,K+2,K+3,K,K+3,K+1});}
            }
            Normals.Init(FVector::CrossProduct(ArrowMotion.Direction,Up).GetSafeNormal(),V.Num());
            Mesh->SetWorldTransform(FTransform::Identity);
            Mesh->CreateMeshSection_LinearColor(0,V,Tri,Normals,U0,U1,Empty,Empty,Colors,Tangents,false,false);continue;
        }
        const TSharedPtr<FJsonObject>* Geometry=nullptr;
        if(E.Data->TryGetObjectField(TEXT("geometry"),Geometry))
        {
            const auto G=*Geometry;TArray<FVector> V,Normals;TArray<int32> Tri;TArray<FVector2D> UV0,UV1,EmptyUV;
            TArray<FLinearColor> Colors;TArray<FProcMeshTangent> Tangents;
            const auto& Positions=G->GetArrayField(TEXT("vertices"));const auto& Times=G->GetArrayField(TEXT("frames"));
            const auto& U0=G->GetArrayField(TEXT("uv0"));const auto& U1=G->GetArrayField(TEXT("uv1"));
            for(int32 I=0;I<Positions.Num();++I)
            {
                const FVector P=Vec(Positions[I]);const double F=Times[I]->AsNumber();
                V.Add(F>=0?RebasePath(P,F):RebaseElement(E,P));
                const auto& A=U0[I]->AsArray();const auto& B=U1[I]->AsArray();UV0.Add({A[0]->AsNumber(),A[1]->AsNumber()});UV1.Add({B[0]->AsNumber(),B[1]->AsNumber()});
            }
            for(const auto& I:G->GetArrayField(TEXT("triangles")))Tri.Add(I->AsNumber());
            Normals.Init(FVector::ZeroVector,V.Num());
            for(int32 I=0;I<Tri.Num();I+=3)
            {const FVector N=FVector::CrossProduct(V[Tri[I+1]]-V[Tri[I]],V[Tri[I+2]]-V[Tri[I]]).GetSafeNormal();for(int32 J=0;J<3;++J)Normals[Tri[I+J]]+=N;}
            for(auto& N:Normals)N=N.GetSafeNormal();Mesh->SetWorldTransform(FTransform::Identity);
            Mesh->CreateMeshSection_LinearColor(0,V,Tri,Normals,UV0,UV1,EmptyUV,EmptyUV,Colors,Tangents,false,false);continue;
        }
        const auto R=E.Data->GetObjectField(TEXT("ribbon"));const auto& Samples=R->GetArrayField(TEXT("samples"));
        TArray<FVector> V,Normals;TArray<int32> Tri;TArray<FVector2D> UV0,UV1,EmptyUV;TArray<FLinearColor> Colors;TArray<FProcMeshTangent> Tangents;
        FVector PreviousTip;double PreviousFrame=0;const double From=R->GetNumberField(TEXT("from_fraction")),Extension=100*R->GetNumberField(TEXT("tip_extension_m"));
        // CC sword/axe exports use 12 m/s; Mar's whip explicitly uses 40 m/s.
        double SpeedReference=12.;R->TryGetNumberField(TEXT("speed_reference_m_s"),SpeedReference);
        bool FollowSourceRoot=false;R->TryGetBoolField(TEXT("follow_source_root"),FollowSourceRoot);
        for(int32 I=0;I<Samples.Num();++I)
        {
            const auto& S=Samples[I]->AsArray();const double F=S[0]->AsNumber();
            auto ToUE=[](FVector P){return FVector(P.X*100,-P.Y*100,P.Z*100);};
            const FVector Guard=ToUE(Vec(S[1])),Tip=ToUE(Vec(S[2])),D=Tip-Guard;
            const FVector Inner=Guard+D*From,Outer=Tip+D.GetSafeNormal()*Extension;
            V.Add(FollowSourceRoot?RebasePath(Inner,F-1):Rebase(Inner,F-1));V.Add(FollowSourceRoot?RebasePath(Outer,F-1):Rebase(Outer,F-1));
            const double Speed=I?FMath::Min(1.,FVector::Distance(Tip,PreviousTip)/100/(F-PreviousFrame)*24/SpeedReference):0;
            UV0.Add({F/1000,0});UV0.Add({F/1000,1});UV1.Add({Speed,0});UV1.Add({Speed,0});
            if(I&&FMath::Abs(F-PreviousFrame-.5)<.001){const int32 K=V.Num()-4;Tri.Append({K,K+2,K+3,K,K+3,K+1});}
            PreviousTip=Tip;PreviousFrame=F;
        }
        if(UV1.Num()>2)UV1[0]=UV1[1]=UV1[2];Normals.Init(FVector::ZeroVector,V.Num());
        for(int32 I=0;I<Tri.Num();I+=3)
        {const FVector N=FVector::CrossProduct(V[Tri[I+1]]-V[Tri[I]],V[Tri[I+2]]-V[Tri[I]]).GetSafeNormal();for(int32 J=0;J<3;++J)Normals[Tri[I+J]]+=N;}
        for(auto& N:Normals)N=N.GetSafeNormal();
        Mesh->SetWorldTransform(FTransform::Identity);
        Mesh->CreateMeshSection_LinearColor(0,V,Tri,Normals,UV0,UV1,EmptyUV,EmptyUV,Colors,Tangents,false,false);
    }
}
double UDragonActionVfx::MoonGroundAt(double AtFrame)const
{
    const auto M=Data->GetObjectField(TEXT("moon"));
    const double Begin=M->GetNumberField(TEXT("frame"));
    if(AtFrame<=Begin)return 0;
    auto Sample=[&](double F)
    {
        const double Front=FDragonMoonMotion::Front((F-Begin)/Data->GetNumberField(TEXT("fps")),MoonVelocity,
            M->GetNumberField(TEXT("lifetime")),M->GetNumberField(TEXT("drag")),M->GetNumberField(TEXT("lead_cm")));
        return FMath::Min(M->GetNumberField(TEXT("source_ground_extent_cm")),Front/FMath::Max(.001,MoonGap)*M->GetNumberField(TEXT("source_gap_cm")))/100.;
    };
    const double A=FMath::FloorToDouble(AtFrame*2)/2;
    return FMath::Lerp(Sample(A),Sample(A+.5),(AtFrame-A)*2);
}
double UDragonActionVfx::Control(const FString& Name)const
{
    if(Name==TEXT("Trail")&&ArrowMotion.bValid&&CurrentClip==TEXT("attack"))
    {
        const auto A=Data->GetObjectField(TEXT("authored_arrow"));
        const double Release=A->GetNumberField(TEXT("source_release_frame"));
        const double End=A->GetNumberField(TEXT("source_impact_frame"))+ArrowImpactFrameOffset+3.;
        if(Frame<Release-.5)return FMath::Clamp((Frame-(Release-1.))/.5,0.,1.);
        return Frame<=End?1.:FMath::Clamp(1.-(Frame-End)/2.5,0.,1.);
    }
    if(Name==TEXT("GbCrack2")&&Data->HasField(TEXT("moon")))return MoonGroundAt(Frame);
    const TArray<TSharedPtr<FJsonValue>>* P=nullptr;
    return Data->GetObjectField(TEXT("controls"))->TryGetArrayField(Name,P)?Curve(*P,Frame):Name==TEXT("Frame")?Frame+1:0;
}
void UDragonActionVfx::ApplyControls(UMaterialInstanceDynamic* M,const TSharedPtr<FJsonObject>& Mapping)
{
    if(M)for(const auto& P:Mapping->Values)
    {
        if(P.Value->Type==EJson::Array)
        {const auto& A=P.Value->AsArray();M->SetVectorParameterValue(FName(*P.Key),FLinearColor(Control(A[0]->AsString()),Control(A[1]->AsString()),Control(A[2]->AsString()),Control(A[3]->AsString())));}
        else M->SetScalarParameterValue(FName(*P.Key),Control(P.Value->AsString()));
    }
}
void UDragonActionVfx::UpdateReleasedMeshes(const FString& Clip,double Seconds,double Now)
{
    if(Now<0||!Caster.IsValid())return;
    const double Dt=ReleaseClock<0?FMath::Clamp(Now,0.,.1):FMath::Max(0.,Now-ReleaseClock);
    const bool NewClip=ReleaseClip!=Clip||Seconds<ReleaseLocal;
    const double IdleBefore=IdleReleaseClock;
    if(Clip==TEXT("idle"))IdleReleaseClock+=Dt;
    TMap<FString,FVector> Live;
    for(const auto& E:Elements)if(E.Data->GetStringField(TEXT("kind"))==TEXT("released_mesh"))
    {
        const FString Bone=E.Data->GetStringField(TEXT("release_bone"));
        if(!Live.Contains(Bone))Live.Add(Bone,DragonResolveBodySocketMesh(Caster.Get(),FName(*Bone))->GetSocketLocation(FName(*Bone)));
    }
    for(int32 I=0;I<Elements.Num();++I)
    {
        const auto& E=Elements[I];if(E.Data->GetStringField(TEXT("kind"))!=TEXT("released_mesh"))continue;
        if(E.Data->GetStringField(TEXT("release_clip"))!=Clip)continue;
        const bool Idle=Clip==TEXT("idle");
        const double Previous=Idle?IdleBefore:NewClip?-1.e-8:ReleaseLocal,Current=Idle?IdleReleaseClock:Seconds;
        for(double Event:FDragonAuthoredReleaseClock::Crossed(Previous,Current,E.Data->GetNumberField(TEXT("release_at")),E.Data->GetNumberField(TEXT("release_period"))))
        {
            auto* Pool=CastChecked<UInstancedStaticMeshComponent>(E.Component.Get());
            auto& Free=FreeReleasedInstances.FindOrAdd(Pool);FDragonReleasedMesh P;P.Element=I;
            P.Instance=Free.IsEmpty()?Pool->AddInstance(FTransform(FQuat::Identity,FVector::ZeroVector,FVector::ZeroVector),true):Free.Pop(EAllowShrinking::No);
            const double Alpha=FMath::Clamp((Event-Previous)/FMath::Max(1.e-8,Current-Previous),0.,1.);
            P.Born=Now-Dt*(1-Alpha);const FString Bone=E.Data->GetStringField(TEXT("release_bone"));
            const FVector End=Live.FindChecked(Bone);const FVector* Begin=PreviousReleaseBones.Find(Bone);
            const FVector Anchor=Begin?FMath::Lerp(*Begin,End,Alpha):End;
            P.Translation=Anchor-Rotation.RotateVector(Vec(E.Data->GetArrayField(TEXT("release_source_bone"))));
            ReleasedMeshes.Add(P);++ReleasedTotal;
        }
    }
    TSet<UInstancedStaticMeshComponent*> Updated;
    for(int32 I=ReleasedMeshes.Num()-1;I>=0;--I)
    {
        const auto& P=ReleasedMeshes[I];const auto& E=Elements[P.Element];auto* Pool=CastChecked<UInstancedStaticMeshComponent>(E.Component.Get());
        const double F=E.Data->GetNumberField(TEXT("release_source_frame"))+(Now-P.Born)*Data->GetNumberField(TEXT("fps"));
        if(F>=E.Data->GetNumberField(TEXT("release_end_frame")))
        {
            Pool->UpdateInstanceTransform(P.Instance,FTransform(FQuat::Identity,FVector::ZeroVector,FVector::ZeroVector),true,false,true);
            FreeReleasedInstances.FindOrAdd(Pool).Add(P.Instance);ReleasedMeshes.RemoveAtSwap(I,1,EAllowShrinking::No);Updated.Add(Pool);continue;
        }
        const auto Channels=E.Data->GetObjectField(TEXT("tracks"))->GetObjectField(TEXT("native_transform"));
        auto Sample=[&](const TCHAR* Name){return Curve(Channels->GetArrayField(Name),F);};
        const FVector Location(Sample(TEXT("Location.X")),Sample(TEXT("Location.Y")),Sample(TEXT("Location.Z")));
        const FVector Scale(Sample(TEXT("Scale.X")),Sample(TEXT("Scale.Y")),Sample(TEXT("Scale.Z")));
        const FQuat Q=Rotation*FRotator(Sample(TEXT("Rotation.Y")),Sample(TEXT("Rotation.Z")),Sample(TEXT("Rotation.X"))).Quaternion();
        FVector Shift=P.Translation;
        // Bone-relative release follows the live wing. Retain the accepted
        // ground height as it settles, even when the live idle bob differs.
        const double Floor=E.Data->GetNumberField(TEXT("release_floor_z"));
        const double Height=Vec(E.Data->GetArrayField(TEXT("release_source_point"))).Z-Floor;
        Shift.Z=FMath::Lerp(Home.Z,Shift.Z,FMath::Clamp((Location.Z-Floor)/FMath::Max(.001,Height),0.,1.));
        Pool->UpdateInstanceTransform(P.Instance,FTransform(Q,Rotation.RotateVector(Location)+Shift,Scale),true,false,true);
        Pool->SetVisibility(true);Updated.Add(Pool);if(!Scale.IsNearlyZero(.0001))++VisibleElements;
    }
    for(auto* Pool:Updated)Pool->MarkRenderStateDirty();
    ReleasedPeak=FMath::Max(ReleasedPeak,ReleasedMeshes.Num());
    PreviousReleaseBones=MoveTemp(Live);ReleaseClip=Clip;ReleaseLocal=Seconds;ReleaseClock=Now;
}
void UDragonActionVfx::Update(const FString& Clip,double Seconds,bool bSourceHit,double PresentationClock)
{
    RefreshPropTextureResidency();
    const double PreviousFrame=Frame;const double UnwrappedSeconds=Seconds;
    const TSharedPtr<FJsonObject>* Segment=nullptr;
    if(!Data->GetObjectField(TEXT("segments"))->TryGetObjectField(Clip,Segment)){Stop();return;}
    double LoopDuration=0;
    if((*Segment)->TryGetNumberField(TEXT("loop_duration_seconds"),LoopDuration)&&LoopDuration>0)
        Seconds=FMath::Fmod(FMath::Max(0.,Seconds),LoopDuration);
    const double NextFrame=(*Segment)->GetNumberField(TEXT("start"))+Seconds*Data->GetNumberField(TEXT("fps"));
    bool Reset=false;Data->TryGetBoolField(TEXT("reset_on_clock_jump"),Reset);
    if(Reset&&bActive&&(CurrentClip!=Clip||NextFrame<Frame))Stop();
    Frame=NextFrame;
    double StopFrame=0;if((*Segment)->TryGetNumberField(TEXT("stop_frame"),StopFrame)&&Frame>=StopFrame){Stop();return;}
    bActive=true;bHit=bSourceHit;CurrentClip=Clip;VisibleElements=0;
    UpdateReleasedMeshes(Clip,UnwrappedSeconds,PresentationClock);
    SourceBonePoses.Reset();LiveBonePoses.Reset();const TSharedPtr<FJsonObject>* Bones=nullptr;
    if(Caster.IsValid()&&Data->TryGetObjectField(TEXT("pose_anchor_bones"),Bones))for(const auto& Pair:(*Bones)->Values)
    {
        SourceBonePoses.Add(FString(*Pair.Key),BoneCurvePose(Pair.Value->AsArray(),Frame,Data->GetNumberField(TEXT("pose_anchor_hz"))/Data->GetNumberField(TEXT("fps"))));
        LiveBonePoses.Add(FString(*Pair.Key),DragonResolveBodySocketMesh(Caster.Get(),FName(*Pair.Key))->GetSocketTransform(FName(*Pair.Key)));
    }
    const TSharedPtr<FJsonObject>* Environment=nullptr;
    if(Data->TryGetObjectField(TEXT("environment_light_ratios"),Environment))
    {
        if(EnvironmentLightIntensities.IsEmpty())
        {
            auto CollectEnvLight=[&](AActor* A)
            {
                if(!A || A->IsHidden())return;
                TArray<ULightComponentBase*> Lights;A->GetComponents(Lights);
                for(auto* Light:Lights)if(Light&&Light->IsVisible()&&Light->bAffectsWorld&&(Light->IsA<UDirectionalLightComponent>()||Light->IsA<USkyLightComponent>()))EnvironmentLightIntensities.Add(Light,Light->Intensity);
            };
            for(TActorIterator<ADirectionalLight> It(GetWorld());It;++It)CollectEnvLight(*It);
            for(TActorIterator<ASkyLight> It(GetWorld());It;++It)CollectEnvLight(*It);
        }
        for(const auto& Pair:EnvironmentLightIntensities)if(auto* Light=Pair.Key.Get())
        {
            const TCHAR* Key=Light->IsA<USkyLightComponent>()?TEXT("sky"):TEXT("sun");
            const float Power=Pair.Value*Curve((*Environment)->GetArrayField(Key),Frame);
            if(auto* Sky=Cast<USkyLightComponent>(Light))Sky->SetIntensity(Power);
            else CastChecked<UDirectionalLightComponent>(Light)->SetIntensity(Power);
        }
    }
    for(auto& E:Elements)
    {
        auto* C=E.Component.Get();if(!C||E.Data->GetStringField(TEXT("kind"))==TEXT("released_mesh"))continue;
        if(!HiddenElementLabels.IsEmpty()&&HiddenElementLabels.Contains(E.Data->GetStringField(TEXT("label"))))
        {if(auto* L=Cast<UPointLightComponent>(C))L->SetIntensity(0);C->SetVisibility(false);continue;}
        const TArray<TSharedPtr<FJsonValue>>* ActiveClips=nullptr;
        if(E.Data->TryGetArrayField(TEXT("active_clips"),ActiveClips)&&
           !ActiveClips->ContainsByPredicate([&Clip](const TSharedPtr<FJsonValue>& V){return V->AsString()==Clip;}))
        {C->SetVisibility(false);continue;}
        bool IsArrow=false;E.Data->TryGetBoolField(TEXT("authored_arrow_mesh"),IsArrow);
        if(IsArrow)
        {
            const auto A=Data->GetObjectField(TEXT("authored_arrow"));
            const double T=(Frame-Data->GetObjectField(TEXT("segments"))->GetObjectField(TEXT("attack"))->GetNumberField(TEXT("start")))/Data->GetNumberField(TEXT("fps"));
            const bool Visible=Clip==TEXT("attack")&&ArrowMotion.bValid&&T>=A->GetNumberField(TEXT("nocked_start_seconds"))&&T<ArrowMotion.Arrival;
            if(Visible)
            {
                if(T<ArrowMotion.Release)C->SetWorldTransform(NockedArrowPose(T)*FTransform(ArrowFacing,Home));
                else C->SetWorldTransform(FTransform(FRotationMatrix::MakeFromZX(ArrowMotion.Direction,FVector::UpVector).ToQuat(),ArrowMotion.Tail(T)));
                // A magic orb shares the authored flight path but retains its
                // own CC material envelope. Physical arrows have no controls.
                if(E.Material.IsValid())ApplyControls(E.Material.Get(),E.Data->GetObjectField(TEXT("material"))->GetObjectField(TEXT("controls")));
                ++VisibleElements;
            }
            C->SetVisibility(Visible);continue;
        }
        bool ImpactClock=false;E.Data->TryGetBoolField(TEXT("arrow_impact_clock"),ImpactClock);
        TGuardValue<double> ElementClock(Frame,Frame-(Clip==TEXT("attack")&&ImpactClock?ArrowImpactFrameOffset:0.));
        const double ElementFrame=Frame-E.GroundTimeOffset;
        const auto T=E.Data->GetObjectField(TEXT("transform"));FVector Location=Vec(T->GetArrayField(TEXT("location"))),Scale=Vec(T->GetArrayField(TEXT("scale")));
        const auto Tracks=E.Data->GetObjectField(TEXT("tracks"));const TArray<TSharedPtr<FJsonValue>>* Points=nullptr;
        if(Tracks->TryGetArrayField(TEXT("transform"),Points))TransformCurve(*Points,ElementFrame,Location,Scale);
        bool Allowed=!E.bHitOnly||bSourceHit;
        if(Tracks->TryGetArrayField(TEXT("visibility"),Points))Allowed&=VisibleAt(*Points,ElementFrame);
        if(E.Data->GetStringField(TEXT("kind"))==TEXT("depth_proxy"))
        {
            // Its parent and leader pose already supply the live transform.
            // It contributes custom depth only, never an extra visible effect.
            C->SetVisibility(Allowed&&Caster.IsValid()&&!Caster->IsHidden()&&Caster->GetSkeletalMeshComponent()->IsVisible());continue;
        }
        FVector NativeRotation=Vec(T->GetArrayField(TEXT("rotation")));const TSharedPtr<FJsonObject>* NativeChannels=nullptr;
        if(Tracks->TryGetObjectField(TEXT("native_transform"),NativeChannels))
        {
            auto Sample=[&](const TCHAR* Name,double Default){const TArray<TSharedPtr<FJsonValue>>* P=nullptr;return (*NativeChannels)->TryGetArrayField(Name,P)&&!P->IsEmpty()?Curve(*P,ElementFrame):Default;};
            Location={Sample(TEXT("Location.X"),Location.X),Sample(TEXT("Location.Y"),Location.Y),Sample(TEXT("Location.Z"),Location.Z)};
            NativeRotation={Sample(TEXT("Rotation.X"),NativeRotation.X),Sample(TEXT("Rotation.Y"),NativeRotation.Y),Sample(TEXT("Rotation.Z"),NativeRotation.Z)};
            Scale={Sample(TEXT("Scale.X"),Scale.X),Sample(TEXT("Scale.Y"),Scale.Y),Sample(TEXT("Scale.Z"),Scale.Z)};
        }
        if(auto* FX=Cast<UNiagaraComponent>(C))
        {
            const TSharedPtr<FJsonObject>* Targets=nullptr;
            if(E.Data->TryGetObjectField(TEXT("target_parameters"),Targets)&&Target.IsValid())for(const auto& P:(*Targets)->Values)
            {
                const auto D=P.Value->AsObject();const FVector Source=Vec(D->GetArrayField(TEXT("value")));
                const FVector Value=Target->GetActorLocation()+Rotation.RotateVector(Source-Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("target"))));
                if(D->GetStringField(TEXT("kind"))==TEXT("position"))FX->SetVariablePosition(FName(*P.Key),Value);
                else FX->SetVariableVec3(FName(*P.Key),Value);
            }
            FVector R=Vec(T->GetArrayField(TEXT("rotation")));const TSharedPtr<FJsonObject>* Channels=nullptr;
            if(Tracks->TryGetObjectField(TEXT("native_transform"),Channels))
            {
                auto Sample=[&](const TCHAR* Name,double Default){const TArray<TSharedPtr<FJsonValue>>* P=nullptr;return (*Channels)->TryGetArrayField(Name,P)&&!P->IsEmpty()?Curve(*P,ElementFrame):Default;};
                Location={Sample(TEXT("Location.X"),Location.X),Sample(TEXT("Location.Y"),Location.Y),Sample(TEXT("Location.Z"),Location.Z)};
                R={Sample(TEXT("Rotation.X"),R.X),Sample(TEXT("Rotation.Y"),R.Y),Sample(TEXT("Rotation.Z"),R.Z)};
                Scale={Sample(TEXT("Scale.X"),Scale.X),Sample(TEXT("Scale.Y"),Scale.Y),Sample(TEXT("Scale.Z"),Scale.Z)};
            }
            if(!E.Data->HasField(TEXT("socket")))
            {
                FQuat Orientation=Rotation*FRotator(R.Y,R.Z,R.X).Quaternion();
                if(E.Data->HasField(TEXT("projectile")))Orientation=(TargetHome-RebaseElement(E,Location)).GetSafeNormal2D().Rotation().Quaternion();
                const TArray<TSharedPtr<FJsonValue>>* FlightDirection=nullptr;
                if(E.Data->TryGetArrayField(TEXT("projectile_direction"),FlightDirection))
                    Orientation=FDragonAuthoredProjectileMotion::Reorient(Orientation,Rotation.RotateVector(Vec(*FlightDirection)),ProjectileCorrection(E));
                if(E.Data->HasField(TEXT("pose_anchor")))
                    C->SetWorldTransform(PoseAnchored(E,FTransform(FRotator(R.Y,R.Z,R.X).Quaternion(),Location,Scale)));
                else C->SetWorldTransform(FTransform(Orientation,RebaseElement(E,Location),Scale));
            }
            const auto& Range=E.Data->GetArrayField(TEXT("ranges"))[E.RangeIndex]->AsArray();
            const double Start=Range[0]->AsNumber(),End=Range[1]->AsNumber();
            if(!Allowed||ElementFrame<Start)
            {if(E.bStarted)FX->DeactivateImmediate();E.bStarted=false;E.bFinished=false;C->SetVisibility(false);continue;}
            if(!E.bStarted&&ElementFrame<End){FX->Activate(true);E.bStarted=true;}
            if(E.bStarted&&!E.bFinished&&ElementFrame>=End)
            {
                if(Range[2]->AsString().StartsWith(TEXT("DEACTIVATE"))){FX->DeactivateImmediate();E.bFinished=true;}
                else if(auto Controller=FX->GetSystemInstanceController();Controller.IsValid()&&Controller->IsValid())
                    Controller->SetRequestedExecutionState_Deferred(ENiagaraExecutionState::Inactive);
            }
            if(E.bStarted&&!E.bFinished)FX->SetDesiredAge((ElementFrame-Start)/Data->GetNumberField(TEXT("fps")));
            const bool Visible=E.bStarted&&!E.bFinished&&FX->IsActive();C->SetVisibility(Visible);if(Visible)++VisibleElements;
        }
        else if(auto* Volume=Cast<UHeterogeneousVolumeComponent>(C))
        {
            ApplyControls(E.Material.Get(),E.Data->GetObjectField(TEXT("material"))->GetObjectField(TEXT("controls")));
            FQuat Q=Rotation*FRotator(NativeRotation.Y,NativeRotation.Z,NativeRotation.X).Quaternion();
            if(E.Data->HasField(TEXT("uniform_span")))
            {const auto Span=UniformSpan(E);Q=Span.GetRotation()*FRotator(NativeRotation.Y,NativeRotation.Z,NativeRotation.X).Quaternion();Scale*=Span.GetScale3D();}
            Volume->SetWorldTransform(FTransform(Q,RebaseElement(E,Location),Scale));
            if(Tracks->TryGetArrayField(TEXT("volume_frame"),Points))Volume->SetFrame(Curve(*Points,ElementFrame));
            Volume->SetVisibility(Allowed&&!Scale.IsNearlyZero(.0001));
            if(Volume->IsVisible())++VisibleElements;
        }
        else if(auto* Post=Cast<UPostProcessComponent>(C))
        {
            ApplyControls(E.Material.Get(),E.Data->GetObjectField(TEXT("material"))->GetObjectField(TEXT("controls")));
            Post->bEnabled=Allowed;Post->SetVisibility(Allowed);if(Allowed)++VisibleElements;
        }
        else if(auto* Light=Cast<UPointLightComponent>(C))
        {
            const double Power=Allowed&&Tracks->TryGetArrayField(TEXT("intensity"),Points)?Curve(*Points,Frame):0;
            Light->SetIntensity(Power);
            if(!E.Data->HasField(TEXT("socket")))
                Light->SetWorldLocation(E.Data->HasField(TEXT("pose_anchor"))?
                    PoseAnchored(E,FTransform(FQuat::Identity,Location,FVector::OneVector)).GetLocation():RebaseElement(E,Location));
            Light->SetVisibility(Power>.0001);if(Power>.0001)++VisibleElements;
        }
        else
        {
            const FString Kind=E.Data->GetStringField(TEXT("kind"));const bool Ribbon=Kind==TEXT("ribbon")||Kind==TEXT("geometry");
            bool Visible=Allowed&&(Ribbon||!Scale.IsNearlyZero(.0001));
            const auto Mapping=E.Data->GetObjectField(TEXT("material"))->GetObjectField(TEXT("controls"));
            if(const auto Gate=Mapping->TryGetField(TEXT("F")))Visible&=Control(Gate->AsString())>.00001;
            ApplyControls(E.Material.Get(),Mapping);
            if(!E.SlotMaterials.IsEmpty())
            {
                const auto& Slots=E.Data->GetArrayField(TEXT("slot_materials"));
                for(int32 I=1;I<E.SlotMaterials.Num();++I)if(E.SlotMaterials[I].IsValid())
                    ApplyControls(E.SlotMaterials[I].Get(),Slots[I]->AsObject()->GetObjectField(TEXT("controls")));
            }
            if(Kind==TEXT("ghost"))
            {
                const double Freeze=E.Data->GetNumberField(TEXT("freeze_frame"));
                const double Advance=FMath::Max(0.,Frame-Freeze)*.001;
                auto* Ghost=CastChecked<UPoseableMeshComponent>(C);
                if(Visible)
                {
                    const double End=E.Data->GetObjectField(TEXT("ghost_pose"))->GetNumberField(TEXT("end_frame"));
                    const double K=FMath::Clamp((Frame-Freeze)/FMath::Max(.001,End-Freeze),0.,1.);
                    for(int32 I=0;I<E.GhostStart.Num();++I)Ghost->BoneSpaceTransforms[I].Blend(E.GhostStart[I],E.GhostEnd[I],K);
                    Ghost->RefreshBoneTransforms();
                }
                const auto Anchors=Data->GetObjectField(TEXT("anchors"));
                C->SetWorldTransform(FTransform(Rotation*FRotator(0,Anchors->GetNumberField(TEXT("yaw")),0).Quaternion(),RuntimeRootAt(Freeze+Advance),Caster->GetActorScale3D()));
            }
            else if(!Ribbon)
            {
                FVector R=NativeRotation;
                if(Tracks->TryGetArrayField(TEXT("yaw"),Points))R.Z=Curve(*Points,Frame);
                FQuat Q=Rotation*FRotator(R.Y,R.Z,R.X).Quaternion();FString Axis;
                if(ImpactClock&&ArrowMotion.bValid)Q=ArrowEffectRotation*FRotator(R.Y,R.Z,R.X).Quaternion();
                bool Beam=false;E.Data->TryGetBoolField(TEXT("dragon_breath_cone"),Beam);
                if(Beam&&Target.IsValid())
                {
                    // CC's cone overshoots the authored chest point by 12%.
                    // Recompute only its flight span for this pair of actors.
                    const FVector SourceEnd=Location+FRotator(R.Y,R.Z,R.X).Vector()*(Scale.X*100/1.12);
                    const FVector ActualStart=RebaseElement(E,Location);
                    const FVector ActualEnd=Target->GetActorLocation()+Rotation.RotateVector(SourceEnd-Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("target"))));
                    const FVector Delta=ActualEnd-ActualStart;Q=Delta.Rotation().Quaternion();Scale.X=Delta.Size()*1.12/100;
                }
                bool bHasCustomWorldLoc=false;FVector CustomWorldLoc=FVector::ZeroVector;
                bool BeamSpan=false;E.Data->TryGetBoolField(TEXT("beam_span"),BeamSpan);
                if(BeamSpan&&Target.IsValid())
                {
                    // Continuous palm-origin -> target-chest span mapping so hand orb and beam
                    // stay 100% locked together at any chapter battle distance without neck gaps.
                    const auto Anchors=Data->GetObjectField(TEXT("anchors"));
                    const FVector SH=Vec(Anchors->GetArrayField(TEXT("home"))),ST=Vec(Anchors->GetArrayField(TEXT("target")));
                    const TArray<TSharedPtr<FJsonValue>>* OriginArr=nullptr;
                    const FVector SO=E.Data->TryGetArrayField(TEXT("beam_origin"),OriginArr)?Vec(*OriginArr):SH;
                    const FVector SpanAxis2D(ST.X-SO.X,ST.Y-SO.Y,0.);
                    const FVector SpanCorr=Target->GetActorLocation()-Home-Rotation.RotateVector(ST-SH);
                    auto MapBeamPt=[&](const FVector& S)
                    {
                        const FVector Rel2D(S.X-SO.X,S.Y-SO.Y,0.);
                        const double Along=FMath::Clamp(FVector::DotProduct(Rel2D,SpanAxis2D)/FMath::Max(1.,SpanAxis2D.SizeSquared()),0.,1.);
                        return Home+Rotation.RotateVector(S-SH)+Along*SpanCorr;
                    };
                    const FVector SourceEnd=Location+FRotator(R.Y,R.Z,R.X).Vector()*(Scale.X*100.);
                    const FVector ActualStart=MapBeamPt(Location);
                    const FVector ActualEnd=MapBeamPt(SourceEnd);
                    const FVector Delta=ActualEnd-ActualStart;
                    if(Delta.SizeSquared()>1.)
                    {
                        Q=Delta.Rotation().Quaternion();
                        Scale.X=Delta.Size()/100.;
                    }
                    CustomWorldLoc=ActualStart;bHasCustomWorldLoc=true;
                }
                if(E.Data->HasField(TEXT("uniform_span")))
                {const auto Span=UniformSpan(E);Q=Span.GetRotation()*FRotator(R.Y,R.Z,R.X).Quaternion();Scale*=Span.GetScale3D();}
                if(E.Data->TryGetStringField(TEXT("travel_axis"),Axis)&&Target.IsValid())
                {
                    const auto A=Data->GetObjectField(TEXT("anchors"));const FVector D=Vec(A->GetArrayField(TEXT("target")))-Vec(A->GetArrayField(TEXT("home")));
                    const FVector Direction=Q.RotateVector(Axis==TEXT("Z")?FVector::UpVector:FVector::ForwardVector);
                    const FVector Forward=Rotation.RotateVector(D.GetSafeNormal());
                    const double Factor=FVector::DotProduct(Target->GetActorLocation()-Home,Forward)/FMath::Max(.001,D.Size());
                    const FVector Adjusted=(Direction+Forward*FVector::DotProduct(Direction,Forward)*(Factor-1)).GetSafeNormal();
                    if(!Adjusted.IsNearlyZero())Q=FQuat::FindBetweenNormals(Direction,Adjusted)*Q;
                }
                const TArray<TSharedPtr<FJsonValue>>* FlightDirection=nullptr;
                if(E.Data->TryGetArrayField(TEXT("projectile_direction"),FlightDirection))
                    Q=FDragonAuthoredProjectileMotion::Reorient(Q,Rotation.RotateVector(Vec(*FlightDirection)),ProjectileCorrection(E));
                if(Kind==TEXT("decal"))
                {
                    const double Bound=FMath::Max(1.,(Rotation.RotateVector(SpanDelta)+SpanCorrection).Size()/FMath::Max(.001,SpanDelta.Size()));
                    Scale.Y*=Bound;Scale.Z*=Bound;
                }
                if(!E.Data->HasField(TEXT("socket")))
                    C->SetWorldTransform(FTransform(Q,bHasCustomWorldLoc?CustomWorldLoc:RebaseElement(E,Location),Scale));
                if(Kind==TEXT("skeletal"))if(auto* Skel=Cast<USkeletalMeshComponent>(C);Skel&&Visible)
                {
                    const double AnimStart=E.Data->GetNumberField(TEXT("animation_start_frame"));
                    const double AnimSeconds=FMath::Max(0.,(ElementFrame-AnimStart)/Data->GetNumberField(TEXT("fps")));
                    Skel->SetPosition(AnimSeconds,false);
                    Skel->TickAnimation(0.f,false);
                    Skel->RefreshBoneTransforms();
                }
            }
            C->SetVisibility(Visible);if(Visible)++VisibleElements;
        }
    }
    const auto O=Data->GetObjectField(TEXT("overlays"));
    if(CasterOverlay&&Caster.IsValid())
    {ApplyControls(CasterOverlay,O->GetObjectField(TEXT("caster"))->GetObjectField(TEXT("controls")));DragonForEachBodyMesh(Caster.Get(),[&](USkeletalMeshComponent* M){M->SetOverlayMaterial(CasterOverlay);});}
    if(TargetOverlay&&Target.IsValid())
    {TGuardValue<double> ImpactClock(Frame,Frame-(Clip==TEXT("attack")&&ArrowMotion.bValid?ArrowImpactFrameOffset:0.));ApplyControls(TargetOverlay,O->GetObjectField(TEXT("target"))->GetObjectField(TEXT("controls")));DragonForEachBodyMesh(Target.Get(),[&](USkeletalMeshComponent* M){M->SetOverlayMaterial(bSourceHit?TargetOverlay.Get():nullptr);});}
    if(VolumeStreaming)VolumeStreaming->UpdateVolumeStreaming(FMath::Max(0.,(Frame-PreviousFrame)/Data->GetNumberField(TEXT("fps"))));
    if(!BodyMaterials.IsEmpty()&&Caster.IsValid())
    {
        const auto Mapping=Data->GetObjectField(TEXT("body_material_controls"));auto* Mesh=Caster->GetSkeletalMeshComponent();
        for(int32 I=0;I<BodyMaterials.Num();++I)if(BodyMaterials[I]){ApplyControls(BodyMaterials[I],Mapping);if(Mesh->GetMaterial(I)!=BodyMaterials[I])Mesh->SetMaterial(I,BodyMaterials[I]);}
    }
}
void UDragonActionVfx::UpdateCameraProjection()
{
    if(!bActive||!Target.IsValid())return;auto* PC=GetWorld()->GetFirstPlayerController();if(!PC)return;
    const auto* View=PC->GetViewTarget();if(!View)return;
    const FTransform ViewTransform(View->GetActorRotation(),View->GetActorLocation());
    const FVector ViewLocation=ViewTransform.GetLocation(),ViewForward=ViewTransform.GetRotation().GetForwardVector(),ViewUp=ViewTransform.GetRotation().GetUpVector();
    const TSharedPtr<FJsonObject>* Projection=nullptr;
    if(Data->TryGetObjectField(TEXT("dragon_projection"),Projection))
    {
        const auto D=*Projection;const FVector R=Vec(D->GetArrayField(TEXT("source_camera_rotation")));
        const FTransform SourceView(FRotator(R.Y,R.Z,R.X),Vec(D->GetArrayField(TEXT("source_camera_location"))));
        auto Project=[](const FTransform& View,FVector World)
        {const FVector P=View.InverseTransformPosition(World);return FVector2D(P.Y/FMath::Max(.001,P.X),P.Z/FMath::Max(.001,P.X));};
        const FVector SourceMouth=VectorCurve(D->GetArrayField(TEXT("mouth")),Frame),SourceChest=VectorCurve(D->GetArrayField(TEXT("target_chest")),Frame);
        const FVector ST=Vec(Data->GetObjectField(TEXT("anchors"))->GetArrayField(TEXT("target")));
        const FVector Mouth=DragonResolveBodySocketMesh(Caster.Get(),TEXT("s_fire01"))->GetSocketLocation(TEXT("s_fire01"));
        const FVector Chest=Target->GetActorLocation()+Rotation.RotateVector(SourceChest-ST);
        const FVector2D SA=Project(SourceView,SourceMouth),SB=Project(SourceView,SourceChest);
        const FVector2D LA=Project(ViewTransform,Mouth),LB=Project(ViewTransform,Chest);
        const double DX=SB.X-SA.X;
        if(FMath::Abs(DX)>.00001)
        {
            // Preserve screen-up while mirroring an enemy breath. A 180-degree
            // similarity rotation would turn its smoke and flame upside down.
            const double SX=(LB.X-LA.X)/DX,SY=FMath::Abs(SX),Shear=(LB.Y-LA.Y-SY*(SB.Y-SA.Y))/DX;
            auto Map=[&](FVector2D P){return LA+FVector2D(SX*(P.X-SA.X),SY*(P.Y-SA.Y)+Shear*(P.X-SA.X));};
            ScreenSpanAnchorError=FMath::Max((Map(SA)-LA).Size(),(Map(SB)-LB).Size());
            for(auto& E:Elements)
            {
                bool ScreenSpan=false;E.Data->TryGetBoolField(TEXT("screen_span"),ScreenSpan);if(!ScreenSpan)continue;
                auto* Mesh=CastChecked<UProceduralMeshComponent>(E.Component.Get());const auto G=E.Data->GetObjectField(TEXT("geometry"));
                TArray<FVector> V,N;TArray<FVector2D> UV,UV1,Empty;TArray<int32> Tri;TArray<FLinearColor> Colors;TArray<FProcMeshTangent> Tangents;
                for(const auto& P:G->GetArrayField(TEXT("vertices")))
                {const auto Q=Map(Project(SourceView,Vec(P)));V.Add(ViewTransform.TransformPosition(FVector(200,Q.X*200,Q.Y*200)));N.Add(-ViewForward);}
                for(const auto& P:G->GetArrayField(TEXT("uv0"))){const auto& Q=P->AsArray();UV.Add(FVector2D(Q[0]->AsNumber(),Q[1]->AsNumber()));}
                const int32 TriSign=(SX<0)?-1:1;
                UV1.Init(FVector2D::ZeroVector,V.Num());
                if(E.ScreenSpanVertCount==V.Num() && E.ScreenSpanTriSign==TriSign)
                {
                    Mesh->UpdateMeshSection_LinearColor(0,V,N,UV,UV1,Empty,Empty,Colors,Tangents,false);
                }
                else
                {
                    for(const auto& P:G->GetArrayField(TEXT("triangles")))Tri.Add(P->AsNumber());
                    if(SX<0)for(int32 I=0;I<Tri.Num();I+=3)Swap(Tri[I+1],Tri[I+2]);
                    Mesh->CreateMeshSection_LinearColor(0,V,Tri,N,UV,UV1,Empty,Empty,Colors,Tangents,false,false);
                    E.ScreenSpanVertCount=V.Num();
                    E.ScreenSpanTriSign=TriSign;
                }
                ++ScreenSpanUpdates;
            }
        }
        FVector Hole=FVector::ZeroVector;const TArray<TSharedPtr<FJsonValue>>* HoleTarget=nullptr;
        if(D->TryGetArrayField(TEXT("hole_target"),HoleTarget))
        {
            const FVector Center=Target->GetActorLocation()+Rotation.RotateVector(Vec(*HoleTarget)-ST);
            Hole=Center+(ViewLocation-Center).GetSafeNormal2D()*70+FVector(0,0,15);
        }
        for(auto& E:Elements)
        {
            FString Role;if(!E.Data->TryGetStringField(TEXT("camera_role"),Role))continue;auto* C=E.Component.Get();if(!C)continue;
            if(Role==TEXT("flash")||Role==TEXT("darken"))
            {
                int32 W=0,H=0;PC->GetViewportSize(W,H);if(W<=0||H<=0)continue;
                const auto* Camera=View->FindComponentByClass<UCameraComponent>();const double Fov=Camera?Camera->FieldOfView:60;
                const double Distance=Role==TEXT("flash")?300:290;
                const double Width=FMath::Max(600.,2*Distance*FMath::Tan(FMath::DegreesToRadians(Fov*.5))*1.1),Height=FMath::Max(400.,Width*H/W);
                const FQuat Q=FRotationMatrix::MakeFromYZ(-ViewForward,ViewUp).ToQuat();
                C->SetWorldTransform(FTransform(Q,ViewLocation+ViewForward*Distance-ViewUp*Height*.5,FVector(Width/100,1,Height/100)));
            }
            else if(HoleTarget)
            {
                const FVector TowardView=(ViewLocation-Hole).GetSafeNormal2D();
                if(Role==TEXT("lens"))C->SetWorldTransform(FTransform(FRotationMatrix::MakeFromYZ(TowardView,FVector::UpVector).ToQuat(),Hole-FVector(0,0,240),C->GetComponentScale()));
                else if(Role==TEXT("disc"))
                {
                    const FVector Sight=(Hole-ViewLocation).GetSafeNormal();
                    const FVector Up=(FVector::UpVector-Sight*Sight.Z).GetSafeNormal();
                    const FVector Normal=FQuat(Sight,FMath::DegreesToRadians(14.)).RotateVector(Up*FMath::Cos(FMath::DegreesToRadians(16.))-Sight*FMath::Sin(FMath::DegreesToRadians(16.)));
                    C->SetWorldTransform(FTransform(FRotationMatrix::MakeFromZ(Normal).ToQuat(),Hole,C->GetComponentScale()));
                    if(E.Material.IsValid())E.Material->SetVectorParameterValue(TEXT("CC_HoleCameraRelative"),FLinearColor(Hole-ViewLocation));
                }
                else C->SetWorldLocation(Hole+(Role==TEXT("hole_light")?TowardView*60:FVector::ZeroVector));
            }
        }
    }
    // The authored Plane uses +X as text-right and -Y as text-up.
    // Turn it toward the authored battle view for either camp; positive
    // scale preserves UVs and prevents the Chinese glyph reading backwards.
    for(auto& E:Elements)
    {
        bool Face=false;E.Data->TryGetBoolField(TEXT("face_battle_camera"),Face);
        if(Face)if(auto* C=E.Component.Get())
        {
            const FVector Right=FRotator(0,ViewTransform.Rotator().Yaw,0).RotateVector(FVector::RightVector);
            C->SetWorldRotation(FRotationMatrix::MakeFromXY(Right,-FVector::UpVector).ToQuat());
        }
    }
    const TSharedPtr<FJsonObject>* Screen=nullptr;if(!Data->TryGetObjectField(TEXT("screen_cut"),Screen))return;
    int32 W=0,H=0;PC->GetViewportSize(W,H);if(W<=0||H<=0)return;
    const auto A=Data->GetObjectField(TEXT("anchors"));const FVector ST=Vec(A->GetArrayField(TEXT("target"))),SH=Vec(A->GetArrayField(TEXT("home")));
    FVector2D P0,P1,Center;
    auto Point=[&](const TCHAR* Key)
    {
        const FVector P=Vec((*Screen)->GetArrayField(Key)),D=ST-SH;
        const double Along=FVector::DotProduct(P-SH,D)/FMath::Max(.001,D.SizeSquared());
        return Home+Rotation.RotateVector(P-SH)+Along*(Target->GetActorLocation()-Home-Rotation.RotateVector(D));
    };
    if(!PC->ProjectWorldLocationToScreen(Point(TEXT("p0")),P0)||!PC->ProjectWorldLocationToScreen(Point(TEXT("p1")),P1)||
       !PC->ProjectWorldLocationToScreen(Target->GetActorLocation()+FVector(0,0,125),Center))return;
    double Angle=FMath::Atan2(P1.Y-P0.Y,P1.X-P0.X);
    if(FMath::Abs(Angle)<FMath::DegreesToRadians(12.))Angle=FMath::DegreesToRadians(Angle<0?-12.:12.);
    for(auto& E:Elements)if(Cast<UPostProcessComponent>(E.Component.Get())&&E.Material.IsValid())
    {E.Material->SetVectorParameterValue(TEXT("CC_ScreenOrigin"),FLinearColor(Center.X/W,Center.Y/H,0,0));
     E.Material->SetVectorParameterValue(TEXT("CC_ScreenDirection"),FLinearColor(FMath::Cos(Angle),FMath::Sin(Angle),0,0));
     E.Material->SetScalarParameterValue(TEXT("CC_ScreenAspect"),double(W)/H);}
}
void UDragonActionVfx::Stop()
{
    if(!ReleasedMeshes.IsEmpty())
    {
        TSet<UInstancedStaticMeshComponent*> Cleared;
        for(const auto& E:Elements)if(auto* Pool=Cast<UInstancedStaticMeshComponent>(E.Component.Get());Pool&&!Cleared.Contains(Pool))
        {Pool->ClearInstances();Cleared.Add(Pool);}
    }
    ReleasedMeshes.Empty();FreeReleasedInstances.Empty();PreviousReleaseBones.Empty();ReleaseClip.Empty();ReleaseClock=-1;ReleaseLocal=IdleReleaseClock=0;
    for(const auto& Pair:EnvironmentLightIntensities)if(auto* Light=Pair.Key.Get())
    {
        if(auto* Sky=Cast<USkyLightComponent>(Light))Sky->SetIntensity(Pair.Value);
        else CastChecked<UDirectionalLightComponent>(Light)->SetIntensity(Pair.Value);
    }
    EnvironmentLightIntensities.Empty();
    if(VolumeStreaming)VolumeStreaming->SetVolumePlaybackEnabled(false);
    for(auto& E:Elements)
    {if(auto* C=E.Component.Get()){C->SetVisibility(false);if(auto* P=Cast<UPostProcessComponent>(C))P->bEnabled=false;if(auto* FX=Cast<UNiagaraComponent>(C);FX&&E.bStarted)FX->DeactivateImmediate();}E.bStarted=false;E.bFinished=false;}
    if(Caster.IsValid())DragonForEachBodyMesh(Caster.Get(),[&](USkeletalMeshComponent* M){if(M->GetOverlayMaterial()==CasterOverlay)M->SetOverlayMaterial(nullptr);});
    if(Target.IsValid())DragonForEachBodyMesh(Target.Get(),[&](USkeletalMeshComponent* M){if(M->GetOverlayMaterial()==TargetOverlay)M->SetOverlayMaterial(nullptr);});
    if(Caster.IsValid())for(int32 I=0;I<BodyMaterials.Num();++I)
    {auto* Mesh=Caster->GetSkeletalMeshComponent();if(Mesh->GetMaterial(I)==BodyMaterials[I])Mesh->SetMaterial(I,BodyOriginals[I]);}
    bActive=false;VisibleElements=0;CurrentClip.Empty();HiddenElementLabels.Empty();
}
FRotator UDragonActionVfx::Shake()const
{
    if(!bActive)return FRotator::ZeroRotator;TSharedPtr<FJsonObject> S=Data->GetObjectField(TEXT("camera_shake"));
    const TSharedPtr<FJsonObject>* Miss=nullptr;if(!bHit&&Data->TryGetObjectField(TEXT("miss_camera_shake"),Miss))S=*Miss;
    const double F=Frame-(CurrentClip==TEXT("attack")&&ArrowMotion.bValid?ArrowImpactFrameOffset:0.);
    return {Curve(S->GetArrayField(TEXT("Rotation.Y")),F),Curve(S->GetArrayField(TEXT("Rotation.Z")),F),Curve(S->GetArrayField(TEXT("Rotation.X")),F)};
}
double UDragonActionVfx::CameraBob()const
{
    const TArray<TSharedPtr<FJsonValue>>* CurvePoints=nullptr;
    return bActive&&Data->TryGetArrayField(TEXT("camera_bob"),CurvePoints)?Curve(*CurvePoints,Frame):0;
}
bool UDragonActionVfx::CameraBloom(double& Intensity)const
{
    const TArray<TSharedPtr<FJsonValue>>* Points=nullptr;
    if(!bActive||!Data->TryGetArrayField(TEXT("camera_bloom"),Points))return false;
    Intensity=Curve(*Points,Frame);return true;
}
void UDragonActionVfx::AppendFramingPoints(TArray<FVector>& Points)const
{
    // Only explicitly authored hero objects participate. Ambient smoke and
    // transient particle bounds must not drive camera distance.
    if(!bActive)return;
    for(const auto& E:Elements)
    {
        bool FrameMesh=false;E.Data->TryGetBoolField(TEXT("camera_frame"),FrameMesh);
        if(!FrameMesh)continue;
        if(auto* Mesh=Cast<UStaticMeshComponent>(E.Component.Get());Mesh&&Mesh->IsVisible())
        {
            const FBox Bounds=Mesh->Bounds.GetBox();
            for(double X:{Bounds.Min.X,Bounds.Max.X})for(double Y:{Bounds.Min.Y,Bounds.Max.Y})for(double Z:{Bounds.Min.Z,Bounds.Max.Z})
                Points.Add(FVector(X,Y,Z));
        }
    }
}
TSharedRef<FJsonObject> UDragonActionVfx::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("active"),bActive);O->SetNumberField(TEXT("authored_frame"),Frame);
    auto Point=[](FVector P){return TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(P.X),MakeShared<FJsonValueNumber>(P.Y),MakeShared<FJsonValueNumber>(P.Z)};};
    double Form=-1;Data->TryGetNumberField(TEXT("form"),Form);O->SetNumberField(TEXT("form"),Form);
    O->SetBoolField(TEXT("geometry_source_hit"),bGeometryHit);
    double Bloom=0;O->SetBoolField(TEXT("camera_bloom_active"),CameraBloom(Bloom));O->SetNumberField(TEXT("camera_bloom"),Bloom);
    int32 AuthoredLightingComponents=0,LightingMismatches=0;
    for(const auto& E:Elements)if(auto* Primitive=Cast<UPrimitiveComponent>(E.Component.Get()))
    {
        bool Value=false;bool Authored=false;
        if(E.Data->TryGetBoolField(TEXT("affect_dynamic_indirect_lighting"),Value))
        {Authored=true;LightingMismatches+=bool(Primitive->bAffectDynamicIndirectLighting)!=Value;}
        if(E.Data->TryGetBoolField(TEXT("affect_distance_field_lighting"),Value))
        {Authored=true;LightingMismatches+=bool(Primitive->bAffectDistanceFieldLighting)!=Value;}
        if(E.Data->TryGetBoolField(TEXT("affect_indirect_lighting_while_hidden"),Value))
        {Authored=true;LightingMismatches+=bool(Primitive->bAffectIndirectLightingWhileHidden)!=Value;}
        AuthoredLightingComponents+=Authored;
    }
    O->SetNumberField(TEXT("authored_lighting_components"),AuthoredLightingComponents);
    O->SetNumberField(TEXT("authored_lighting_mismatches"),LightingMismatches);
    O->SetNumberField(TEXT("released_live"),ReleasedMeshes.Num());O->SetNumberField(TEXT("released_total"),ReleasedTotal);
    O->SetNumberField(TEXT("released_peak"),ReleasedPeak);O->SetNumberField(TEXT("release_clock"),ReleaseClock);
    if(Data->HasField(TEXT("authored_arrow")))
    {
        auto A=MakeShared<FJsonObject>();A->SetBoolField(TEXT("valid"),ArrowMotion.bValid);
        A->SetNumberField(TEXT("release"),ArrowMotion.Release);A->SetNumberField(TEXT("arrival"),ArrowMotion.Arrival);
        A->SetNumberField(TEXT("speed_cm_s"),ArrowMotion.Speed);A->SetNumberField(TEXT("length_cm"),ArrowMotion.Length);
        A->SetNumberField(TEXT("impact_frame_offset"),ArrowImpactFrameOffset);A->SetStringField(TEXT("target_anchor"),ArrowTargetAnchor);
        A->SetArrayField(TEXT("nock"),Point(ArrowMotion.Nock));A->SetArrayField(TEXT("contact"),Point(ArrowMotion.Contact));
        for(const auto& E:Elements)if(E.Data->HasField(TEXT("authored_arrow_mesh")))if(auto* C=E.Component.Get())
        {A->SetBoolField(TEXT("visible"),C->IsVisible());A->SetArrayField(TEXT("tail"),Point(C->GetComponentLocation()));A->SetArrayField(TEXT("tip"),Point(C->GetComponentTransform().TransformPosition(FVector(0,0,ArrowMotion.Length))));}
        O->SetObjectField(TEXT("authored_arrow"),A);
    }
    O->SetNumberField(TEXT("idle_release_clock"),IdleReleaseClock);
    // Inspect the actual procedural vertex buffer, so the component audit
    // catches a lost per-source speed scale after geometry construction.
    int32 RibbonCount=0;double RibbonReference=0,RibbonError=0;
    for(const auto& E:Elements)
    {
        const TSharedPtr<FJsonObject>* R=nullptr;
        auto* Mesh=Cast<UProceduralMeshComponent>(E.Component.Get());
        if(!Mesh||!E.Data->TryGetObjectField(TEXT("ribbon"),R))continue;
        auto* Section=Mesh->GetProcMeshSection(0);if(!Section)continue;
        ++RibbonCount;double Reference=12.;(*R)->TryGetNumberField(TEXT("speed_reference_m_s"),Reference);RibbonReference=Reference;
        const auto& Samples=(*R)->GetArrayField(TEXT("samples"));
        if(Samples.Num()<2||!FMath::IsFinite(Reference)||Reference<=0||Section->ProcVertexBuffer.Num()!=Samples.Num()*2){RibbonError=DBL_MAX;continue;}
        for(int32 I=0;I<Samples.Num();++I)
        {
            const int32 K=I==0?1:I;
            const auto& A=Samples[K-1]->AsArray();const auto& B=Samples[K]->AsArray();
            const double Delta=B[0]->AsNumber()-A[0]->AsNumber();
            if(!FMath::IsFinite(Delta)||Delta<=0){RibbonError=DBL_MAX;continue;}
            const double Expected=FMath::Min(1.,FVector::Distance(Vec(B[2]),Vec(A[2]))*24/Delta/Reference);
            for(int32 J=0;J<2;++J)RibbonError=FMath::Max(RibbonError,FMath::Abs(Section->ProcVertexBuffer[I*2+J].UV1.X-Expected));
        }
    }
    O->SetNumberField(TEXT("ribbon_count"),RibbonCount);O->SetNumberField(TEXT("ribbon_speed_reference_m_s"),RibbonReference);
    O->SetNumberField(TEXT("ribbon_source_speed_uv_max_error"),RibbonError);
    int32 Native=0,NativeVisible=0;
    for(const auto& E:Elements)if(auto* FX=Cast<UNiagaraComponent>(E.Component.Get())){++Native;if(FX->IsVisible()&&FX->IsActive())++NativeVisible;}
    O->SetNumberField(TEXT("native_system_instances"),Native);O->SetNumberField(TEXT("native_visible"),NativeVisible);
    int32 HitVisible=0;
    for(const auto& E:Elements)if(E.bHitOnly)if(auto* C=E.Component.Get())
        if(C->IsVisible()&&!C->GetComponentScale().IsNearlyZero(.0001))++HitVisible;
    O->SetNumberField(TEXT("hit_only_visible"),HitVisible);
    TArray<TSharedPtr<FJsonValue>> DepthProxies;
    for(const auto& E:Elements)if(E.Data->GetStringField(TEXT("kind"))==TEXT("depth_proxy"))if(auto* Proxy=Cast<USkeletalMeshComponent>(E.Component.Get()))
    {
        auto P=MakeShared<FJsonObject>();auto* Body=Caster.IsValid()?Caster->GetSkeletalMeshComponent():nullptr;
        P->SetBoolField(TEXT("same_mesh"),Body&&Proxy->GetSkeletalMeshAsset()==Body->GetSkeletalMeshAsset());
        P->SetBoolField(TEXT("same_pose"),Body&&Proxy->LeaderPoseComponent.Get()==Body);
        P->SetBoolField(TEXT("main_pass"),Proxy->bRenderInMainPass);P->SetBoolField(TEXT("depth_pass"),Proxy->bRenderInDepthPass);
        P->SetBoolField(TEXT("custom_depth"),Proxy->bRenderCustomDepth);P->SetBoolField(TEXT("visible"),Proxy->IsVisible());
        P->SetBoolField(TEXT("casts_shadow"),Proxy->CastShadow);TArray<TSharedPtr<FJsonValue>> Mats;
        for(int32 I=0;I<Proxy->GetNumMaterials();++I)Mats.Add(MakeShared<FJsonValueString>(GetPathNameSafe(Proxy->GetMaterial(I))));
        P->SetArrayField(TEXT("materials"),Mats);DepthProxies.Add(MakeShared<FJsonValueObject>(P));
    }
    O->SetArrayField(TEXT("depth_proxies"),DepthProxies);
    int32 Ghosts=0;for(const auto& E:Elements)if(auto* G=Cast<UPoseableMeshComponent>(E.Component.Get());G&&G->IsVisible())++Ghosts;
    O->SetNumberField(TEXT("ghost_visible"),Ghosts);
    O->SetNumberField(TEXT("pose_anchor_bones"),SourceBonePoses.Num());
    TArray<TSharedPtr<FJsonValue>> Poses;
    for(const auto& E:Elements)if(E.Data->HasField(TEXT("pose_anchor")))if(auto* C=E.Component.Get();C&&C->IsVisible())
    {
        auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("label"),E.Data->GetStringField(TEXT("label")));
        D->SetStringField(TEXT("bone"),E.Data->GetStringField(TEXT("pose_anchor")));
        const FVector L=C->GetComponentLocation();D->SetArrayField(TEXT("location"),{MakeShared<FJsonValueNumber>(L.X),MakeShared<FJsonValueNumber>(L.Y),MakeShared<FJsonValueNumber>(L.Z)});
        bool PositionOnly=false;E.Data->TryGetBoolField(TEXT("pose_anchor_position_only"),PositionOnly);
        if(PositionOnly)
        {
            D->SetBoolField(TEXT("position_only"),true);D->SetArrayField(TEXT("up"),Point(C->GetUpVector()));
            const FString Name=E.Data->GetStringField(TEXT("pose_anchor"));
            if(const auto* A=SourceBonePoses.Find(Name))D->SetArrayField(TEXT("source_bone"),Point(A->GetLocation()));
            if(const auto* A=LiveBonePoses.Find(Name))D->SetArrayField(TEXT("live_bone"),Point(A->GetLocation()));
            const TSharedPtr<FJsonObject>* Blend=nullptr;
            if(E.Data->TryGetObjectField(TEXT("pose_anchor_blend"),Blend))
            {
                const FString Other=(*Blend)->GetStringField(TEXT("bone"));
                D->SetStringField(TEXT("blend_bone"),Other);D->SetNumberField(TEXT("blend_weight"),(*Blend)->GetNumberField(TEXT("weight")));
                if(const auto* A=SourceBonePoses.Find(Other))D->SetArrayField(TEXT("source_blend_bone"),Point(A->GetLocation()));
                if(const auto* A=LiveBonePoses.Find(Other))D->SetArrayField(TEXT("live_blend_bone"),Point(A->GetLocation()));
            }
            D->SetArrayField(TEXT("rotation_quat"),{MakeShared<FJsonValueNumber>(Rotation.X),MakeShared<FJsonValueNumber>(Rotation.Y),MakeShared<FJsonValueNumber>(Rotation.Z),MakeShared<FJsonValueNumber>(Rotation.W)});
        }
        Poses.Add(MakeShared<FJsonValueObject>(D));
    }
    O->SetArrayField(TEXT("visible_pose_anchors"),Poses);
    O->SetNumberField(TEXT("skeletal_mesh_bindings"),SkeletalBindings);O->SetNumberField(TEXT("socket_bindings"),SocketBindings);
    O->SetNumberField(TEXT("screen_span_updates"),ScreenSpanUpdates);O->SetNumberField(TEXT("screen_span_anchor_error"),ScreenSpanAnchorError);
    O->SetNumberField(TEXT("particle_materials"),ParticleMaterials.Num());O->SetNumberField(TEXT("pending_material_shaders"),PendingMaterialShaders);
    TArray<TSharedPtr<FJsonValue>> Props;TSet<UMaterialInterface*> SeenParents;
    for(const auto& E:Elements)if(E.Material.IsValid()&&Cast<UStaticMeshComponent>(E.Component.Get()))
    {
        auto* M=E.Material.Get();if(SeenParents.Contains(M->Parent))continue;SeenParents.Add(M->Parent);
        auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("parent"),GetPathNameSafe(M->Parent));
        const auto* Resource=M->GetMaterialResource(GMaxRHIShaderPlatform);
        D->SetBoolField(TEXT("shader_map_complete"),Resource&&Resource->IsGameThreadShaderMapComplete());
        auto Textures=MakeShared<FJsonObject>();
        for(const TCHAR* Name:{TEXT("BaseTex"),TEXT("NormalTex"),TEXT("ORMTex")})
        {UTexture* Texture=nullptr;if(M->GetTextureParameterValue(FMaterialParameterInfo(Name),Texture))Textures->SetStringField(Name,GetPathNameSafe(Texture));}
        D->SetObjectField(TEXT("textures"),Textures);Props.Add(MakeShared<FJsonValueObject>(D));
    }
    O->SetArrayField(TEXT("prop_materials"),Props);
    O->SetNumberField(TEXT("pending_prop_textures"),PendingPropTextures);
    TArray<TSharedPtr<FJsonValue>> PropMips;
    for(UTexture2D* T:PropTextures)
    {
        const auto& State=T->GetStreamableResourceState();auto D=MakeShared<FJsonObject>();
        D->SetStringField(TEXT("texture"),T->GetPathName());D->SetNumberField(TEXT("initial_resident_mips"),InitialPropTextureMips.FindRef(T));
        D->SetNumberField(TEXT("resident_mips"),T->GetNumResidentMips());D->SetNumberField(TEXT("max_mips"),State.MaxNumLODs);
        D->SetNumberField(TEXT("requested_mips"),State.NumRequestedLODs);D->SetBoolField(TEXT("fully_streamed_in"),HasAllPropTextureMips(T));
        D->SetNumberField(TEXT("non_optional_mips"),State.NumNonOptionalLODs);
        D->SetNumberField(TEXT("cinematic_mips"),T->NumCinematicMipLevels);
        D->SetBoolField(TEXT("streaming_state_valid"),State.IsValid());
        D->SetBoolField(TEXT("supports_streaming"),State.bSupportsStreaming);
        PropMips.Add(MakeShared<FJsonValueObject>(D));
    }
    O->SetArrayField(TEXT("prop_texture_residency"),PropMips);
    TArray<TSharedPtr<FJsonValue>> Projectiles;
    for(const auto& E:Elements)if(E.Data->HasField(TEXT("projectile_direction"))||E.Data->HasField(TEXT("projectile_progress")))if(auto* C=E.Component.Get())
    {
        auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("label"),E.Data->GetStringField(TEXT("label")));
        D->SetArrayField(TEXT("flight_frames"),E.Data->GetArrayField(TEXT("projectile_flight_frames")));
        D->SetArrayField(TEXT("location"),Point(C->GetComponentLocation()));D->SetArrayField(TEXT("forward_y"),Point(C->GetComponentQuat().RotateVector(FVector::RightVector)));
        D->SetArrayField(TEXT("scale"),Point(C->GetComponentScale()));
        D->SetArrayField(TEXT("endpoint_correction"),Point(ProjectileCorrection(E)));D->SetBoolField(TEXT("visible"),C->IsVisible());
        if(auto* Mesh=Cast<UStaticMeshComponent>(C))
        {
            D->SetStringField(TEXT("mesh"),GetPathNameSafe(Mesh->GetStaticMesh()));
            if(E.Material.IsValid())D->SetStringField(TEXT("material_parent"),GetPathNameSafe(E.Material->Parent));
        }
        if(auto* Light=Cast<UPointLightComponent>(C))
        {
            D->SetBoolField(TEXT("cast_shadows"),Light->CastShadows);D->SetNumberField(TEXT("intensity"),Light->Intensity);
            D->SetNumberField(TEXT("source_radius"),Light->SourceRadius);D->SetNumberField(TEXT("attenuation_radius"),Light->AttenuationRadius);
        }
        Projectiles.Add(MakeShared<FJsonValueObject>(D));
    }
    if(!Projectiles.IsEmpty())
    {
        O->SetArrayField(TEXT("projectiles"),Projectiles);O->SetArrayField(TEXT("projectile_home"),Point(Home));O->SetArrayField(TEXT("projectile_target_home"),Point(TargetHome));
        O->SetArrayField(TEXT("projectile_rotation_quat"),{MakeShared<FJsonValueNumber>(Rotation.X),MakeShared<FJsonValueNumber>(Rotation.Y),MakeShared<FJsonValueNumber>(Rotation.Z),MakeShared<FJsonValueNumber>(Rotation.W)});
    }
    if(VolumeStreaming)
    {
        O->SetObjectField(TEXT("volume_streaming"),VolumeStreaming->Diagnostics());TArray<TSharedPtr<FJsonValue>> Volumes;
        for(const auto& E:Elements)if(auto* V=Cast<UHeterogeneousVolumeComponent>(E.Component.Get()))
        {
            auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("label"),E.Data->GetStringField(TEXT("label")));
            D->SetBoolField(TEXT("visible"),V->IsVisible());D->SetNumberField(TEXT("frame"),V->Frame);
            D->SetBoolField(TEXT("cast_shadow"),V->CastShadow);D->SetStringField(TEXT("scale"),V->GetComponentScale().ToString());
            D->SetStringField(TEXT("location"),V->GetComponentLocation().ToString());Volumes.Add(MakeShared<FJsonValueObject>(D));
        }
        O->SetArrayField(TEXT("volumes"),Volumes);
    }
    if(Data->HasField(TEXT("moon")))
    {
        O->SetNumberField(TEXT("moon_velocity_cm_s"),MoonVelocity);O->SetNumberField(TEXT("moon_gap_cm"),MoonGap);O->SetNumberField(TEXT("moon_arrival_error_cm"),MoonArrivalError);
        O->SetNumberField(TEXT("moon_ground_source_m"),MoonGroundAt(Frame));
        int32 Adjusted=0;double Minimum=0,Maximum=0;
        for(const auto& E:Elements)if(E.Data->HasField(TEXT("ground_pass_source_cm")))
        {++Adjusted;Minimum=FMath::Min(Minimum,E.GroundTimeOffset);Maximum=FMath::Max(Maximum,E.GroundTimeOffset);}
        O->SetNumberField(TEXT("moon_ground_timed_pieces"),Adjusted);O->SetNumberField(TEXT("moon_ground_offset_min"),Minimum);O->SetNumberField(TEXT("moon_ground_offset_max"),Maximum);
        TArray<TSharedPtr<FJsonValue>> Used;
        for(const auto& E:Elements)if(E.Data->HasField(TEXT("projectile")))if(auto* FX=Cast<UNiagaraComponent>(E.Component.Get());FX&&FX->IsActive())
        {
            TArray<UMaterialInterface*> Mats;FX->GetUsedMaterials(Mats);
            for(auto* M:Mats)
            {
                auto V=MakeShared<FJsonObject>();V->SetStringField(TEXT("material"),GetPathNameSafe(M));
                if(M)
                {
                    V->SetStringField(TEXT("base"),GetPathNameSafe(M->GetMaterial()));
                    if(auto* MI=Cast<UMaterialInstance>(M))V->SetStringField(TEXT("parent"),GetPathNameSafe(MI->Parent));
                    V->SetBoolField(TEXT("mesh_usage"),M->GetMaterial()->GetUsageByFlag(MATUSAGE_NiagaraMeshParticles));
                    V->SetNumberField(TEXT("blend_mode"),M->GetBlendMode());
                    const auto* Resource=M->GetMaterialResource(GMaxRHIShaderPlatform);
                    V->SetBoolField(TEXT("shader_map_complete"),Resource&&Resource->IsGameThreadShaderMapComplete());
                }
                Used.Add(MakeShared<FJsonValueObject>(V));
            }
        }
        O->SetArrayField(TEXT("moon_runtime_materials"),Used);
    }
    if(!BodyMaterials.IsEmpty())O->SetNumberField(TEXT("eye_glow"),bActive?Control(TEXT("EyeGlow")):1.);
    O->SetNumberField(TEXT("components"),Components.Num());O->SetNumberField(TEXT("visible"),VisibleElements);O->SetStringField(TEXT("clip"),CurrentClip);return O;
}
void UDragonActionVfx::EndPlay(const EEndPlayReason::Type Reason)
{Stop();for(auto C:Components)if(C)C->DestroyComponent();Components.Empty();Materials.Empty();Super::EndPlay(Reason);}
