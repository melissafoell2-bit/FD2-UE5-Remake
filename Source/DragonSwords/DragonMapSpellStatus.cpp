#include "DragonMapSpellVfx.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "CineCameraActor.h"
#include "NiagaraComponent.h"
#include "Dom/JsonObject.h"
namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* K){const auto& A=O->GetArrayField(K);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
}
bool UDragonMapSpellVfx::PrepareStatus(FString& Error)
{
    for(auto& U:Targets)if(!U.StatusVisual.Initialize(Data->GetObjectField(TEXT("status_visual")),RecipientMeshes.FindRef(U.Result.Slot).Get(),Caster,Camera->GetActorLocation(),Error))return false;
    for(auto& E:Effects)if(const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;}))
    {
        if(E.Definition->GetStringField(TEXT("label")).Contains(TEXT("Para_")))U->StatusVisual.BindArcs(E.Actor->FindComponentByClass<UNiagaraComponent>());
        if(U->Result.bMiss)
        {TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* C:Components)C->SetVisibility(false,true);E.bRecipientAbsent=true;}
    }
    UpdateStatus(0);return true;
}
void UDragonMapSpellVfx::UpdateStatus(double Frame)
{
    const double Prototype=Data->GetNumberField(TEXT("prototype_hit"));const auto Timeline=Data->GetObjectField(TEXT("status_visual"))->GetObjectField(TEXT("timeline"));
    const double Release=Status.Spell==20?Prototype+4:Timeline->GetObjectField(TEXT("release_body"))->GetNumberField(TEXT("Char_Hano"));
    for(auto& U:Targets)U.StatusVisual.Body(FMath::Max(0.,Frame-U.HitFrame+Prototype),Release,!U.Result.bMiss);
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;});
        if(E.SurfaceMesh.IsValid())
        {
            const auto* Surface=E.SurfaceMesh.Get();E.Anchor->SetWorldTransform(FTransform(Surface->GetComponentQuat(),Surface->GetComponentLocation(),Vec(E.Definition->GetObjectField(TEXT("attachment")),TEXT("source_socket_scale"))));
        }
        const auto& Visual=U?U->StatusVisual:Targets[0].StatusVisual;
        const double Local=U?FMath::Clamp(Frame-U->HitFrame+Prototype,0.,Data->GetNumberField(TEXT("frames"))-1.000001):Status.NativeFrame(Frame);
        Visual.Apply(E.Actor.Get(),E.Anchor.Get(),E.Definition,Local,ProjectileStart,Center,Camera->GetActorLocation(),Basis);
    }
}
