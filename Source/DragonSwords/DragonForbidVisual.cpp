#include "DragonForbidVisual.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "NiagaraComponent.h"
#include "Dom/JsonObject.h"
namespace {
double Smooth(double T){T=FMath::Clamp(T,0.,1.);return T*T*(3-2*T);}
FVector Direction(double A){return FVector(FMath::Cos(A),FMath::Sin(A),0);}
void Place(AActor* Actor,USceneComponent* Anchor,FTransform Desired)
{
    const FTransform Relative=Actor->GetRootComponent()->GetRelativeTransform();
    const FQuat Rotation=Desired.GetRotation()*Relative.GetRotation().Inverse();
    const FVector Scale=Desired.GetScale3D()/Relative.GetScale3D();
    Anchor->SetWorldTransform(FTransform(Rotation,Desired.GetLocation()-Rotation.RotateVector(Scale*Relative.GetLocation()),Scale));
}
}
bool FDragonForbidVisual::Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,FString& Error)
{
    Data=Definition;Mesh=Actual;
    if(!Actual||!Actual->GetSkeletalMeshAsset()){Error=TEXT("封咒術缺少受體自己的骨骼");return false;}
    Home=Actual->GetOwner()->GetActorTransform();bMap=Data->GetBoolField(TEXT("map"));bMiss=Data->GetBoolField(TEXT("miss"));
    Phase=Actual->GetPosition();bPauseBefore=Actual->bPauseAnims;
    FVector Sum=FVector::ZeroVector,Top(0,0,-DBL_MAX),Bone=Top;int32 Count=0;
    for(int32 I=0;I<Actual->GetNumBones();++I)
    {
        const FName N=Actual->GetBoneName(I);const auto P=Actual->GetBoneLocation(N);if(P.ContainsNaN())continue;
        Sum+=P;++Count;if(P.Z>Top.Z)Top=P;
        const FString Name=N.ToString().ToLower();
        if(Name==TEXT("head")||Name==TEXT("head_x")||Name==TEXT("head.x")||Name==TEXT("c_head.x")||Name==TEXT("c_head_x")||Name==TEXT("bip001 head"))
        {Bone=P;HeadBone=N.ToString();}
    }
    if(!Count){Error=TEXT("封咒術受體姿勢為空");return false;}
    if(HeadBone.IsEmpty()){Bone=Top;HeadBone=TEXT("highest_bone");}
    const double Ground=Home.GetLocation().Z;Height=FMath::Max(60.,Top.Z-Ground);
    if(bMap)
    {
        const auto B=Actual->GetSkeletalMeshAsset()->GetBounds();
        const double MeshTop=Actual->GetComponentTransform().TransformPosition(B.Origin+FVector(0,0,B.BoxExtent.Z)).Z;
        const double HH=FMath::Max(30.,Bone.Z-Ground);HeadAbove=FMath::Clamp(MeshTop-Bone.Z,.12*HH,.85*HH);
        Head=Bone+FVector(0,0,.5*HeadAbove);Height=Bone.Z+HeadAbove-Ground;
        Radius=FMath::Max(28.,FMath::Max(.22*Height,.85*HeadAbove));
    }
    else {Head=Bone+FVector(0,0,.08*Height);Radius=FMath::Max(28.,.22*Height);}
    Feet=Sum/Count;Feet.Z=Ground+2;CircleRadius=.62*FMath::Max(Height,140.);return true;
}
void FDragonForbidVisual::Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double Frame,FVector Center,FVector Camera)const
{
    if(!Effect||!Anchor||!Mesh.IsValid())return;
    FString Role;if(!Row->TryGetStringField(TEXT("hostile_status_role"),Role))return;
    const FVector Up=FVector::UpVector,Ground=Home.GetLocation(),DC=(Camera-Ground).GetSafeNormal2D();
    FTransform Desired=Effect->GetRootComponent()->GetRelativeTransform();Desired.SetRotation(FQuat::Identity);
    if(Role==TEXT("GSFX_SoulCircle")&&!bMap)
    {
        Desired.SetLocation(Feet);
        if(auto* FX=Effect->FindComponentByClass<UNiagaraComponent>())FX->SetVariableFloat(TEXT("User.MagicCircle_size"),2.4*CircleRadius);
    }
    else if(Role==TEXT("GSFX_HeadWrap")&&!bMap)
    {Desired.SetLocation(Head-Up*(.1*Height));Desired.SetScale3D(FVector(Radius/68.));}
    else if(Role.Contains(TEXT("Band"))||Role.Contains(TEXT("Wind")))
    {
        const int32 I=FCString::Atoi(*Role.Right(1));if(I<0||I>2)return;
        const double Tilts[]={38,-38,6};const double Tilt=FMath::DegreesToRadians(Tilts[I]);FVector P;
        if(!bMap)
        {
            const double R0=54+2*I,R1=68+2*I,F=FMath::Max(R0,Frame),Hit=84;
            const double A0=FMath::Atan2(DC.Y,DC.X)+PI/3+2*PI*I/3,AE=A0+2*PI*.75;
            const FVector E1=Direction(AE),E2=Direction(AE+PI/2)*FMath::Cos(Tilt)+Up*FMath::Sin(Tilt);
            if(F<=R1)
            {
                const double U=(F-R0)/14.,S=Smooth(U),A=A0+2*PI*.75*U,R=FMath::Lerp(CircleRadius,Radius,S);
                P=FMath::Lerp(Feet,Head,S);P.Z=Ground.Z+6+(Head.Z-Ground.Z-6)*(.25*U+.75*S);P+=Direction(A)*R;
            }
            else
            {
                const double T=(F-R1)/(Hit-R1),Theta=2*PI*1.4*FMath::Min(T,1.6);
                const double R=Radius*(bMiss?1+FMath::Max(0.,F-Hit+3)*.16:1-.18*Smooth(FMath::Min(T,1.)));
                P=Head+E1*(R*FMath::Cos(Theta))+E2*(R*FMath::Sin(Theta));if(bMiss)P+=Up*(FMath::Max(0.,F-Hit+3)*3);
            }
            if(auto* FX=Effect->FindComponentByClass<UNiagaraComponent>())FX->SetVariableFloat(TEXT("User.Trail_Width"),42*FMath::Max(.5,Height/185.));
        }
        else
        {
            const double Hit=Data->GetNumberField(TEXT("prototype_hit")),B0=Hit-30+2*I,B1=B0+14,F=FMath::Max(B0,Frame),FM=Hit-3;
            const FVector Right=FVector::CrossProduct(Up,DC).GetSafeNormal(),E1=(DC*FMath::Cos(PI/6)+Up*.5).GetSafeNormal();
            const FVector Up2=FVector::CrossProduct(E1,Right).GetSafeNormal(),E2=(Right*FMath::Cos(Tilt)+Up2*FMath::Sin(Tilt)).GetSafeNormal();
            const bool Far=(Ground-Center).Size2D()>30;
            const double Angle=Far?FMath::Atan2(Ground.Y-Center.Y,Ground.X-Center.X):FMath::Atan2(DC.Y,DC.X)+PI/2;
            const double A=Angle+(Far?FMath::DegreesToRadians((I-1)*40.):2*PI*I/3);
            FVector Start=(Far?Center:Ground)+Direction(A)*40;Start.Z=Center.Z+4;
            const FVector DS=(Start-Head).GetSafeNormal();const double T0=FMath::Atan2(FVector::DotProduct(E2,DS),FVector::DotProduct(E1,DS))+FMath::DegreesToRadians(25.);
            auto Orbit=[&](double T,double R){return Head+E1*(R*FMath::Cos(T))+E2*(R*FMath::Sin(T));};
            const FVector Q=Orbit(T0,Radius),Tangent=(-E1*FMath::Sin(T0)+E2*FMath::Cos(T0)).GetSafeNormal();
            const FVector C1=Start+Up*70+(Q-Start).GetSafeNormal()*20,C2=Q-Tangent*70;
            const double W=2*PI*1.4/(Hit-B1);
            if(F<=B1)
            {
                const double S=FMath::Pow((F-B0)/14.,1.4),M=1-S;P=Start*(M*M*M)+C1*(3*M*M*S)+C2*(3*M*S*S)+Q*(S*S*S);
            }
            else if(bMiss&&F>FM)
            {
                const double T=T0+W*(FM-B1),Dt=F-FM;const FVector M=Orbit(T,Radius),TG=(-E1*FMath::Sin(T)+E2*FMath::Cos(T)).GetSafeNormal();
                P=M+TG*(W*Radius*Dt)+(M-Head).GetSafeNormal()*(.5*W*Radius*Dt)+Up*(2.5*Dt);
            }
            else
            {
                double Theta=T0+W*(FMath::Min(F,Hit)-B1);const double R=bMiss?Radius:Radius*(1-.08*Smooth(FMath::Min((F-B1)/(Hit-B1),1.)));
                if(!bMiss&&F>Hit){const double D=F-Hit,WS=2*PI*1.4/24;Theta+=WS*D+(W-WS)*6*(1-FMath::Exp(-D/6));}
                P=Orbit(Theta,R);
            }
        }
        Desired.SetLocation(P);
    }
    else return;
    Place(Effect,Anchor,Desired);
}
void FDragonForbidVisual::Body(double Frame,double Hit,FVector Center,FVector Camera)
{
    if(!bMap||!Mesh.IsValid())return;
    // CC map uses the recipient's existing idle plus its authored recoil/dodge.
    // No donor animation, attack logic or status write is introduced here.
    auto* A=Mesh->GetOwner();A->SetActorTransform(Home);Mesh->bPauseAnims=true;
    double T=Phase+Frame/24.;if(const auto* Single=Mesh->GetSingleNodeInstance())if(const auto* Anim=Single->GetAnimationAsset())T=FMath::Fmod(T,Anim->GetPlayLength());
    Mesh->SetPosition(T,false);Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
    const double D=Frame-Hit;
    if(bMiss)
    {
        const FVector Out=(Home.GetLocation()-Center).GetSafeNormal2D();
        const FVector Side=FVector::CrossProduct(FVector::UpVector,Out.IsNearlyZero()?(Camera-Home.GetLocation()).GetSafeNormal2D():Out).GetSafeNormal();
        const double K=D<-6?0:D<-3?(D+6)/3:D<6?1:D<16?(16-D)/10:0;
        A->SetActorLocation(Home.GetLocation()+Side*32*K);
    }
    else
    {
        const double K=D<0?0:D<2?D/2:D<9?(9-D)/7:0;
        auto R=Home.Rotator();R.Pitch-=5*K;A->SetActorRotation(R);
    }
}
void FDragonForbidVisual::Restore()
{if(bRestored)return;bRestored=true;if(bMap&&Mesh.IsValid()){Mesh->bPauseAnims=bPauseBefore;Mesh->GetOwner()->SetActorTransform(Home);}}
TSharedRef<FJsonObject> FDragonForbidVisual::Diagnostics()const
{
    auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("head"),Head.ToString());D->SetStringField(TEXT("feet"),Feet.ToString());D->SetNumberField(TEXT("height"),Height);D->SetNumberField(TEXT("wrap_radius"),Radius);
    D->SetNumberField(TEXT("head_above"),HeadAbove);D->SetStringField(TEXT("head_bone"),HeadBone);D->SetBoolField(TEXT("miss"),bMiss);D->SetBoolField(TEXT("map"),bMap);D->SetBoolField(TEXT("restored"),bRestored);
    D->SetStringField(TEXT("mesh"),Mesh.IsValid()?GetPathNameSafe(Mesh->GetSkeletalMeshAsset()):TEXT(""));return D;
}
