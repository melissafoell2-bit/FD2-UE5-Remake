#include "DragonMapSpellVfx.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "CineCameraActor.h"
#include "Dom/JsonObject.h"
namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* Key)
{const auto& A=O->GetArrayField(Key);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
double Smooth(double X){X=FMath::Clamp(X,0.,1.);return X*X*(3-2*X);}
}
bool UDragonMapSpellVfx::PrepareDynamicHealing()
{
    TArray<FDragonHealingMoment> Moments;
    for(const auto& Pair:RecipientLocations)Moments.Add({RecipientSlots[Pair.Key],Pair.Key,Pair.Value});
    const auto Config=Data->GetObjectField(TEXT("dynamic_recipients"));
    if(!Healing.Build(Data->GetIntegerField(TEXT("spell")),MoveTemp(Moments),Center,Camera->GetActorRightVector().GetSafeNormal2D(),Config->GetNumberField(TEXT("source_last")),DurationFrames))return false;
    DurationFrames=Healing.Frames;
    SourceStart=Vec(Data,TEXT("projectile_source_start"));SourceEnd=Vec(Data,TEXT("projectile_source_end"));
    FVector Heading=(Center-Caster).GetSafeNormal2D();
    if(Heading.IsNearlyZero())Heading=Basis.RotateVector((Vec(Data,TEXT("source_center"))-Vec(Data,TEXT("source_caster"))).GetSafeNormal2D());
    ProjectileStart=Caster+Heading*22+FVector(0,0,78);
    ProjectileEnd=Center+Basis.RotateVector(SourceEnd-Vec(Data,TEXT("source_center")));
    ProjectileRotation=FQuat::FindBetweenNormals((SourceEnd-SourceStart).GetSafeNormal(),(ProjectileEnd-ProjectileStart).GetSafeNormal());
    return true;
}
void UDragonMapSpellVfx::UpdateDynamicHealing(double Frame)
{
    double Pulse=0;
    for(const auto& R:Healing.Recipients)Pulse+=FMath::Max(0.,1-FMath::Abs(Frame-(R.Heal+3))/8)*.5;
    Pulse+=FMath::Max(0.,1-FMath::Abs(Frame-(Healing.Pulse1+3))/8)*.8;
    Pulse+=FMath::Max(0.,1-FMath::Abs(Frame-(Healing.Pulse2+3))/8)*.6;
    for(auto& E:Effects)if(E.Actor.IsValid()&&E.Anchor.IsValid())
    {
        const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;});
        const auto* Moment=Healing.Recipients.FindByPredicate([&](const auto& T){return T.Slot==E.RecipientSlot;});
        const TSharedPtr<FJsonObject>* Lotus=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("lotus"),Lotus))
        {
            const auto L=*Lotus;const bool Small=L->GetBoolField(TEXT("small"));
            if(Small&&(!U||U->Tile==FIntPoint::ZeroValue))
            {E.Actor->SetActorHiddenInGame(true);continue;}
            E.Actor->SetActorHiddenInGame(false);
            const double Start=Small?Moment->Arrival:L->GetNumberField(TEXT("f0"));
            const double T=(Frame-Start)/14.,Ease=T<=0?0:1-FMath::Pow(1-FMath::Min(1.,T),3);
            const double Overshoot=.12*FMath::Sin(PI*FMath::Clamp(T,0.,1.)),Close=Smooth((Frame-Healing.Close)/16.);
            const double Theta=FMath::DegreesToRadians((L->GetNumberField(TEXT("th"))*(Ease+Overshoot)+6*Pulse)*(1-Close));
            const double Height=L->GetNumberField(TEXT("h"))*Ease*(1-Close),Size=(.3+.7*Ease)*(1-.5*Close);
            const double Phi=FMath::DegreesToRadians(L->GetNumberField(TEXT("a0"))+360*L->GetNumberField(TEXT("petal"))/L->GetNumberField(TEXT("n"))+L->GetNumberField(TEXT("spin"))*(Frame-Start));
            const FVector Radial(FMath::Cos(Phi),FMath::Sin(Phi),0),Tangent(-FMath::Sin(Phi),FMath::Cos(Phi),0);
            const FVector Along=Radial*FMath::Cos(Theta)+FVector::UpVector*FMath::Sin(Theta),Normal=FVector::CrossProduct(Tangent,Along).GetSafeNormal();
            const FVector Source=Vec(Data,Small?TEXT("source_target"):TEXT("source_center"));
            const double Length=L->GetNumberField(TEXT("L"))*Size,Width=Frame>=Start?L->GetNumberField(TEXT("W"))*Size:.1;
            const FVector Base(Source.X,Source.Y,Vec(Data,TEXT("source_center")).Z+2+Height);
            E.Actor->GetRootComponent()->SetRelativeTransform(FTransform(FRotationMatrix::MakeFromZY(Normal,Along).ToQuat(),Base+Radial*(L->GetNumberField(TEXT("r"))*(.6+.4*Ease))+Along*(Length*.5),FVector(FMath::Max(.1,Width)/100,FMath::Max(.1,Length)/100,1)));
        }
        bool Head=false;E.Definition->TryGetBoolField(TEXT("head_relative"),Head);
        if(Head&&U)
        {
            FVector Origin=E.Origin;Origin.Z+=U->HeadHeight-E.Definition->GetNumberField(TEXT("source_head_z"));
            E.Anchor->SetWorldTransform(FTransform(Basis,Origin));
        }
        bool Wings=false;E.Definition->TryGetBoolField(TEXT("face_actual_camera"),Wings);
        if(Wings&&U)
        {
            const auto Native=E.Actor->GetRootComponent()->GetRelativeTransform();
            const FVector ToCamera=(Camera->GetActorLocation()-U->Ground).GetSafeNormal2D();
            const double Yaw=ToCamera.Rotation().Yaw-90;
            const FVector X=FRotationMatrix(FRotator(0,Yaw,0)).GetUnitAxis(EAxis::X);
            const FVector Z=FVector::UpVector*FMath::Cos(FMath::DegreesToRadians(35.))-ToCamera*FMath::Sin(FMath::DegreesToRadians(35.));
            const FQuat Desired=FRotationMatrix::MakeFromXZ(X,Z).ToQuat(),Correction=Desired*Native.GetRotation().Inverse();
            const FVector Destination=U->Ground-ToCamera*22+FVector(0,0,Native.GetLocation().Z-Vec(Data,TEXT("source_target")).Z);
            E.Anchor->SetWorldTransform(FTransform(Correction,Destination-Correction.RotateVector(Native.GetLocation())));
        }
    }
}
