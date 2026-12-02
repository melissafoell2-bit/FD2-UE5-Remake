#include "DragonMapSpellVfx.h"
#include "Animation/AnimSequence.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "CineCameraActor.h"
#include "Engine/DirectionalLight.h"
#include "Engine/PointLight.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Dom/JsonObject.h"

namespace {
double Smooth(double X){X=FMath::Clamp(X,0.,1.);return X*X*(3-2*X);}
double Sample(double T,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();if(T<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)if(T<=B->X)return FMath::Lerp(A->Y,B->Y,(T-A->X)/(B->X-A->X));
    return (Keys.end()-1)->Y;
}
void RewindSetSceneLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}
// The accepted source integrates its acceleration in half-frame steps.
double HandAngle(double T,const FDragonRewindMoment& M,double Speed,double Initial)
{
    double Angle=Initial;
    for(double F=M.Show;F<T;F+=.5)
    {
        const double W=F<M.Show+6?20+(Speed-20)*Smooth((F-M.Show)/6):F<M.Hit-3?Speed:Speed*FMath::Max(0.,1-(F-M.Hit+3)/4);
        Angle+=W*FMath::Min(.5,T-F);
    }
    return Angle;
}
void SetPose(AActor* Actor,FVector P,FQuat R,FVector Scale)
{Actor->SetActorTransform(FTransform(R,P,Scale));}
void Dart(AActor* Actor,FVector A,FVector B,FVector Camera,double Frame,double Start,double End,double Width)
{
    const double F=FMath::Clamp(Frame,Start,End);
    const FVector P=FMath::Lerp(A,B,Smooth((F-Start)/(End-Start)));
    const FVector Previous=FMath::Lerp(A,B,Smooth((FMath::Max(Start,F-1.8)-Start)/(End-Start)));
    const FVector Tip=P,Base=FMath::Lerp(Previous,P,.18),D=Tip-Base;
    Actor->SetActorHiddenInGame(Frame<Start||Frame>End||D.IsNearlyZero());
    if(D.IsNearlyZero())return;
    // Native SM_SYStreak extends from local X=0 to X=1 metre.
    const FVector X=D.GetSafeNormal(),View=Camera-(Base+Tip)*.5,Y=(View-X*FVector::DotProduct(View,X)).GetSafeNormal();
    SetPose(Actor,Base,FRotationMatrix::MakeFromXY(X,Y).ToQuat(),FVector(D.Length()/100*1.08,1,Width/100));
}
}

bool UDragonMapSpellVfx::PrepareRewind(FString& Error)
{
    if(!CasterMesh.IsValid()||!Camera.IsValid()){Error=TEXT("行動術缺少實際施法者或固定地圖機位");return false;}
    auto* Mesh=CasterMesh.Get();const auto Pose=Data->GetObjectField(TEXT("caster_pose"));
    FString CastAnimPath=Data->GetStringField(TEXT("caster_animation"));
    const TArray<TSharedPtr<FJsonValue>>* MaterialPathsPtr=&Pose->GetArrayField(TEXT("materials"));
    const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
    if(Mesh->GetSkeletalMeshAsset()&&Data->TryGetArrayField(TEXT("caster_variants"),Variants))
    {
        const FString MeshPath=Mesh->GetSkeletalMeshAsset()->GetPathName();
        for(const auto& Val:*Variants)
        {
            const auto Var=Val->AsObject();if(!Var)continue;
            FString VarMeshPath;
            if(Var->TryGetStringField(TEXT("skeletal_mesh"),VarMeshPath)&&VarMeshPath==MeshPath)
            {
                CastAnimPath=Var->GetStringField(TEXT("caster_animation"));
                MaterialPathsPtr=&Var->GetArrayField(TEXT("materials"));
                break;
            }
        }
    }
    RewindCastAnimation=Cast<UAnimSequence>(FSoftObjectPath(CastAnimPath).ResolveObject());
    if(!RewindCastAnimation||!Mesh->GetSkeletalMeshAsset()||RewindCastAnimation->GetSkeleton()!=Mesh->GetSkeletalMeshAsset()->GetSkeleton())
    {Error=TEXT("行動術 ACT06 與當前 Q 版共享骨架不符");return false;}
    auto* Idle=Mesh->GetSingleNodeInstance();RewindIdleAnimation=Idle?Idle->GetAnimationAsset():nullptr;
    if(!RewindIdleAnimation||RewindIdleAnimation->GetPlayLength()<=0){Error=TEXT("行動術無法保存地圖待機狀態");return false;}
    const auto& Paths=*MaterialPathsPtr;
    if(Paths.Num()!=Mesh->GetNumMaterials()){Error=TEXT("行動術抬頭材質槽不符");return false;}
    TArray<UMaterialInterface*> CastMaterials;
    for(const auto& Path:Paths)
    {
        auto* M=Cast<UMaterialInterface>(FSoftObjectPath(Path->AsString()).ResolveObject());
        if(!M){Error=TEXT("行動術原生抬頭材質未預載");return false;}CastMaterials.Add(M);
    }
    RewindIdleSeconds=Mesh->GetPosition();bRewindOriginalPause=Mesh->bPauseAnims;
    RewindCasterTransform=Mesh->GetOwner()->GetActorTransform();
    RewindOriginalPrimitiveData=Mesh->GetCustomPrimitiveData().Data;
    for(int32 I=0;I<Mesh->GetNumMaterials();++I)
    {RewindOriginalMaterials.Add(Mesh->GetMaterial(I));Mesh->SetMaterial(I,CastMaterials[I]);Materials.AddUnique(CastMaterials[I]);}
    Mesh->PrecachePSOs();

    // Scheme A spatial enhancement: Volumetric sacred light veil, dynamic golden point lights,
    // subtle daylight pullback, and synchronized un-petrification golden ascension rings.
    if(UWorld* World=GetWorld())
    {
        FActorSpawnParameters SpawnParams;
        SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

        // 0. Write CustomDepth Stencil=0 on all solid 3D clock/gear/band/shard meshes (same as SkyKeyRitual.cpp)
        // so map M??c_PP_UnitSilhouette never draws blue occluded-unit X-ray outlines on top of the astrolabe!
        for(auto& E:Effects)if(E.Actor.IsValid()&&E.Definition.IsValid())
        {
            const FString Role=E.Definition->GetStringField(TEXT("role"));
            if(Role.StartsWith(TEXT("Big"))||Role.StartsWith(TEXT("Gear"))||Role.StartsWith(TEXT("Band"))||Role.StartsWith(TEXT("Clock"))||Role.StartsWith(TEXT("Shards")))
            {
                TInlineComponentArray<UPrimitiveComponent*> Prims(E.Actor.Get());
                for(auto* Prim:Prims)if(Prim){Prim->SetRenderCustomDepth(true);Prim->SetCustomDepthStencilValue(0);}
            }
        }

        // 1. Capture movable directional sun lights for subtle climax contrast pullback (restored in RestoreRewind).
        for(TActorIterator<ADirectionalLight> It(World);It;++It)
        {
            if(It->GetLevel()!=World->PersistentLevel)continue;
            if(auto* Dir=It->FindComponentByClass<UDirectionalLightComponent>())
                if(Dir->Mobility==EComponentMobility::Movable&&Dir->Intensity>0.f)
                    RewindSceneLights.Add({Dir,Dir->Intensity,1.f});
        }

        // 2. Volumetric sacred light veil connecting giant astrolabe clock to the 5-tile cross.
        auto* GodRayMesh=Cast<UStaticMesh>(FSoftObjectPath(TEXT("/Game/Shared/StaticMesh/GS25_V2/SM_RW_GodRay.SM_RW_GodRay")).ResolveObject());
        auto* GodRayMat=Cast<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/Shared/Material/GS25_V2/M_GSM25_GodRay.M_GSM25_GodRay")).ResolveObject());
        if(GodRayMesh&&GodRayMat)
        {
            auto* A=World->SpawnActor<AStaticMeshActor>(Center+FVector(0.,0.,-4.),FRotator::ZeroRotator,SpawnParams);
            auto* C=A->GetStaticMeshComponent();
            C->SetMobility(EComponentMobility::Movable);
            C->SetStaticMesh(GodRayMesh);
            C->SetCastShadow(false);
            C->SetAffectDynamicIndirectLighting(false);
            C->SetAffectDistanceFieldLighting(false);
            C->SetTranslucentSortPriority(2);
            C->SetBoundsScale(4.f);
            RewindGodRayMID=UMaterialInstanceDynamic::Create(GodRayMat,this);
            RewindGodRayMID->SetScalarParameterValue(TEXT("Intensity"),0.f);
            C->SetMaterial(0,RewindGodRayMID);
            Materials.AddUnique(RewindGodRayMID);
            A->SetActorScale3D(FVector(1.85,1.85,3.08));
            A->SetActorHiddenInGame(true);
            RewindGodRayActor=A;
            RewindExtraActors.Add(A);
        }

        // 3. Dynamic golden point lights illuminating the 3D PBR astrolabe bezel and chibi heroes below.
        auto SpawnGoldLight=[&](const FVector& Loc,FLinearColor Color,float Atten,float SrcR)->UPointLightComponent*
        {
            auto* A=World->SpawnActor<APointLight>(Loc,FRotator::ZeroRotator,SpawnParams);
            auto* L=A->PointLightComponent.Get();
            L->SetMobility(EComponentMobility::Movable);
            L->SetIntensityUnits(ELightUnits::Candelas);
            L->SetLightColor(Color);
            L->SetSourceRadius(SrcR);
            L->SetAttenuationRadius(Atten);
            L->SetCastShadows(false);
            L->SetIntensity(0.f);
            RewindExtraActors.Add(A);
            return L;
        };
        const FVector BigPos=Center+FVector(0.,0.,300.);
        const FVector ToCam=(Camera->GetActorLocation()-BigPos).GetSafeNormal();
        RewindClockLight=SpawnGoldLight(BigPos+ToCam*115.+FVector(0.,0.,40.),FLinearColor(1.f,.80f,.36f,1.f),640.f,42.f);
        RewindGroundLight=SpawnGoldLight(Center+FVector(0.,0.,145.),FLinearColor(1.f,.72f,.28f,1.f),480.f,45.f);

        // 4. Synchronized golden ascension rings riding each recovering ally's StoneProgress wave.
        auto* RingMesh=Cast<UStaticMesh>(FSoftObjectPath(TEXT("/Game/Shared/StaticMesh/08d7c2d23dfb/SM_RW_RingThin.SM_RW_RingThin")).ResolveObject());
        auto* RingMat=Cast<UMaterialInterface>(FSoftObjectPath(TEXT("/Game/Shared/Material/761c486e8417/M_GSM25_Ring.M_GSM25_Ring")).ResolveObject());
        if(RingMesh&&RingMat)
        {
            for(const auto& M:Rewind.Recipients)
            {
                if(M.bMiss)continue;
                auto* A=World->SpawnActor<AStaticMeshActor>(M.Position,FRotator::ZeroRotator,SpawnParams);
                auto* C=A->GetStaticMeshComponent();
                C->SetMobility(EComponentMobility::Movable);
                C->SetStaticMesh(RingMesh);
                C->SetCastShadow(false);
                C->SetTranslucentSortPriority(5);
                C->SetBoundsScale(3.f);
                auto* MID=UMaterialInstanceDynamic::Create(RingMat,this);
                MID->SetScalarParameterValue(TEXT("T0"),0.f);
                MID->SetScalarParameterValue(TEXT("T1"),300.f);
                MID->SetScalarParameterValue(TEXT("LF"),1.f);
                MID->SetScalarParameterValue(TEXT("Glow"),3.6f);
                MID->SetScalarParameterValue(TEXT("Fade"),0.f);
                MID->SetVectorParameterValue(TEXT("COL"),FLinearColor(1.f,.74f,.24f,1.f));
                C->SetMaterial(0,MID);
                Materials.AddUnique(MID);
                A->SetActorHiddenInGame(true);
                RewindAscendRings.Add({M.Slot,A,MID});
                RewindExtraActors.Add(A);
            }
        }
    }

    bRewindPrepared=true;
    return true;
}

void UDragonMapSpellVfx::UpdateRewind(double Frame)
{
    if(!bRewindPrepared||!CasterMesh.IsValid()||!Camera.IsValid())return;
    auto* Mesh=CasterMesh.Get();const auto Pose=Data->GetObjectField(TEXT("caster_pose"));
    const auto& Sections=Pose->GetArrayField(TEXT("sections"));
    const auto Middle=Sections[1]->AsObject(),Last=Sections[2]->AsObject();
    const double Start=Middle->GetNumberField(TEXT("start")),End=Last->GetNumberField(TEXT("start")),Seconds=Frame/24.;
    UAnimationAsset* Animation=Seconds>=Start&&Seconds<End?RewindCastAnimation.Get():RewindIdleAnimation.Get();
    double Local=Seconds-Start;
    if(Seconds<Start)Local=Seconds+Sections[0]->AsObject()->GetNumberField(TEXT("first_phase"));
    else if(Seconds>=End)Local=Seconds-End+Last->GetNumberField(TEXT("first_phase"));
    if(Animation==RewindIdleAnimation)Local=FMath::Fmod(Local,Animation->GetPlayLength());
    if(Mesh->GetSingleNodeInstance()->GetAnimationAsset()!=Animation)Mesh->PlayAnimation(Animation,Animation==RewindIdleAnimation);
    Mesh->bPauseAnims=true;Mesh->SetPosition(float(Local),false);Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
    const auto& PrimitiveData=Pose->GetArrayField(TEXT("primitive_data"));
    for(int32 I=0;I<PrimitiveData.Num();++I)Mesh->SetCustomPrimitiveDataFloat(I,PrimitiveData[I]->AsNumber());
    FVector Heading=(Center-Caster).GetSafeNormal2D();
    if(Heading.IsNearlyZero())Heading=Basis.RotateVector(FVector(-1,-1,0)).GetSafeNormal2D();
    const double Yaw=FMath::RadiansToDegrees(FMath::Atan2(-Heading.X,Heading.Y));
    const FVector ToCamera=(Camera->GetActorLocation()-Caster).GetSafeNormal2D();
    auto Facing=[&](double Y){return FRotator(0,Y,0).RotateVector(FVector::YAxisVector);};
    const double Biased=FVector::DotProduct(Facing(Yaw+30),ToCamera)>FVector::DotProduct(Facing(Yaw-30),ToCamera)?Yaw+30:Yaw-30;
    Mesh->GetOwner()->SetActorRotation(FRotator(0,Biased,0));
    const FVector Hand=Caster+Heading*26+FVector(0,0,92),Big=Center+FVector(0,0,300);

    // Update subtle daylight pullback, volumetric sacred light veil, and dynamic golden point lights.
    const double SunDim=Sample(Frame,{{0.,1.},{22.,1.},{36.,.78},{106.,.78},{134.,1.}});
    for(const auto& L:RewindSceneLights)if(auto* C=L.Component.Get())RewindSetSceneLight(C,float(L.Original*SunDim));

    if(RewindGodRayActor.IsValid()&&IsValid(RewindGodRayMID))
    {
        const double RayInt=Sample(Frame,{{0.,0.},{25.,0.},{38.,.78},{85.,.85},{89.,1.15},{95.,.56},{116.,.38},{130.,0.}});
        const bool bShow=RayInt>0.005;
        RewindGodRayActor->SetActorHiddenInGame(!bShow);
        if(bShow)
        {
            const double Flare=1.+.08*Smooth((Frame-85.)/4.)*(1.-Smooth((Frame-91.)/12.));
            RewindGodRayActor->SetActorLocationAndRotation(Center+FVector(0.,0.,-4.),FRotator(0.,Frame*0.45,0.));
            RewindGodRayActor->SetActorScale3D(FVector(2.05*Flare,2.05*Flare,3.08));
            RewindGodRayMID->SetScalarParameterValue(TEXT("Intensity"),float(RayInt));
        }
    }
    if(RewindClockLight.IsValid())
    {
        const double IClock=Sample(Frame,{{0.,0.},{24.,0.},{36.,2.4},{86.,2.8},{89.,4.2},{96.,1.0},{108.,0.}});
        RewindClockLight->SetIntensity(float(IClock));
    }
    if(RewindGroundLight.IsValid())
    {
        const double IGround=Sample(Frame,{{0.,0.},{24.,0.},{38.,1.5},{86.,1.8},{90.,2.6},{96.,1.4},{116.,1.0},{134.,0.}});
        RewindGroundLight->SetIntensity(float(IGround));
    }

    for(auto& U:Targets)if(U.Actor.IsValid())
    {
        const auto* M=Rewind.Find(U.Result.Slot);if(!M||M->bMiss)continue;
        if(auto* TargetMesh=U.Actor->FindComponentByClass<USkeletalMeshComponent>())
        {
            const double Progress=FDragonRewindMapTimeline::StoneProgress(Frame,M->Hit);
            const double Top=FMath::Max(195.,U.HeadHeight+7.);
            const double CutZ=U.Ground.Z-6+(Top+6)*Progress;
            TargetMesh->SetCustomPrimitiveDataFloat(12,CutZ);
            TargetMesh->SetCustomPrimitiveDataFloat(13,7);
            TargetMesh->SetCustomPrimitiveDataFloat(14,Frame>=M->Hit+1&&Frame<M->Hit+15?1:0);

            for(auto& AR:RewindAscendRings)if(AR.Slot==U.Result.Slot&&AR.Actor.IsValid()&&AR.MID.IsValid())
            {
                const bool bRingOn=Frame>=M->Hit+0.5&&Frame<=M->Hit+16.5;
                AR.Actor->SetActorHiddenInGame(!bRingOn);
                if(bRingOn)
                {
                    const double Alpha=Smooth((Frame-M->Hit)/2.5)*(1.-Smooth((Frame-(M->Hit+13.5))/3.));
                    const double Rad=0.56-0.14*FMath::Sin(Progress*PI)+0.10*Progress;
                    const FQuat Horiz=FRotationMatrix::MakeFromXZ(FVector::XAxisVector,-FVector::YAxisVector).ToQuat();
                    const FQuat Spin(FVector::UpVector,FMath::DegreesToRadians((Frame-M->Hit)*18.));
                    SetPose(AR.Actor.Get(),FVector(U.Ground.X,U.Ground.Y,CutZ+6.),Spin*Horiz,FVector(Rad,Rad,Rad));
                    AR.MID->SetScalarParameterValue(TEXT("Fade"),float(Alpha));
                }
            }
        }
    }
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        bool Procedural=false;E.Definition->TryGetBoolField(TEXT("procedural_rewind"),Procedural);if(!Procedural)continue;
        auto* Actor=E.Actor.Get();const FString Role=E.Definition->GetStringField(TEXT("role"));
        const auto* M=Rewind.Find(E.RecipientSlot);
        if(!M)
        {
            if(Role==TEXT("Rise")){Dart(Actor,Hand,Big,Camera->GetActorLocation(),Frame,30,37,18);continue;}
            if(Role==TEXT("CastOrb")||Role==TEXT("CastFlash"))
            {
                double Size=Sample(Frame,{{29,.001},{30,.52},{33,.28},{38,.001}});
                if(Role==TEXT("CastOrb"))
                {
                    auto At=[](double F){return .18+.13*Smooth((F-12)/12)+.016*FMath::Sin(F*2.1);};
                    if(Frame<12)Size=Sample(Frame,{{11,.001},{12,At(12)}});
                    else if(Frame<=31){const double F=FMath::FloorToDouble(Frame);Size=FMath::Lerp(At(F),At(F+1),Frame-F);}
                    else Size=Sample(Frame,{{31,At(31)},{34,.001}});
                }
                Actor->SetActorHiddenInGame(Size<=.001);
                SetPose(Actor,Hand,FRotationMatrix::MakeFromZ(Camera->GetActorLocation()-Hand).ToQuat(),FVector(Size,Size,1));
            }
            continue;
        }
        const auto* U=Targets.FindByPredicate([&](const auto& T){return T.Result.Slot==M->Slot;});if(!U)continue;
        const FVector P=U->Ground+FVector(0,0,FMath::Max(188.,U->HeadHeight+18.)),Chest=U->Ground+FVector(0,0,72);
        FVector Normal=(Camera->GetActorLocation()-P).GetSafeNormal();
        FVector Up=(FVector::UpVector-Normal*Normal.Z).GetSafeNormal(),Right=FVector::CrossProduct(Normal,Up).GetSafeNormal();
        const double Tilts[]={24,-28,20,-24,28};const FQuat Tilt(FVector::UpVector,FMath::DegreesToRadians(Tilts[M->Ordinal]));
        Normal=Tilt.RotateVector(Normal);Up=Tilt.RotateVector(Up);Right=Tilt.RotateVector(Right);
        const double Bob=3*FMath::Sin((Frame-M->Show)/7+M->Ordinal);
        const double ClockSize=.66*(.6+.4*Smooth((Frame-M->Show)/4));
        double T0=M->Show,T1=M->End+.5;bool Visible=true;
        if(Role.StartsWith(TEXT("Clock")))
        {
            FVector X=Right,Z=Up,Location=P+FVector(0,0,Bob);
            if(Role!=TEXT("Clock"))
            {
                const bool Minute=Role.EndsWith(TEXT("Min"));
                const double Angle=FMath::DegreesToRadians(HandAngle(Frame,*M,Minute?30:6,(Minute?40:130)*M->Ordinal));
                X=Right*FMath::Cos(Angle)+Up*FMath::Sin(Angle);Z=Up*FMath::Cos(Angle)-Right*FMath::Sin(Angle);
                Location+=Normal*2.2;T0+=1;
            }
            Visible=Frame>=M->Show&&Frame<=M->End;
            SetPose(Actor,Location,FRotationMatrix::MakeFromXZ(X,Z).ToQuat(),FVector(ClockSize));
        }
        else if(Role.StartsWith(TEXT("Hoop_")))
        {
            const int32 I=FCString::Atoi(*Role.RightChop(5));T0=M->Show+6+13*I;T1=T0+12;
            Visible=I<M->Hoops&&Frame>=T0&&Frame<=T1;
            const double Size=.88-.72*Smooth((Frame-T0)/12);
            SetPose(Actor,Chest,FRotationMatrix::MakeFromXZ(FVector::XAxisVector,-FVector::YAxisVector).ToQuat(),FVector(Size));
        }
        else if(Role==TEXT("Drop")){Dart(Actor,Big,P,Camera->GetActorLocation(),Frame,FMath::Max(89.,M->Hit-6),M->Hit,14);continue;}
        else if(Role==TEXT("Hit")||Role==TEXT("Cross"))
        {
            const bool Cross=Role==TEXT("Cross");const double F=Frame-M->Hit;
            const double Size=Cross?Sample(F,{{-1,.001},{1,.92},{4,.55},{9,.001}}):Sample(F,{{-1,.001},{1,.85},{8,.001}});
            const FVector Location=Cross?P:Chest;Visible=!M->bMiss&&Size>.001;
            SetPose(Actor,Location,FRotationMatrix::MakeFromZ(Camera->GetActorLocation()-Location).ToQuat(),FVector(Size,Size,1));
        }
        else if(Role==TEXT("ShardsC"))
        {
            T0=M->Hit;T1=M->Hit+12;Visible=!M->bMiss&&Frame>=T0&&Frame<=T1;
            const double Size=.22+.38*(1-FMath::Pow(1-FMath::Clamp((Frame-T0)/12.,0.,1.),2.4));
            SetPose(Actor,P,FRotator(0,37*M->Ordinal+(Frame-T0)*4.5,0).Quaternion(),FVector(Size));
        }
        Actor->SetActorHiddenInGame(!Visible);
        for(auto& Material:E.RewindMaterials)if(Material.IsValid())
        {Material->SetScalarParameterValue(TEXT("T0"),T0);Material->SetScalarParameterValue(TEXT("T1"),T1);}
    }
}

void UDragonMapSpellVfx::RestoreRewind()
{
    if(!bRewindPrepared)return;
    for(const auto& L:RewindSceneLights)if(auto* C=L.Component.Get())RewindSetSceneLight(C,L.Original);
    RewindSceneLights.Reset();
    if(RewindClockLight.IsValid())RewindClockLight->SetIntensity(0.f);
    if(RewindGroundLight.IsValid())RewindGroundLight->SetIntensity(0.f);
    for(AActor* A:RewindExtraActors)if(IsValid(A))A->Destroy();
    RewindExtraActors.Reset();
    RewindAscendRings.Reset();
    RewindGodRayActor.Reset();
    RewindGodRayMID=nullptr;
    RewindClockLight.Reset();
    RewindGroundLight.Reset();
    if(CasterMesh.IsValid())
    {
        auto* Mesh=CasterMesh.Get();Mesh->GetOwner()->SetActorTransform(RewindCasterTransform);
        for(int32 I=0;I<RewindOriginalMaterials.Num();++I)Mesh->SetMaterial(I,RewindOriginalMaterials[I]);
        for(int32 I=0;I<11;++I)Mesh->SetCustomPrimitiveDataFloat(I,RewindOriginalPrimitiveData.IsValidIndex(I)?RewindOriginalPrimitiveData[I]:0);
        Mesh->PlayAnimation(RewindIdleAnimation,true);Mesh->SetPosition(FMath::Fmod(RewindIdleSeconds+Time,RewindIdleAnimation->GetPlayLength()),false);
        Mesh->bPauseAnims=bRewindOriginalPause;Mesh->TickAnimation(0,false);Mesh->RefreshBoneTransforms();
    }
    for(auto& U:Targets)if(U.Actor.IsValid())if(auto* TargetMesh=U.Actor->FindComponentByClass<USkeletalMeshComponent>())TargetMesh->SetCustomPrimitiveDataFloat(14,0);
    bRewindPrepared=false;
}
