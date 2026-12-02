#pragma once
#include "CoreMinimal.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "DragonBlendAnimInstance.generated.h"

// CC's five-frame local-pose joins, evaluated through UE's animation pipeline
// so skinning, sockets and Niagara all consume the same resulting pose.
UCLASS(Transient)
class UDragonBlendAnimInstance : public UAnimSingleNodeInstance
{
    GENERATED_BODY()
public:
    void Sample(UAnimSequence* Animation,bool Loop,double Seconds,bool AllowJoin=true,double JoinFrames=5.);
    void SampleWithPose(UAnimSequence* Animation,double Seconds,const TArray<FTransform>& Previous,double Weight);
protected:
    virtual FAnimInstanceProxy* CreateAnimInstanceProxy()override;
private:
    double TransitionStart=0,LastSeconds=0,ActiveBlendFrame=0;
};
