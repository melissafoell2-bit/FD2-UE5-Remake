#pragma once
#include "CoreMinimal.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"

inline bool DragonIsBodyPartMesh(const USkeletalMeshComponent* Comp)
{
    return Comp && !Comp->LeaderPoseComponent.IsValid() && Comp->GetSkeletalMeshAsset() != nullptr;
}

template <typename FuncType>
inline void DragonForEachBodyMesh(const ASkeletalMeshActor* Actor, FuncType&& Fn)
{
    if (!Actor) return;
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(Actor);
    for (USkeletalMeshComponent* Comp : Meshes)
    {
        if (DragonIsBodyPartMesh(Comp))
        {
            Fn(Comp);
        }
    }
}

inline USkeletalMeshComponent* DragonResolveBodySocketMesh(const ASkeletalMeshActor* Actor, FName Socket)
{
    if (!Actor) return nullptr;
    USkeletalMeshComponent* Primary = Actor->GetSkeletalMeshComponent();
    if (!Primary || Socket.IsNone() || Primary->DoesSocketExist(Socket))
    {
        return Primary;
    }
    TInlineComponentArray<USkeletalMeshComponent*> Meshes(Actor);
    for (USkeletalMeshComponent* Comp : Meshes)
    {
        if (Comp != Primary && DragonIsBodyPartMesh(Comp) && Comp->DoesSocketExist(Socket))
        {
            return Comp;
        }
    }
    return Primary;
}

// Optional, source-measured anatomy for reusable spell/UI placement. This has
// no rule-state access and never scales the source skeleton or effect asset.
inline FVector DragonBattleBodyPoint(const ASkeletalMeshActor* Actor,const TSharedPtr<FJsonObject>& Art,
    const TCHAR* Point,double DefaultHeight)
{
    const TSharedPtr<FJsonObject>* Anchors=nullptr;const TSharedPtr<FJsonObject>* Entry=nullptr;
    if(Art&&Art->TryGetObjectField(TEXT("battle_body_anchors"),Anchors)&&(*Anchors)->TryGetObjectField(Point,Entry))
    {
        const FName Socket(*(*Entry)->GetStringField(TEXT("socket")));
        const auto* Mesh=DragonResolveBodySocketMesh(Actor,Socket);
        if(Mesh&&Mesh->DoesSocketExist(Socket))
            return Mesh->GetSocketLocation(Socket)+FVector(0,0,(*Entry)->GetNumberField(TEXT("height_offset_cm"))*Mesh->GetComponentScale().Z);
    }
    return Actor->GetActorLocation()+FVector(0,0,DefaultHeight);
}
