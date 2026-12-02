#include "DragonStatusVisual.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "NiagaraComponent.h"
#include "Dom/JsonObject.h"
namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* K){const auto& A=O->GetArrayField(K);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
double Smooth(double U){U=FMath::Clamp(U,0.,1.);return U*U*(3-2*U);}
double Curve(const TSharedPtr<FJsonObject>& C,const TCHAR* K,double F,double Default=0)
{
    const TArray<TSharedPtr<FJsonValue>>* Keys=nullptr;if(!C||!C->TryGetArrayField(K,Keys)||Keys->IsEmpty())return Default;
    const auto* A=&(*Keys)[0]->AsArray();if(F<=(*A)[0]->AsNumber())return (*A)[1]->AsNumber();
    for(int32 I=1;I<Keys->Num();++I){const auto& B=(*Keys)[I]->AsArray();if(F<=B[0]->AsNumber())return FMath::Lerp((*A)[1]->AsNumber(),B[1]->AsNumber(),(F-(*A)[0]->AsNumber())/(B[0]->AsNumber()-(*A)[0]->AsNumber()));A=&B;}return (*A)[1]->AsNumber();
}
FTransform Pose(const TSharedPtr<FJsonObject>& Row,double F)
{
    const auto C=Row->GetObjectField(TEXT("native_transform_curves"));
    return FTransform(FRotator(Curve(C,TEXT("Rotation.Y"),F),Curve(C,TEXT("Rotation.Z"),F),Curve(C,TEXT("Rotation.X"),F)),
        FVector(Curve(C,TEXT("Location.X"),F),Curve(C,TEXT("Location.Y"),F),Curve(C,TEXT("Location.Z"),F)),
        FVector(Curve(C,TEXT("Scale.X"),F,1),Curve(C,TEXT("Scale.Y"),F,1),Curve(C,TEXT("Scale.Z"),F,1)));
}
double Bucket(double Value,std::initializer_list<double> Values){double Best=*Values.begin();for(double V:Values)if(FMath::Abs(V-Value)<FMath::Abs(Best-Value))Best=V;return Best;}
FVector WarpPoint(FVector P,FVector SourceStart,FVector SourceEnd,FVector Start,FVector End,FVector SourceCamera,FVector Camera)
{
    const FVector SD=SourceEnd-SourceStart,D=End-Start;const double SL=FMath::Max(.01,SD.Length());
    const FVector SX=SD/SL,X=D.GetSafeNormal(),SY=FVector::CrossProduct(SX,(SourceCamera-(SourceEnd+SourceStart)*.5).GetSafeNormal()).GetSafeNormal();
    const FVector Y=FVector::CrossProduct(X,(Camera-(End+Start)*.5).GetSafeNormal()).GetSafeNormal();
    const FVector SZ=FVector::CrossProduct(SX,SY),Z=FVector::CrossProduct(X,Y),V=P-SourceStart;
    return Start+(X*FVector::DotProduct(V,SX)+Y*FVector::DotProduct(V,SY)+Z*FVector::DotProduct(V,SZ))*(D.Length()/SL);
}
}
bool FDragonStatusVisual::Initialize(const TSharedPtr<FJsonObject>& Definition,USkeletalMeshComponent* Actual,FVector Caster,FVector Camera,FString& Error)
{
    Data=Definition;Mesh=Actual;if(!Mesh.IsValid()||!Mesh->GetSkeletalMeshAsset()){Error=TEXT("狀態特效缺少實際角色骨骼");return false;}
    Spell=Data->GetIntegerField(TEXT("spell"));bMap=Data->GetBoolField(TEXT("map"));Home=Mesh->GetOwner()->GetActorTransform();
    SourceHome=Vec(Data->GetObjectField(TEXT("source_transform")),TEXT("location"));OriginalPhase=Mesh->GetPosition();bPauseBefore=Mesh->bPauseAnims;
    TArray<FVector> All,Candidates;TArray<FString> Names;FBox Bounds(ForceInit);double Head=0;
    for(int32 I=0;I<Mesh->GetNumBones();++I)
    {
        const FName Name=Mesh->GetBoneName(I);const FString Text=Name.ToString().ToLower();const FVector P=Mesh->GetBoneLocation(Name);if(P.ContainsNaN())continue;
        All.Add(P);Bounds+=P;
        if(Text==TEXT("head")||Text==TEXT("head_x")||Text==TEXT("head.x")||Text==TEXT("c_head.x")||Text==TEXT("c_head_x"))Head=P.Z-Home.GetLocation().Z;
        bool Skip=false;for(const TCHAR* S:{TEXT("root"),TEXT("ik"),TEXT("pole"),TEXT("target"),TEXT("twist"),TEXT("helper"),TEXT("socket"),TEXT("attach"),TEXT("weapon"),TEXT("prop")})Skip|=Text.Contains(S);
        if(!Skip){Candidates.Add(P);Names.Add(Name.ToString());}
    }
    if(All.IsEmpty()||Candidates.IsEmpty()){Error=TEXT("狀態特效角色姿勢沒有可用骨骼");return false;}
    const FVector Extent=Bounds.GetSize();Size=FMath::Max(40.,FMath::Max(Bounds.Max.Z-Home.GetLocation().Z,FMath::Max(Extent.X,Extent.Y)));
    ArcScale=FMath::Max(bMap?1.:0.,Bucket(Size/185.,{.5,.75,1.,1.5,2.,3.}));
    FVector Mean=FVector::ZeroVector;for(const auto& P:All)Mean+=P;Mean/=All.Num();
    const auto B=Mesh->GetSkeletalMeshAsset()->GetBounds();const double MeshTop=Mesh->GetComponentTransform().TransformPosition(B.Origin+FVector(0,0,B.BoxExtent.Z)).Z-Home.GetLocation().Z;
    if(Head<=0)Head=Bounds.Max.Z-Home.GetLocation().Z;
    Top=Head>0&&MeshTop>1.02*Head&&MeshTop<1.9*Head?MeshTop:Head*(bMap?1.3:1.)+(bMap?0:24);
    Top=FMath::Max(Top,40.);
    FVector CandidateMean=FVector::ZeroVector;for(const auto& P:Candidates)CandidateMean+=P;CandidateMean/=Candidates.Num();
    TSet<int32> Chosen;
    for(int32 K=0;K<FMath::Min(6,Candidates.Num());++K)
    {
        int32 Pick=-1;double Best=-1;
        for(int32 I=0;I<Candidates.Num();++I)if(!Chosen.Contains(I))
        {double D=Points.IsEmpty()?FVector::DistSquared(Candidates[I],CandidateMean):DBL_MAX;for(const auto& P:Points)D=FMath::Min(D,FVector::DistSquared(P,Candidates[I]));if(D>Best){Best=D;Pick=I;}}
        Chosen.Add(Pick);Points.Add(Candidates[Pick]);PointNames.Add(Names[Pick]);
    }
    while(Points.Num()<6){Points.Add(Points.Last());PointNames.Add(PointNames.Last());}
    const FVector TowardCaster=(Caster-Home.GetLocation()).GetSafeNormal2D(),TowardCamera=(Camera-Home.GetLocation()).GetSafeNormal2D();
    const FVector Direction=bMap?(FVector::UpVector*.95+TowardCaster*.15+TowardCamera*.1).GetSafeNormal():(TowardCaster*.8+TowardCamera*.35).GetSafeNormal();
    Orb=FVector(Mean.X,Mean.Y,Home.GetLocation().Z+(bMap?1.:.72)*(Bounds.Max.Z-Home.GetLocation().Z))+Direction*((bMap?1.6:.5)*FMath::Min(Size,400.)+30);
    if(Spell==21)SourceOrb=Vec(Data,TEXT("source_orb"));return true;
}
void FDragonStatusVisual::BindArcs(UNiagaraComponent* FX)const
{
    if(Spell!=21||!FX)return;
    FX->SetVariableFloat(TEXT("User.Scale"),ArcScale);FX->SetVariableFloat(TEXT("User.SpawnRate"),1.4*FMath::Pow(ArcScale,1.5));
}
void FDragonStatusVisual::Body(double Frame,double Release,bool bHit)
{
    if(Spell!=21||!Mesh.IsValid()||!bHit)return;
    // Only this presentation owns the proxy's phase. Actual status was already
    // committed by the original field processor, and is never set here.
    if(bMap)
    {
        Mesh->bPauseAnims=true;double Phase=OriginalPhase+FMath::Max(0.,Frame-Release)/24.;
        if(const auto* Single=Mesh->GetSingleNodeInstance())if(const auto* Anim=Single->GetAnimationAsset())Phase=FMath::Fmod(Phase,Anim->GetPlayLength());
        Mesh->SetPosition(Phase,false);Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
    }
    const auto C=Data->GetObjectField(TEXT("body_curves"));
    const FVector R=Vec(Data->GetObjectField(TEXT("source_transform")),TEXT("rotation"));
    const FRotator Delta(Curve(C,TEXT("Rotation.Y"),Frame,R.Y)-R.Y,Curve(C,TEXT("Rotation.Z"),Frame,R.Z)-R.Z,Curve(C,TEXT("Rotation.X"),Frame,R.X)-R.X);
    Mesh->GetOwner()->SetActorRotation(Delta.Quaternion()*Home.GetRotation());
    const double Z=Curve(C,TEXT("Location.Z"),Frame,SourceHome.Z)-SourceHome.Z;
    Mesh->GetOwner()->SetActorLocation(Home.GetLocation()+FVector(0,0,Z));
}
void FDragonStatusVisual::Apply(AActor* Effect,USceneComponent* Anchor,const TSharedPtr<FJsonObject>& Row,double F,FVector Launch,FVector Center,FVector Camera,FQuat Basis)const
{
    if(!Effect||!Anchor||!Mesh.IsValid())return;
    FString Role;if(!Row->TryGetStringField(TEXT("status_role"),Role)||Row->HasTypedField<EJson::Object>(TEXT("attachment")))return;
    const FTransform Native=Pose(Row,F);FTransform Desired=Native;const auto T=Data->GetObjectField(TEXT("timeline"));
    const FVector Ground=Home.GetLocation();double Arrival=bMap?T->GetObjectField(Spell==20?TEXT("at"):TEXT("arrive"))->GetNumberField(TEXT("Char_Hano")):T->GetNumberField(TEXT("arrive"));
    const FVector Hub=Center+FVector(0,0,Spell==20?185:200);FVector P=Native.GetLocation();bool Billboard=true;
    if(Role==TEXT("main_projectile"))
    {
        const double U=FMath::Clamp((F-22)/14.,0.,1.);P=FMath::Lerp(Launch,Hub,Smooth(U))+FVector(0,0,(Spell==20?45:50)*FMath::Sin(PI*U));
        if(Spell==20){const FVector D=Hub-Launch;P+=FVector(-D.Y,D.X,0).GetSafeNormal()*25*FMath::Sin(PI*U);Billboard=false;}
    }
    else if(Spell==20)
    {
        const double K=Top/Data->GetNumberField(TEXT("source_top"));
        if(Role.Contains(TEXT("Herb")))
        {
            Billboard=false;const int32 Part=Role==TEXT("GSFX_HerbTrail")?0:FCString::Atoi(*Role.Right(1));const double Rise=bMap?26:30;
            FVector Incoming=(bMap?Center:Launch)-Ground;if(Incoming.Size2D()<20)Incoming=Launch-Ground;
            const double A0=FMath::Atan2(Incoming.Y,Incoming.X),AC=FMath::Atan2(Camera.Y-Ground.Y,Camera.X-Ground.X),Sign=FMath::Sin(AC-A0)>=0?1:-1;
            auto Helix=[&](double U)
            {
                U=FMath::Clamp(U,0.,1.);const double Angle=A0+Sign*(2*PI*1.25*(.85*U+.15*Smooth(U))+Part*2*PI/3*Smooth(U/.3));
                const double Radius=(bMap?FMath::Max(40.,.42*Top):50*K)*(1-.15*FMath::Sin(PI*U))+(bMap?.16*Top:30*K)*U*U*U;
                const double StartZ=bMap?.1*Top:18*K,EndZ=bMap?1.08*Top:Top+15*K;
                return Ground+FVector(Radius*FMath::Cos(Angle),Radius*FMath::Sin(Angle),StartZ+(EndZ-StartZ)*(.7*U+.3*Smooth(U)));
            };
            P=Helix((F-Arrival)/Rise);
            if(Part==0&&F<=Arrival)
            {
                const FVector Start=bMap?Hub:Launch,End=Helix(0),D=End-Start;const double U=FMath::Clamp((F-(bMap?Arrival-10:44))/(bMap?10:Arrival-44),0.,1.);
                P=FMath::Lerp(Start,End,Smooth(U))+FVector(0,0,(bMap?20:55)*FMath::Sin(PI*U))+FVector(-D.Y,D.X,0).GetSafeNormal()*(bMap?18:30)*FMath::Sin(PI*U);
            }
        }
        else P=Ground+Basis.RotateVector((P-SourceHome)*K);
    }
    else if(Role.Contains(TEXT("_Str")))
    {
        FString Left,Right;Role.Split(TEXT("_Str"),&Left,&Right);Right.RemoveFromStart(TEXT("H"));const int32 Index=FCString::Atoi(*Right);
        if(!Points.IsValidIndex(Index))return;const auto& A=Data->GetArrayField(TEXT("source_points"))[Index]->AsArray();const FVector SP(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber());
        const FVector SourceCamera=Vec(Data,TEXT("source_camera"));
        const FVector N0=Native.GetLocation(),N1=N0+Native.GetRotation().RotateVector(FVector::ForwardVector)*(Native.GetScale3D().X*100/1.04);
        const FVector P0=WarpPoint(N0,SP,SourceOrb,Points[Index],Orb,SourceCamera,Camera),P1=WarpPoint(N1,SP,SourceOrb,Points[Index],Orb,SourceCamera,Camera),D=P1-P0;
        const double SK=Data->GetObjectField(TEXT("source_para"))->GetNumberField(TEXT("k"));
        Desired=FTransform(FRotationMatrix::MakeFromXY(D.GetSafeNormal(),Camera-(P0+P1)*.5).ToQuat(),P0,FVector(D.Length()/100*1.04,1,Native.GetScale3D().Z*ArcScale/SK));Billboard=false;P=P0;
    }
    else
    {
        const double K=ArcScale/Data->GetObjectField(TEXT("source_para"))->GetNumberField(TEXT("k"));
        if(Role==TEXT("GSFX_Orb")&&F<=Arrival)
        {
            const FVector Start=bMap?Hub:Launch;const double StartFrame=bMap?Arrival-10:44,U=FMath::Clamp((F-StartFrame)/(Arrival-StartFrame),0.,1.);
            P=FMath::Lerp(Start,Orb,Smooth(U))+FVector(0,0,(bMap?25:35)*FMath::Sin(PI*U));
            if(!bMap){const FVector D=Orb-Start;P+=FVector(-D.Y,D.X,0).GetSafeNormal()*18*FMath::Sin(PI*U);}
        }
        else P=Orb+Basis.RotateVector((P-SourceOrb)*K);
        if(!bMap)Desired.SetScale3D(Native.GetScale3D()*FVector(K,1,K));
    }
    Desired.SetLocation(P);if(Billboard)Desired.SetRotation(bMap?FRotationMatrix::MakeFromZ(Camera-P).ToQuat():FRotationMatrix::MakeFromYZ(Camera-P,FVector::UpVector).ToQuat());
    if(!Billboard&&!Role.Contains(TEXT("_Str")))Desired.SetRotation(Basis*Native.GetRotation());
    // Parent compensation preserves sequencer-owned relative tracks even when
    // the world evaluates them again after this component's update.
    const FTransform Relative=Effect->GetRootComponent()->GetRelativeTransform();
    const FQuat ParentRotation=Desired.GetRotation()*Relative.GetRotation().Inverse();
    const FVector ParentScale=Desired.GetScale3D()/Relative.GetScale3D();
    // Inverse()*Desired is not exact for a rotated nonuniform-scale SRT.
    // Solve UE's actual child*parent composition directly, including location.
    const FVector ParentLocation=Desired.GetLocation()-ParentRotation.RotateVector(ParentScale*Relative.GetLocation());
    Anchor->SetWorldTransform(FTransform(ParentRotation,ParentLocation,ParentScale));
}
void FDragonStatusVisual::Restore()
{
    if(bRestored)return;bRestored=true;if(!Mesh.IsValid())return;
    if(Spell==21){Mesh->bPauseAnims=bPauseBefore;Mesh->GetOwner()->SetActorTransform(Home);}
}
TSharedRef<FJsonObject> FDragonStatusVisual::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("spell"),Spell);O->SetNumberField(TEXT("height"),Top);O->SetNumberField(TEXT("size"),Size);O->SetNumberField(TEXT("arc_scale"),ArcScale);
    O->SetStringField(TEXT("orb"),Orb.ToString());O->SetStringField(TEXT("ground"),Home.GetLocation().ToString());
    O->SetStringField(TEXT("mesh"),Mesh.IsValid()?GetPathNameSafe(Mesh->GetSkeletalMeshAsset()):TEXT(""));O->SetNumberField(TEXT("pose_phase"),Mesh.IsValid()?Mesh->GetPosition():-1);O->SetBoolField(TEXT("restored"),bRestored);
    TArray<TSharedPtr<FJsonValue>> Names;for(const auto& N:PointNames)Names.Add(MakeShared<FJsonValueString>(N));O->SetArrayField(TEXT("extremities"),Names);return O;
}
