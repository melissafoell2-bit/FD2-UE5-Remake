#pragma once
#include "CoreMinimal.h"
#include "Animation/AnimInstance.h"
#include "DragonPoseEcho.generated.h"
class USkeletalMeshComponent;
class UMaterialInterface;
struct FDragonPoseSample{double Frame=0;TArray<FTransform> Bones;};
// A short history of the actual evaluated local pose, including blends. Mesh,
// skeleton, animation assets and materials remain shared with the live unit.
struct FDragonPoseHistory
{
    TArray<FDragonPoseSample> Samples;
    void Capture(USkeletalMeshComponent* Source,double Frame);
    TArray<FTransform> At(double Frame)const;
};
UCLASS(Transient)
class UDragonPoseEchoAnimInstance:public UAnimInstance
{
    GENERATED_BODY()
public:
    void Sample(TArray<FTransform> Bones);
protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy()override;
};
bool DragonConfigurePoseEcho(USkeletalMeshComponent* Echo,USkeletalMeshComponent* Source,UMaterialInterface* Material,FString& Error);
void DragonUpdatePoseEcho(USkeletalMeshComponent* Echo,const FDragonPoseHistory& History,double Frame);
