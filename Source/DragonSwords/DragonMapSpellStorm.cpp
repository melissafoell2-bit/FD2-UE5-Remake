#include "DragonMapSpellVfx.h"
#include "StormSpellGeometry.h"
#include "LightningMapPresentation.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "CineCameraActor.h"

FVector UDragonMapSpellVfx::DivineMapReaction(const FDragonMapSpellUnit& U,double Frame)const
{
    const auto R=Data->GetObjectField(TEXT("source_targets"))->GetObjectField(FString::Printf(TEXT("%d,%d"),U.Tile.X,U.Tile.Y));
    if(Frame<96)
        return !U.Result.bMiss&&Frame>=R->GetNumberField(TEXT("start"))
            ?Basis.RotateVector(DragonStorm::Position(R->GetObjectField(TEXT("tremor_curves")),Frame)-DragonStorm::V(R,TEXT("tremor_source")))
            :FVector::ZeroVector;
    FVector Away=(U.Home-Center).GetSafeNormal2D();if(U.Tile==FIntPoint::ZeroValue)Away=(U.Home-Caster).GetSafeNormal2D();
    const double T=Frame-96;
    FVector Offset=Away*DragonLightningMap::Jolt(T)*(U.Result.bMiss?5.:14.);
    Offset.Z=T<1?T*4:T<3?(3-T)*2:0;
    return Offset;
}

void UDragonMapSpellVfx::UpdateDivineMap(double Frame)
{
    for(auto& U:Targets)if(!U.StormContactSocket.IsNone())if(auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get())
    {
        U.StormContact=Mesh->GetSocketLocation(U.StormContactSocket);
        U.StormBodyOffset=U.Result.bMiss?FVector::ZeroVector:U.StormContact-(U.Home+Basis.RotateVector(FVector(0,0,U.StormSourceContactHeight)));
        if(!U.bStormBurstCaptured)
        {
            // The authored body splashes start60cm above the native actor;
            // released fragments retain their ballistic path after the dome.
            U.StormBurstOffset=U.Result.bMiss?FVector::ZeroVector:U.StormContact-(U.Home+Basis.RotateVector(FVector(0,0,60)));
            if(Frame>=96)U.bStormBurstCaptured=true;
        }
    }
    for(auto& E:Effects)
    {
        E.bStormAdapted=false;
        if(!E.Actor.IsValid()||!E.Anchor.IsValid()||E.bRecipientAbsent||E.bHiddenForMiss)continue;
        FString Kind;if(!E.Definition->TryGetStringField(TEXT("divine_kind"),Kind)||Kind==TEXT("rain"))continue;
        const auto* U=Targets.FindByPredicate([&](const auto& R){return R.Result.Slot==E.RecipientSlot;});if(!U)continue;
        double From=0;if(E.Definition->TryGetNumberField(TEXT("visible_from_frame"),From))
        {TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* C:Components)C->SetVisibility(Frame>=From,true);}
        const auto Native=E.Actor->GetRootComponent()->GetRelativeTransform();E.NativePose=Native;
        E.Anchor->SetWorldTransform(FTransform(Basis,E.Origin));
        if(Kind!=TEXT("crawl")&&Kind!=TEXT("splash"))continue;
        if(Kind==TEXT("crawl")&&(Native.GetScale3D().X<=.00101||Native.GetScale3D().Z<=.00101))continue;
        const FTransform Parent(Basis,E.Origin+(Kind==TEXT("splash")?U->StormBurstOffset:U->StormBodyOffset));
        const FTransform Desired=Native*Parent;
        // A repeated identical parent transform otherwise leaves a child's
        // just-evaluated near-pole world cache untouched. Force propagation
        // through the proven precise anchor path after every native sample.
        DragonStorm::ApplyParent(E.Anchor.Get(),Native,Desired);
        E.StormA=Desired.GetLocation();E.StormB=DragonStorm::End(Desired);E.bStormAdapted=true;
    }
}

FVector UDragonMapSpellVfx::StormMapReaction(const FDragonMapSpellUnit& U,double Frame)const
{
    const FString Key=FString::Printf(TEXT("%d,%d"),U.Tile.X,U.Tile.Y);
    const auto R=Data->GetObjectField(TEXT("source_targets"))->GetObjectField(Key);
    FVector Offset=FVector::ZeroVector;
    if(!U.Result.bMiss&&Frame>=R->GetNumberField(TEXT("start"))&&Frame<84)
        Offset=Basis.RotateVector(DragonStorm::Position(R->GetObjectField(TEXT("tremor_curves")),Frame)-DragonStorm::V(R,TEXT("tremor_source")));
    if(Frame>=84)
    {
        FVector Away=(U.Home-Center).GetSafeNormal2D();if(U.Tile==FIntPoint::ZeroValue)Away=(U.Home-Caster).GetSafeNormal2D();
        const double T=Frame-84;
        Offset=Away*DragonLightningMap::Jolt(T)*(U.Result.bMiss?5.:14.);
        Offset.Z=T<1?T*4:T<3?(3-T)*2:0;
    }
    return Offset;
}

void UDragonMapSpellVfx::UpdateStormMap(double Frame)
{
    const FTransform Field(Basis,Center-Basis.RotateVector(DragonStorm::V(Data,TEXT("source_center"))));
    for(auto& U:Targets)if(!U.StormContactSocket.IsNone())if(auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get())
    {
        U.StormContact=Mesh->GetSocketLocation(U.StormContactSocket);
        U.StormBodyOffset=U.Result.bMiss?FVector::ZeroVector:U.StormContact-(U.Home+Basis.RotateVector(FVector(0,0,U.StormSourceContactHeight)));
        // Released fragments keep their native ballistic path after frame84.
        if(!U.bStormBurstCaptured){U.StormBurstOffset=U.StormBodyOffset;if(Frame>=84)U.bStormBurstCaptured=true;}
    }
    auto Endpoint=[&](int32 Index)
    {
        const auto B=Data->GetArrayField(TEXT("storm_beams"))[Index]->AsObject();const auto& S=B->GetArrayField(TEXT("samples"));
        const double At=FMath::Clamp(Frame-B->GetNumberField(TEXT("start")),0.,double(S.Num()-1));const int32 I=FMath::FloorToInt(At);
        return FMath::Lerp(DragonStorm::V(S[I]->AsObject(),TEXT("endpoint")),DragonStorm::V(S[FMath::Min(I+1,S.Num()-1)]->AsObject(),TEXT("endpoint")),At-I);
    };
    for(auto& E:Effects)
    {
        E.bStormAdapted=false;
        if(!E.Actor.IsValid()||!E.Anchor.IsValid()||E.bRecipientAbsent||E.bHiddenForMiss)continue;
        FString Kind;if(!E.Definition->TryGetStringField(TEXT("storm_kind"),Kind))continue;
        const auto* U=Targets.FindByPredicate([&](const auto& R){return R.Result.Slot==E.RecipientSlot;});if(!U)continue;
        double From=0;if(E.Definition->TryGetNumberField(TEXT("visible_from_frame"),From))
        {TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* C:Components)C->SetVisibility(Frame>=From,true);}
        const auto Native=E.Actor->GetRootComponent()->GetRelativeTransform();E.NativePose=Native;
        // Reset the separate anchor, never overwrite a Sequencer-owned key.
        E.Anchor->SetWorldTransform(FTransform(Basis,E.Origin));
        if(Kind==TEXT("crawl")||Kind==TEXT("splash"))
        {
            const FTransform Parent(Basis,E.Origin+(Kind==TEXT("splash")?U->StormBurstOffset:U->StormBodyOffset));
            E.Anchor->SetWorldTransform(Parent);
            const FTransform Desired=Native*Parent;
            E.StormA=Desired.GetLocation();E.StormB=DragonStorm::End(Desired);E.bStormAdapted=true;
            continue;
        }
        if(Kind!=TEXT("beam")||Native.GetScale3D().Z<=.00101||Native.GetScale3D().X<=.00101)continue;
        const int32 Index=E.Definition->GetIntegerField(TEXT("storm_source_target"));
        const FVector NativeEndpoint=Endpoint(Index),SourcePose=DragonStorm::V(E.Definition,TEXT("source_recipient_pose"));
        const bool SourceMiss=E.Definition->GetBoolField(TEXT("storm_source_miss"));
        FVector Local=NativeEndpoint-SourcePose;
        if(U->Result.bMiss)
        {Local.X=(Local.X-(SourceMiss?45:0))*(SourceMiss?1:.75)+45;Local.Y*=SourceMiss?1:.75;Local.Z=2;}
        else if(SourceMiss)
        {Local.X=(Local.X-45)*4/3.;Local.Y*=4/3.;Local.Z=Endpoint(0).Z-Data->GetArrayField(TEXT("storm_beams"))[0]->AsObject()->GetArrayField(TEXT("source_pose"))[2]->AsNumber();}
        const FVector DesiredEnd=(U->Result.bMiss?U->Ground:U->Home)+Basis.RotateVector(Local)+U->StormBodyOffset;
        const FVector Delta=DesiredEnd-Field.TransformPosition(NativeEndpoint);
        const auto& Weights=E.Definition->GetArrayField(TEXT("storm_segment"));
        const FVector A=Field.TransformPosition(Native.GetLocation())+Delta*Weights[0]->AsNumber();
        // Native rotation/length interpolation is not identical to linear
        // endpoint interpolation. The terminal segment must still end at
        // the actual contact (or exactly2cm above ground for a MISS).
        const FVector B=Weights[1]->AsNumber()==1.?DesiredEnd:Field.TransformPosition(DragonStorm::End(Native))+Delta*Weights[1]->AsNumber();
        if(FVector::DistSquared(A,B)<.000001)continue;
        DragonStorm::ApplyParent(E.Anchor.Get(),Native,DragonStorm::Line(A,B,Camera->GetActorLocation(),Native.GetScale3D().Z));
        E.bStormAdapted=true;E.StormA=A;E.StormB=B;
    }
}
