#include "DragonMapSpellVfx.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "CineCameraActor.h"
#include "Dom/JsonObject.h"
#include "NiagaraComponent.h"
bool UDragonMapSpellVfx::PrepareForbid(FString& Error)
{
    for(auto& U:Targets)
    {
        const auto Definition=Data->GetObjectField(U.Result.bMiss?TEXT("recipient_miss"):TEXT("recipient"))->GetObjectField(TEXT("hostile_status"));
        if(!U.ForbidVisual.Initialize(Definition,RecipientMeshes.FindRef(U.Result.Slot).Get(),Error))return false;
        U.HeadHeight=U.ForbidVisual.Height;
    }
    UpdateForbid(0);return true;
}
void UDragonMapSpellVfx::UpdateForbid(double Frame)
{
    for(auto& U:Targets)U.ForbidVisual.Body(Frame,U.HitFrame,Center,Camera->GetActorLocation());
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;});
        if(U)
        {
            const double NativeFrame=FMath::Max(0.,Frame-U->HitFrame+(U->Result.bMiss?65:62));
            U->ForbidVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,NativeFrame,Center,Camera->GetActorLocation());
            FString Role;
            if(NativeFrame>=Data->GetNumberField(TEXT("frames"))-1.01&&
                E.Definition->TryGetStringField(TEXT("hostile_status_role"),Role)&&Role.Contains(TEXT("Wind")))
            {
                // The authored four-recipient sequence is held inside its last
                // frame for larger original rosters. Continue the short trails'
                // simulation age along their unchanged CC orbit until the real
                // roster's tail ends; otherwise early recipients freeze in air.
                if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())N->SetDesiredAge(float((NativeFrame-60)/24.));
            }
            if((!bGargoyleSubpass||bGargoyleFinalPass)&&U->Result.HpAfter<=0&&Frame>=U->HitFrame+43)
            {TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* C:Components)C->SetVisibility(false,true);}
        }
        else if(E.Definition->GetStringField(TEXT("anchor"))==TEXT("caster"))
        {
            // Engine Plane is XY, unlike the battle kit's XZ quad.
            const auto Relative=E.Actor->GetRootComponent()->GetRelativeTransform();
            const FQuat Desired=FRotationMatrix::MakeFromZ(Camera->GetActorLocation()-ProjectileStart).ToQuat();
            const FQuat Parent=Desired*Relative.GetRotation().Inverse();
            E.Anchor->SetWorldTransform(FTransform(Parent,ProjectileStart-Parent.RotateVector(Relative.GetLocation())));
        }
    }
}
