#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "Components/SceneComponent.h"
#include "Math/QuatRotationTranslationMatrix.h"

// Shared geometric operations only. No gameplay state or random generator.
namespace DragonStorm
{
inline FVector V(const TArray<TSharedPtr<FJsonValue>>& A)
{return FVector(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber());}
inline FVector V(const TSharedPtr<FJsonObject>& O,const TCHAR* K){return V(O->GetArrayField(K));}
inline double Curve(const TArray<TSharedPtr<FJsonValue>>& K,double F)
{
    if(K.IsEmpty())return 0;
    if(F<=K[0]->AsArray()[0]->AsNumber())return K[0]->AsArray()[1]->AsNumber();
    for(int32 I=1;I<K.Num();++I){const auto& A=K[I-1]->AsArray();const auto& B=K[I]->AsArray();
        if(F<=B[0]->AsNumber())return FMath::Lerp(A[1]->AsNumber(),B[1]->AsNumber(),(F-A[0]->AsNumber())/FMath::Max(.000001,B[0]->AsNumber()-A[0]->AsNumber()));}
    return K.Last()->AsArray()[1]->AsNumber();
}
inline FVector Position(const TSharedPtr<FJsonObject>& C,double F)
{return FVector(Curve(C->GetArrayField(TEXT("Location.X")),F),Curve(C->GetArrayField(TEXT("Location.Y")),F),Curve(C->GetArrayField(TEXT("Location.Z")),F));}
inline FVector End(const FTransform& T)
{return T.GetLocation()+T.GetRotation().GetAxisX()*(T.GetScale3D().X*100/1.04);}
inline FTransform Line(FVector A,FVector B,FVector Camera,double Width)
{
    const FVector X=(B-A).GetSafeNormal(),View=Camera-(A+B)*.5;
    FVector Y=(View-X*FVector::DotProduct(View,X)).GetSafeNormal();
    if(Y.IsNearlyZero())Y=FVector::CrossProduct(X,FVector::UpVector).GetSafeNormal();
    return FTransform(FRotationMatrix::MakeFromXY(X,Y).ToQuat(),A,FVector(FVector::Distance(A,B)/100*1.04,1,Width));
}
// Solve Native * Parent = Desired in UE's separate rotation/scale transform
// convention. Inverse()*Desired is not exact for a nonuniformly scaled line.
inline FTransform Parent(const FTransform& Native,const FTransform& Desired)
{
    const FQuat Q=Desired.GetRotation()*Native.GetRotation().Inverse();
    const FVector S=Desired.GetScale3D()/Native.GetScale3D();
    return FTransform(Q,Desired.GetLocation()-Q.RotateVector(S*Native.GetLocation()),S);
}
inline void ApplyParent(USceneComponent* Anchor,const FTransform& Native,const FTransform& Desired)
{
    // These transient, collision-free anchors are unparented. Sequencer owns
    // the child's native relative transform; only this adapter parent changes.
    check(!Anchor->GetAttachParent());
    const FTransform T=Parent(Native,Desired);
    // SceneComponent's normal quaternion setter round-trips through
    // FQuat::Rotator, whose pole threshold snaps a near-vertical rotation.
    // A sub-degree error then rotates the large native source offset. Matrix
    // extraction preserves the actual near-pole pitch instead of snapping it.
    const FRotator R=FQuatRotationTranslationMatrix(T.GetRotation(),FVector::ZeroVector).Rotator();
    Anchor->SetRelativeLocation_Direct(T.GetLocation());
    Anchor->SetRelativeRotation_Direct(R);
    Anchor->SetRelativeScale3D_Direct(T.GetScale3D());
    Anchor->UpdateComponentToWorld(EUpdateTransformFlags::None,ETeleportType::TeleportPhysics);
}
}
