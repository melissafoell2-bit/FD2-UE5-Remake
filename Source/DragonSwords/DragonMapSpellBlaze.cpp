#include "DragonMapSpellVfx.h"
#include "CCVisualRandom.h"
#include "DragonSpellVfx.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/DecalComponent.h"
#include "Components/HeterogeneousVolumeComponent.h"
#include "Components/LightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DecalActor.h"
#include "Engine/PointLight.h"
#include "Engine/PostProcessVolume.h"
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
#include "SparseVolumeTexture/SparseVolumeTexture.h"

namespace {
constexpr double BlazeTau=6.283185307179586476925286766559;

double BlazeSS(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}

double BlazeLinear(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,(F-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}

double BlazeSmoothCtrl(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,BlazeSS((F-A->X)/FMath::Max(1e-6,B->X-A->X)));
    return (Keys.end()-1)->Y;
}

double BlazeEnvAt(double F,std::initializer_list<FVector2D> Keys)
{
    auto First=Keys.begin(),Last=Keys.end()-1;
    if(F<First->X||F>Last->X)return 0.;
    return BlazeLinear(F,Keys);
}

void BlazeSetSceneLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}

TArray<FVector> BlazeBallistic(FVector P0,FVector V0,int32 Steps,double Gravity,bool bHasFloor,double FloorZ,double Bounce=0.3)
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

FVector BlazeSamplePoints(const TArray<FVector>& Pts,double Rel)
{
    if(Pts.IsEmpty())return FVector::ZeroVector;
    const double Clamped=FMath::Clamp(Rel,0.,double(Pts.Num()-1));
    const int32 I0=FMath::FloorToInt(Clamped),I1=FMath::Min(I0+1,Pts.Num()-1);
    return FMath::Lerp(Pts[I0],Pts[I1],Clamped-I0);
}

FRotator BlazePyRot(double Roll,double Pitch,double Yaw)
{
    return FRotator(Pitch,Yaw,Roll);
}

FRotator BlazeFaceCamQuad(const FVector& P,const FVector& CamLoc)
{
    return FRotationMatrix::MakeFromYZ(CamLoc-P,FVector::UpVector).Rotator();
}
}

bool UDragonMapSpellVfx::PrepareBlaze(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,
    FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=29||!Camera.IsValid()||!CasterMesh.IsValid()||TileGround.IsEmpty())
    {Error=TEXT("熾炎刀地圖版缺少固定機位、施法者或格子高度");return false;}

    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;

    // Bind chapter lights from lights_by_level (SUN k=1.0, SKYLIGHT k=0.8, CHAR_FILL k=0.6).
    if(Data->HasField(TEXT("lights_by_level")))
    {
        const TSharedPtr<FJsonObject>* NativeLights=nullptr;
        if(!Data->GetObjectField(TEXT("lights_by_level"))->TryGetObjectField(GetWorld()->GetOutermost()->GetName(),NativeLights))
        {Error=TEXT("熾炎刀本地圖的原生燈光綁定未核實");return false;}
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
                            BlazeSceneLights.Add({C,C->Intensity,Role.Value});
            }
        }
    }

    // Validate committed Fd2Core receipts and build recipient table.
    TArray<FDragonBlazeMoment> Rows;
    TSet<FIntPoint> OccupiedRecipientTiles;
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
        {Error=TEXT("熾炎刀地圖版只接受原版一次提交的劍技傷害回執");return false;}

        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
        const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
        const float* Z=TileGround.Find(Tile);
        if(!Z){Error=TEXT("熾炎刀目標超出菱形 13 格地面高度表");return false;}

        FDragonBlazeMoment M;
        M.Slot=R.Slot;
        M.Tile=Tile;
        M.Position=(*A)->GetActorLocation();
        M.Position.Z=*Z;
        M.bLethal=(R.HpAfter<=0);
        M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,CamRight2D)/300.,-.8,.8);
        Rows.Add(M);
        OccupiedRecipientTiles.Add(Tile);
        RecipientLocations.Add(Tile,M.Position);
        RecipientSlots.Add(Tile,R.Slot);
        RecipientMeshes.Add(R.Slot,(*A)->FindComponentByClass<USkeletalMeshComponent>());
    }

    // Compute median ground Z (GZL) and slope span across walkable diamond cells.
    FCollisionQueryParams RoofQuery(SCENE_QUERY_STAT(FD2BlazeRoof),true);
    RoofQuery.AddIgnoredActor(GetOwner());
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))RoofQuery.AddIgnoredActor(Pair.Value);

    TArray<float> ValidGroundZs;
    TMap<FIntPoint,float> PadCells;
    double MinGroundZ=DBL_MAX,MaxGroundZ=-DBL_MAX;
    for(const auto& Pair:TileGround)
    {
        const FIntPoint Tile=Pair.Key;
        const float CellZ=Pair.Value;
        const FVector CellWorld=Center+Basis.RotateVector(FVector(Tile.X*100.,Tile.Y*100.,0.));
        bool bWallBlocked=false;
        if(Tile!=FIntPoint::ZeroValue&&!OccupiedRecipientTiles.Contains(Tile))
        {
            TArray<FHitResult> Hits;
            GetWorld()->LineTraceMultiByObjectType(Hits,
                FVector(CellWorld.X,CellWorld.Y,CellZ+260.),
                FVector(CellWorld.X,CellWorld.Y,CellZ+38.),
                FCollisionObjectQueryParams(ECC_WorldStatic),RoofQuery);
            for(const auto& H:Hits)if(H.bBlockingHit){bWallBlocked=true;break;}
        }
        if(!bWallBlocked)
        {
            ValidGroundZs.Add(CellZ);
            PadCells.Add(Tile,CellZ);
            MinGroundZ=FMath::Min(MinGroundZ,double(CellZ));
            MaxGroundZ=FMath::Max(MaxGroundZ,double(CellZ));
        }
    }
    if(ValidGroundZs.IsEmpty())
    {
        ValidGroundZs.Add(Caster.Z);
        MinGroundZ=MaxGroundZ=Caster.Z;
    }
    for(const auto& M:Rows){MinGroundZ=FMath::Min(MinGroundZ,M.Position.Z);MaxGroundZ=FMath::Max(MaxGroundZ,M.Position.Z);}
    ValidGroundZs.Sort();
    const double GZL=ValidGroundZs[ValidGroundZs.Num()/2];

    AActor* CasterActor=CasterMesh->GetOwner();
    BlazeCasterTransform=CasterActor->GetActorTransform();
    bBlazeCasterCaptured=true;
    const FVector CasterLoc=CasterActor->GetActorLocation();
    const FVector C0(CasterLoc.X,CasterLoc.Y,GZL);

    if(!Blaze.Build(C0,MoveTemp(Rows)))
    {Error=TEXT("熾炎刀原版有效目標時序建立失敗");return false;}
    DurationFrames=Blaze.Frames;

    // Populate Targets for HUD Optima numerals & diagnostics.
    for(const auto& R:Results)
    {
        AActor* UnitActor=Actors.FindChecked(R.Slot);
        const auto* M=Blaze.Find(R.Slot);
        if(!M){Error=TEXT("熾炎刀目標時序查找失敗");return false;}
        FDragonMapSpellUnit U;
        U.Result=R;
        U.Actor=UnitActor;
        U.HomeTransform=UnitActor->GetActorTransform();
        U.Home=U.HomeTransform.GetLocation();
        U.Ground=M->Position;
        U.Tile=M->Tile;
        U.HitFrame=M->Erupt;
        U.NumberFrame=M->Number;
        U.DeathFrame=M->Die0;
        U.NumberStaggerZ=0.;
        U.DisplayAmount=FMath::Max(int64(0),R.HpBefore-R.HpAfter);
        Targets.Add(U);
    }

    // Disable decal reception on all map character primitives; restore in RestoreBlaze().
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))
    {
        TInlineComponentArray<UPrimitiveComponent*> Prims(Pair.Value);
        for(auto* Prim:Prims)if(Prim)
        {
            BlazeBodyDecals.Add({Prim,bool(Prim->bReceivesDecals)});
            Prim->SetReceivesDecals(false);
        }
    }

    // Ensure chibi Tieno's local +Y front faces toward the camera hemisphere so the plunged flame blade isn't behind his back.
    const FVector CamLoc=Camera->GetActorLocation();
    auto CamDir2D=[&](const FVector& P)
    {
        FVector D(CamLoc.X-P.X,CamLoc.Y-P.Y,0.);
        D=D.GetSafeNormal();
        return D.IsNearlyZero()?FVector(0.,-1.,0.):D;
    };
    const FVector CamFront=CamDir2D(C0);
    double CasterYaw=CasterActor->GetActorRotation().Yaw;
    FVector Face(-FMath::Sin(FMath::DegreesToRadians(CasterYaw)),FMath::Cos(FMath::DegreesToRadians(CasterYaw)),0.);
    if(FVector::DotProduct(Face,CamFront)<0.25)
    {
        Face=CamFront;
        CasterYaw=FMath::RadiansToDegrees(FMath::Atan2(-Face.X,Face.Y));
        FRotator NewRot=CasterActor->GetActorRotation();
        NewRot.Yaw=CasterYaw;
        CasterActor->SetActorRotation(NewRot);
    }
    const FVector BP=C0+Face*32.;
    const FVector Chest0=C0+Face*12.+FVector(0.,0.,60.);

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
    auto* MatEmberO=LoadMat(TEXT("ember_orange_material"));
    auto* MatEmberG=LoadMat(TEXT("ember_gold_material"));
    auto* MatHeat=LoadMat(TEXT("heat_material"));
    auto* MatFlash=LoadMat(TEXT("flash_material"));
    auto* MatSpark=LoadMat(TEXT("spark_material"));
    auto* MatShockBase=LoadMat(TEXT("shock_material"));
    auto* MatBladeBase=LoadMat(TEXT("blade_material"));
    auto* MatPillarBase=LoadMat(TEXT("pillar_material"));
    auto* MatHelixBase=LoadMat(TEXT("helix_material"));
    auto* MatCrackHotBase=LoadMat(TEXT("crack_hot_material"));
    auto* MatCrackScorchBase=LoadMat(TEXT("crack_scorch_material"));
    auto* MatDustBase=LoadMat(TEXT("dust_material"));
    auto* MatChipBase=LoadMat(TEXT("chip_material"));
    auto* MatDeathGlow=LoadMat(TEXT("death_glow_material"));
    auto* MatDeathStar=LoadMat(TEXT("death_star_material"));

    auto* SysDeathEmber=LoadNS(TEXT("death_ember_system"));
    auto* SysHBFirst=LoadNS(TEXT("hellblade_first_system"));
    auto* SysHBLoop=LoadNS(TEXT("hellblade_loop_system"));

    auto* MeshQuad=LoadMesh(TEXT("quad_mesh"));
    auto* MeshStreak=LoadMesh(TEXT("streak_mesh"));
    auto* MeshPlane=LoadMesh(TEXT("plane_mesh"));
    auto* MeshCylinder=LoadMesh(TEXT("cylinder_mesh"));
    auto* MatExplosion=LoadMat(TEXT("explosion_material"));
    auto* SvtExplosion=Cast<UStreamableSparseVolumeTexture>(FSoftObjectPath(Assets->GetStringField(TEXT("explosion_svt"))).ResolveObject());

    TArray<UStaticMesh*> HelixMeshes,RockMeshes;
    for(const auto& V:Assets->GetArrayField(TEXT("helix_meshes")))
        if(auto* M=Cast<UStaticMesh>(FSoftObjectPath(V->AsString()).ResolveObject()))HelixMeshes.Add(M);
    for(const auto& V:Assets->GetArrayField(TEXT("rock_meshes")))
        if(auto* M=Cast<UStaticMesh>(FSoftObjectPath(V->AsString()).ResolveObject()))RockMeshes.Add(M);

    if(!MatPad||!MatEmberO||!MatEmberG||!MatHeat||!MatFlash||!MatSpark||!MatShockBase||!MatBladeBase||
       !MatPillarBase||!MatHelixBase||!MatCrackHotBase||!MatCrackScorchBase||!MatDustBase||!MatChipBase||
       !MatDeathGlow||!MatDeathStar||!SysDeathEmber||!SysHBFirst||!SysHBLoop||
       !MeshQuad||!MeshStreak||!MeshPlane||!MeshCylinder||!MatExplosion||!SvtExplosion||
       HelixMeshes.Num()!=3||RockMeshes.Num()!=6)
    {Error=TEXT("熾炎刀地圖共享特效資產未完成預載");return false;}

    TArray<double> RockExtCm;
    for(const auto& V:Data->GetArrayField(TEXT("rock_ext_cm")))RockExtCm.Add(V->AsNumber());
    if(RockExtCm.Num()!=6){Error=TEXT("熾炎刀碎石尺寸表不完整");return false;}
    const double HelixHeightCm=Data->GetNumberField(TEXT("helix_h_cm"));
    const double PillarHeightCm=260.;
    const double HelixScale=PillarHeightCm/FMath::Max(1.,HelixHeightCm);

    auto MakeMID=[&](UMaterialInterface* Base)->UMaterialInstanceDynamic*
    {
        auto* MID=UMaterialInstanceDynamic::Create(Base,this);
        if(MID)Materials.AddUnique(MID);
        return MID;
    };

    BlazeDustMID=MakeMID(MatDustBase);
    BlazeDustMID->SetVectorParameterValue(TEXT("C0"),FLinearColor(C0.X,C0.Y,C0.Z,1.f));
    BlazeChipMID=MakeMID(MatChipBase);
    BlazeShockMID=MakeMID(MatShockBase);
    BlazeBladeMID=MakeMID(MatBladeBase);

    const FVector BladeCamDir=CamDir2D(BP);
    const FVector BladeRight=FVector::CrossProduct(FVector::UpVector,BladeCamDir).GetSafeNormal();
    BlazeBladeMID->SetScalarParameterValue(TEXT("BaseZ"),float(C0.Z));
    BlazeBladeMID->SetVectorParameterValue(TEXT("RT"),FLinearColor(BladeRight.X,BladeRight.Y,0.f,0.f));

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
        BlazeActors.Add(A);
        return A;
    };

    auto AddQuad=[&](UMaterialInterface* Mat,int32 SortPriority,TArray<FDragonBlazeQuadKey>&& Keys)
    {
        FDragonBlazeQuad Q;
        Q.Actor=SpawnMeshActor(MeshQuad,Mat,SortPriority);
        Q.Keys=MoveTemp(Keys);
        BlazeQuads.Add(MoveTemp(Q));
    };

    auto SpawnPointLight=[&](const FVector& Loc,FLinearColor Color,float AttenuationRadius,float SourceRadius,TArray<FVector2D>&& Keys)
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
        BlazeActors.Add(A);
        BlazePointLights.Add({L,MoveTemp(Keys)});
    };

    auto SpawnNiagara=[&](UNiagaraSystem* System,const FVector& Loc,const FRotator& Rot,double Scale,double StartFrame,double EndFrame,bool bSetVanishColor=false)
    {
        auto* A=GetWorld()->SpawnActor<ANiagaraActor>(Loc,Rot,SpawnParams);
        A->SetDestroyOnSystemFinish(false);
        auto* N=A->GetNiagaraComponent();
        N->SetMobility(EComponentMobility::Movable);
        N->bAutoActivate=false;
        N->SetAsset(System);
        A->SetActorScale3D(FVector(Scale));
        if(bSetVanishColor)
            N->SetVariableLinearColor(FName(TEXT("User.All Change Color")),FLinearColor(1.f,.55f,.2f,1.f));
        N->SetForceSolo(true);
        N->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        N->SetSeekDelta(1.f/24.f);
        N->SetAllowScalability(false);
        N->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
        N->DeactivateImmediate();
        N->SetRenderingEnabled(false);
        N->PrecachePSOs();
        BlazeActors.Add(A);
        BlazeNiagaras.Add({N,StartFrame,EndFrame,false});
    };

    FDragonCCVisualRandom Rs(29);

    // Phase 1: 13-cell diamond range pads (sorted by Manhattan ring then tile).
    TArray<FIntPoint> SortedPads;
    PadCells.GetKeys(SortedPads);
    SortedPads.Sort([](const FIntPoint& A,const FIntPoint& B){
        const int32 DA=FMath::Abs(A.X)+FMath::Abs(A.Y),DB=FMath::Abs(B.X)+FMath::Abs(B.Y);
        if(DA!=DB)return DA<DB;
        return A.X!=B.X?A.X<B.X:A.Y<B.Y;
    });
    for(const FIntPoint& Tile:SortedPads)
    {
        const int32 Dist=FMath::Abs(Tile.X)+FMath::Abs(Tile.Y);
        const double On=FDragonBlazeMapTimeline::RangeOn+2.*Dist;
        const double Off=Blaze.Exit0+2.*Dist;
        const FVector WorldXY=Center+Basis.RotateVector(FVector(Tile.X*100.,Tile.Y*100.,0.));
        FDragonBlazePad Pad;
        Pad.Actor=SpawnMeshActor(MeshPlane,MatPad,2);
        Pad.Location=FVector(WorldXY.X,WorldXY.Y,PadCells[Tile]+2.);
        Pad.Keys.Add({On,.2});
        Pad.Keys.Add({On+4.,.97});
        int32 PulseIdx=0;
        for(double F=On+12.;F<Off;F+=8.,++PulseIdx)Pad.Keys.Add({F,(PulseIdx%2==0)?.93:.98});
        Pad.Keys.Add({Off,.95});
        Pad.Keys.Add({Off+5.,.2});
        Pad.OnFrame=On;
        Pad.OffFrame=Off+5.;
        BlazePads.Add(MoveTemp(Pad));
    }

    // Phase 2: Heat gathering (18 rising embers + chest orb + <=0.5 cd point light).
    for(int32 K=0;K<18;++K)
    {
        const int32 Ts=FDragonBlazeMapTimeline::HeatStart+Rs.RandInt(0,FDragonBlazeMapTimeline::Plunge-FDragonBlazeMapTimeline::HeatStart-6);
        const int32 Life=Rs.RandInt(10,16);
        const double Ang=Rs.Uniform(0.,BlazeTau),R0=Rs.Uniform(14.,34.),Z0=Rs.Uniform(20.,90.);
        const double Vx=Rs.Uniform(-12.,12.),Vy=Rs.Uniform(-12.,12.),S0=.035*Rs.Uniform(.7,1.2);
        const FVector S(C0.X+FMath::Cos(Ang)*R0,C0.Y+FMath::Sin(Ang)*R0,GZL+Z0);
        TArray<FDragonBlazeQuadKey> Keys;
        Keys.Add({double(Ts-1),S,.001});
        for(int32 I=0;I<=Life;++I)
            Keys.Add({double(Ts+I),S+FVector(Vx*I/24.,Vy*I/24.,70.*I/24.),S0*FMath::Sqrt(FMath::Max(0.,1.-double(I)/Life))});
        Keys.Add({double(Ts+Life+1),S,.001});
        AddQuad((K%3==0)?MatEmberG:MatEmberO,6,MoveTemp(Keys));
    }
    {
        TArray<FDragonBlazeQuadKey> HeatKeys;
        HeatKeys.Add({double(FDragonBlazeMapTimeline::HeatStart-1),Chest0,.001});
        for(int32 F=FDragonBlazeMapTimeline::HeatStart;F<=FDragonBlazeMapTimeline::Plunge;++F)
        {
            const double Sz=.06+.16*BlazeSS((F-FDragonBlazeMapTimeline::HeatStart)/double(FDragonBlazeMapTimeline::Plunge-FDragonBlazeMapTimeline::HeatStart))+.012*FMath::Sin(F*2.1);
            HeatKeys.Add({double(F),Chest0,Sz});
        }
        HeatKeys.Add({double(FDragonBlazeMapTimeline::Plunge+3),Chest0,.001});
        AddQuad(MatHeat,6,MoveTemp(HeatKeys));
    }
    SpawnPointLight(Chest0,FLinearColor(1.f,.4f,.08f,1.f),160.f,8.f,{{7.,0.},{28.,.5},{33.,0.}});

    // Phase 3: Plunge (camera-oriented vertical flame blade + flash + shock ring + 16 ballistic sparks + 5 dust quads).
    BlazeBladeActor=SpawnMeshActor(MeshPlane,BlazeBladeMID,7);
    const FVector BladeCenter=BP+FVector(0.,0.,100.)+BladeCamDir*2.;
    BlazeBladeActor->SetActorLocationAndRotation(BladeCenter,FRotationMatrix::MakeFromZX(BladeCamDir,FVector::UpVector).Rotator());
    BlazeBladeActor->SetActorScale3D(FVector(2.4,2.4,1.));

    AddQuad(MatFlash,8,{
        {29.,BP+FVector(0.,0.,15.),.001},
        {30.,BP+FVector(0.,0.,15.),.45},
        {33.,BP+FVector(0.,0.,15.),.22},
        {38.,BP+FVector(0.,0.,15.),.001}
    });

    BlazeShockActor=SpawnMeshActor(MeshPlane,BlazeShockMID,1);
    BlazeShockActor->SetActorLocationAndRotation(FVector(BP.X,BP.Y,C0.Z+3.),FRotator::ZeroRotator);

    SpawnPointLight(BP+FVector(0.,0.,40.),FLinearColor(1.f,.4f,.08f,1.f),220.f,10.f,
        {{29.,0.},{30.,1.0},{36.,.5},{Blaze.LastErupt+4.,.3},{Blaze.LastErupt+12.,0.}});

    for(int32 J=0;J<16;++J)
    {
        const double Th=Rs.Uniform(0.,BlazeTau);
        const FVector V0=FVector(FMath::Cos(Th),FMath::Sin(Th),0.)*Rs.Uniform(120.,260.)+FVector(0.,0.,Rs.Uniform(140.,300.));
        const int32 Life=Rs.RandInt(5,8);
        FDragonBlazeStreak S;
        S.Actor=SpawnMeshActor(MeshStreak,MatSpark,6);
        S.StartFrame=FDragonBlazeMapTimeline::Plunge;
        S.LifeFrames=Life;
        S.WidthCm=1.6;
        S.TailFrames=2;
        S.Points=BlazeBallistic(BP+FVector(0.,0.,8.),V0,Life,700.,false,0.);
        BlazeStreaks.Add(MoveTemp(S));
    }
    for(int32 J=0;J<5;++J)
    {
        const double Th=BlazeTau*J/5.+Rs.Uniform(-.3,.3);
        const FVector P0=BP+FVector(FMath::Cos(Th),FMath::Sin(Th),0.)*Rs.Uniform(18.,30.)+FVector(0.,0.,10.);
        TArray<FDragonBlazeQuadKey> Keys;
        Keys.Add({29.,P0,.001});
        for(int32 I=0;I<=16;++I)
            Keys.Add({double(30+I),P0+FVector(0.,0.,12.*I/16.),.14+.36*FMath::Pow(BlazeSS(I/16.),.7)});
        Keys.Add({47.,P0,.001});
        AddQuad(BlazeDustMID,3,MoveTemp(Keys));
    }

    // Phase 4: 12-branch lava crack & scorch decals + per-recipient traveling dust & ballistic chips.
    double MaxDistCm=0.;
    for(const auto& M:Blaze.Recipients)MaxDistCm=FMath::Max(MaxDistCm,M.DistM*100.);
    const double DecalHalfXY=FMath::Max(280.,MaxDistCm+65.);
    const double DecalDepth=FMath::Max(60.,(MaxGroundZ-MinGroundZ)+60.);
    const double ZSpan=FMath::Max(.28,(MaxGroundZ-MinGroundZ)/100.+.28);

    auto ConfigureCrackMID=[&](UMaterialInstanceDynamic* MID)
    {
        MID->SetVectorParameterValue(TEXT("C0"),FLinearColor(C0.X,C0.Y,C0.Z,1.f));
        MID->SetScalarParameterValue(TEXT("ZSpan"),float(ZSpan));
        const FLinearColor Far(C0.X+100000.,C0.Y,C0.Z,1.f);
        for(int32 K=0;K<12;++K)
        {
            const bool bActive=K<Blaze.Recipients.Num();
            const FVector BPos=bActive?Blaze.Recipients[K].Position:FVector::ZeroVector;
            MID->SetVectorParameterValue(*FString::Printf(TEXT("B%d"),K),bActive?FLinearColor(BPos.X,BPos.Y,BPos.Z,1.f):Far);
            MID->SetScalarParameterValue(*FString::Printf(TEXT("E%d"),K),bActive?float(Blaze.Recipients[K].Erupt):99999.f);
        }
    };
    BlazeCrackScorchMID=MakeMID(MatCrackScorchBase);
    BlazeCrackHotMID=MakeMID(MatCrackHotBase);
    ConfigureCrackMID(BlazeCrackScorchMID);
    ConfigureCrackMID(BlazeCrackHotMID);

    const FVector DecalCenter(C0.X,C0.Y,0.5*(MinGroundZ+MaxGroundZ)+10.);
    for(int32 Layer=0;Layer<2;++Layer)
    {
        auto* DA=GetWorld()->SpawnActor<ADecalActor>(DecalCenter,FRotator(-90.,0.,0.),SpawnParams);
        auto* DC=DA->GetDecal();
        DC->SetMobility(EComponentMobility::Movable);
        DC->DecalSize=FVector(DecalDepth,DecalHalfXY,DecalHalfXY);
        DC->SortOrder=Layer;
        DC->SetDecalMaterial(Layer==0?BlazeCrackScorchMID:BlazeCrackHotMID);
        DC->PrecachePSOs();
        BlazeActors.Add(DA);
    }

    for(int32 K=0;K<Blaze.Recipients.Num();++K)
    {
        const auto& M=Blaze.Recipients[K];
        FVector Dv(M.Position.X-C0.X,M.Position.Y-C0.Y,0.);
        Dv=Dv.GetSafeNormal();if(Dv.IsNearlyZero())Dv=FVector(1.,0.,0.);
        const FVector Sv=FVector::CrossProduct(Dv,FVector::UpVector).GetSafeNormal();
        static constexpr double Fracs[2]={.38,.72};
        for(int32 J=0;J<2;++J)
        {
            const double Sm=M.DistM*Fracs[J];
            const int32 Tp=FDragonBlazeMapTimeline::CrackStart+FMath::RoundToInt(Sm/FDragonBlazeMapTimeline::CrackSpeedMPerFrame);
            const double GroundAtChip=FMath::Lerp(C0.Z,M.Position.Z,Fracs[J]);
            const FVector P0(C0.X+Dv.X*Sm*100.+Sv.X*(12.*(J%2?1.:-1.)),C0.Y+Dv.Y*Sm*100.+Sv.Y*(12.*(J%2?1.:-1.)),GroundAtChip+10.);
            TArray<FDragonBlazeQuadKey> Keys;
            Keys.Add({double(Tp-1),P0,.001});
            for(int32 I=0;I<=16;++I)
                Keys.Add({double(Tp+I),P0+FVector(0.,0.,10.*I/16.),.12+.3*FMath::Pow(BlazeSS(I/16.),.7)});
            Keys.Add({double(Tp+17),P0,.001});
            AddQuad(BlazeDustMID,3,MoveTemp(Keys));

            const double Diam=Rs.Uniform(3.5,5.5);
            const FVector Pr(C0.X+Dv.X*Sm*100.,C0.Y+Dv.Y*Sm*100.,GroundAtChip+Diam*.5);
            const FVector V0=Sv*Rs.Uniform(-60.,60.)+Dv*Rs.Uniform(10.,40.)+FVector(0.,0.,Rs.Uniform(150.,230.));
            const int32 MeshIdx=(2*K+J)%6;
            FDragonBlazeChipRock Chip;
            Chip.Actor=SpawnMeshActor(RockMeshes[MeshIdx],BlazeChipMID,0,true);
            Chip.StartFrame=Tp;
            Chip.BaseScale=Diam/FMath::Max(RockExtCm[MeshIdx],1e-3);
            Chip.Points=BlazeBallistic(Pr,V0,22,980.,true,GroundAtChip+Diam*.35,.3);
            Chip.R0=FVector(Rs.Uniform(0.,360.),Rs.Uniform(0.,360.),Rs.Uniform(0.,360.));
            Chip.Av=FVector(Rs.Uniform(-25.,25.),Rs.Uniform(-25.,25.),Rs.Uniform(-25.,25.));
            BlazeChipRocks.Add(MoveTemp(Chip));
        }
    }

    // Phase 5: Per-recipient eruption (SVT VDB_Explosion_11 + HellBlade Niagara + Pillar + 3 Helices + Swirl Rocks + Dust + Lethal Vanish FX).
    if(!VolumeStreaming)
    {
        VolumeStreaming=NewObject<UDragonSpellVfx>(GetOwner());
        GetOwner()->AddInstanceComponent(VolumeStreaming);
        VolumeStreaming->RegisterComponent();
        int32 WindowFrames=0;
        Data->TryGetNumberField(TEXT("volume_window_frames"),WindowFrames);
        FString ExplosionSvtPath;
        if(Assets)Assets->TryGetStringField(TEXT("explosion_svt"),ExplosionSvtPath);
        if(WindowFrames>0&&!ExplosionSvtPath.IsEmpty()&&!Blaze.Recipients.IsEmpty())
        {
            auto Stream=MakeShared<FJsonObject>(*Data);
            auto Plans=MakeShared<FJsonObject>();
            TArray<TSharedPtr<FJsonValue>> Cases;
            TSet<FString> SeenCases;
            const int32 TotalF=FMath::CeilToInt(DurationFrames);
            for(int32 F=0;F<=TotalF;++F)
            {
                TArray<FIntPoint> Ranges;
                for(const auto& M:Blaze.Recipients)
                {
                    const int32 Cur=(F>=M.Erupt&&F<=M.Erupt+40.)?FMath::Clamp(FMath::FloorToInt((F-M.Erupt)*2.),0,80):0;
                    const FIntPoint R(FMath::Max(0,Cur-2),FMath::Min(80,Cur+WindowFrames-1));
                    Ranges.AddUnique(R);
                }
                Ranges.Sort([](const FIntPoint& A,const FIntPoint& B){return A.X!=B.X?A.X<B.X:A.Y<B.Y;});
                FString Sig;
                for(const auto& R:Ranges)Sig+=FString::Printf(TEXT("%d-%d;"),R.X,R.Y);
                if(SeenCases.Contains(Sig))continue;
                SeenCases.Add(Sig);
                TArray<TSharedPtr<FJsonValue>> ResRows;
                for(const auto& R:Ranges)
                {
                    TArray<TSharedPtr<FJsonValue>> Pair={MakeShared<FJsonValueNumber>(R.X),MakeShared<FJsonValueNumber>(R.Y)};
                    ResRows.Add(MakeShared<FJsonValueArray>(Pair));
                }
                Cases.Add(MakeShared<FJsonValueArray>(ResRows));
            }
            Plans->SetArrayField(ExplosionSvtPath,Cases);
            Stream->SetObjectField(TEXT("volume_disjoint_reservations"),Plans);
            VolumeStreaming->ConfigureVolumeStreaming(Stream);
        }
        else
        {
            VolumeStreaming->ConfigureVolumeStreaming(Data);
        }
    }

    static const FLinearColor HelixColors[3][2]={
        {FLinearColor(1.f,.30f,.05f,1.f),FLinearColor(1.f,.70f,.30f,1.f)},
        {FLinearColor(1.f,.50f,.10f,1.f),FLinearColor(1.f,.84f,.48f,1.f)},
        {FLinearColor(1.f,.40f,.07f,1.f),FLinearColor(1.f,.76f,.38f,1.f)}
    };

    for(int32 K=0;K<Blaze.Recipients.Num();++K)
    {
        const auto& M=Blaze.Recipients[K];
        const double T=M.Erupt;
        const FVector B=M.Position;
        const FVector Chest=FVector(B.X,B.Y,B.Z+62.)+CamDir2D(B)*6.;

        // Heterogeneous volume explosion (81 frames @ rate 2.0 -> 40 frames).
        {
            auto* VolActor=GetWorld()->SpawnActor<AActor>(B+FVector(0.,0.,35.),BlazePyRot(90.,0.,0.),SpawnParams);
            auto* Root=NewObject<USceneComponent>(VolActor);
            Root->SetMobility(EComponentMobility::Movable);
            VolActor->SetRootComponent(Root);
            VolActor->AddInstanceComponent(Root);
            Root->RegisterComponent();
            Root->SetWorldLocationAndRotation(B+FVector(0.,0.,35.),BlazePyRot(90.,0.,0.));

            auto* Vol=NewObject<UHeterogeneousVolumeComponent>(VolActor);
            Vol->SetMobility(EComponentMobility::Movable);
            Vol->SetupAttachment(Root);
            Vol->SetMaterial(0,MatExplosion);
            Vol->bPlaying=false;
            Vol->Frame=0.f;
            Vol->FrameRate=48.f;
            Vol->StartFrame=0.f;
            Vol->EndFrame=80.f;
            Vol->bLooping=false;
            Vol->bIssueBlockingRequests=false;
            // Batch 209: Match 4K-tuned laser VDB settings (3x lighting downsample + 1.5x step factor) for lush multi-target 4K FPS.
            Vol->LightingDownsampleFactor=3.f;
            Vol->StepFactor=1.5f;
            Vol->ShadowStepFactor=3.f;
            Vol->SetCastShadow(false);
            VolActor->AddInstanceComponent(Vol);
            Vol->RegisterComponent();
            Vol->SetRelativeScale3D(FVector(.035));
            Vol->SetVisibility(false,true);
            Vol->PrecachePSOs();
            if(!VolumeStreaming->RegisterVolume(Vol,Error,80,0))return false;
            BlazeActors.Add(VolActor);
            BlazeVolumes.Add({Vol,T,T+40.,.035});
        }

        AddQuad(MatFlash,8,{
            {T-1.,Chest,.001},
            {T,Chest,.4},
            {T+3.,Chest,.2},
            {T+8.,Chest,.001}
        });

        SpawnNiagara(SysHBFirst,FVector(B.X,B.Y,B.Z+2.),BlazePyRot(0.,0.,30.*K),140./737.56,T-1.,T+14.);
        SpawnNiagara(SysHBLoop,FVector(B.X,B.Y,B.Z+2.),BlazePyRot(0.,0.,30.*K),190./893.38,T+2.,T+double(FDragonBlazeMapTimeline::PillarLife-10));

        FDragonBlazePillar Pil;
        Pil.PillarMID=MakeMID(MatPillarBase);
        Pil.PillarMID->SetScalarParameterValue(TEXT("BaseZ"),float(B.Z));
        Pil.PillarMID->SetScalarParameterValue(TEXT("T0"),float(T));
        Pil.PillarActor=SpawnMeshActor(MeshCylinder,Pil.PillarMID,3,false,4.f);
        Pil.PillarActor->SetActorLocationAndRotation(FVector(B.X,B.Y,B.Z+PillarHeightCm*.5),FRotator::ZeroRotator);
        Pil.EruptFrame=T;
        Pil.Ordinal=K;
        Pil.HelixScale=HelixScale;
        for(int32 J=0;J<3;++J)
        {
            Pil.HelixMIDs[J]=MakeMID(MatHelixBase);
            Pil.HelixMIDs[J]->SetScalarParameterValue(TEXT("T0"),float(T+.5*J));
            Pil.HelixMIDs[J]->SetVectorParameterValue(TEXT("COL"),HelixColors[J][0]);
            Pil.HelixMIDs[J]->SetVectorParameterValue(TEXT("CORE"),HelixColors[J][1]);
            Pil.HelixActors[J]=SpawnMeshActor(HelixMeshes[J],Pil.HelixMIDs[J],4,false,4.f);
            Pil.HelixActors[J]->SetActorLocation(FVector(B.X,B.Y,B.Z+1.));
        }
        BlazePillars.Add(MoveTemp(Pil));

        {
            TArray<FVector2D> PilLightKeys;
            PilLightKeys.Add({T-1.,0.});
            for(int32 F=int32(T);F<int32(T)+FDragonBlazeMapTimeline::PillarLife;F+=2)
                PilLightKeys.Add({double(F),.7*(.85+.15*FMath::Sin(F*1.3))});
            PilLightKeys.Add({T+FDragonBlazeMapTimeline::PillarLife+4.,0.});
            SpawnPointLight(B+FVector(0.,0.,110.)+CamDir2D(B)*20.,FLinearColor(1.f,.55f,.22f,1.f),200.f,12.f,MoveTemp(PilLightKeys));
        }

        for(int32 J=0;J<4;++J)
        {
            const double Th0=Rs.Uniform(0.,BlazeTau);
            const double Om=Rs.Uniform(.35,.5)*(Rs.Below(2)?1.:-1.);
            const double R0=Rs.Uniform(26.,44.);
            const int32 Dur=Rs.RandInt(18,24);
            const double Diam=Rs.Uniform(4.,7.);
            const int32 T0=int32(T)+Rs.RandInt(0,3);
            const FVector Rr0(Rs.Uniform(0.,360.),Rs.Uniform(0.,360.),Rs.Uniform(0.,360.));
            const int32 MeshIdx=(K+J)%6;
            FDragonBlazeSwirlRock Swirl;
            Swirl.Actor=SpawnMeshActor(RockMeshes[MeshIdx],BlazeChipMID,0,true);
            Swirl.Base=B;
            Swirl.StartFrame=T0;
            Swirl.DurationFrames=Dur;
            Swirl.Theta0=Th0;
            Swirl.Omega=Om;
            Swirl.Radius0=R0;
            Swirl.DiamCm=Diam;
            Swirl.PillarHeightCm=PillarHeightCm;
            Swirl.BaseScale=Diam/FMath::Max(RockExtCm[MeshIdx],1e-3);
            Swirl.R0=Rr0;
            BlazeSwirlRocks.Add(MoveTemp(Swirl));
        }

        for(int32 J=0;J<3;++J)
        {
            const double Th=BlazeTau*J/3.+Rs.Uniform(-.4,.4);
            const FVector P0=B+FVector(FMath::Cos(Th),FMath::Sin(Th),0.)*Rs.Uniform(20.,32.)+FVector(0.,0.,12.);
            TArray<FDragonBlazeQuadKey> Keys;
            Keys.Add({T-1.,P0,.001});
            for(int32 I=0;I<=16;++I)
                Keys.Add({T+I,P0+FVector(0.,0.,14.*I/16.),.16+.34*FMath::Pow(BlazeSS(I/16.),.7)});
            Keys.Add({T+17.,P0,.001});
            AddQuad(BlazeDustMID,3,MoveTemp(Keys));
        }

        // Phase 6: Lethal-only death vanish burst (survivors get zero death FX).
        if(M.bLethal)
        {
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
            SpawnNiagara(SysDeathEmber,B+FVector(0.,0.,20.),FRotator::ZeroRotator,.1,VEnd-4.,VEnd+22.,true);
        }
    }

    if(!VolumeStreaming->PrepareWholeClipResidency(Error))return false;
    VolumeStreaming->SetVolumePlaybackEnabled(true);
    UpdateBlaze(0.);
    return true;
}

void UDragonMapSpellVfx::CollectBlazeVolumeFrames(double Frame,TMap<UHeterogeneousVolumeComponent*,float>& Out)const
{
    for(const auto& V:BlazeVolumes)if(V.Component.IsValid())
    {
        const float Desired=(Frame>=V.StartFrame&&Frame<=V.EndFrame)?float(FMath::Clamp((Frame-V.StartFrame)*2.,0.,80.)):0.f;
        Out.Add(V.Component.Get(),Desired);
    }
}

void UDragonMapSpellVfx::UpdateBlaze(double Frame)
{
    const double EndF=DurationFrames;
    const FVector CamLoc=Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector;

    // 1. Evaluate global CC_* scalar curves (exact match to ue_gsm2_vfx29.py CUR).
    const float HeatVal=float(BlazeLinear(Frame,{{0.,0.},{12.,0.},{30.,1.},{31.,0.},{EndF,0.}}));
    const float BladeVal=float(BlazeLinear(Frame,{{0.,0.},{25.,0.},{26.,1.},{34.,1.},{40.,0.},{EndF,0.}}));
    const float DropVal=Frame<30.?float(120.*(1.-BlazeSS((Frame-26.)/4.))):0.f;
    const float RingVal=float(BlazeLinear(Frame,{{0.,0.},{29.,0.},{30.,1.},{37.,0.},{EndF,0.}}));
    const float CrackVal=float(BlazeLinear(Frame,{{0.,1.},{Blaze.LastErupt+20.,1.},{Blaze.LastErupt+40.,.25},{Blaze.Exit0,.2},{Blaze.Exit0+12.,0.},{EndF,0.}}));
    const float ScorchVal=float(BlazeLinear(Frame,{{0.,1.},{Blaze.Exit0,1.},{Blaze.Exit0+12.,0.},{EndF,0.}}));
    const float ChipHotVal=float(BlazeLinear(Frame,{{0.,0.},{Blaze.FirstErupt-1.,0.},{Blaze.FirstErupt,1.},{Blaze.LastErupt+10.,0.},{EndF,0.}}));

    if(BlazeDustMID)BlazeDustMID->SetScalarParameterValue(TEXT("CC_GSM29T"),float(Frame));
    if(BlazeChipMID)BlazeChipMID->SetScalarParameterValue(TEXT("CC_GSM29ChipHot"),ChipHotVal);
    if(BlazeShockMID)BlazeShockMID->SetScalarParameterValue(TEXT("CC_GSM29Ring"),RingVal);
    if(BlazeBladeMID)
    {
        BlazeBladeMID->SetScalarParameterValue(TEXT("CC_GSM29T"),float(Frame));
        BlazeBladeMID->SetScalarParameterValue(TEXT("CC_GSM29Drop"),DropVal);
        BlazeBladeMID->SetScalarParameterValue(TEXT("CC_GSM29Blade"),BladeVal);
    }
    if(BlazeCrackScorchMID)
    {
        BlazeCrackScorchMID->SetScalarParameterValue(TEXT("CC_GSM29T"),float(Frame));
        BlazeCrackScorchMID->SetScalarParameterValue(TEXT("CC_GSM29Heat"),HeatVal);
        BlazeCrackScorchMID->SetScalarParameterValue(TEXT("CC_GSM29Scorch"),ScorchVal);
    }
    if(BlazeCrackHotMID)
    {
        BlazeCrackHotMID->SetScalarParameterValue(TEXT("CC_GSM29T"),float(Frame));
        BlazeCrackHotMID->SetScalarParameterValue(TEXT("CC_GSM29Heat"),HeatVal);
        BlazeCrackHotMID->SetScalarParameterValue(TEXT("CC_GSM29Crack"),CrackVal);
    }

    // 2. Range pads.
    for(const auto& Pad:BlazePads)if(Pad.Actor.IsValid())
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

    // 3. Blade & Shock ring.
    if(BlazeBladeActor.IsValid())
    {
        const bool bVis=BladeVal>1e-3f;
        BlazeBladeActor->SetActorHiddenInGame(!bVis);
    }
    if(BlazeShockActor.IsValid())
    {
        const bool bVis=(Frame>=29.&&Frame<=38.&&RingVal>1e-3f);
        BlazeShockActor->SetActorHiddenInGame(!bVis);
        if(bVis)
        {
            const double S=2.4*BlazeLinear(Frame,{{29.,.001},{30.,.2},{37.,1.},{38.,.001}});
            BlazeShockActor->SetActorScale3D(FVector(S,S,1.));
        }
    }

    // 4. Camera-facing quads.
    for(const auto& Q:BlazeQuads)if(Q.Actor.IsValid()&&!Q.Keys.IsEmpty())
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
        Q.Actor->SetActorLocationAndRotation(P,BlazeFaceCamQuad(P,CamLoc));
        Q.Actor->SetActorScale3D(FVector(Sz,1.,Sz));
    }

    // 5. Plunge spark streaks.
    for(const auto& S:BlazeStreaks)if(S.Actor.IsValid())
    {
        const double Rel=Frame-S.StartFrame;
        if(Rel<0.||Rel>S.LifeFrames)
        {S.Actor->SetActorHiddenInGame(true);continue;}
        const FVector Head=BlazeSamplePoints(S.Points,Rel);
        const FVector Tail=BlazeSamplePoints(S.Points,FMath::Max(0.,Rel-S.TailFrames));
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

    // 6. Ballistic crack rocks & swirling eruption rocks.
    for(const auto& R:BlazeChipRocks)if(R.Actor.IsValid())
    {
        if(Frame<R.StartFrame||Frame>=Blaze.Exit0+12.)
        {R.Actor->SetActorHiddenInGame(true);continue;}
        const double Rel=Frame-R.StartFrame;
        const FVector P=BlazeSamplePoints(R.Points,Rel);
        const double SpinT=FMath::Min(Rel,14.);
        const FVector Ang=R.R0+R.Av*SpinT;
        const double Fade=Frame<Blaze.Exit0+4.?1.:FMath::Max(0.,1.-(Frame-(Blaze.Exit0+4.))/8.);
        const double Scale=R.BaseScale*Fade;
        if(Scale<=1e-3){R.Actor->SetActorHiddenInGame(true);continue;}
        R.Actor->SetActorHiddenInGame(false);
        R.Actor->SetActorLocationAndRotation(P,BlazePyRot(Ang.X,Ang.Y,Ang.Z));
        R.Actor->SetActorScale3D(FVector(Scale));
    }

    for(const auto& S:BlazeSwirlRocks)if(S.Actor.IsValid())
    {
        const double U=(Frame-S.StartFrame)/FMath::Max(1.,double(S.DurationFrames));
        if(U<0.||U>=1.)
        {S.Actor->SetActorHiddenInGame(true);continue;}
        const double Uc=FMath::Clamp(U,0.,1.);
        const double Dt=Frame-S.StartFrame;
        const double Th=S.Theta0+S.Omega*Dt;
        const FVector P(
            S.Base.X+FMath::Cos(Th)*S.Radius0*(1.+.4*Uc),
            S.Base.Y+FMath::Sin(Th)*S.Radius0*(1.+.4*Uc),
            S.Base.Z+S.DiamCm*.5+(S.PillarHeightCm*.9)*FMath::Pow(BlazeSS(Uc),.8));
        const double Fade=U<.8?1.:FMath::Max(0.,1.-(U-.8)/.2);
        const double Scale=S.BaseScale*Fade;
        if(Scale<=1e-3){S.Actor->SetActorHiddenInGame(true);continue;}
        S.Actor->SetActorHiddenInGame(false);
        S.Actor->SetActorLocationAndRotation(P,BlazePyRot(S.R0.X+18.*Dt,S.R0.Y+18.*Dt,S.R0.Z+18.*Dt));
        S.Actor->SetActorScale3D(FVector(Scale));
    }

    // 7. Pillars & 3 rotating Helices per recipient.
    for(const auto& P:BlazePillars)
    {
        if(P.PillarMID)
        {
            P.PillarMID->SetScalarParameterValue(TEXT("CC_GSM29T"),float(Frame));
            P.PillarMID->SetScalarParameterValue(TEXT("CC_GSM29Pillar"),1.f);
        }
        if(P.PillarActor.IsValid())
        {
            const bool bVis=(Frame>=P.EruptFrame&&Frame<=P.EruptFrame+FDragonBlazeMapTimeline::PillarLife+2.);
            P.PillarActor->SetActorHiddenInGame(!bVis);
            if(bVis)P.PillarActor->SetActorScale3D(FVector(22./50.,22./50.,260./100.));
        }
        for(int32 J=0;J<3;++J)
        {
            if(P.HelixMIDs[J])
            {
                P.HelixMIDs[J]->SetScalarParameterValue(TEXT("CC_GSM29T"),float(Frame));
                P.HelixMIDs[J]->SetScalarParameterValue(TEXT("CC_GSM29Pillar"),1.f);
            }
            if(P.HelixActors[J].IsValid())
            {
                const bool bVis=(Frame>=P.EruptFrame&&Frame<=P.EruptFrame+FDragonBlazeMapTimeline::PillarLife+5.);
                P.HelixActors[J]->SetActorHiddenInGame(!bVis);
                if(bVis)
                {
                    P.HelixActors[J]->SetActorRotation(BlazePyRot(0.,0.,-(Frame-P.EruptFrame)*11.+40.*P.Ordinal));
                    P.HelixActors[J]->SetActorScale3D(FVector(P.HelixScale));
                }
            }
        }
    }

    // 8. Heterogeneous volumes (SVT VDB_Explosion_11).
    for(const auto& V:BlazeVolumes)if(V.Component.IsValid())
    {
        auto* Comp=V.Component.Get();
        const bool bVis=(Frame>=V.StartFrame&&Frame<=V.EndFrame);
        Comp->SetVisibility(bVis,true);
        if(auto* Owner=Comp->GetOwner())Owner->SetActorHiddenInGame(!bVis);
        Comp->Frame=bVis?float(FMath::Clamp((Frame-V.StartFrame)*2.,0.,80.)):0.f;
    }

    // 9. Niagara systems (DesiredAge seek, SET_SYSTEM_INACTIVE at EndFrame so living tails fade naturally).
    for(auto& NS:BlazeNiagaras)if(NS.Component.IsValid())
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

    // 10. Point lights (candelas).
    for(const auto& PL:BlazePointLights)if(PL.Component.IsValid()&&!PL.Keys.IsEmpty())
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

    // 11. Scene light dimming & fixed-camera PostProcess bloom (never touching camera rotation/focal/transform).
    const double Dim=BlazeSmoothCtrl(Frame,{
        {0.,1.},{8.,1.},{18.,.84},{Blaze.LastErupt+30.,.84},{Blaze.Exit0+6.,1.},{EndF,1.}
    });
    for(const auto& SL:BlazeSceneLights)if(SL.Component.IsValid())
        BlazeSetSceneLight(SL.Component.Get(),float(SL.Original*(1.-(1.-Dim)*SL.Weight)));

    if(Camera.IsValid())
    {
        auto& Post=Camera->GetCineCameraComponent()->PostProcessSettings;
        Post.bOverride_BloomThreshold=true;Post.BloomThreshold=2.f;
        Post.bOverride_BloomSizeScale=true;Post.BloomSizeScale=3.f;
        Post.bOverride_VignetteIntensity=true;Post.VignetteIntensity=0.f;
        double Bloom=BlazeEnvAt(Frame,{{0.,0.},{8.,.02},{30.,.06},{Blaze.LastErupt+30.,.05},{Blaze.Exit1,0.}});
        Bloom=FMath::Max(Bloom,BlazeEnvAt(Frame,{{29.,0.},{30.,.05},{34.,0.}}));
        for(const auto& M:Blaze.Recipients)
            Bloom=FMath::Max(Bloom,BlazeEnvAt(Frame,{{M.Erupt-1.,0.},{M.Erupt,.05},{M.Erupt+4.,0.}}));
        Post.bOverride_BloomIntensity=true;Post.BloomIntensity=float(Bloom);
    }
}

void UDragonMapSpellVfx::RestoreBlaze()
{
    for(const auto& D:BlazeBodyDecals)if(D.Component.IsValid())
        D.Component->SetReceivesDecals(D.bReceivesDecals);
    BlazeBodyDecals.Empty();

    for(const auto& SL:BlazeSceneLights)if(SL.Component.IsValid())
        BlazeSetSceneLight(SL.Component.Get(),SL.Original);

    for(const auto& PL:BlazePointLights)if(PL.Component.IsValid())
        PL.Component->SetIntensity(0.f);

    if(bBlazeCasterCaptured&&CasterMesh.IsValid()&&CasterMesh->GetOwner())
        CasterMesh->GetOwner()->SetActorTransform(BlazeCasterTransform);
    bBlazeCasterCaptured=false;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::BlazeDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("recipients"),Blaze.Recipients.Num());
    O->SetNumberField(TEXT("lethal_count"),Blaze.LethalCount);
    O->SetNumberField(TEXT("first_erupt"),Blaze.FirstErupt);
    O->SetNumberField(TEXT("last_erupt"),Blaze.LastErupt);
    O->SetNumberField(TEXT("exit0"),Blaze.Exit0);
    O->SetNumberField(TEXT("exit1"),Blaze.Exit1);
    O->SetNumberField(TEXT("frames"),Blaze.Frames);
    O->SetNumberField(TEXT("spawned_actors"),BlazeActors.Num());
    O->SetNumberField(TEXT("range_pads"),BlazePads.Num());
    O->SetNumberField(TEXT("pillars"),BlazePillars.Num());
    O->SetNumberField(TEXT("volumes"),BlazeVolumes.Num());
    O->SetNumberField(TEXT("niagaras"),BlazeNiagaras.Num());
    O->SetNumberField(TEXT("scene_lights_bound"),BlazeSceneLights.Num());
    return O;
}
