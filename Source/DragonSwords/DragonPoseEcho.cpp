#include "DragonPoseEcho.h"
#include "Animation/AnimInstanceProxy.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInterface.h"
namespace {
struct FDragonEchoProxy final:FAnimInstanceProxy
{
    explicit FDragonEchoProxy(UAnimInstance* Instance):FAnimInstanceProxy(Instance){}
    TArray<FTransform> Bones;
    virtual bool Evaluate(FPoseContext& Output)override
    {
        Output.ResetToRefPose();const auto& Container=Output.Pose.GetBoneContainer();
        for(const auto Index:Output.Pose.ForEachBoneIndex())
        {const int32 MeshIndex=Container.MakeMeshPoseIndex(Index).GetInt();if(Bones.IsValidIndex(MeshIndex))Output.Pose[Index]=Bones[MeshIndex];}
        return true;
    }
};
}
void FDragonPoseHistory::Capture(USkeletalMeshComponent* Source,double Frame)
{
    if(!Source||Source->GetBoneSpaceTransforms().IsEmpty())return;
    if(!Samples.IsEmpty()&&Frame<=Samples.Last().Frame)return;
    FDragonPoseSample S;S.Frame=Frame;S.Bones=Source->GetBoneSpaceTransforms();Samples.Add(MoveTemp(S));
    while(Samples.Num()>2&&Samples[1].Frame<Frame-10)Samples.RemoveAt(0);
}
TArray<FTransform> FDragonPoseHistory::At(double Frame)const
{
    if(Samples.IsEmpty())return {};
    if(Frame<=Samples[0].Frame)return Samples[0].Bones;
    for(int32 I=1;I<Samples.Num();++I)if(Frame<=Samples[I].Frame)
    {
        const auto& A=Samples[I-1];const auto& B=Samples[I];if(A.Bones.Num()!=B.Bones.Num())return B.Bones;
        const double T=(Frame-A.Frame)/FMath::Max(.000001,B.Frame-A.Frame);TArray<FTransform> Out;Out.SetNum(A.Bones.Num());
        for(int32 K=0;K<Out.Num();++K)Out[K].Blend(A.Bones[K],B.Bones[K],T);
        return Out;
    }
    return Samples.Last().Bones;
}
FAnimInstanceProxy* UDragonPoseEchoAnimInstance::CreateAnimInstanceProxy(){return new FDragonEchoProxy(this);}
void UDragonPoseEchoAnimInstance::Sample(TArray<FTransform> Bones)
{GetProxyOnGameThread<FDragonEchoProxy>().Bones=MoveTemp(Bones);}
bool DragonConfigurePoseEcho(USkeletalMeshComponent* Echo,USkeletalMeshComponent* Source,UMaterialInterface* Material,FString& Error)
{
    if(!Echo||!Source||!Source->GetSkeletalMeshAsset()||!Material||!Material->CheckMaterialUsage_Concurrent(MATUSAGE_SkeletalMesh))
    {Error=TEXT("速度術殘影缺少實際角色網格或原生骨骼材質");return false;}
    Echo->SetSkeletalMeshAsset(Source->GetSkeletalMeshAsset());
    for(int32 I=0;I<Echo->GetNumMaterials();++I)Echo->SetMaterial(I,Material);
    Echo->SetAnimInstanceClass(UDragonPoseEchoAnimInstance::StaticClass());Echo->bPauseAnims=true;
    Echo->VisibilityBasedAnimTickOption=EVisibilityBasedAnimTickOption::AlwaysTickPoseAndRefreshBones;
    Echo->bEnableUpdateRateOptimizations=false;Echo->SetCastShadow(false);Echo->PrecachePSOs();
    auto* Instance=Cast<UDragonPoseEchoAnimInstance>(Echo->GetAnimInstance());
    if(!Instance){Error=TEXT("速度術殘影姿勢消費者未建立");return false;}
    Instance->Sample(Source->GetBoneSpaceTransforms());Echo->TickAnimation(0,false);Echo->RefreshBoneTransforms();return true;
}
void DragonUpdatePoseEcho(USkeletalMeshComponent* Echo,const FDragonPoseHistory& History,double Frame)
{
    if(!Echo)return;
    if(auto* Instance=Cast<UDragonPoseEchoAnimInstance>(Echo->GetAnimInstance()))
    {Instance->Sample(History.At(Frame));Echo->TickAnimation(0,false);Echo->RefreshBoneTransforms();}
}
