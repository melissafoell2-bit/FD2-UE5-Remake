#include "DragonMapSpellVfx.h"
#include "Dom/JsonObject.h"
#include "Components/SkeletalMeshComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"

namespace {
FVector Vector(const TSharedPtr<FJsonObject>& D,const TCHAR* Key)
{const auto& A=D->GetArrayField(Key);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
}
bool UDragonMapSpellVfx::PrepareDragonFire(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Camera.IsValid()||!CasterMesh.IsValid()){Error=TEXT("炎龍地圖機位或施法者缺失");return false;}
    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;
    DragonCasterTransform=CasterMesh->GetOwner()->GetActorTransform();
    TArray<FDragonFireMapMoment> Rows;
    for(const auto& R:Results)
    {
        auto* A=Actors.FindRef(R.Slot);
        if(!A||!R.Unit||!R.SourceReceipt){Error=TEXT("炎龍地圖缺少原版有效目標回執");return false;}
        FDragonFireMapMoment M;M.Slot=R.Slot;M.bMiss=R.bMiss;
        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));M.Tile={CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y"))};
        M.Position=A->GetActorLocation();if(const float* Z=TileGround.Find(M.Tile))M.Position.Z=*Z;
        M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,Camera->GetActorRightVector().GetSafeNormal2D())/200.,-.8,.8);Rows.Add(M);
    }
    if(!DragonFire.Build(MoveTemp(Rows),Center,Caster)){Error=TEXT("炎龍地圖目標次序無效");return false;}
    const FVector NativeCaster=Vector(Data,TEXT("source_caster")),NativeCenter=Vector(Data,TEXT("source_center"));
    const FVector NativeHeading=(NativeCenter-NativeCaster).GetSafeNormal2D();
    FVector Heading=(Center-Caster).GetSafeNormal2D();if(Heading.IsNearlyZero())Heading=Basis.RotateVector(NativeHeading);
    DragonRigRotation=FQuat::FindBetweenNormals(NativeHeading,Heading);
    SourceStart=Vector(Data,TEXT("projectile_source_start"));SourceEnd=Vector(Data,TEXT("projectile_source_end"));
    ProjectileStart=Caster+Heading*22+FVector(0,0,80);
    ProjectileEnd=Center+DragonRigRotation.RotateVector(SourceEnd-NativeCenter);
    ProjectileRotation=FQuat::FindBetweenNormals((SourceEnd-SourceStart).GetSafeNormal(),(ProjectileEnd-ProjectileStart).GetSafeNormal());
    return true;
}
void UDragonMapSpellVfx::UpdateDragonFire(double Frame)
{
    for(const auto& E:Effects)for(const auto& B:E.NativeMaterialBindings)MaterialClock.Apply(B,Frame);
    // Source map uses its own idle pose, turned toward the range center.
    // Preserve that choice without borrowing the battle caster skeleton.
    if(CasterMesh.IsValid())CasterMesh->GetOwner()->SetActorRotation(FRotator(0,(Center-Caster).Rotation().Yaw-90,0));
}
