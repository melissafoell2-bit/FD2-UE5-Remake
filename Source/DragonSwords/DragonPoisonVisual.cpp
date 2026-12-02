#include "DragonPoisonVisual.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"
#include "NiagaraComponent.h"
#include "Dom/JsonObject.h"
namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* K){const auto& A=O->GetArrayField(K);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
double Smooth(double U){U=FMath::Clamp(U,0.,1.);return U*U*(3-2*U);}
double Curve(const TSharedPtr<FJsonObject>& C,const TCHAR* K,double F,double Default=0)
{
    const TArray<TSharedPtr<FJsonValue>>* Keys=nullptr;if(!C||!C->TryGetArrayField(K,Keys)||Keys->IsEmpty())return Default;
    const auto* A=&(*Keys)[0]->AsArray();if(F<=(*A)[0]->AsNumber())return (*A)[1]->AsNumber();
    for(int32 I=1;I<Keys->Num();++I){const auto& B=(*Keys)[I]->AsArray();if(F<=B[0]->AsNumber())return FMath::Lerp((*A)[1]->AsNumber(),B[1]->AsNumber(),(F-(*A)[0]->AsNumber())/(B[0]->AsNumber()-(*A)[0]->AsNumber()));A=&B;}
    return (*A)[1]->AsNumber();
}
FTransform Pose(const TSharedPtr<FJsonObject>& Row,double F)
{
    const auto C=Row->GetObjectField(TEXT("native_transform_curves"));
    const auto N=Row->GetObjectField(TEXT("native_transform"));const FVector L=Vec(N,TEXT("location")),R=Vec(N,TEXT("rotation")),S=Vec(N,TEXT("scale"));
    return FTransform(FRotator(Curve(C,TEXT("Rotation.Y"),F,R.Y),Curve(C,TEXT("Rotation.Z"),F,R.Z),Curve(C,TEXT("Rotation.X"),F,R.X)),
        FVector(Curve(C,TEXT("Location.X"),F,L.X),Curve(C,TEXT("Location.Y"),F,L.Y),Curve(C,TEXT("Location.Z"),F,L.Z)),
        FVector(Curve(C,TEXT("Scale.X"),F,S.X),Curve(C,TEXT("Scale.Y"),F,S.Y),Curve(C,TEXT("Scale.Z"),F,S.Z)));
}
void SetDesired(AActor* Effect,USceneComponent* Anchor,const FTransform& Desired)
{
    const auto Relative=Effect->GetRootComponent()->GetRelativeTransform();
    const FQuat R=Desired.GetRotation()*Relative.GetRotation().Inverse();
    const FVector S=Desired.GetScale3D()/Relative.GetScale3D();
    Anchor->SetWorldTransform(FTransform(R,Desired.GetLocation()-R.RotateVector(S*Relative.GetLocation()),S));
}
}
bool FDragonPoisonVisual::Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,FString& Error)
{
    Data=Definition;Mesh=Actual;if(!Mesh.IsValid()||!Mesh->GetSkeletalMeshAsset()){Error=TEXT("施毒效果缺少實際受術骨骼");return false;}
    bMap=Data->GetBoolField(TEXT("map"));bMiss=Data->GetBoolField(TEXT("miss"));Data->TryGetBoolField(TEXT("turn_poison"),bTick);
    Home=Mesh->GetOwner()->GetActorTransform();NativeHit=Data->GetNumberField(TEXT("prototype_hit"));
    FBox Bounds(ForceInit);FVector Mean=FVector::ZeroVector;int32 Count=0;
    for(int32 I=0;I<Mesh->GetNumBones();++I){const FVector P=Mesh->GetBoneLocation(Mesh->GetBoneName(I));if(!P.ContainsNaN()){Bounds+=P;Mean+=P;++Count;}}
    if(!Count){Error=TEXT("施毒效果沒有實際角色姿勢");return false;}Mean/=Count;
    const FVector Ground=Home.GetLocation(),Extent=Bounds.GetSize();Height=Bounds.Max.Z-Ground.Z;
    Size=FMath::Max(40.,FMath::Max(Height,FMath::Max(Extent.X,Extent.Y)));GeometryScale=bMap?1.:FMath::Clamp(Size/185.,.6,3.);
    BodyPoint=FVector(bMap?Ground.X:Mean.X,bMap?Ground.Y:Mean.Y,Ground.Z+(bMap?.5:.55)*Height);return true;
}
void FDragonPoisonVisual::BindFX(UNiagaraComponent* FX,const FString& Role)const
{
    if(FX&&Role.Contains(TEXT("Bub")))FX->SetVariableVec2(TEXT("User.Size_Bubble"),FVector2D(bMap?26.:34.*GeometryScale,bMap?26.:34.*GeometryScale));
}
void FDragonPoisonVisual::Body(double Frame,double HitFrame,FVector Center,FVector Caster)
{
    if(!bMap||bTick||!Mesh.IsValid())return;
    if(bMiss)
    {
        FVector Away=Home.GetLocation()-Center;if(Away.Size2D()<=20)Away=Home.GetLocation()-Caster;Away=Away.GetSafeNormal2D();
        const double R=Frame-HitFrame,Offset=R<-4?0:R<-1?(R+4)/3:R<8?1:R<18?1-(R-8)/10:0;
        Mesh->GetOwner()->SetActorLocation(Home.GetLocation()-FVector(-Away.Y,Away.X,0)*32*Offset);return;
    }
    const double F=Frame-HitFrame+NativeHit;
    const auto C=Data->GetObjectField(TEXT("body_curves"));const FVector R=Vec(Data->GetObjectField(TEXT("source_transform")),TEXT("rotation"));
    const FRotator Delta(Curve(C,TEXT("Rotation.Y"),F,R.Y)-R.Y,Curve(C,TEXT("Rotation.Z"),F,R.Z)-R.Z,Curve(C,TEXT("Rotation.X"),F,R.X)-R.X);
    Mesh->GetOwner()->SetActorRotation(Delta.Quaternion()*Home.GetRotation());
}
void FDragonPoisonVisual::Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double F,FVector Launch,FVector Center,FVector Camera)const
{
    if(!Effect||!Anchor||!Mesh.IsValid()||Row->HasTypedField<EJson::Object>(TEXT("attachment")))return;
    FString Role;if(!Row->TryGetStringField(TEXT("poison_role"),Role)||Role.StartsWith(TEXT("GSFX_Pad")))return;
    const FTransform Native=Pose(Row,F);FTransform Desired=Native;const FVector Ground=Home.GetLocation();
    FVector Away=Ground-(bMap?Center:Launch);if(bMap&&Away.Size2D()<=20)Away=Ground-Launch;Away=Away.GetSafeNormal2D();
    const FVector Side(-Away.Y,Away.X,0),Hub=Center+FVector(0,0,210);
    const FVector Destination=bMiss?Ground+FVector(0,0,bMap?3:4)+Away*(bMap?20:105*GeometryScale)+Side*(bMap?55:45*GeometryScale):BodyPoint;
    FVector P=Native.GetLocation();bool Billboard=false;
    if(Role==TEXT("GSFX_MainBall"))
    {const double U=FMath::Clamp((F-28)/14.,0.,1.);P=FMath::Lerp(Launch,Hub,Smooth(U))+FVector(0,0,60*FMath::Sin(PI*U));}
    else if(Role==TEXT("GSFX_HubBurst"))P=Hub;
    else if(Role==TEXT("GSFX_Glob"))
    {const double U=FMath::Clamp((F-(NativeHit-10))/10.,0.,1.);P=FMath::Lerp(Hub,Destination,U)+FVector(0,0,35*4*U*(1-U));}
    else if(Role==TEXT("GSFX_ToxBall"))
    {const double U=FMath::Clamp((F-56)/16.,0.,1.);P=FMath::Lerp(Launch,Destination,U)+FVector(0,0,70*4*U*(1-U));}
    else if(Role==TEXT("GSFX_Burst")||Role==TEXT("GSFX_ToxBurst"))
        P=bMiss?Destination:bMap?Ground+FVector(0,0,5):BodyPoint-FVector(0,0,.25*Height);
    else if(Role==TEXT("GSFX_Bub")||Role==TEXT("GSFX_ToxBubbles"))P=BodyPoint;
    else if(Role==TEXT("GSFX_TickFlash"))
    {const double K=Height/Data->GetNumberField(TEXT("source_height"));P=Ground+FVector(0,-6*K,72*K);Billboard=true;Desired.SetScale3D(Native.GetScale3D()*FVector(K,K,1));}
    else return;
    if(!bMap&&Role!=TEXT("GSFX_ToxBubbles"))Desired.SetScale3D(Native.GetScale3D()*(GeometryScale/Data->GetNumberField(TEXT("source_geometry_scale"))));
    if(Billboard)Desired.SetRotation(FRotationMatrix::MakeFromZ(Camera-P).ToQuat());
    else if(Role.Contains(TEXT("Ball"))||Role.Contains(TEXT("Glob"))||Role==TEXT("GSFX_ToxBurst"))
    {
        const FVector D=Role==TEXT("GSFX_MainBall")?Hub-Launch:Role==TEXT("GSFX_Glob")?Destination-Hub:Away;
        Desired.SetRotation(FRotator(0,FMath::RadiansToDegrees(FMath::Atan2(D.Y,D.X)),0).Quaternion());
    }
    Desired.SetLocation(P);SetDesired(Effect,Anchor,Desired);
}
void FDragonPoisonVisual::Restore()
{if(bRestored)return;bRestored=true;if(Mesh.IsValid())Mesh->GetOwner()->SetActorTransform(Home);}
TSharedRef<FJsonObject> FDragonPoisonVisual::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("spell"),26);O->SetNumberField(TEXT("height"),Height);O->SetNumberField(TEXT("size"),Size);O->SetNumberField(TEXT("geometry_scale"),GeometryScale);
    O->SetStringField(TEXT("mesh"),Mesh.IsValid()?GetPathNameSafe(Mesh->GetSkeletalMeshAsset()):TEXT(""));O->SetStringField(TEXT("body"),BodyPoint.ToString());
    O->SetBoolField(TEXT("turn_poison"),bTick);O->SetBoolField(TEXT("miss"),bMiss);O->SetBoolField(TEXT("restored"),bRestored);return O;
}
