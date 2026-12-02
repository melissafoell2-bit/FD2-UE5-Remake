#include "DragonMapSpellVfx.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "CineCameraActor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Dom/JsonObject.h"
namespace {
FVector Vec(const TSharedPtr<FJsonObject>& O,const TCHAR* K){const auto& A=O->GetArrayField(K);return {A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber()};}
double Smooth(double X){X=FMath::Clamp(X,0.,1.);return X*X*(3-2*X);}
double Curve(double T,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(T-A->X)/(B->X-A->X));
    return (Keys.end()-1)->Y;
}
void Billboard(AActor* A,FVector P,FVector Camera,double Scale)
{A->SetActorTransform(FTransform(FRotationMatrix::MakeFromZ(Camera-P).ToQuat(),P,FVector(Scale,Scale,1)));}
}
bool UDragonMapSpellVfx::PrepareBuff(FString& Error)
{
    if(!Camera.IsValid()||Targets.Num()!=Buff.Recipients.Num()){Error=TEXT("強化術實際目標或固定機位缺失");return false;}
    for(auto& E:Effects)
    {
        const TSharedPtr<FJsonObject>* W=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("buff_weapon"),W))E.BuffWeaponIndex=(*W)->GetIntegerField(TEXT("index"));
        const TSharedPtr<FJsonObject>* Echo=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("pose_echo"),Echo))
        {
            auto* Material=Cast<UMaterialInterface>(FSoftObjectPath((*Echo)->GetStringField(TEXT("material"))).ResolveObject());
            auto* Mesh=E.Actor->FindComponentByClass<USkeletalMeshComponent>();
            if(!DragonConfigurePoseEcho(Mesh,RecipientMeshes.FindRef(E.RecipientSlot).Get(),Material,Error))return false;
            E.BuffMaterial=Mesh->CreateDynamicMaterialInstance(0);
            if(!E.BuffMaterial.IsValid()){Error=TEXT("速度術殘影實例材質未建立");return false;}
            for(int32 I=0;I<Mesh->GetNumMaterials();++I)Mesh->SetMaterial(I,E.BuffMaterial.Get());Materials.AddUnique(E.BuffMaterial.Get());
        }
        // The same receipt controls every effect. A MISS never acquires an
        // aura, ghost, success icon or a second stat/HP operation.
        if(const auto* M=Buff.Find(E.RecipientSlot);M&&M->bMiss)
        {
            TInlineComponentArray<USceneComponent*> Components(E.Actor.Get());for(auto* C:Components)C->SetVisibility(false,true);
            E.bRecipientAbsent=true;
        }
    }
    const int32 OriginalEffects=Effects.Num();
    for(int32 I=12;I<Buff.Weapons.Num();++I)for(int32 K=0;K<OriginalEffects;++K)if(Effects[K].BuffWeaponIndex==I%12)
    {
        auto E=Effects[K];FActorSpawnParameters P;P.Owner=GetOwner();P.Template=E.Actor.Get();P.ObjectFlags|=RF_Transient;
        auto* A=GetWorld()->SpawnActor<AActor>(E.Actor->GetClass(),FTransform::Identity,P);
        if(!A){Error=TEXT("強化術額外有效目標的共享武器實例建立失敗");return false;}
        auto* Anchor=NewObject<USceneComponent>(GetOwner());Anchor->SetMobility(EComponentMobility::Movable);GetOwner()->AddInstanceComponent(Anchor);Anchor->RegisterComponent();
        A->GetRootComponent()->SetMobility(EComponentMobility::Movable);A->AttachToComponent(Anchor,FAttachmentTransformRules::KeepWorldTransform);
        E.Actor=A;E.Anchor=Anchor;E.BuffWeaponIndex=I;Effects.Add(E);BuffExtraActors.Add(A);
    }
    UpdateBuff(0);return true;
}
void UDragonMapSpellVfx::UpdateBuff(double Frame)
{
    const FVector CameraPosition=Camera->GetActorLocation(),Right=Camera->GetActorRightVector().GetSafeNormal2D();
    for(auto& U:Targets)if(Buff.Spell==19)U.PoseHistory.Capture(RecipientMeshes.FindRef(U.Result.Slot).Get(),Frame);
    auto Chest=[&](const FDragonMapSpellUnit& U){return U.Ground+FVector(0,0,72)+(CameraPosition-U.Ground).GetSafeNormal2D()*6;};
    auto Orbit=[&](const FDragonBuffWeapon& W,double F,FVector& Position,FVector& Axis)
    {
        const double Angle=W.Phase+Buff.OrbitAngle(F),U=Smooth((F-33)/44.);
        const FVector Radial=Basis.RotateVector(FVector(FMath::Cos(Angle),FMath::Sin(Angle),0));
        Position=Center+FVector(0,0,70+25*U+5*FMath::Sin(3*W.Phase))+Radial*(185-15*U);
        Axis=(FVector::UpVector*FMath::Cos(FMath::DegreesToRadians(12.))+Radial*FMath::Sin(FMath::DegreesToRadians(12.))).GetSafeNormal();
    };
    for(auto& E:Effects)if(!E.bRecipientAbsent&&E.Actor.IsValid()&&E.Anchor.IsValid())
    {
        const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==E.RecipientSlot;});
        const auto* M=Buff.Find(E.RecipientSlot);auto* A=E.Actor.Get();
        if(E.SurfaceMesh.IsValid())
        {
            const auto* Surface=E.SurfaceMesh.Get();const auto Attachment=E.Definition->GetObjectField(TEXT("attachment"));
            E.Anchor->SetWorldTransform(FTransform(Surface->GetComponentQuat(),Surface->GetComponentLocation(),Vec(Attachment,TEXT("source_socket_scale"))));
        }
        if(E.BuffWeaponIndex>=0)
        {
            const auto& W=Buff.Weapons[E.BuffWeaponIndex];const auto D=E.Definition->GetObjectField(TEXT("buff_weapon"));
            const auto* Recipient=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==W.Slot;});if(!Recipient)continue;
            const FString Kind=D->GetStringField(TEXT("kind"));const FVector End=Chest(*Recipient);FVector Release,AxisRelease;Orbit(W,W.Release,Release,AxisRelease);
            E.Anchor->SetWorldTransform(FTransform::Identity);
            if(Kind==TEXT("mesh"))
            {
                const double On=33+W.Index,Scale0=D->GetNumberField(TEXT("scale"));FVector P,Z;double Scale=0;
                if(Frame<=W.Release)
                {
                    Orbit(W,Frame,P,Z);const double App=Frame<On?0:1-FMath::Pow(1-FMath::Clamp((Frame-On)/6.,0.,1.),3);
                    Scale=FMath::Max(.001,Scale0*App);
                }
                else
                {
                    const double T=FMath::Clamp((Frame-W.Release)/9.,0.,1.),Ease=T*T;P=FMath::Lerp(Release,End,Ease);
                    Z=FMath::Lerp(AxisRelease,(End-Release).GetSafeNormal(),Smooth(T*2)).GetSafeNormal();Scale=FMath::Max(.001,Scale0*(1-.85*Ease));
                }
                FVector Face=(CameraPosition-P).GetSafeNormal2D();Face=(Face-Z*FVector::DotProduct(Face,Z)).GetSafeNormal();
                if(Frame<=W.Release)
                {const double Sway=FMath::DegreesToRadians(20.)*FMath::Sin(2*PI*Frame/30+1.7*W.Phase);Face=(Face*FMath::Cos(Sway)+FVector::CrossProduct(Z,Face)*FMath::Sin(Sway)).GetSafeNormal();}
                const FQuat R=D->GetBoolField(TEXT("thin_x"))?FRotationMatrix::MakeFromZX(Z,Face).ToQuat():FRotationMatrix::MakeFromZY(Z,Face).ToQuat();
                A->SetActorTransform(FTransform(R,P-R.RotateVector(Vec(D,TEXT("origin"))*Scale),FVector(Scale)));
                A->SetActorHiddenInGame(Frame<On||Frame>W.Arrival);
            }
            else if(Kind==TEXT("trail"))
            {
                const double Lag=D->GetNumberField(TEXT("lag")),F=Frame-Lag,T=FMath::Clamp((F-W.Release)/9.,0.,1.);
                Billboard(A,FMath::Lerp(Release,End,T*T),CameraPosition,Lag==1?.07:.05);A->SetActorHiddenInGame(F<W.Release||F>W.Arrival);
            }
            else
            {
                Billboard(A,End,CameraPosition,Curve(Frame-W.Arrival,{{-1,.001},{0,.24},{3,.001}}));A->SetActorHiddenInGame(Recipient->Result.bMiss||Frame<W.Arrival-1||Frame>W.Arrival+3);
            }
        }
        const TSharedPtr<FJsonObject>* Drop=nullptr;
        if(U&&M&&E.Definition->TryGetObjectField(TEXT("buff_drop"),Drop))
        {
            const double Lag=(*Drop)->GetNumberField(TEXT("lag")),F=Frame-Lag,Start=M->Hit-9,T=FMath::Clamp((F-Start)/9.,0.,1.),Ease=.5*T*T+.5*T;
            const FVector End=Chest(*U),From=Center+FVector(0,0,55)+(End-Center).GetSafeNormal2D()*27;
            const FVector P=FMath::Lerp(From,End,Ease)+FVector(0,0,30*FMath::Sin(PI*T));E.Anchor->SetWorldTransform(FTransform::Identity);
            if((*Drop)->GetStringField(TEXT("kind"))==TEXT("bubble"))A->SetActorTransform(FTransform(FQuat::Identity,P,FVector(26./125*(1-.6*Ease))));
            else Billboard(A,P,CameraPosition,Lag==0?.16:Lag==1?.08:.055);
            A->SetActorHiddenInGame(U->Result.bMiss||F<Start||F>=M->Hit);
        }
        bool Icon=false;E.Definition->TryGetBoolField(TEXT("buff_icon"),Icon);
        if(Icon&&U)
        {
            const double Age=Frame-U->NumberFrame,Scale=Curve(Age,{{0,.2},{2,1.25},{5,1},{35,1},{39,0}}),Rise=Curve(Age,{{0,0},{2,8},{5,14},{35,28},{39,31}});
            const auto Style=Data->GetObjectField(TEXT("number_style"));const int32 Digits=FString::Printf(TEXT("+%lld"),U->DisplayAmount).Len();
            const double Offset=(Digits*Style->GetNumberField(TEXT("world_size"))*.6+Style->GetNumberField(TEXT("icon_gap_cm")))*.5;
            const FVector P=U->Ground+Basis.RotateVector(FVector(0,Style->GetNumberField(TEXT("offset_y")),FMath::Max(Style->GetNumberField(TEXT("base_z")),U->HeadHeight+16)+U->NumberStaggerZ+Rise))-Right*Offset*Scale;
            E.Anchor->SetWorldTransform(FTransform::Identity);
            const double Size=Style->GetNumberField(TEXT("icon_size_cm"))/100*Scale;
            A->SetActorTransform(FTransform(FRotationMatrix::MakeFromZX(CameraPosition-P,Camera->GetActorRightVector()).ToQuat(),P,FVector(Size,Size,1)));
            A->SetActorHiddenInGame(U->Result.bMiss||Age<0||Age>=39);
        }
        const TSharedPtr<FJsonObject>* Echo=nullptr;
        if(U&&M&&E.Definition->TryGetObjectField(TEXT("pose_echo"),Echo))
        {
            const double Part=(*Echo)->GetNumberField(TEXT("part")),Start=M->Hit+2+Part,End=Start+7-2*Part,Sign=M->Ordinal%2==0?1:-1;
            const auto* Live=RecipientMeshes.FindRef(U->Result.Slot).Get();const FVector Z=(FVector::UpVector+Right*(Sign*FMath::Tan(FMath::DegreesToRadians(8.)))).GetSafeNormal();
            const FQuat R=FRotationMatrix::MakeFromZX(Z,Live->GetForwardVector()).ToQuat();
            const double T=FMath::Clamp((Frame-Start)/4.,0.,1.);const FVector P=Live->GetComponentLocation()+Right*(Sign*22*(.15+.85*(1-FMath::Square(1-T))));
            E.Anchor->SetWorldTransform(FTransform::Identity);A->SetActorTransform(FTransform(R,P,Live->GetComponentScale()));
            DragonUpdatePoseEcho(A->FindComponentByClass<USkeletalMeshComponent>(),U->PoseHistory,Frame-(*Echo)->GetNumberField(TEXT("lag_frames")));
            if(E.BuffMaterial.IsValid())for(int32 I=0;I<5;++I)E.BuffMaterial->SetScalarParameterValue(FName(*FString::Printf(TEXT("CC_GSM19G%d"),I)),Curve(Frame-(M->Hit+2),{{-1,0},{0,1},{2,.9},{7,0}}));
            A->SetActorHiddenInGame(U->Result.bMiss||Frame<Start||Frame>End);
        }
        const FString Label=E.Definition->GetStringField(TEXT("label"));
        if(E.bProceduralBuffDart)
        {
            auto At=[&](double F){const double T=FMath::Clamp((F-22)/7.,0.,1.);return FMath::Lerp(ProjectileStart,ProjectileEnd,Smooth(FMath::Pow(T,.7)))+FVector(0,0,35*FMath::Sin(PI*T));};
            const FVector Tip=At(Frame),Base=FMath::Lerp(Tip,At(Frame-1),.45),D=Tip-Base;
            const auto Native=A->GetRootComponent()->GetRelativeTransform();
            A->SetActorHiddenInGame(Frame<22||Frame>29||D.IsNearlyZero());
            if(!D.IsNearlyZero())
            {
                const FTransform Desired(FRotationMatrix::MakeFromXY(D.GetSafeNormal(),CameraPosition-(Tip+Base)*.5).ToQuat(),Base,FVector(D.Length()/100*1.04,1,Label==TEXT("GSFX_Dart")?.06:.18));
                E.Anchor->SetWorldTransform(Native.Inverse()*Desired);
            }
        }
    }
}
