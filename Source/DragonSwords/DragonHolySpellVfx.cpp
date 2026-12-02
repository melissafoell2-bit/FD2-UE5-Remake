#include "DragonSpellVfx.h"
#include "StormSpellGeometry.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"

bool UDragonSpellVfx::PrepareHoly(FString& Error)
{
    const TSharedPtr<FJsonObject>* Definition=nullptr;
    if(!Data->TryGetObjectField(TEXT("holy"),Definition))return true;
    HolyData=*Definition;
    auto* Mesh=Target->GetSkeletalMeshComponent();const FString TargetPath=Mesh->GetSkeletalMeshAsset()->GetPathName();
    FString Bone;
    if(!HolyData->GetObjectField(TEXT("target_bones"))->TryGetStringField(TargetPath,Bone)||!Mesh->DoesSocketExist(FName(*Bone)))
    {Error=TEXT("聖光彈受術者缺少已核實的身體掛點");return false;}
    HolyTargetBone=FName(*Bone);
    const FString CasterPath=Caster->GetSkeletalMeshComponent()->GetSkeletalMeshAsset()->GetPathName();
    const TSharedPtr<FJsonObject>* Outlet=nullptr;
    if(HolyData->GetObjectField(TEXT("outlets"))->TryGetObjectField(CasterPath,Outlet))HolyOutletData=*Outlet;
    if(HolyOutletData)
    {
        const FName OutletBone(*HolyOutletData->GetStringField(TEXT("bone")));
        if(!Caster->GetSkeletalMeshComponent()->DoesSocketExist(OutletBone))
        {Error=TEXT("聖光彈施法口骨骼未映射");return false;}
    }
    else if(!Caster->GetSkeletalMeshComponent()->DoesSocketExist(TEXT("hand_r"))&&
            !(CasterDefinition&&CasterDefinition->HasField(TEXT("cast_outlet"))))
    {Error=TEXT("聖光彈施法口骨骼未映射");return false;}
    const auto& Rows=HolyData->GetArrayField(TEXT("projectiles"));
    if(Rows.Num()!=12){Error=TEXT("聖光彈必須保留十二發原生彈道");return false;}
    for(const auto& Value:Rows)
    {
        const auto Row=Value->AsObject();FDragonHolyFlight F;
        F.Arc.First=Row->GetNumberField(TEXT("launch"));F.Arc.Last=Row->GetNumberField(TEXT("hit"));F.Arc.Power=Row->GetNumberField(TEXT("power"));
        F.Arc.SourceStart=DragonStorm::V(Row,TEXT("source_start"));F.Arc.SourceControl=DragonStorm::V(Row,TEXT("source_control"));F.Arc.SourceEnd=DragonStorm::V(Row,TEXT("source_end"));
        F.LaunchOffset=DragonStorm::V(Row,TEXT("launch_offset"));F.ImpactOffset=DragonStorm::V(Row,TEXT("impact_offset"));
        const auto& Keys=Row->GetArrayField(TEXT("native_keys"));
        for(const auto& Key:Keys)
        {
            const auto& K=Key->AsArray();
            if(K.Num()!=4||K[0]->AsNumber()!=F.Arc.First+F.Arc.NativePoints.Num())
            {Error=TEXT("聖光彈原生線性鍵缺失");return false;}
            F.Arc.NativePoints.Add(FVector(K[1]->AsNumber(),K[2]->AsNumber(),K[3]->AsNumber()));
        }
        if(F.Arc.Last-F.Arc.First+1!=Keys.Num()||F.Arc.Power!=1.25||!F.Arc.NativeAt(F.Arc.First).Equals(F.Arc.SourceStart,.001)||!F.Arc.NativeAt(F.Arc.Last).Equals(F.Arc.SourceEnd,.001))
        {Error=TEXT("聖光彈原生端點或時間區間不符");return false;}
        HolyFlights.Add(MoveTemp(F));
    }
    return true;
}

FTransform UDragonSpellVfx::HolyOutlet()const
{
    auto* Mesh=Caster->GetSkeletalMeshComponent();
    if(!HolyOutletData)
    {
        if(Mesh->DoesSocketExist(TEXT("hand_r")))return Mesh->GetSocketTransform(TEXT("hand_r"),RTS_World);
        FTransform Authored;
        if(CharacterCastOutlet(Authored))return Authored;
        return Caster->GetActorTransform();
    }
    const auto Socket=Mesh->GetSocketTransform(FName(*HolyOutletData->GetStringField(TEXT("bone"))),RTS_World);
    const auto Point=DragonStorm::V(HolyOutletData,TEXT("offset"));
    // Staff geometry follows the actual animated bone. M090's accepted
    // authored muzzle is instead a fixed character-space offset from hand_l.
    const bool Local=HolyOutletData->GetStringField(TEXT("space"))==TEXT("bone");
    const FVector Position=Local?Socket.TransformPosition(Point):Socket.GetLocation()+Mesh->GetComponentTransform().TransformVector(Point);
    return FTransform(Socket.GetRotation(),Position,FVector::OneVector);
}

FVector UDragonSpellVfx::HolyTargetPoint()const
{return Target->GetSkeletalMeshComponent()->GetSocketLocation(HolyTargetBone);}

bool UDragonSpellVfx::UpdateHoly(bool bHit,FString& Error)
{
    if(!HolyData)return true;
    if(!Caster.IsValid()||!Target.IsValid()){Error=TEXT("聖光彈實際角色已失效");return false;}
    bHolyHit=bHit;const FVector Outlet=HolyOutlet().GetLocation();
    const FVector Focus=HolyTargetPoint()+(bHit?FVector::ZeroVector:Rotation.RotateVector(FVector(45,0,6)));
    for(auto& F:HolyFlights)
    {
        if(!F.bLaunched)
        {
            FVector Capture=Outlet;
            if(Frame>=F.Arc.First&&HolyPreviousFrame>=0&&HolyPreviousFrame<Frame)
                Capture=FMath::Lerp(HolyPreviousOutlet,Outlet,FMath::Clamp((F.Arc.First-HolyPreviousFrame)/(Frame-HolyPreviousFrame),0.,1.));
            F.LaunchOutlet=Capture;F.Start=Capture+Rotation.RotateVector(F.LaunchOffset);
            if(Frame>=F.Arc.First){F.bLaunched=true;F.CaptureFrame=Frame;}
        }
        if(!F.bLanded)
        {
            F.End=Focus+Rotation.RotateVector(F.ImpactOffset);
            if(Frame>=F.Arc.Last){F.bLanded=true;F.ImpactFrame=Frame;}
        }
        if(!F.Arc.Control(F.Start,F.End,F.Control)){Error=TEXT("聖光彈起終點無法建立有效弧面");return false;}
    }
    for(auto& E:Effects)
    {
        E.bHolyAdapted=false;
        if(!E.Actor.IsValid()||!E.Anchor.IsValid())continue;
        int32 Index=0;const bool Flight=E.Definition->TryGetNumberField(TEXT("holy_flight"),Index);
        if(!Flight&&!E.Definition->TryGetNumberField(TEXT("holy_impact"),Index))continue;
        if(!HolyFlights.IsValidIndex(Index)){Error=TEXT("聖光彈效果索引越界");return false;}
        const auto& F=HolyFlights[Index];const auto Native=E.NativePose;
        FTransform Desired;
        if(Flight)
        {
            Desired=FTransform(F.Arc.Rotation(Frame,Rotation,Native.GetRotation(),F.Start,F.Control,F.End),
                F.Arc.At(Frame,Rotation,F.Start,F.Control,F.End),Native.GetScale3D());
        }
        else
        {
            // Preserve the accepted rounded impact-centre offset relative to
            // the full-precision projectile endpoint, plus each dust/light key.
            Desired=FTransform(Rotation*Native.GetRotation(),F.End+Rotation.RotateVector(Native.GetLocation()-F.Arc.SourceEnd),Native.GetScale3D());
        }
        DragonStorm::ApplyParent(E.Anchor.Get(),Native,Desired);E.HolyDesired=Desired;E.bHolyAdapted=true;
    }
    if(Frame>HolyPreviousFrame){HolyPreviousFrame=Frame;HolyPreviousOutlet=Outlet;}
    return true;
}

TSharedRef<FJsonObject> UDragonSpellVfx::HolyDiagnostics()const
{
    auto Result=MakeShared<FJsonObject>();Result->SetNumberField(TEXT("frame"),Frame);Result->SetBoolField(TEXT("hit"),bHolyHit);
    Result->SetStringField(TEXT("live_outlet"),HolyOutlet().GetLocation().ToString());Result->SetStringField(TEXT("target_focus"),HolyTargetPoint().ToString());
    Result->SetStringField(TEXT("target_bone"),HolyTargetBone.ToString());Result->SetNumberField(TEXT("head_framing_vertices"),StormHeadFramingVertices);
    TArray<TSharedPtr<FJsonValue>> Flights,Actors;int32 Launched=0,Landed=0;double Error=0,RotationError=0,RawRotationError=0,RotationNormError=0;
    for(int32 I=0;I<HolyFlights.Num();++I)
    {
        const auto& F=HolyFlights[I];auto Row=MakeShared<FJsonObject>();Launched+=F.bLaunched;Landed+=F.bLanded;
        Row->SetNumberField(TEXT("index"),I);Row->SetNumberField(TEXT("launch"),F.Arc.First);Row->SetNumberField(TEXT("hit"),F.Arc.Last);
        Row->SetBoolField(TEXT("launched"),F.bLaunched);Row->SetBoolField(TEXT("landed"),F.bLanded);
        Row->SetNumberField(TEXT("capture_frame"),F.CaptureFrame);Row->SetNumberField(TEXT("impact_frame"),F.ImpactFrame);
        Row->SetStringField(TEXT("launch_outlet"),F.LaunchOutlet.ToString());Row->SetStringField(TEXT("start"),F.Start.ToString());
        Row->SetStringField(TEXT("end"),F.End.ToString());Row->SetStringField(TEXT("control"),F.Control.ToString());
        Row->SetStringField(TEXT("position"),F.Arc.At(Frame,Rotation,F.Start,F.Control,F.End).ToString());Flights.Add(MakeShared<FJsonValueObject>(Row));
    }
    for(const auto& E:Effects)if(E.bHolyAdapted&&E.Actor.IsValid())
    {
        const auto Actual=E.Actor->GetActorTransform();auto Row=MakeShared<FJsonObject>();const double D=FVector::Distance(Actual.GetLocation(),E.HolyDesired.GetLocation());
        const auto A=Actual.GetRotation(),B=E.HolyDesired.GetRotation();
        // Retain the direct-dot result and norm residuals, but measure the
        // actual relative rotation with the stable, scale-independent atan2.
        const double Raw=FMath::RadiansToDegrees(A.AngularDistance(B));
        const double R=DragonHoly::RotationDistanceDegrees(A,B);
        Error=FMath::Max(Error,D);RotationError=FMath::Max(RotationError,R);RawRotationError=FMath::Max(RawRotationError,Raw);
        RotationNormError=FMath::Max(RotationNormError,FMath::Max(FMath::Abs(A.SizeSquared()-1),FMath::Abs(B.SizeSquared()-1)));
        Row->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));Row->SetNumberField(TEXT("position_error_cm"),D);Row->SetNumberField(TEXT("rotation_error_deg"),R);
        Row->SetNumberField(TEXT("raw_rotation_error_deg"),Raw);Row->SetNumberField(TEXT("actual_rotation_norm_squared"),A.SizeSquared());Row->SetNumberField(TEXT("desired_rotation_norm_squared"),B.SizeSquared());
        Row->SetArrayField(TEXT("actual_quaternion_xyzw"),{MakeShared<FJsonValueNumber>(A.X),MakeShared<FJsonValueNumber>(A.Y),MakeShared<FJsonValueNumber>(A.Z),MakeShared<FJsonValueNumber>(A.W)});
        Row->SetArrayField(TEXT("desired_quaternion_xyzw"),{MakeShared<FJsonValueNumber>(B.X),MakeShared<FJsonValueNumber>(B.Y),MakeShared<FJsonValueNumber>(B.Z),MakeShared<FJsonValueNumber>(B.W)});
        Row->SetStringField(TEXT("actual_position"),Actual.GetLocation().ToString());Actors.Add(MakeShared<FJsonValueObject>(Row));
    }
    Result->SetArrayField(TEXT("flights"),Flights);Result->SetArrayField(TEXT("actors"),Actors);Result->SetNumberField(TEXT("launched"),Launched);Result->SetNumberField(TEXT("landed"),Landed);
    Result->SetNumberField(TEXT("max_transform_error_cm"),Error);Result->SetNumberField(TEXT("max_rotation_error_deg"),RotationError);
    Result->SetNumberField(TEXT("max_raw_rotation_error_deg"),RawRotationError);Result->SetNumberField(TEXT("max_rotation_norm_squared_error"),RotationNormError);return Result;
}
