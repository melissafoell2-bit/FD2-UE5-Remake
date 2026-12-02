#include "DragonMapSpellVfx.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "CineCameraActor.h"
#include "Dom/JsonObject.h"
#include "NiagaraComponent.h"
namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* K){const auto& A=O->GetArrayField(K);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
}
bool UDragonMapSpellVfx::PrepareParalysis(FString& Error)
{
    for(auto& U:Targets)
    {
        const auto Definition=Data->GetObjectField(U.Result.bMiss?TEXT("recipient_miss"):TEXT("recipient"))->GetObjectField(TEXT("hostile_status"));
        if(!U.ParalysisVisual.Initialize(Definition,RecipientMeshes.FindRef(U.Result.Slot).Get(),U.HitFrame,nullptr,Error))return false;
        U.HeadHeight=U.ParalysisVisual.Height;
    }
    for(auto& E:Effects)if(E.Actor.IsValid())if(const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;}))
        U->ParalysisVisual.BindFX(E.Actor->FindComponentByClass<UNiagaraComponent>(),E.Definition->GetStringField(TEXT("label")));
    UpdateParalysis(0);return true;
}
void UDragonMapSpellVfx::UpdateParalysis(double Frame)
{
    for(auto& U:Targets)U.ParalysisVisual.Body(Frame,U.HitFrame,Center,Caster);
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;});
        if(E.SurfaceMesh.IsValid())
        {
            const auto* M=E.SurfaceMesh.Get();E.Anchor->SetWorldTransform(FTransform(M->GetComponentQuat(),M->GetComponentLocation(),Vec(E.Definition->GetObjectField(TEXT("attachment")),TEXT("source_socket_scale"))));
        }
        if(U)
        {
            const double NativeFrame=FMath::Max(0.,Frame-U->HitFrame+U->ParalysisVisual.NativeHit);
            U->ParalysisVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,NativeFrame,ProjectileStart,Center,Camera->GetActorLocation());
            if(E.SurfaceMesh.IsValid()&&NativeFrame>=Data->GetNumberField(TEXT("frames"))-1.01)
            {
                if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())N->SetDesiredAge(float((NativeFrame-U->ParalysisVisual.NativeHit-1)/24.));
            }
            if((!bGargoyleSubpass||bGargoyleFinalPass)&&U->Result.HpAfter<=0&&Frame>=U->HitFrame+43)
            {TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* C:Components)C->SetVisibility(false,true);}
        }
        else
        {
            if(E.Definition->GetStringField(TEXT("anchor"))==TEXT("caster"))
            {
                const auto Relative=E.Actor->GetRootComponent()->GetRelativeTransform();
                const FQuat Desired=FRotationMatrix::MakeFromZ(Camera->GetActorLocation()-ProjectileStart).ToQuat(),R=Desired*Relative.GetRotation().Inverse();
                E.Anchor->SetWorldTransform(FTransform(R,ProjectileStart-R.RotateVector(Relative.GetLocation())));
            }
            else Targets[0].ParalysisVisual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,Forbid.NativeFrame(Frame),ProjectileStart,Center,Camera->GetActorLocation());
        }
    }
}
