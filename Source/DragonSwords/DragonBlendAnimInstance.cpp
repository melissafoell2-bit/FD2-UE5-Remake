#include "DragonBlendAnimInstance.h"
#include "Animation/AnimSingleNodeInstanceProxy.h"
#include "Animation/AnimSequence.h"
#include "Components/SkeletalMeshComponent.h"

namespace {
struct FDragonBlendProxy final : FAnimSingleNodeInstanceProxy
{
    explicit FDragonBlendProxy(UAnimInstance* Instance):FAnimSingleNodeInstanceProxy(Instance){}
    TArray<FTransform> Previous;
    double Frame=6,ExplicitWeight=-1,BlendFrames=5.;
    bool bChecked=false,bBlend=false;
    virtual bool Evaluate(FPoseContext& Output)override
    {
        const bool Result=FAnimSingleNodeInstanceProxy::Evaluate(Output);
        if(Previous.IsEmpty()||(ExplicitWeight<0&&Frame>=BlendFrames))return Result;
        const auto& Bones=Output.Pose.GetBoneContainer();
        if(!bChecked&&ExplicitWeight<0)
        {
            bChecked=true;
            for(const auto Index:Output.Pose.ForEachBoneIndex())
            {
                const int32 MeshIndex=Bones.MakeMeshPoseIndex(Index).GetInt();
                if(!Previous.IsValidIndex(MeshIndex))continue;
                const FString Name=Bones.GetReferenceSkeleton().GetBoneName(MeshIndex).ToString();
                if(Name==TEXT("root")||Name.Contains(TEXT("cc_")))continue;
                if(Previous[MeshIndex].GetRotation().AngularDistance(Output.Pose[Index].GetRotation())>FMath::DegreesToRadians(6.))
                {bBlend=true;break;}
            }
        }
        if(!bBlend&&ExplicitWeight<0)return Result;
        // The CC export bakes these weights at 24fps. Interpolate the baked
        // samples between frames rather than adding a different easing curve.
        const double Denom=FMath::Max(1.,BlendFrames)+1.;
        auto Weight=[Denom](double F){const double X=FMath::Clamp((F+1)/Denom,0.,1.);return X*X*(3-2*X);};
        const double Lower=FMath::FloorToDouble(FMath::Max(0.,Frame));
        const double W=ExplicitWeight>=0?ExplicitWeight:FMath::Lerp(Weight(Lower),Weight(Lower+1),FMath::Max(0.,Frame)-Lower);
        for(const auto Index:Output.Pose.ForEachBoneIndex())
        {
            const int32 MeshIndex=Bones.MakeMeshPoseIndex(Index).GetInt();
            if(!Previous.IsValidIndex(MeshIndex)||Bones.GetReferenceSkeleton().GetBoneName(MeshIndex)==TEXT("root"))continue;
            const FTransform A=Previous[MeshIndex],B=Output.Pose[Index];
            Output.Pose[Index]=FTransform(FQuat::Slerp(A.GetRotation(),B.GetRotation(),W).GetNormalized(),
                FMath::Lerp(A.GetTranslation(),B.GetTranslation(),W),FMath::Lerp(A.GetScale3D(),B.GetScale3D(),W));
        }
        return Result;
    }
};
}
FAnimInstanceProxy* UDragonBlendAnimInstance::CreateAnimInstanceProxy(){return new FDragonBlendProxy(this);}
void UDragonBlendAnimInstance::Sample(UAnimSequence* Animation,bool Loop,double Seconds,bool AllowJoin,double JoinFrames)
{
    auto& Proxy=GetProxyOnGameThread<FDragonBlendProxy>();
    Proxy.ExplicitWeight=-1;
    const double ClampedJoinFrames=FMath::Max(1.,JoinFrames);
    if(GetCurrentAsset()!=Animation)
    {
        const bool HadAnimation=GetCurrentAsset()!=nullptr;
        TArray<FTransform> Previous=HadAnimation?GetSkelMeshComponent()->GetBoneSpaceTransforms():TArray<FTransform>();
        SetAnimationAsset(Animation,Loop,1);SetPlaying(false);TransitionStart=Seconds;LastSeconds=Seconds;ActiveBlendFrame=0.;
        Proxy.Previous=MoveTemp(Previous);Proxy.bChecked=!AllowJoin;Proxy.bBlend=false;Proxy.BlendFrames=ClampedJoinFrames;
    }
    else if(Loop&&Proxy.bBlend&&ActiveBlendFrame<Proxy.BlendFrames&&(Seconds<LastSeconds||Seconds-LastSeconds>1.))
    {
        // Preserve in-progress join blending across local-to-battle-clock handoffs (>1s jump or wrap) on looping clips.
        TransitionStart=Seconds-(ActiveBlendFrame+1.)/24.;
    }
    Proxy.BlendFrames=ClampedJoinFrames;
    ActiveBlendFrame=FMath::Max(0.,Seconds-TransitionStart)*24.;
    Proxy.Frame=ActiveBlendFrame;
    LastSeconds=Seconds;
    const double Duration=Animation->GetPlayLength();
    SetPosition(Loop?FMath::Fmod(FMath::Max(0.,Seconds),Duration):FMath::Clamp(Seconds,0.,Duration),false);
}

void UDragonBlendAnimInstance::SampleWithPose(UAnimSequence* Animation,double Seconds,const TArray<FTransform>& Previous,double Weight)
{
    if(GetCurrentAsset()!=Animation)SetAnimationAsset(Animation,false,1);SetPlaying(false);
    auto& Proxy=GetProxyOnGameThread<FDragonBlendProxy>();Proxy.Previous=Previous;Proxy.ExplicitWeight=FMath::Clamp(Weight,0.,1.);
    SetPosition(FMath::Clamp(Seconds,0.,double(Animation->GetPlayLength())),false);
}
