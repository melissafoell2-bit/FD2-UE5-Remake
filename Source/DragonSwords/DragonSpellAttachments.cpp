#include "DragonSpellVfx.h"
#include "SpellAttachmentGraph.h"
#include "StormSpellGeometry.h"
#include "Components/SceneComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/SkeletalMesh.h"

bool UDragonSpellVfx::PrepareCasterOutlet(FString& Error)
{
    const TSharedPtr<FJsonObject>* Outlets=nullptr;
    if(!Data->TryGetObjectField(TEXT("caster_outlets"),Outlets))return true;
    auto* Mesh=Caster->GetSkeletalMeshComponent();const TSharedPtr<FJsonObject>* Outlet=nullptr;
    if(!(*Outlets)->TryGetObjectField(Mesh->GetSkeletalMeshAsset()->GetPathName(),Outlet))
    {
        NativeCasterOutletData.Reset();
        if((CasterDefinition&&CasterDefinition->HasField(TEXT("cast_outlet")))||Mesh->DoesSocketExist(TEXT("hand_r")))return true;
        Error=TEXT("本法術尚未核實此角色施法出口");return false;
    }
    NativeCasterOutletData=*Outlet;const FString Space=(*Outlet)->GetStringField(TEXT("space"));
    if((Space!=TEXT("bone")&&Space!=TEXT("character"))||!Mesh->DoesSocketExist(FName(*(*Outlet)->GetStringField(TEXT("bone")))))
    {Error=TEXT("法術施法出口空間或骨骼無效");return false;}
    const auto& Offset=(*Outlet)->GetArrayField(TEXT("offset"));
    if(Offset.Num()!=3){Error=TEXT("法術施法出口偏移缺失");return false;}
    for(const auto& V:Offset)if(!FMath::IsFinite(V->AsNumber())){Error=TEXT("法術施法出口偏移無效");return false;}
    return true;
}

bool UDragonSpellVfx::PrepareEffectAttachments(FString& Error)
{
    TArray<FString> Labels,Parents;
    for(const auto& E:Effects)
    {
        Labels.Add(E.Definition->GetStringField(TEXT("label")));
        Parents.Add(E.bEffectAttachment?E.Definition->GetObjectField(TEXT("attachment"))->GetStringField(TEXT("parent_label")):FString());
    }
    FDragonSpellAttachmentGraph Graph;if(!Graph.Read(Labels,Parents,Error))return false;
    EffectOrder=Graph.Order;
    for(const int32 I:EffectOrder)
    {
        auto& E=Effects[I];E.EffectParent=Graph.Parents[I];
        if(!E.bEffectAttachment)continue;
        const auto Attachment=E.Definition->GetObjectField(TEXT("attachment"));
        bool Inherit=false;Attachment->TryGetBoolField(TEXT("inherit_native_scale"),Inherit);
        if(!Inherit||!Effects.IsValidIndex(E.EffectParent)){Error=TEXT("原生效果父層或縮放繼承缺失");return false;}
        auto* ParentActor=Effects[E.EffectParent].Actor.Get();TArray<USceneComponent*> Components;
        ParentActor->GetComponents<USceneComponent>(Components);USceneComponent* Parent=nullptr;
        for(auto* C:Components)if(C->GetName()==Attachment->GetStringField(TEXT("parent_component")))
        {if(Parent){Error=TEXT("原生父組件名稱重複");return false;}Parent=C;}
        if(!Parent||(!E.Socket.IsNone()&&!Parent->DoesSocketExist(E.Socket)))
        {Error=TEXT("原生父組件或武器掛點缺失：")+Labels[I];return false;}
        if(!E.Anchor->AttachToComponent(Parent,FAttachmentTransformRules::SnapToTargetIncludingScale,E.Socket))
        {Error=TEXT("法術效果階層掛接失敗：")+Labels[I];return false;}
        E.Anchor->SetRelativeTransform(FTransform::Identity);E.EffectParentComponent=Parent;
        // The blade Niagara tick must also wait for the skeletal ancestor,
        // even when its immediate parent is a static weapon component.
        TArray<UActorComponent*> Children;E.Actor->GetComponents<UActorComponent>(Children);
        TSet<USceneComponent*> Seen;
        for(auto* Ancestor=Parent;Ancestor;Ancestor=Ancestor->GetAttachParent())
        {
            if(Seen.Contains(Ancestor)){Error=TEXT("原生組件掛接形成循環");return false;}Seen.Add(Ancestor);
            for(auto* Child:Children)if(Child!=Ancestor)Child->AddTickPrerequisiteComponent(Ancestor);
        }
        E.Actor->AddTickPrerequisiteActor(ParentActor);
    }
    return true;
}

FVector UDragonSpellVfx::TargetPresentationOffset(double Seconds,bool bHit)const
{
    if(MissVariant&&!bHit)return MissVariant->TargetPresentationOffset(Seconds,bHit);
    const TSharedPtr<FJsonObject>* Motion=nullptr;
    if(Data&&Data->TryGetObjectField(TEXT("target_translation"),Motion))
        return Rotation.RotateVector(DragonStorm::Position((*Motion)->GetObjectField(TEXT("curves")),Seconds*24.)-DragonStorm::V(*Motion,TEXT("source")));
    return StormTargetOffset(Seconds,bHit);
}

TSharedRef<FJsonObject> UDragonSpellVfx::EffectAttachmentDiagnostics()const
{
    auto Out=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows;
    double MaxPosition=0,MaxRotation=0,MaxScale=0;bool Connected=true;
    for(const auto& E:Effects)if(E.bEffectAttachment)
    {
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));
        const auto* Parent=E.EffectParentComponent.Get();
        const bool Valid=Parent&&E.Anchor.IsValid()&&E.Actor.IsValid()&&E.Anchor->GetAttachParent()==Parent&&E.Anchor->GetAttachSocketName()==E.Socket;
        Row->SetBoolField(TEXT("connected"),Valid);Connected&=Valid;
        if(Valid)
        {
            const FTransform Socket=Parent->GetSocketTransform(E.Socket,RTS_World),Expected=E.NativePose*Socket,Actual=E.Actor->GetActorTransform();
            const double Position=FVector::Distance(Expected.GetLocation(),Actual.GetLocation());
            const double RotationError=DragonHoly::RotationDistanceDegrees(Expected.GetRotation(),Actual.GetRotation());
            const double Scale=FVector::Distance(Expected.GetScale3D(),Actual.GetScale3D());
            MaxPosition=FMath::Max(MaxPosition,Position);MaxRotation=FMath::Max(MaxRotation,RotationError);MaxScale=FMath::Max(MaxScale,Scale);
            Row->SetStringField(TEXT("parent_component"),Parent->GetPathName());Row->SetStringField(TEXT("socket"),E.Socket.ToString());
            Row->SetStringField(TEXT("parent_socket_location"),Socket.GetLocation().ToString());Row->SetStringField(TEXT("actual_location"),Actual.GetLocation().ToString());
            Row->SetStringField(TEXT("actual_rotation"),Actual.GetRotation().ToString());Row->SetStringField(TEXT("actual_scale"),Actual.GetScale3D().ToString());
            Row->SetNumberField(TEXT("position_error_cm"),Position);Row->SetNumberField(TEXT("rotation_error_deg"),RotationError);Row->SetNumberField(TEXT("scale_error"),Scale);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Out->SetBoolField(TEXT("all_connected"),Connected);Out->SetArrayField(TEXT("edges"),Rows);
    Out->SetNumberField(TEXT("max_position_error_cm"),MaxPosition);Out->SetNumberField(TEXT("max_rotation_error_deg"),MaxRotation);Out->SetNumberField(TEXT("max_scale_error"),MaxScale);
    Out->SetBoolField(TEXT("target_origin_frozen"),bFrozenTargetOrigin);Out->SetStringField(TEXT("target_origin"),FrozenTargetOrigin.ToString());
    Out->SetStringField(TEXT("target_offset"),TargetPresentationOffset(Frame/24.,bVariantVisible).ToString());
    return Out;
}
