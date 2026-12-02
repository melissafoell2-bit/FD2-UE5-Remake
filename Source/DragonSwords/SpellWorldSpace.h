#pragma once
#include "CoreMinimal.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Dom/JsonObject.h"

// CC's masks and world-space noise stay in the original authored coordinates.
// This is the inverse of the actual per-effect parent, including enemy-facing
// rotation, tile translation and the dynamically selected MISS displacement.
inline void DragonSpellWorldSpace(UMaterialInstanceDynamic* Material,const FTransform& SourceToWorld,
    const TSharedPtr<FJsonObject>& Definition,const FVector& CameraWorld)
{
    if(!Material)return;
    bool Enabled=false;Definition->TryGetBoolField(TEXT("world_to_source"),Enabled);if(!Enabled)return;
    const FVector Origin=SourceToWorld.GetLocation();
    const FVector X=SourceToWorld.TransformVector(FVector::ForwardVector);
    const FVector Y=SourceToWorld.TransformVector(FVector::RightVector);
    const FVector Z=SourceToWorld.TransformVector(FVector::UpVector);
    const double Determinant=FVector::DotProduct(X,FVector::CrossProduct(Y,Z));
    check(FMath::Abs(Determinant)>.000001);
    const FVector Rows[]={FVector::CrossProduct(Y,Z)/Determinant,FVector::CrossProduct(Z,X)/Determinant,FVector::CrossProduct(X,Y)/Determinant};
    for(int32 I=0;I<3;++I)
        Material->SetVectorParameterValue(FName(*FString::Printf(TEXT("CC_WorldToSource%c"),'X'+I)),
            FLinearColor(Rows[I].X,Rows[I].Y,Rows[I].Z,-FVector::DotProduct(Rows[I],Origin)));
    FString Name;
    if(Definition->TryGetStringField(TEXT("source_camera_parameter"),Name))
    {
        const FVector Camera=SourceToWorld.InverseTransformPosition(CameraWorld);
        Material->SetVectorParameterValue(FName(*Name),FLinearColor(Camera.X,Camera.Y,Camera.Z));
    }
}

inline TSharedRef<FJsonObject> DragonSpellWorldSpaceDiagnostics(UMaterialInstanceDynamic* Material,
    const FTransform& SourceToWorld,const TSharedPtr<FJsonObject>& Definition,const FVector& CameraWorld)
{
    auto Result=MakeShared<FJsonObject>();
    if(!Material){Result->SetBoolField(TEXT("valid"),false);return Result;}
    TArray<FMaterialParameterInfo> Parameters;TArray<FGuid> Ids;Material->GetAllVectorParameterInfo(Parameters,Ids);
    FLinearColor Rows[3];bool Valid=true;
    for(int32 I=0;I<3;++I)
    {
        const FName Name(*FString::Printf(TEXT("CC_WorldToSource%c"),'X'+I));
        Valid&=Parameters.ContainsByPredicate([&](const auto& P){return P.Name==Name;});
        Rows[I]=Material->K2_GetVectorParameterValue(Name);
    }
    double Maximum=0;
    for(const FVector& Source:{FVector::ZeroVector,FVector(100,0,0),FVector(0,100,0),FVector(0,0,100)})
    {
        const FVector World=SourceToWorld.TransformPosition(Source);FVector Actual;
        for(int32 I=0;I<3;++I)Actual[I]=Rows[I].R*World.X+Rows[I].G*World.Y+Rows[I].B*World.Z+Rows[I].A;
        Maximum=FMath::Max(Maximum,FVector::Dist(Actual,Source));
    }
    FString CameraParameter;double CameraError=0;
    if(Definition->TryGetStringField(TEXT("source_camera_parameter"),CameraParameter))
    {
        const FName Name(*CameraParameter);Valid&=Parameters.ContainsByPredicate([&](const auto& P){return P.Name==Name;});
        const auto Actual=Material->K2_GetVectorParameterValue(Name);const FVector Expected=SourceToWorld.InverseTransformPosition(CameraWorld);
        CameraError=FVector::Dist(FVector(Actual.R,Actual.G,Actual.B),Expected);
    }
    Result->SetBoolField(TEXT("valid"),Valid);Result->SetNumberField(TEXT("max_source_point_error_cm"),Maximum);
    Result->SetNumberField(TEXT("camera_error_cm"),CameraError);Result->SetStringField(TEXT("instance"),Material->GetPathName());return Result;
}
