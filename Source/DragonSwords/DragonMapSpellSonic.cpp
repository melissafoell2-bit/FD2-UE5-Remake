#include "DragonMapSpellVfx.h"
#include "CCVisualRandom.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DecalActor.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraActor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"

namespace {
constexpr double SonicTau=6.283185307179586476925286766559;

double SonicSS(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}

double SonicLinear(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,(F-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}

double SonicSmoothCtrl(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,SonicSS((F-A->X)/FMath::Max(1e-6,B->X-A->X)));
    return (Keys.end()-1)->Y;
}

double SonicEnvAt(double F,std::initializer_list<FVector2D> Keys)
{
    auto First=Keys.begin(),Last=Keys.end()-1;
    if(F<First->X||F>Last->X)return 0.;
    return SonicLinear(F,Keys);
}

void SonicSetSceneLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}

TArray<FVector> SonicBallistic(FVector P0,FVector V0,int32 Steps,double Gravity,bool bHasFloor,double FloorZ,double Bounce=0.3)
{
    TArray<FVector> Pts;Pts.Reserve(Steps+1);
    FVector P=P0,V=V0;const double Dt=1./24.;bool bBounced=false;
    for(int32 K=0;K<=Steps;++K)
    {
        Pts.Add(P);
        V.Z-=Gravity*Dt;
        P+=V*Dt;
        if(bHasFloor&&P.Z<FloorZ)
        {
            P.Z=FloorZ;
            if(!bBounced&&FMath::Abs(V.Z)>60.){V=FVector(V.X*.5,V.Y*.5,-V.Z*Bounce);bBounced=true;}
            else V=FVector::ZeroVector;
        }
    }
    return Pts;
}

FVector SonicSamplePoints(const TArray<FVector>& Pts,double Rel)
{
    if(Pts.IsEmpty())return FVector::ZeroVector;
    const double Clamped=FMath::Clamp(Rel,0.,double(Pts.Num()-1));
    const int32 I0=FMath::FloorToInt(Clamped),I1=FMath::Min(I0+1,Pts.Num()-1);
    return FMath::Lerp(Pts[I0],Pts[I1],Clamped-I0);
}

FRotator SonicPyRot(double Roll,double Pitch,double Yaw)
{
    return FRotator(Pitch,Yaw,Roll);
}

FRotator SonicFaceCamQuad(const FVector& P,const FVector& CamLoc)
{
    return FRotationMatrix::MakeFromYZ(CamLoc-P,FVector::UpVector).Rotator();
}
}

bool UDragonMapSpellVfx::PrepareSonic(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,
    FIntPoint CenterCell,FIntPoint CasterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=30||!Camera.IsValid()||!CasterMesh.IsValid()||
       CasterCell.X<0||CasterCell.Y<0||CasterCell==CenterCell||
       (CasterCell.X!=CenterCell.X&&CasterCell.Y!=CenterCell.Y)||TileGround.IsEmpty())
    {Error=TEXT("音速刃地圖版缺少固定機位、施法格或四向直線目標格");return false;}

    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;

    // Bind chapter lights from lights_by_level (SUN k=1.0, SKYLIGHT k=0.8, CHAR_FILL k=0.6).
    if(Data->HasField(TEXT("lights_by_level")))
    {
        const TSharedPtr<FJsonObject>* NativeLights=nullptr;
        if(!Data->GetObjectField(TEXT("lights_by_level"))->TryGetObjectField(GetWorld()->GetOutermost()->GetName(),NativeLights))
        {Error=TEXT("音速刃本地圖的原生燈光綁定未核實");return false;}
        static const TPair<FString,float> LightRoles[]={
            {TEXT("SUN"),1.f},{TEXT("SKYLIGHT"),.8f},{TEXT("CHAR_FILL"),.6f}
        };
        if(ULevel* Level=GetWorld()->PersistentLevel)
        {
            for(const auto& Role:LightRoles)
            {
                const TSharedPtr<FJsonObject>* Native=nullptr;
                if((*NativeLights)->TryGetObjectField(Role.Key,Native))
                    if(AActor* LightActor=FindObjectFast<AActor>(Level,FName(*(*Native)->GetStringField(TEXT("actor")))))
                        if(auto* C=LightActor->FindComponentByClass<ULightComponentBase>())
                            SonicSceneLights.Add({C,C->Intensity,Role.Value});
            }
        }
    }

    const FIntPoint RayStep=(CenterCell.X==CasterCell.X)
        ?FIntPoint(0,CenterCell.Y<CasterCell.Y?-1:1)
        :FIntPoint(CenterCell.X<CasterCell.X?-1:1,0);

    // Collect in-bounds ray tiles k=1..4 from TileGround (populated in TacticalSpell.cpp).
    int32 MaxRayLength=4;
    Data->TryGetNumberField(TEXT("ray_length"),MaxRayLength);
    MaxRayLength=FMath::Clamp(MaxRayLength,1,4);

    TArray<FIntPoint> RayNativeTiles;
    TArray<float> ValidGroundZs;
    double MinGroundZ=DBL_MAX,MaxGroundZ=-DBL_MAX;
    {
        const FIntPoint CasterNativeTile(CenterCell.X-CasterCell.X,CenterCell.Y-CasterCell.Y);
        const float CasterZ=TileGround.FindRef(CasterNativeTile);
        ValidGroundZs.Add(TileGround.Contains(CasterNativeTile)?CasterZ:float(Caster.Z));
        MinGroundZ=FMath::Min(MinGroundZ,double(ValidGroundZs.Last()));
        MaxGroundZ=FMath::Max(MaxGroundZ,double(ValidGroundZs.Last()));
    }
    for(int32 StepIdx=1;StepIdx<=MaxRayLength;++StepIdx)
    {
        const FIntPoint RayCell=CasterCell+RayStep*StepIdx;
        const FIntPoint NativeTile(CenterCell.X-RayCell.X,CenterCell.Y-RayCell.Y);
        const float* Z=TileGround.Find(NativeTile);
        if(!Z)break;
        RayNativeTiles.Add(NativeTile);
        ValidGroundZs.Add(*Z);
        MinGroundZ=FMath::Min(MinGroundZ,double(*Z));
        MaxGroundZ=FMath::Max(MaxGroundZ,double(*Z));
    }
    if(RayNativeTiles.IsEmpty()){Error=TEXT("音速刃直線格高度表缺失");return false;}

    // World ray direction: native tile offset for +1 RayStep is (-RayStep.X, -RayStep.Y).
    const FVector Dir=Basis.RotateVector(FVector(-RayStep.X*100.,-RayStep.Y*100.,0.)).GetSafeNormal2D();
    if(Dir.IsNearlyZero()){Error=TEXT("音速刃世界射線方向無效");return false;}

    // Validate committed Fd2Core receipts and build recipient table.
    TArray<FDragonSonicMoment> Rows;
    const FVector CamRight2D=Camera->GetActorRightVector().GetSafeNormal2D();
    for(const auto& R:Results)
    {
        AActor* const* A=Actors.Find(R.Slot);
        double Slot=-1,Before=0,After=0;
        bool Complete=false,Miss=false;
        const TArray<TSharedPtr<FJsonValue>>* Hits=nullptr;
        if(!A||!*A||!R.Unit||!R.SourceReceipt||
           !R.SourceReceipt->TryGetNumberField(TEXT("target"),Slot)||Slot!=R.Slot||
           !R.SourceReceipt->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
           !R.SourceReceipt->TryGetBoolField(TEXT("miss"),Miss)||Miss||R.bMiss||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_before"),Before)||Before!=R.HpBefore||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_after"),After)||After!=R.HpAfter||
           !R.SourceReceipt->TryGetArrayField(TEXT("hits"),Hits)||Hits->IsEmpty())
        {Error=TEXT("音速刃地圖版只接受原版一次提交的劍技傷害回執");return false;}

        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
        const FIntPoint UnitCell(Cell->GetIntegerField(TEXT("x")),Cell->GetIntegerField(TEXT("y")));
        const FIntPoint Delta=UnitCell-CasterCell;
        const int32 StepIdx=Delta.X*RayStep.X+Delta.Y*RayStep.Y;
        const int32 CrossIdx=Delta.X*RayStep.Y-Delta.Y*RayStep.X;
        if(CrossIdx!=0||StepIdx<1||StepIdx>RayNativeTiles.Num())
        {Error=TEXT("音速刃目標不在原版四向直線射程內");return false;}

        const FIntPoint Tile(CenterCell.X-UnitCell.X,CenterCell.Y-UnitCell.Y);
        const float* Z=TileGround.Find(Tile);
        if(!Z){Error=TEXT("音速刃目標缺少地面高度");return false;}

        FDragonSonicMoment M;
        M.Slot=R.Slot;
        M.RayStepIndex=StepIdx;
        M.Tile=Tile;
        M.Position=(*A)->GetActorLocation();
        M.Position.Z=*Z;
        M.bLethal=(R.HpAfter<=0);
        M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,CamRight2D)/300.,-.8,.8);
        Rows.Add(M);
        MinGroundZ=FMath::Min(MinGroundZ,M.Position.Z);
        MaxGroundZ=FMath::Max(MaxGroundZ,M.Position.Z);
        RecipientLocations.Add(Tile,M.Position);
        RecipientSlots.Add(Tile,R.Slot);
        RecipientMeshes.Add(R.Slot,(*A)->FindComponentByClass<USkeletalMeshComponent>());
    }

    ValidGroundZs.Sort();
    const double GZL=ValidGroundZs[ValidGroundZs.Num()/2];

    AActor* CasterActor=CasterMesh->GetOwner();
    SonicCasterTransform=CasterActor->GetActorTransform();
    bSonicCasterCaptured=true;
    const FVector CasterLoc=CasterActor->GetActorLocation();
    const FVector C0(CasterLoc.X,CasterLoc.Y,GZL);

    if(!Sonic.Build(C0,Dir,RayNativeTiles.Num(),MoveTemp(Rows)))
    {Error=TEXT("音速刃原版有效目標時序建立失敗");return false;}
    DurationFrames=Sonic.Frames;

    // Populate Targets for HUD Optima numerals & diagnostics.
    for(const auto& R:Results)
    {
        AActor* UnitActor=Actors.FindChecked(R.Slot);
        const auto* M=Sonic.Find(R.Slot);
        if(!M){Error=TEXT("音速刃目標時序查找失敗");return false;}
        FDragonMapSpellUnit U;
        U.Result=R;
        U.Actor=UnitActor;
        U.HomeTransform=UnitActor->GetActorTransform();
        U.Home=U.HomeTransform.GetLocation();
        U.Ground=M->Position;
        U.Tile=M->Tile;
        U.HitFrame=M->Hit;
        U.NumberFrame=M->Number;
        U.DeathFrame=M->Die0;
        U.NumberStaggerZ=0.;
        U.DisplayAmount=FMath::Max(int64(0),R.HpBefore-R.HpAfter);
        Targets.Add(U);
    }

    // Disable decal reception on all map character primitives; restore in RestoreSonic().
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))
    {
        TInlineComponentArray<UPrimitiveComponent*> Prims(Pair.Value);
        for(auto* Prim:Prims)if(Prim)
        {
            SonicBodyDecals.Add({Prim,bool(Prim->bReceivesDecals)});
            Prim->SetReceivesDecals(false);
        }
    }

    const FVector CamLoc=Camera->GetActorLocation();
    auto CamDir2D=[&](const FVector& P)
    {
        FVector D(CamLoc.X-P.X,CamLoc.Y-P.Y,0.);
        D=D.GetSafeNormal();
        return D.IsNearlyZero()?FVector(0.,-1.,0.):D;
    };

    // Match ue_gsm2_vfx30.py m2/m3: face along ray biased 30 deg toward camera so chibi Midi's face is visible.
    {
        const FVector CamFront=CamDir2D(C0);
        FVector Face=Sonic.Dir;
        if(FVector::DotProduct(Face,CamFront)<0.82)
        {
            FVector Lat=CamFront-Sonic.Dir*FVector::DotProduct(CamFront,Sonic.Dir);
            if(Lat.SizeSquared()>1e-4)Lat.Normalize();
            else Lat=(FVector::DotProduct(Sonic.Side,CamRight2D)>=0.)?Sonic.Side:-Sonic.Side;
            const double BiasRad=FMath::DegreesToRadians(30.);
            Face=(Sonic.Dir*FMath::Cos(BiasRad)+Lat*FMath::Sin(BiasRad)).GetSafeNormal();
        }
        FRotator NewRot=CasterActor->GetActorRotation();
        NewRot.Yaw=FMath::RadiansToDegrees(FMath::Atan2(-Face.X,Face.Y));
        CasterActor->SetActorRotation(NewRot);
    }

    auto AtD=[&](double DistM,double Z=0.,double LatCm=0.)
    {
        return C0+Sonic.Dir*(DistM*100.)+Sonic.Side*LatCm+FVector(0.,0.,Z);
    };
    SonicHandPoint=AtD(0.28,58.);

    // Resolve preloaded assets from Data->assets.
    const auto Assets=Data->GetObjectField(TEXT("assets"));
    auto LoadMat=[&](const TCHAR* Key)->UMaterialInterface*
    {
        auto* M=Cast<UMaterialInterface>(FSoftObjectPath(Assets->GetStringField(Key)).ResolveObject());
        if(M)Materials.AddUnique(M);
        return M;
    };
    auto LoadMesh=[&](const TCHAR* Key)->UStaticMesh*
    {
        return Cast<UStaticMesh>(FSoftObjectPath(Assets->GetStringField(Key)).ResolveObject());
    };
    auto LoadNS=[&](const TCHAR* Key)->UNiagaraSystem*
    {
        return Cast<UNiagaraSystem>(FSoftObjectPath(Assets->GetStringField(Key)).ResolveObject());
    };

    auto* MatPad=LoadMat(TEXT("range_pad_material"));
    auto* MatOrb=LoadMat(TEXT("orb_material"));
    auto* MatFlash=LoadMat(TEXT("flash_material"));
    auto* MatMoteIce=LoadMat(TEXT("mote_ice_material"));
    auto* MatMoteGold=LoadMat(TEXT("mote_gold_material"));
    auto* MatSpark=LoadMat(TEXT("spark_material"));
    auto* MatSprayIce=LoadMat(TEXT("spray_ice_material"));
    auto* MatSprayGold=LoadMat(TEXT("spray_gold_material"));
    auto* MatWindArcBase=LoadMat(TEXT("wind_arc_material"));
    auto* MatRingBase=LoadMat(TEXT("charge_ring_material"));
    auto* MatShockBase=LoadMat(TEXT("shock_material"));
    auto* MatBoomBase=LoadMat(TEXT("boom_material"));
    auto* MatWaveBase=LoadMat(TEXT("wave_material"));
    auto* MatFurrowSoilBase=LoadMat(TEXT("furrow_soil_material"));
    auto* MatFurrowHotBase=LoadMat(TEXT("furrow_hot_material"));
    auto* MatSlash=LoadMat(TEXT("slash_material"));
    auto* MatDustBase=LoadMat(TEXT("dust_material"));
    auto* MatChipBase=LoadMat(TEXT("chip_material"));
    auto* MatDeathGlow=LoadMat(TEXT("death_glow_material"));
    auto* MatDeathStar=LoadMat(TEXT("death_star_material"));
    auto* SysDeathEmber=LoadNS(TEXT("death_ember_system"));
    auto* MeshQuad=LoadMesh(TEXT("quad_mesh"));
    auto* MeshStreak=LoadMesh(TEXT("streak_mesh"));
    auto* MeshPlane=LoadMesh(TEXT("plane_mesh"));
    auto* MeshWave=LoadMesh(TEXT("wave_mesh"));

    TArray<UStaticMesh*> RockMeshes;
    for(const auto& V:Assets->GetArrayField(TEXT("rock_meshes")))
        if(auto* M=Cast<UStaticMesh>(FSoftObjectPath(V->AsString()).ResolveObject()))RockMeshes.Add(M);

    if(!MatPad||!MatOrb||!MatFlash||!MatMoteIce||!MatMoteGold||!MatSpark||!MatSprayIce||!MatSprayGold||
       !MatWindArcBase||!MatRingBase||!MatShockBase||!MatBoomBase||!MatWaveBase||!MatFurrowSoilBase||
       !MatFurrowHotBase||!MatSlash||!MatDustBase||!MatChipBase||!MatDeathGlow||!MatDeathStar||
       !SysDeathEmber||!MeshQuad||!MeshStreak||!MeshPlane||!MeshWave||RockMeshes.Num()!=6)
    {Error=TEXT("音速刃地圖共享特效資產未完成預載");return false;}

    TArray<double> RockExtCm;
    for(const auto& V:Data->GetArrayField(TEXT("rock_ext_cm")))RockExtCm.Add(V->AsNumber());
    if(RockExtCm.Num()!=6){Error=TEXT("音速刃碎石尺寸表不完整");return false;}
    const double WaveH0Cm=Data->GetNumberField(TEXT("wave_h0_cm"));
    bool bWaveFlip=false;Data->TryGetBoolField(TEXT("wave_flip"),bWaveFlip);
    SonicWaveScaleBase=110./FMath::Max(WaveH0Cm,1.);

    auto MakeMID=[&](UMaterialInterface* Base)->UMaterialInstanceDynamic*
    {
        auto* MID=UMaterialInstanceDynamic::Create(Base,this);
        if(MID)Materials.AddUnique(MID);
        return MID;
    };

    SonicRingMID=MakeMID(MatRingBase);
    SonicShockMID=MakeMID(MatShockBase);
    SonicBoomMID=MakeMID(MatBoomBase);
    SonicWaveMID=MakeMID(MatWaveBase);
    SonicChipMID=MakeMID(MatChipBase);
    SonicExtraWaveMIDs.Reset();SonicExtraBoomMIDs.Reset();
    SonicExtraWaveActors.Reset();SonicExtraBoomActors.Reset();
    for(int32 ExtraIdx=0;ExtraIdx<2;++ExtraIdx)
    {
        SonicExtraWaveMIDs.Add(MakeMID(MatWaveBase));
        SonicExtraBoomMIDs.Add(MakeMID(MatBoomBase));
    }

    const double ZSpan=FMath::Max(.28,(MaxGroundZ-MinGroundZ)/100.+.28);
    auto ConfigureRayMID=[&](UMaterialInstanceDynamic* MID,bool bHasTime,bool bHasZSpan)
    {
        MID->SetVectorParameterValue(TEXT("P0"),FLinearColor(C0.X,C0.Y,C0.Z,1.f));
        MID->SetVectorParameterValue(TEXT("DD"),FLinearColor(Sonic.Dir.X,Sonic.Dir.Y,0.f,0.f));
        MID->SetScalarParameterValue(TEXT("X0"),float(FDragonSonicMapTimeline::WaveStartM));
        if(bHasZSpan)
        {
            MID->SetScalarParameterValue(TEXT("Dstop"),float(Sonic.DEnd));
            MID->SetScalarParameterValue(TEXT("ZSpan"),float(ZSpan));
        }
        if(bHasTime)
        {
            MID->SetScalarParameterValue(TEXT("T0"),float(FDragonSonicMapTimeline::Release));
            MID->SetScalarParameterValue(TEXT("Vf"),float(FDragonSonicMapTimeline::WaveSpeedMPerFrame));
        }
    };
    SonicFurrowSoilMID=MakeMID(MatFurrowSoilBase);
    SonicFurrowHotMID=MakeMID(MatFurrowHotBase);
    SonicDustMID=MakeMID(MatDustBase);
    ConfigureRayMID(SonicFurrowSoilMID,false,true);
    ConfigureRayMID(SonicFurrowHotMID,true,true);
    ConfigureRayMID(SonicDustMID,true,false);

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags|=RF_Transient;
    SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    auto SpawnMeshActor=[&](UStaticMesh* Mesh,UMaterialInterface* Mat,int32 SortPriority,bool bCastShadow=false,float BoundsScale=1.f)->AStaticMeshActor*
    {
        auto* A=GetWorld()->SpawnActor<AStaticMeshActor>(FVector(0,0,-5000),FRotator::ZeroRotator,SpawnParams);
        auto* C=A->GetStaticMeshComponent();
        C->SetMobility(EComponentMobility::Movable);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetStaticMesh(Mesh);
        C->SetMaterial(0,Mat);
        C->SetCastShadow(bCastShadow);
        C->SetReceivesDecals(false);
        C->TranslucencySortPriority=SortPriority;
        if(BoundsScale>1.f)C->SetBoundsScale(BoundsScale);
        Materials.AddUnique(Mat);
        C->PrecachePSOs();
        A->SetActorHiddenInGame(true);
        SonicActors.Add(A);
        return A;
    };

    auto AddQuad=[&](UMaterialInterface* Mat,int32 SortPriority,TArray<FDragonBlazeQuadKey>&& Keys)
    {
        FDragonBlazeQuad Q;
        Q.Actor=SpawnMeshActor(MeshQuad,Mat,SortPriority);
        Q.Keys=MoveTemp(Keys);
        SonicQuads.Add(MoveTemp(Q));
    };

    auto SpawnPointLight=[&](const FVector& Loc,FLinearColor Color,float AttenuationRadius,float SourceRadius,TArray<FVector2D>&& Keys)->UPointLightComponent*
    {
        auto* A=GetWorld()->SpawnActor<APointLight>(Loc,FRotator::ZeroRotator,SpawnParams);
        auto* L=A->PointLightComponent.Get();
        L->SetMobility(EComponentMobility::Movable);
        L->SetIntensityUnits(ELightUnits::Candelas);
        L->SetLightColor(Color);
        L->SetSourceRadius(SourceRadius);
        L->SetAttenuationRadius(AttenuationRadius);
        L->SetCastShadows(false);
        L->SetIntensity(0.f);
        SonicActors.Add(A);
        SonicPointLights.Add({L,MoveTemp(Keys)});
        return L;
    };

    auto SpawnNiagara=[&](UNiagaraSystem* System,const FVector& Loc,const FRotator& Rot,double Scale,double StartFrame,double EndFrame)
    {
        auto* A=GetWorld()->SpawnActor<ANiagaraActor>(Loc,Rot,SpawnParams);
        A->SetDestroyOnSystemFinish(false);
        auto* N=A->GetNiagaraComponent();
        N->SetMobility(EComponentMobility::Movable);
        N->bAutoActivate=false;
        N->SetAsset(System);
        A->SetActorScale3D(FVector(Scale));
        N->SetVariableLinearColor(FName(TEXT("User.All Change Color")),FLinearColor(.75f,.9f,1.f,1.f));
        N->SetForceSolo(true);
        N->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        N->SetSeekDelta(1.f/24.f);
        N->SetAllowScalability(false);
        N->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
        N->DeactivateImmediate();
        N->SetRenderingEnabled(false);
        N->PrecachePSOs();
        SonicActors.Add(A);
        SonicNiagaras.Add({N,StartFrame,EndFrame,false});
    };

    // Phase 1: 4-cell ray orange range pads (near to far).
    for(int32 Idx=0;Idx<RayNativeTiles.Num();++Idx)
    {
        const FIntPoint Tile=RayNativeTiles[Idx];
        const double On=FDragonSonicMapTimeline::RangeOn+2.*Idx;
        const double Off=Sonic.Exit0+2.*Idx;
        const FVector WorldXY=Center+Basis.RotateVector(FVector(Tile.X*100.,Tile.Y*100.,0.));
        const float PadZ=TileGround.FindChecked(Tile);
        FDragonBlazePad Pad;
        Pad.Actor=SpawnMeshActor(MeshPlane,MatPad,2);
        Pad.Location=FVector(WorldXY.X,WorldXY.Y,PadZ+2.);
        Pad.Keys.Add({On,.2});
        Pad.Keys.Add({On+4.,.97});
        int32 PulseIdx=0;
        for(double F=On+12.;F<Off;F+=8.,++PulseIdx)Pad.Keys.Add({F,(PulseIdx%2==0)?.93:.98});
        Pad.Keys.Add({Off,.95});
        Pad.Keys.Add({Off+5.,.2});
        Pad.OnFrame=On;
        Pad.OffFrame=Off+5.;
        SonicPads.Add(MoveTemp(Pad));
    }

    // Phase 2: Charge (ice-blue double ground ring + 8 3D wind arcs + 14 spiral motes + orb + <=1.08 cd point light).
    FDragonCCVisualRandom Rs(30);
    SonicRingActor=SpawnMeshActor(MeshPlane,SonicRingMID,1);
    SonicRingActor->SetActorLocationAndRotation(FVector(C0.X,C0.Y,GZL+2.5),FRotator::ZeroRotator);

    for(int32 K=0;K<8;++K)
    {
        const double U=K/7.;
        const double Z=12.+100.*U+Rs.Uniform(-6.,6.);
        const double Diam=1.05*(1.-.25*U)*Rs.Uniform(.9,1.08);
        const double Spd=(Rs.Below(2)?-1.:1.)*Rs.Uniform(.28,.42);
        const double Span=Rs.Uniform(.28,.42);
        const int32 TOn=FDragonSonicMapTimeline::ChargeStart+FMath::RoundToInt(U*10.);
        const double TiltRoll=Rs.Uniform(-14.,14.);
        const double TiltPitch=Rs.Uniform(-14.,14.);
        const double Ph=Rs.Uniform(0.,SonicTau);
        const double Wd=Rs.Uniform(.035,.06);
        const double Yaw=Rs.Uniform(0.,360.);

        auto* ArcMID=MakeMID(MatWindArcBase);
        ArcMID->SetScalarParameterValue(TEXT("Spd"),float(Spd));
        ArcMID->SetScalarParameterValue(TEXT("Ph"),float(Ph));
        ArcMID->SetScalarParameterValue(TEXT("Span"),float(Span));
        ArcMID->SetScalarParameterValue(TEXT("Rr"),.82f);
        ArcMID->SetScalarParameterValue(TEXT("Wd"),float(Wd));
        SonicArcMIDs.Add(ArcMID);

        FDragonSonicWindArc Arc;
        Arc.Actor=SpawnMeshActor(MeshPlane,ArcMID,5);
        Arc.Actor->SetActorLocationAndRotation(FVector(C0.X,C0.Y,GZL+Z),SonicPyRot(TiltRoll,TiltPitch,Yaw));
        Arc.OnFrame=TOn;
        Arc.Diam=Diam;
        SonicArcs.Add(MoveTemp(Arc));
    }

    for(int32 K=0;K<14;++K)
    {
        const int32 Ts=FDragonSonicMapTimeline::ChargeStart+Rs.RandInt(0,FDragonSonicMapTimeline::ChargePeak-FDragonSonicMapTimeline::ChargeStart-12);
        const int32 Dur=Rs.RandInt(9,13);
        const double Ph0=Rs.Uniform(0.,SonicTau);
        const double R0=Rs.Uniform(65.,100.);
        const double Z0=Rs.Uniform(15.,120.);
        const double Spin=(Rs.Below(2)?-1.:1.)*Rs.Uniform(1.2,2.2);
        TArray<FDragonBlazeQuadKey> Keys;
        Keys.Add({double(Ts-1),SonicHandPoint,.001});
        for(int32 F=Ts;F<=Ts+Dur;++F)
        {
            const double U=double(F-Ts)/double(Dur);
            const double E=SonicSS(U);
            const double Ang=Ph0+Spin*U*PI;
            const FVector S(C0.X+FMath::Cos(Ang)*R0,C0.Y+FMath::Sin(Ang)*R0,GZL+Z0);
            const double Sz=.045*(.5+.5*FMath::Sin(PI*FMath::Min(U,1.)));
            Keys.Add({double(F),FMath::Lerp(S,SonicHandPoint,E),Sz});
        }
        Keys.Add({double(Ts+Dur+1),SonicHandPoint,.001});
        AddQuad((K%3==0)?MatMoteGold:MatMoteIce,7,MoveTemp(Keys));
    }

    {
        TArray<FDragonBlazeQuadKey> OrbKeys;
        OrbKeys.Add({double(FDragonSonicMapTimeline::ChargeStart-1),SonicHandPoint,.001});
        for(int32 F=FDragonSonicMapTimeline::ChargeStart;F<=FDragonSonicMapTimeline::Release;++F)
        {
            const double Sz=.05+.11*SonicSS((F-FDragonSonicMapTimeline::ChargeStart)/double(FDragonSonicMapTimeline::ChargePeak-FDragonSonicMapTimeline::ChargeStart))+.01*FMath::Sin(F*2.3);
            OrbKeys.Add({double(F),SonicHandPoint,Sz});
        }
        OrbKeys.Add({double(FDragonSonicMapTimeline::Release+2),SonicHandPoint,.001});
        AddQuad(MatOrb,6,MoveTemp(OrbKeys));
    }

    const FLinearColor IceWhite(.78f,.92f,1.f,1.f);
    SpawnPointLight(SonicHandPoint,IceWhite,180.f,10.f,{
        {double(FDragonSonicMapTimeline::ChargeStart-1),0.},
        {double(FDragonSonicMapTimeline::ChargePeak),.6},
        {double(FDragonSonicMapTimeline::Release),1.08},
        {double(FDragonSonicMapTimeline::Release+4),0.}
    });

    // Phase 3: Release (flash + camera-tilted vertical sonic boom ring + ground shock ring + <=1.0 cd light).
    AddQuad(MatFlash,8,{
        {double(FDragonSonicMapTimeline::Release-1),SonicHandPoint,.001},
        {double(FDragonSonicMapTimeline::Release),SonicHandPoint,.26},
        {double(FDragonSonicMapTimeline::Release+2),SonicHandPoint,.24},
        {double(FDragonSonicMapTimeline::Release+5),SonicHandPoint,.001}
    });

    const FVector BoomCenter=SonicHandPoint+Sonic.Dir*22.;
    const FVector BoomNormal=(Sonic.Dir+CamDir2D(BoomCenter)*.7).GetSafeNormal();
    SonicBoomRot=FRotationMatrix::MakeFromZ(BoomNormal).Rotator();
    SonicBoomActor=SpawnMeshActor(MeshPlane,SonicBoomMID,6);
    SonicBoomActor->SetActorLocationAndRotation(BoomCenter,SonicBoomRot);
    for(int32 ExtraIdx=0;ExtraIdx<SonicExtraBoomMIDs.Num();++ExtraIdx)
    {
        auto* ExtraBoom=SpawnMeshActor(MeshPlane,SonicExtraBoomMIDs[ExtraIdx],7+ExtraIdx);
        ExtraBoom->SetActorLocationAndRotation(BoomCenter,SonicBoomRot);
        SonicExtraBoomActors.Add(ExtraBoom);
    }

    SonicShockActor=SpawnMeshActor(MeshPlane,SonicShockMID,1);
    SonicShockActor->SetActorLocationAndRotation(FVector(C0.X,C0.Y,GZL+3.),FRotator::ZeroRotator);

    SpawnPointLight(SonicHandPoint+Sonic.Dir*20.,IceWhite,240.f,10.f,{
        {double(FDragonSonicMapTimeline::Release-1),0.},
        {double(FDragonSonicMapTimeline::Release),1.0},
        {double(FDragonSonicMapTimeline::Release+4),0.}
    });

    // Triple Escalating Crescent Sonic Waves (0.85x -> 1.32x -> 1.85x, leaned 32 deg away from camera).
    {
        const double LeanRad=FMath::DegreesToRadians(32.);
        const FVector ZW=(FVector::UpVector*FMath::Cos(LeanRad)-CamDir2D(AtD(2.5))*FMath::Sin(LeanRad)).GetSafeNormal();
        SonicWaveRot=FRotationMatrix::MakeFromXZ(Sonic.Dir*(bWaveFlip?-1.:1.),ZW).Rotator();
        SonicWaveActor=SpawnMeshActor(MeshWave,SonicWaveMID,5,false,4.f);
        SonicWaveActor->SetActorLocationAndRotation(AtD(FDragonSonicMapTimeline::WaveStartM,1.),SonicWaveRot);
        for(int32 ExtraIdx=0;ExtraIdx<SonicExtraWaveMIDs.Num();++ExtraIdx)
        {
            auto* ExtraWave=SpawnMeshActor(MeshWave,SonicExtraWaveMIDs[ExtraIdx],6+ExtraIdx,false,5.f);
            ExtraWave->SetActorLocationAndRotation(AtD(FDragonSonicMapTimeline::WaveStartM,1.),SonicWaveRot);
            SonicExtraWaveActors.Add(ExtraWave);
        }
    }

    SonicWaveLight=SpawnPointLight(AtD(0.,45.),FLinearColor(.75f,.88f,1.f,1.f),220.f,10.f,{
        {double(FDragonSonicMapTimeline::Release-1),0.},
        {double(FDragonSonicMapTimeline::Release),.8},
        {double(FMath::FloorToInt(Sonic.WaveEnd)),.8},
        {double(FMath::FloorToInt(Sonic.WaveOut)+2),0.}
    });

    // Two-layer ground furrow decals (FurrowSoil sort 0 + FurrowHot sort 1).
    {
        const double DMid=(FDragonSonicMapTimeline::WaveStartM+Sonic.DEnd)*.5;
        const FVector DecalXY=AtD(DMid,0.);
        const FVector DecalCenter(DecalXY.X,DecalXY.Y,.5*(MinGroundZ+MaxGroundZ)+10.);
        const double DecalHalfXY=(Sonic.DEnd-FDragonSonicMapTimeline::WaveStartM)*50.+60.;
        const double DecalDepth=FMath::Max(60.,(MaxGroundZ-MinGroundZ)+60.);
        for(int32 Layer=0;Layer<2;++Layer)
        {
            auto* DA=GetWorld()->SpawnActor<ADecalActor>(DecalCenter,FRotator(-90.,0.,0.),SpawnParams);
            auto* DC=DA->GetDecal();
            DC->SetMobility(EComponentMobility::Movable);
            DC->DecalSize=FVector(DecalDepth,DecalHalfXY,DecalHalfXY);
            DC->SortOrder=Layer;
            DC->SetDecalMaterial(Layer==0?SonicFurrowSoilMID:SonicFurrowHotMID);
            DC->PrecachePSOs();
            SonicActors.Add(DA);
        }
    }

    // Ground scrape sparks (2 per frame along wave front) + 22 ballistic soil chips + 14 dust quads.
    const int32 LastSparkFrame=FMath::FloorToInt(Sonic.WaveEnd);
    for(int32 F=FDragonSonicMapTimeline::Release+1;F<=LastSparkFrame;++F)
    {
        for(int32 J=0;J<2;++J)
        {
            const FVector P0=AtD(FDragonSonicMapTimeline::WaveDistAt(F)-.08,3.,Rs.Uniform(-8.,8.));
            const FVector V0=Sonic.Dir*(-Rs.Uniform(80.,200.))+FVector(0.,0.,Rs.Uniform(120.,260.))+Sonic.Side*Rs.Uniform(-70.,70.);
            const int32 Life=Rs.RandInt(4,6);
            FDragonBlazeStreak S;
            S.Actor=SpawnMeshActor(MeshStreak,MatSpark,6);
            S.StartFrame=F;
            S.LifeFrames=Life;
            S.WidthCm=1.5;
            S.TailFrames=2;
            S.Points=SonicBallistic(P0,V0,Life,600.,false,0.);
            SonicStreaks.Add(MoveTemp(S));
        }
    }

    for(int32 K=0;K<22;++K)
    {
        const double D=Rs.Uniform(FDragonSonicMapTimeline::WaveStartM+.15,Sonic.DEnd-.1);
        const double SideSign=Rs.Below(2)?-1.:1.;
        const int32 Tl=FMath::RoundToInt(FDragonSonicMapTimeline::Release+(D-FDragonSonicMapTimeline::WaveStartM)/FDragonSonicMapTimeline::WaveSpeedMPerFrame);
        const double Diam=Rs.Uniform(4.5,9.0);
        const int32 MeshIdx=K%6;
        const double BaseScale=Diam/FMath::Max(RockExtCm[MeshIdx],1e-3);
        const FVector P0=AtD(D,Diam*.5+1.,SideSign*Rs.Uniform(4.,9.));
        const FVector V0=Sonic.Side*(SideSign*Rs.Uniform(55.,130.))+Sonic.Dir*Rs.Uniform(10.,60.)+FVector(0.,0.,Rs.Uniform(140.,250.));
        const TArray<FVector> Pts=SonicBallistic(P0,V0,26,980.,true,GZL+Diam*.35,.3);
        const FVector R0(Rs.Uniform(0.,360.),Rs.Uniform(0.,360.),Rs.Uniform(0.,360.));
        const FVector Av(Rs.Uniform(-25.,25.),Rs.Uniform(-25.,25.),Rs.Uniform(-25.,25.));

        FDragonSonicChipRock Chip;
        Chip.Actor=SpawnMeshActor(RockMeshes[MeshIdx],SonicChipMID,0,true);
        Chip.StartFrame=Tl;
        Chip.FadeStartFrame=Sonic.Exit0+double(K%6);
        Chip.BaseScale=BaseScale;
        Chip.DiamCm=Diam;
        Chip.Points=Pts;
        Chip.Rots.Reserve(Pts.Num());
        FVector CurRot=R0;
        for(int32 I=0;I<Pts.Num();++I)
        {
            const bool bMoving=(I==0)||((Pts[I]-Pts[I-1]).Size()>0.05);
            if(bMoving)CurRot+=Av;
            Chip.Rots.Add(CurRot);
        }
        SonicChipRocks.Add(MoveTemp(Chip));
    }

    for(int32 K=0;K<14;++K)
    {
        const double D=FDragonSonicMapTimeline::WaveStartM+.2+(Sonic.DEnd-FDragonSonicMapTimeline::WaveStartM-.3)*(K+Rs.Uniform(0.,.8))/14.;
        const double SideSign=(K%2==0)?1.:-1.;
        const int32 T0=FMath::RoundToInt(FDragonSonicMapTimeline::Release+(D-FDragonSonicMapTimeline::WaveStartM)/FDragonSonicMapTimeline::WaveSpeedMPerFrame)+1;
        const int32 Life=Rs.RandInt(14,18);
        const FVector P0=AtD(D,Rs.Uniform(8.,14.),SideSign*Rs.Uniform(12.,20.));
        const FVector Drift=Sonic.Side*(SideSign*12.)+FVector(0.,0.,10.)+Sonic.Dir*6.;
        TArray<FDragonBlazeQuadKey> Keys;
        Keys.Add({double(T0-1),P0,.001});
        for(int32 I=0;I<=Life;++I)
        {
            const double U=double(I)/double(Life);
            Keys.Add({double(T0+I),P0+Drift*U,.12+(.48-.12)*FMath::Pow(SonicSS(U),.7)});
        }
        Keys.Add({double(T0+Life+1),P0,.001});
        AddQuad(SonicDustMID,3,MoveTemp(Keys));
    }

    // Phase 4 & 5: Per-recipient slash, hit flash, 6 forward sprays, and lethal-only vanish FX + 4 end-of-ray trails.
    for(const auto& M:Sonic.Recipients)
    {
        const double T=M.Hit;
        const FVector B=M.Position;
        const FVector Chest=FVector(B.X,B.Y,B.Z+62.)+CamDir2D(B)*6.;

        AddQuad(MatSlash,9,{
            {T-1.,Chest,.001},
            {T,Chest,.9},
            {T+3.,Chest,.9*.92},
            {T+7.,Chest,.001}
        });
        AddQuad(MatFlash,8,{
            {T-1.,Chest,.001},
            {T,Chest,.22},
            {T+2.,Chest,.16},
            {T+6.,Chest,.001}
        });

        for(int32 J=0;J<6;++J)
        {
            const FVector V0=Sonic.Dir*Rs.Uniform(150.,280.)+FVector(0.,0.,Rs.Uniform(20.,120.))+Sonic.Side*Rs.Uniform(-80.,80.);
            const int32 Life=Rs.RandInt(5,7);
            FDragonBlazeStreak S;
            S.Actor=SpawnMeshActor(MeshStreak,(J%2)?MatSprayGold:MatSprayIce,7);
            S.StartFrame=T;
            S.LifeFrames=Life;
            S.WidthCm=1.8;
            S.TailFrames=2;
            S.Points=SonicBallistic(Chest,V0,Life,300.,false,0.);
            SonicStreaks.Add(MoveTemp(S));
        }
    }

    for(int32 J=0;J<4;++J)
    {
        const int32 T0=FMath::FloorToInt(Sonic.WaveEnd);
        const FVector P0=AtD(Sonic.DEnd,Rs.Uniform(25.,80.),Rs.Uniform(-10.,10.));
        const FVector V0=Sonic.Dir*Rs.Uniform(280.,360.)+FVector(0.,0.,Rs.Uniform(-30.,50.))+Sonic.Side*Rs.Uniform(-35.,35.);
        FDragonBlazeStreak S;
        S.Actor=SpawnMeshActor(MeshStreak,MatSprayIce,6);
        S.StartFrame=T0;
        S.LifeFrames=6;
        S.WidthCm=2.2;
        S.TailFrames=3;
        S.Points=SonicBallistic(P0,V0,6,0.,false,0.);
        SonicStreaks.Add(MoveTemp(S));
    }

    for(const auto& M:Sonic.Recipients)
    {
        if(!M.bLethal)continue;
        const FVector B=M.Position;
        const FVector VanishP=B+FVector(0.,0.,70.);
        const double VEnd=M.Vanish;
        AddQuad(MatDeathStar,9,{
            {VEnd-5.,VanishP,.001},
            {VEnd-2.,VanishP,.8},
            {VEnd+1.,VanishP,.5},
            {VEnd+7.,VanishP,.001}
        });
        AddQuad(MatDeathGlow,8,{
            {VEnd-6.,VanishP,.001},
            {VEnd-2.,VanishP,.7},
            {VEnd+3.,VanishP,.3},
            {VEnd+9.,VanishP,.001}
        });
        SpawnNiagara(SysDeathEmber,B+FVector(0.,0.,20.),FRotator::ZeroRotator,.1,VEnd-4.,VEnd+22.);
    }

    UpdateSonic(0.);
    return true;
}

void UDragonMapSpellVfx::UpdateSonic(double Frame)
{
    const double EndF=DurationFrames;
    const FVector CamLoc=Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector;
    const double Rel=double(FDragonSonicMapTimeline::Release);
    const double Ch0=double(FDragonSonicMapTimeline::ChargeStart);
    const double Ch1=double(FDragonSonicMapTimeline::ChargePeak);
    const double TEndFloor=double(FMath::FloorToInt(Sonic.WaveEnd));
    const double TOutCeil=FMath::CeilToDouble(Sonic.WaveOut);

    // 1. Evaluate global CC_* scalar curves (exact match to ue_gsm2_vfx30.py CUR).
    const float WaveDVal=Frame<Rel?-1.f:float(FMath::Min(FDragonSonicMapTimeline::WaveDistAt(Frame),Sonic.DOut));
    const float WaveFVal=float(SonicLinear(Frame,{{0.,0.},{Rel-1.,0.},{Rel,1.},{TEndFloor,1.},{TOutCeil+1.,0.},{EndF,0.}}));
    const float FurVal=float(SonicLinear(Frame,{{0.,1.},{Sonic.Exit0,1.},{Sonic.Exit0+12.,0.},{EndF,0.}}));
    const float RingVal=float(SonicLinear(Frame,{{0.,0.},{Ch0-1.,0.},{Ch0+4.,1.},{Rel,1.},{Rel+5.,0.},{EndF,0.}}));
    const float ShockVal=float(SonicLinear(Frame,{{0.,0.},{Rel-1.,0.},{Rel,1.},{Rel+6.,0.},{EndF,0.}}));
    const float BoomVal=float(SonicLinear(Frame,{{0.,0.},{Rel-1.,0.},{Rel,1.},{Rel+2.,1.},{Rel+5.,0.},{EndF,0.}}));
    const float ChipHotVal=float(SonicLinear(Frame,{{0.,0.},{Rel,1.},{TEndFloor+4.,.6},{TEndFloor+14.,0.},{EndF,0.}}));

    if(SonicRingMID)
    {
        SonicRingMID->SetScalarParameterValue(TEXT("CC_GSM30T"),float(Frame));
        SonicRingMID->SetScalarParameterValue(TEXT("CC_GSM30Ring"),RingVal);
    }
    for(UMaterialInstanceDynamic* ArcMID:SonicArcMIDs)if(ArcMID)
    {
        ArcMID->SetScalarParameterValue(TEXT("CC_GSM30T"),float(Frame));
        ArcMID->SetScalarParameterValue(TEXT("CC_GSM30Ring"),RingVal);
    }
    if(SonicShockMID)SonicShockMID->SetScalarParameterValue(TEXT("CC_GSM30Shock"),ShockVal);
    if(SonicBoomMID)SonicBoomMID->SetScalarParameterValue(TEXT("CC_GSM30Boom"),BoomVal*0.92f);
    if(SonicWaveMID)
    {
        SonicWaveMID->SetScalarParameterValue(TEXT("CC_GSM30T"),float(Frame));
        SonicWaveMID->SetScalarParameterValue(TEXT("CC_GSM30WaveF"),WaveFVal*0.90f);
    }
    static constexpr double kExtraDelay[2]={3.5, 7.5};
    static constexpr double kExtraWaveScale[2]={1.32, 1.85};
    static constexpr float kExtraWaveAmp[2]={1.38f, 1.88f};
    static constexpr double kExtraBoomScale[2]={1.35, 1.85};
    static constexpr float kExtraBoomAmp[2]={1.30f, 1.72f};
    for(int32 ExtraIdx=0;ExtraIdx<2;++ExtraIdx)
    {
        const double Fw=Frame-kExtraDelay[ExtraIdx];
        const float Wf=float(SonicLinear(Fw,{{0.,0.},{Rel-1.,0.},{Rel,1.},{TEndFloor,1.},{TOutCeil+1.,0.},{EndF,0.}}));
        const float Bf=float(SonicLinear(Fw,{{0.,0.},{Rel-1.,0.},{Rel,1.},{Rel+2.,1.},{Rel+5.,0.},{EndF,0.}}));
        if(SonicExtraWaveMIDs.IsValidIndex(ExtraIdx)&&SonicExtraWaveMIDs[ExtraIdx])
        {
            SonicExtraWaveMIDs[ExtraIdx]->SetScalarParameterValue(TEXT("CC_GSM30T"),float(FMath::Max(0.,Fw)));
            SonicExtraWaveMIDs[ExtraIdx]->SetScalarParameterValue(TEXT("CC_GSM30WaveF"),Wf*kExtraWaveAmp[ExtraIdx]);
        }
        if(SonicExtraBoomMIDs.IsValidIndex(ExtraIdx)&&SonicExtraBoomMIDs[ExtraIdx])
            SonicExtraBoomMIDs[ExtraIdx]->SetScalarParameterValue(TEXT("CC_GSM30Boom"),Bf*kExtraBoomAmp[ExtraIdx]);
    }
    if(SonicFurrowSoilMID)
    {
        SonicFurrowSoilMID->SetScalarParameterValue(TEXT("CC_GSM30WaveD"),WaveDVal);
        SonicFurrowSoilMID->SetScalarParameterValue(TEXT("CC_GSM30Fur"),FurVal);
    }
    if(SonicFurrowHotMID)
    {
        SonicFurrowHotMID->SetScalarParameterValue(TEXT("CC_GSM30T"),float(Frame));
        SonicFurrowHotMID->SetScalarParameterValue(TEXT("CC_GSM30WaveD"),WaveDVal);
        SonicFurrowHotMID->SetScalarParameterValue(TEXT("CC_GSM30Fur"),FurVal);
    }
    if(SonicDustMID)SonicDustMID->SetScalarParameterValue(TEXT("CC_GSM30T"),float(Frame));
    if(SonicChipMID)SonicChipMID->SetScalarParameterValue(TEXT("CC_GSM30ChipHot"),ChipHotVal);

    // 2. Range pads.
    for(const auto& Pad:SonicPads)if(Pad.Actor.IsValid())
    {
        const bool bVis=(Frame>=Pad.OnFrame&&Frame<=Pad.OffFrame);
        Pad.Actor->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            double S=.2;
            for(int32 I=0;I+1<Pad.Keys.Num();++I)
            {
                if(Frame<=Pad.Keys[0].X){S=Pad.Keys[0].Y;break;}
                if(Frame>=Pad.Keys.Last().X){S=Pad.Keys.Last().Y;break;}
                if(Frame>=Pad.Keys[I].X&&Frame<=Pad.Keys[I+1].X)
                {S=FMath::Lerp(Pad.Keys[I].Y,Pad.Keys[I+1].Y,(Frame-Pad.Keys[I].X)/FMath::Max(1e-6,Pad.Keys[I+1].X-Pad.Keys[I].X));break;}
            }
            Pad.Actor->SetActorLocation(Pad.Location);
            Pad.Actor->SetActorScale3D(FVector(S,S,1.));
        }
    }

    // 3. ChargeRing, 8 WindArcs, Boom, Shock, Crescent Wave & moving WaveLight.
    if(SonicRingActor.IsValid())
    {
        const bool bVis=(Frame>=Ch0-1.&&Frame<=Rel+5.&&RingVal>1e-3f);
        SonicRingActor->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const double S=SonicLinear(Frame,{{Ch0-1.,.2},{Ch0+5.,.95},{Ch1,.95*1.2},{Rel+2.,.95*1.45},{Rel+5.,.001}});
            SonicRingActor->SetActorScale3D(FVector(S,S,1.));
        }
    }
    for(const auto& Arc:SonicArcs)if(Arc.Actor.IsValid())
    {
        const bool bVis=(Frame>=Arc.OnFrame-1.&&Frame<=Rel+4.&&RingVal>1e-3f);
        Arc.Actor->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const double S=Arc.Diam*SonicLinear(Frame,{{Arc.OnFrame-1.,.001},{Arc.OnFrame+5.,1.},{Rel,1.},{Rel+3.,1.6},{Rel+4.,.001}});
            Arc.Actor->SetActorScale3D(FVector(S,S,1.));
        }
    }
    if(SonicBoomActor.IsValid())
    {
        const bool bVis=(Frame>=Rel-1.&&Frame<=Rel+6.&&BoomVal>1e-3f);
        SonicBoomActor->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const FVector BoomBase=SonicHandPoint+Sonic.Dir*22.;
            const double FwdCm=SonicLinear(Frame,{{Rel-1.,0.},{Rel,0.},{Rel+2.,18.},{Rel+5.,40.},{Rel+6.,40.}});
            const double S=0.88*SonicLinear(Frame,{{Rel-1.,.001},{Rel,.3},{Rel+2.,.65},{Rel+5.,1.05},{Rel+6.,.001}});
            SonicBoomActor->SetActorLocationAndRotation(BoomBase+Sonic.Dir*FwdCm,SonicBoomRot);
            SonicBoomActor->SetActorScale3D(FVector(S,S,1.));
        }
    }
    for(int32 ExtraIdx=0;ExtraIdx<SonicExtraBoomActors.Num()&&ExtraIdx<2;++ExtraIdx)
    {
        auto& BA=SonicExtraBoomActors[ExtraIdx];
        if(!BA.IsValid())continue;
        const double Fb=Frame-kExtraDelay[ExtraIdx];
        const float Bf=float(SonicLinear(Fb,{{0.,0.},{Rel-1.,0.},{Rel,1.},{Rel+2.,1.},{Rel+5.,0.},{EndF,0.}}));
        const bool bVis=(Fb>=Rel-1.&&Fb<=Rel+6.&&Bf>1e-3f);
        BA->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const FVector BoomBase=SonicHandPoint+Sonic.Dir*(22.+24.*(ExtraIdx+1))+FVector(0.,0.,10.*(ExtraIdx+1));
            const double FwdCm=SonicLinear(Fb,{{Rel-1.,0.},{Rel,0.},{Rel+2.,22.},{Rel+5.,48.},{Rel+6.,48.}});
            const double S=kExtraBoomScale[ExtraIdx]*SonicLinear(Fb,{{Rel-1.,.001},{Rel,.3},{Rel+2.,.65},{Rel+5.,1.05},{Rel+6.,.001}});
            BA->SetActorLocationAndRotation(BoomBase+Sonic.Dir*FwdCm,SonicBoomRot);
            BA->SetActorScale3D(FVector(S,S,1.));
        }
    }
    if(SonicShockActor.IsValid())
    {
        const bool bVis=(Frame>=Rel-1.&&Frame<=Rel+7.&&ShockVal>1e-3f);
        SonicShockActor->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const double S=1.7*SonicLinear(Frame,{{Rel-1.,.001},{Rel,.3},{Rel+6.,1.},{Rel+7.,.001}});
            SonicShockActor->SetActorScale3D(FVector(S,S,1.));
        }
    }
    auto UpdateMapWave=[&](AStaticMeshActor* WA,double LocalFrame,double ScaleMul)
    {
        if(!WA)return;
        const float LocalWaveF=float(SonicLinear(LocalFrame,{{0.,0.},{Rel-1.,0.},{Rel,1.},{TEndFloor,1.},{TOutCeil+1.,0.},{EndF,0.}}));
        double WScale=.001;
        if(LocalFrame>=Rel&&LocalFrame<Rel+3.)WScale=SonicWaveScaleBase*(.25+.75*SonicSS((LocalFrame-Rel)/3.));
        else if(LocalFrame>=Rel+3.&&LocalFrame<=Sonic.WaveEnd)WScale=SonicWaveScaleBase;
        else if(LocalFrame>Sonic.WaveEnd&&LocalFrame<=Sonic.WaveOut+1.)WScale=SonicWaveScaleBase*(1.+.25*SonicSS((LocalFrame-Sonic.WaveEnd)/FMath::Max(Sonic.WaveOut-Sonic.WaveEnd,1e-3)));
        WScale*=ScaleMul;
        const bool bVis=(WScale>.002&&LocalWaveF>1e-3f);
        WA->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const double DistM=FMath::Max(FDragonSonicMapTimeline::WaveDistAt(LocalFrame),FDragonSonicMapTimeline::WaveStartM);
            WA->SetActorLocationAndRotation(Sonic.CasterGround+Sonic.Dir*(DistM*100.)+FVector(0.,0.,1.),SonicWaveRot);
            WA->SetActorScale3D(FVector(WScale));
        }
    };
    UpdateMapWave(SonicWaveActor.Get(),Frame,0.85);
    for(int32 ExtraIdx=0;ExtraIdx<SonicExtraWaveActors.Num()&&ExtraIdx<2;++ExtraIdx)
        UpdateMapWave(SonicExtraWaveActors[ExtraIdx].Get(),Frame-kExtraDelay[ExtraIdx],kExtraWaveScale[ExtraIdx]);
    if(SonicWaveLight.IsValid())
    {
        const double DistM=FMath::Max(FDragonSonicMapTimeline::WaveDistAt(Frame),FDragonSonicMapTimeline::WaveStartM)-.35;
        if(auto* Owner=SonicWaveLight->GetOwner())
            Owner->SetActorLocation(Sonic.CasterGround+Sonic.Dir*(DistM*100.)+FVector(0.,0.,45.));
    }

    // 4. Camera-facing quads (motes, charge orb, flashes, slashes, dust, death glow/star).
    for(const auto& Q:SonicQuads)if(Q.Actor.IsValid()&&!Q.Keys.IsEmpty())
    {
        if(Frame<Q.Keys[0].Frame||Frame>Q.Keys.Last().Frame)
        {Q.Actor->SetActorHiddenInGame(true);continue;}
        FVector P=Q.Keys.Last().Position;
        double Sz=Q.Keys.Last().SizeM;
        if(Frame<=Q.Keys[0].Frame){P=Q.Keys[0].Position;Sz=Q.Keys[0].SizeM;}
        else
        {
            for(int32 I=0;I+1<Q.Keys.Num();++I)if(Frame>=Q.Keys[I].Frame&&Frame<=Q.Keys[I+1].Frame)
            {
                const double Alpha=(Frame-Q.Keys[I].Frame)/FMath::Max(1e-6,Q.Keys[I+1].Frame-Q.Keys[I].Frame);
                P=FMath::Lerp(Q.Keys[I].Position,Q.Keys[I+1].Position,Alpha);
                Sz=FMath::Lerp(Q.Keys[I].SizeM,Q.Keys[I+1].SizeM,Alpha);
                break;
            }
        }
        if(Sz<=.0015){Q.Actor->SetActorHiddenInGame(true);continue;}
        Q.Actor->SetActorHiddenInGame(false);
        Q.Actor->SetActorLocationAndRotation(P,SonicFaceCamQuad(P,CamLoc));
        Q.Actor->SetActorScale3D(FVector(Sz,1.,Sz));
    }

    // 5. Streaks (ground sparks, per-hit forward sprays, end-of-ray trails).
    for(const auto& S:SonicStreaks)if(S.Actor.IsValid())
    {
        const double RelF=Frame-S.StartFrame;
        if(RelF<0.||RelF>S.LifeFrames)
        {S.Actor->SetActorHiddenInGame(true);continue;}
        const FVector Head=SonicSamplePoints(S.Points,RelF);
        const FVector Tail=SonicSamplePoints(S.Points,FMath::Max(0.,RelF-S.TailFrames));
        const FVector D=Head-Tail;
        const double Len=D.Size();
        if(Len<=2.)
        {S.Actor->SetActorHiddenInGame(true);continue;}
        const FVector Xv=D/Len;
        const FVector ToCam=CamLoc-(Tail+Head)*.5;
        FVector Yv=ToCam-Xv*FVector::DotProduct(ToCam,Xv);
        Yv=Yv.GetSafeNormal();
        if(Yv.IsNearlyZero())Yv=FVector::UpVector;
        S.Actor->SetActorHiddenInGame(false);
        S.Actor->SetActorLocationAndRotation(Tail,FRotationMatrix::MakeFromXY(Xv,Yv).Rotator());
        S.Actor->SetActorScale3D(FVector(Len/100.*1.1,1.,S.WidthCm/100.));
    }

    // 6. Ballistic soil chips (settle & stop spinning on floor, then sink & shrink at FadeStartFrame..+10).
    for(const auto& R:SonicChipRocks)if(R.Actor.IsValid())
    {
        if(Frame<R.StartFrame||Frame>=R.FadeStartFrame+10.)
        {R.Actor->SetActorHiddenInGame(true);continue;}
        const double RelF=Frame-R.StartFrame;
        FVector P=SonicSamplePoints(R.Points,RelF);
        const double ClampedRot=FMath::Clamp(RelF,0.,double(R.Rots.Num()-1));
        const int32 I0=FMath::FloorToInt(ClampedRot),I1=FMath::Min(I0+1,R.Rots.Num()-1);
        const FVector Ang=FMath::Lerp(R.Rots[I0],R.Rots[I1],ClampedRot-I0);
        double Scale=R.BaseScale;
        if(Frame>R.FadeStartFrame)
        {
            const double U=FMath::Clamp((Frame-R.FadeStartFrame)/10.,0.,1.);
            P.Z-=R.DiamCm*.6*U;
            Scale=FMath::Lerp(R.BaseScale,.001,U);
        }
        if(Scale<=1.5e-3){R.Actor->SetActorHiddenInGame(true);continue;}
        R.Actor->SetActorHiddenInGame(false);
        R.Actor->SetActorLocationAndRotation(P,SonicPyRot(Ang.X,Ang.Y,Ang.Z));
        R.Actor->SetActorScale3D(FVector(Scale));
    }

    // 7. Niagara systems (lethal-only ice-blue vanish ember).
    for(auto& NS:SonicNiagaras)if(NS.Component.IsValid())
    {
        auto* N=NS.Component.Get();
        if(Frame<NS.StartFrame)
        {
            N->DeactivateImmediate();
            N->SetRenderingEnabled(false);
            continue;
        }
        if(auto* Owner=N->GetOwner())Owner->SetActorHiddenInGame(false);
        N->SetRenderingEnabled(true);
        if(!NS.bActivated){N->Activate(true);NS.bActivated=true;}
        if(auto Controller=N->GetSystemInstanceController();Controller.IsValid()&&Controller->IsValid())
        {
            Controller->SetRequestedExecutionState_Deferred(Frame<NS.EndFrame?ENiagaraExecutionState::Active:ENiagaraExecutionState::Inactive);
            if(!Controller->IsComplete())
            {
                const float Age=FMath::RoundToFloat(float((Frame-NS.StartFrame)/24.)*10000.f)/10000.f;
                N->SetDesiredAge(Age);
            }
        }
    }

    // 8. Point lights (candelas).
    for(const auto& PL:SonicPointLights)if(PL.Component.IsValid()&&!PL.Keys.IsEmpty())
    {
        double Val=PL.Keys.Last().Y;
        if(Frame<=PL.Keys[0].X)Val=PL.Keys[0].Y;
        else
        {
            for(int32 I=0;I+1<PL.Keys.Num();++I)if(Frame>=PL.Keys[I].X&&Frame<=PL.Keys[I+1].X)
            {Val=FMath::Lerp(PL.Keys[I].Y,PL.Keys[I+1].Y,(Frame-PL.Keys[I].X)/FMath::Max(1e-6,PL.Keys[I+1].X-PL.Keys[I].X));break;}
        }
        PL.Component->SetIntensity(float(Val));
    }

    // 9. Scene light dimming (0.86) & fixed-camera PostProcess bloom (zero camera transform/angle/focal changes).
    const double Dim=SonicSmoothCtrl(Frame,{
        {0.,1.},{Ch0,1.},{Ch0+10.,.86},{double(FMath::FloorToInt(Sonic.WaveOut))+10.,.86},{Sonic.Exit0+6.,1.},{EndF,1.}
    });
    for(const auto& SL:SonicSceneLights)if(SL.Component.IsValid())
        SonicSetSceneLight(SL.Component.Get(),float(SL.Original*(1.-(1.-Dim)*SL.Weight)));

    if(Camera.IsValid())
    {
        auto& Post=Camera->GetCineCameraComponent()->PostProcessSettings;
        Post.bOverride_BloomThreshold=true;Post.BloomThreshold=2.f;
        Post.bOverride_BloomSizeScale=true;Post.BloomSizeScale=3.f;
        Post.bOverride_VignetteIntensity=true;Post.VignetteIntensity=0.f;
        double Bloom=SonicEnvAt(Frame,{{0.,0.},{Ch0,.02},{Rel,.06},{double(FMath::FloorToInt(Sonic.WaveOut)),.04},{Sonic.Exit1,0.}});
        Bloom=FMath::Max(Bloom,SonicEnvAt(Frame,{{Rel-1.,0.},{Rel,.05},{Rel+4.,0.}}));
        for(const auto& M:Sonic.Recipients)
            Bloom=FMath::Max(Bloom,SonicEnvAt(Frame,{{M.Hit-1.,0.},{M.Hit,.05},{M.Hit+4.,0.}}));
        Post.bOverride_BloomIntensity=true;Post.BloomIntensity=float(Bloom);
    }
}

void UDragonMapSpellVfx::RestoreSonic()
{
    for(const auto& D:SonicBodyDecals)if(D.Component.IsValid())
        D.Component->SetReceivesDecals(D.bReceivesDecals);
    SonicBodyDecals.Empty();

    for(const auto& SL:SonicSceneLights)if(SL.Component.IsValid())
        SonicSetSceneLight(SL.Component.Get(),SL.Original);

    for(const auto& PL:SonicPointLights)if(PL.Component.IsValid())
        PL.Component->SetIntensity(0.f);

    if(bSonicCasterCaptured&&CasterMesh.IsValid()&&CasterMesh->GetOwner())
        CasterMesh->GetOwner()->SetActorTransform(SonicCasterTransform);
    bSonicCasterCaptured=false;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::SonicDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("recipients"),Sonic.Recipients.Num());
    O->SetNumberField(TEXT("ray_count"),Sonic.RayCount);
    O->SetNumberField(TEXT("lethal_count"),Sonic.LethalCount);
    O->SetNumberField(TEXT("first_hit"),Sonic.FirstHit);
    O->SetNumberField(TEXT("last_hit"),Sonic.LastHit);
    O->SetNumberField(TEXT("wave_end"),Sonic.WaveEnd);
    O->SetNumberField(TEXT("wave_out"),Sonic.WaveOut);
    O->SetNumberField(TEXT("exit0"),Sonic.Exit0);
    O->SetNumberField(TEXT("exit1"),Sonic.Exit1);
    O->SetNumberField(TEXT("frames"),Sonic.Frames);
    O->SetNumberField(TEXT("spawned_actors"),SonicActors.Num());
    O->SetNumberField(TEXT("range_pads"),SonicPads.Num());
    O->SetNumberField(TEXT("wind_arcs"),SonicArcs.Num());
    O->SetNumberField(TEXT("niagaras"),SonicNiagaras.Num());
    O->SetNumberField(TEXT("scene_lights_bound"),SonicSceneLights.Num());
    TArray<TSharedPtr<FJsonValue>> DirArr={
        MakeShared<FJsonValueNumber>(Sonic.Dir.X),
        MakeShared<FJsonValueNumber>(Sonic.Dir.Y)
    };
    O->SetArrayField(TEXT("dir_xy"),DirArr);
    return O;
}
