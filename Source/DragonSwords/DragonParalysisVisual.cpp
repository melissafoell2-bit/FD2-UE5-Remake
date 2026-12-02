#include "DragonParalysisVisual.h"
#include "DragonBlendAnimInstance.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Animation/AnimSequence.h"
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
double Bucket(double Value){double Best=.5;for(double V:{.5,.75,1.,1.5,2.,3.})if(FMath::Abs(V-Value)<FMath::Abs(Best-Value))Best=V;return Best;}
void SetDesired(AActor* Effect,USceneComponent* Anchor,const FTransform& Desired)
{
    const auto Relative=Effect->GetRootComponent()->GetRelativeTransform();
    const FQuat R=Desired.GetRotation()*Relative.GetRotation().Inverse();
    const FVector S=Desired.GetScale3D()/Relative.GetScale3D();
    Anchor->SetWorldTransform(FTransform(R,Desired.GetLocation()-R.RotateVector(S*Relative.GetLocation()),S));
}
}
bool FDragonParalysisVisual::Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,double HitFrame,UAnimSequence* OwnHurt,FString& Error)
{
    Data=Definition;Mesh=Actual;if(!Mesh.IsValid()||!Mesh->GetSkeletalMeshAsset()){Error=TEXT("麻痹效果缺少實際受術骨骼");return false;}
    bMap=Data->GetBoolField(TEXT("map"));bMiss=Data->GetBoolField(TEXT("miss"));Home=Mesh->GetOwner()->GetActorTransform();
    Phase=Mesh->GetPosition();bPauseBefore=Mesh->bPauseAnims;
    NativeHit=bMap?Data->GetNumberField(TEXT("prototype_hit")):Data->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("hit"));
    SourceBody=Vec(Data,TEXT("source_body"));SourceDirection=Vec(Data,TEXT("source_direction"));
    FBox Bounds(ForceInit);FVector Mean=FVector::ZeroVector;int32 Count=0;
    for(int32 I=0;I<Mesh->GetNumBones();++I){const FVector P=Mesh->GetBoneLocation(Mesh->GetBoneName(I));if(!P.ContainsNaN()){Bounds+=P;Mean+=P;++Count;}}
    if(!Count){Error=TEXT("麻痹效果無可用角色姿勢");return false;}Mean/=Count;
    const double Ground=Home.GetLocation().Z;const FVector E=Bounds.GetSize();Height=Bounds.Max.Z-Ground;
    Size=FMath::Max(40.,FMath::Max(Height,FMath::Max(E.X,E.Y)));
    GeometryScale=bMap?1.:FMath::Clamp(Size/185.,.6,3.);ArcScale=FMath::Max(bMap?1.:0.,Bucket(Size/185.));
    BodyPoint=FVector(Mean.X,Mean.Y,Ground+(bMap?.62:.84)*Height);
    // Sample the recipient's own accepted freeze pose, then restore it while
    // still behind the loading gate. Never import the demonstration's body.
    auto* Single=Mesh->GetSingleNodeInstance();
    if(!Single)Single=Cast<UAnimSingleNodeInstance>(Mesh->GetAnimInstance());
    if(!Single){Error=TEXT("麻痹受術姿勢缺少獨立動畫實例");return false;}
    Phase=Single->GetCurrentTime();
    auto* Blend=Cast<UDragonBlendAnimInstance>(Single);
    UAnimationAsset* OldAnimation=Single->GetCurrentAsset();const bool OldLoop=Single->IsLooping(),OldPlaying=Single->IsPlaying();
    if(!OldAnimation||(!bMap&&!bMiss&&!OwnHurt)){Error=TEXT("麻痹缺少受術角色自己的受擊動畫");return false;}
    if(!bMiss)
    {
        UAnimationAsset* Frozen=bMap?OldAnimation:OwnHurt;
        const double At=bMap?FMath::Fmod(Phase+(HitFrame+1)/24.,Frozen->GetPlayLength()):FMath::Min(7/24.,Frozen->GetPlayLength());
        if(Blend&&Cast<UAnimSequence>(Frozen))
        {
            Blend->SampleWithPose(Cast<UAnimSequence>(Frozen),At,{},1.);
        }
        else
        {
            Single->SetAnimationAsset(Frozen,bMap,1);Single->SetPlaying(false);Single->SetPosition(At,false);
        }
        Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
    }
    TArray<FVector> Candidates;TArray<FString> Names;FVector Center=FVector::ZeroVector;FBox FrozenBounds(ForceInit);
    for(int32 I=0;I<Mesh->GetNumBones();++I)
    {
        const FName Name=Mesh->GetBoneName(I);const FString Text=Name.ToString().ToLower();bool Skip=false;
        for(const TCHAR* S:{TEXT("root"),TEXT("ik"),TEXT("pole"),TEXT("target"),TEXT("twist"),TEXT("helper"),TEXT("socket"),TEXT("attach"),TEXT("weapon"),TEXT("prop")})Skip|=Text.Contains(S);
        const FVector P=Mesh->GetBoneLocation(Name);if(!P.ContainsNaN())FrozenBounds+=P;
        if(!Skip&&!P.ContainsNaN()){Candidates.Add(P);Names.Add(Name.ToString());Center+=P;}
    }
    if(Blend&&Cast<UAnimSequence>(OldAnimation))
    {
        Blend->Sample(Cast<UAnimSequence>(OldAnimation),OldLoop,Phase,false);Single->SetPlaying(OldPlaying);
    }
    else
    {
        Single->SetAnimationAsset(OldAnimation,OldLoop,1);Single->SetPlaying(OldPlaying);Single->SetPosition(Phase,false);
    }
    Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
    if(Candidates.IsEmpty()){Error=TEXT("麻痹沒有實際關節位置");return false;}
    const FVector FrozenExtent=FrozenBounds.GetSize();const double FrozenSize=FMath::Max(40.,FMath::Max(FrozenBounds.Max.Z-Ground,FMath::Max(FrozenExtent.X,FrozenExtent.Y)));
    ArcScale=FMath::Max(bMap?1.:0.,Bucket(FrozenSize/185.));Center/=Candidates.Num();TSet<int32> Chosen;
    for(int32 K=0;K<FMath::Min(6,Candidates.Num());++K)
    {
        int32 Pick=-1;double Best=-1;
        for(int32 I=0;I<Candidates.Num();++I)if(!Chosen.Contains(I))
        {double D=Joints.IsEmpty()?FVector::DistSquared(Candidates[I],Center):DBL_MAX;for(const auto& P:Joints)D=FMath::Min(D,FVector::DistSquared(P,Candidates[I]));if(D>Best){Best=D;Pick=I;}}
        Chosen.Add(Pick);Joints.Add(Candidates[Pick]);JointNames.Add(Names[Pick]);
    }
    while(Joints.Num()<6){Joints.Add(Joints.Last());JointNames.Add(JointNames.Last());}return true;
}
void FDragonParalysisVisual::BindFX(UNiagaraComponent* FX,const FString& Role)const
{
    if(!FX)return;
    if(Role.Contains(TEXT("Para_")))
    {FX->SetVariableFloat(TEXT("User.Scale"),ArcScale);FX->SetVariableFloat(TEXT("User.SpawnRate"),1.4*FMath::Pow(ArcScale,1.5));}
    else if(Role.Contains(TEXT("Jolt")))FX->SetVariableFloat(TEXT("User.Scale"),bMap?.4:.5*GeometryScale);
}
void FDragonParalysisVisual::Body(double Frame,double HitFrame,FVector Center,FVector Caster)
{
    if(!Mesh.IsValid())return;
    if(bMap)
    {
        Mesh->bPauseAnims=true;
        auto* Single=Mesh->GetSingleNodeInstance();
        if(!Single)Single=Cast<UAnimSingleNodeInstance>(Mesh->GetAnimInstance());
        if(Single)if(auto* Anim=Single->GetCurrentAsset())
        {Single->SetPosition(FMath::Fmod(Phase+(bMiss?Frame:FMath::Min(Frame,HitFrame+1))/24.,Anim->GetPlayLength()),false);Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();}
    }
    if(bMiss)
    {
        if(!bMap)return;
        FVector Toward=Center-BodyPoint;if(Toward.Size2D()<=10)Toward=Caster-BodyPoint;Toward=Toward.GetSafeNormal2D();
        const double R=Frame-HitFrame;
        const double Offset=R<-5?0:R<-2?(R+5)/3:R<7?1:R<17?1-(R-7)/10:0;
        Mesh->GetOwner()->SetActorLocation(Home.GetLocation()+FVector(-Toward.Y,Toward.X,0)*32*Offset);return;
    }
    double F=bMap?Frame-HitFrame+NativeHit:Frame;
    // Extra recipients extend presentation only. Repeat the accepted late
    // jerk segment after the native film; this consumes no random numbers.
    const double End=Data->GetObjectField(TEXT("timeline"))->GetNumberField(TEXT("frames"))-1;
    if(F>End)F=NativeHit+24+FMath::Fmod(F-End,End-NativeHit-24);
    const auto C=Data->GetObjectField(TEXT("body_curves"));const FVector R=Vec(Data->GetObjectField(TEXT("source_transform")),TEXT("rotation"));
    const FRotator Delta(Curve(C,TEXT("Rotation.Y"),F,R.Y)-R.Y,Curve(C,TEXT("Rotation.Z"),F,R.Z)-R.Z,Curve(C,TEXT("Rotation.X"),F,R.X)-R.X);
    Mesh->GetOwner()->SetActorRotation(Delta.Quaternion()*Home.GetRotation());
}
void FDragonParalysisVisual::Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double F,FVector Launch,FVector Center,FVector Camera)const
{
    if(!Effect||!Anchor||!Mesh.IsValid()||Row->HasTypedField<EJson::Object>(TEXT("attachment")))return;
    FString Role;if(!Row->TryGetStringField(TEXT("paralysis_role"),Role)||Role.StartsWith(TEXT("GSFX_Pad")))return;
    const FTransform Native=Pose(Row,F);FTransform Desired=Native;
    FVector Toward=(bMap?Center:Launch)-BodyPoint;if(bMap&&Toward.Size2D()<=10)Toward=Launch-BodyPoint;Toward=Toward.GetSafeNormal2D();
    const FQuat Basis=FQuat::FindBetweenNormals(SourceDirection,Toward);
    const double K=GeometryScale/Data->GetNumberField(TEXT("source_geometry_scale"));
    FVector P=BodyPoint+Basis.RotateVector((Native.GetLocation()-SourceBody)*K);
    const bool Streak=(Role.Contains(TEXT("Fil"))&&!Role.Contains(TEXT("FilHead")))||Role.Contains(TEXT("Dart"));
    if(Role.Contains(TEXT("Dart")))
    {
        const bool Main=Role==TEXT("GSFX_MainDart");const FVector Hub=Center+FVector(0,0,190);
        const FVector Start=bMap&&!Main?Hub:Launch,End=Main?Hub:BodyPoint+Toward*(bMap?44:55*GeometryScale);
        const double Arrival=Main?36:bMap?NativeHit-16:56,Begin=Main?22:bMap?Arrival-8:44;
        const double Lift=Main?45:bMap?18:30;
        auto At=[&](double Frame){const double U=FMath::Clamp((Frame-Begin)/(Arrival-Begin),0.,1.);return FMath::Lerp(Start,End,Smooth(U))+FVector(0,0,Lift*FMath::Sin(PI*U));};
        const FVector P0=At(FMath::Max(Begin,F-3)),P1=At(F),D=P1-P0;
        P=P0;Desired.SetRotation(FRotationMatrix::MakeFromXY(D.IsNearlyZero()?FVector::ForwardVector:D.GetSafeNormal(),Camera-(P0+P1)*.5).ToQuat());
        Desired.SetScale3D(FVector(D.Length()/100*1.04,1,Native.GetScale3D().Z));
    }
    else if(Role.Contains(TEXT("Jolt")))
    {
        const int32 I=FCString::Atoi(*Role.Right(1));if(!Joints.IsValidIndex(I))return;P=Joints[I];
        const FVector Direction=(FVector(P.X-BodyPoint.X,P.Y-BodyPoint.Y,0)+(Camera-Home.GetLocation()).GetSafeNormal2D()*.3+FVector::UpVector*.2).GetSafeNormal();
        Desired.SetRotation(FRotationMatrix::MakeFromX(Direction).ToQuat());
    }
    else if(Role==TEXT("GSFX_HubFlash"))P=Center+FVector(0,0,190);
    else if(Streak)
    {
        const FVector N1=Native.GetLocation()+Native.GetRotation().RotateVector(FVector::ForwardVector)*(Native.GetScale3D().X*100/1.04);
        const FVector P1=BodyPoint+Basis.RotateVector((N1-SourceBody)*K),D=P1-P;
        Desired.SetRotation(FRotationMatrix::MakeFromXY(D.IsNearlyZero()?FVector::ForwardVector:D.GetSafeNormal(),Camera-(P+P1)*.5).ToQuat());
        Desired.SetScale3D(FVector(D.Length()/100*1.04,1,Native.GetScale3D().Z*K));
    }
    else Desired.SetScale3D(Native.GetScale3D()*(bMap?FVector(K,K,1):FVector(K,1,K)));
    if(!Streak&&!Role.Contains(TEXT("Jolt")))Desired.SetRotation(bMap?FRotationMatrix::MakeFromZ(Camera-P).ToQuat():FRotationMatrix::MakeFromYZ(Camera-P,FVector::UpVector).ToQuat());
    Desired.SetLocation(P);SetDesired(Effect,Anchor,Desired);
}
void FDragonParalysisVisual::Restore()
{
    if(bRestored)return;bRestored=true;if(!Mesh.IsValid())return;
    Mesh->bPauseAnims=bPauseBefore;Mesh->GetOwner()->SetActorTransform(Home);
}
TSharedRef<FJsonObject> FDragonParalysisVisual::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("spell"),27);O->SetNumberField(TEXT("height"),Height);O->SetNumberField(TEXT("size"),Size);
    O->SetNumberField(TEXT("geometry_scale"),GeometryScale);O->SetNumberField(TEXT("arc_scale"),ArcScale);O->SetNumberField(TEXT("native_hit"),NativeHit);
    O->SetStringField(TEXT("mesh"),Mesh.IsValid()?GetPathNameSafe(Mesh->GetSkeletalMeshAsset()):TEXT(""));O->SetStringField(TEXT("body"),BodyPoint.ToString());
    O->SetNumberField(TEXT("pose_phase"),Mesh.IsValid()?Mesh->GetPosition():-1);O->SetBoolField(TEXT("miss"),bMiss);O->SetBoolField(TEXT("restored"),bRestored);
    TArray<TSharedPtr<FJsonValue>> Names;for(const auto& N:JointNames)Names.Add(MakeShared<FJsonValueString>(N));O->SetArrayField(TEXT("extremities"),Names);return O;
}
