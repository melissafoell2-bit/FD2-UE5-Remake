#include "DragonMapSpellVfx.h"
#include "CCVisualRandom.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/LightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DragonNiagaraBinding.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraActor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraSystemInstanceController.h"
#include "Rendering/SkeletalMeshRenderData.h"

namespace {
constexpr double SeraphTau=6.283185307179586476925286766559;

double SeraphSS(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}

double SeraphLinear(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,(F-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}

double SeraphSmoothCtrl(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,SeraphSS((F-A->X)/FMath::Max(1e-6,B->X-A->X)));
    return (Keys.end()-1)->Y;
}

double SeraphEnvAt(double F,std::initializer_list<FVector2D> Keys)
{
    auto First=Keys.begin(),Last=Keys.end()-1;
    if(F<First->X||F>Last->X)return 0.;
    return SeraphLinear(F,Keys);
}

void SeraphSetSceneLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}

FRotator SeraphFlatRot(double Rad)
{
    return FRotationMatrix::MakeFromYZ(FVector::UpVector,FVector(FMath::Cos(Rad),FMath::Sin(Rad),0.)).Rotator();
}

FRotator SeraphFaceCamQuad(const FVector& P,const FVector& CamLoc)
{
    return FRotationMatrix::MakeFromYZ(CamLoc-P,FVector::UpVector).Rotator();
}
}

bool UDragonMapSpellVfx::PrepareSeraph(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,
    FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=32||!Camera.IsValid()||!CasterMesh.IsValid()||TileGround.IsEmpty())
    {Error=TEXT("熾天使地圖版缺少固定機位、施法者或範圍地面高度");return false;}

    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;

    // Bind chapter lights from lights_by_level (SUN k=1.0, SKYLIGHT k=0.8, CHAR_FILL k=0.6).
    if(Data->HasField(TEXT("lights_by_level")))
    {
        const TSharedPtr<FJsonObject>* NativeLights=nullptr;
        if(!Data->GetObjectField(TEXT("lights_by_level"))->TryGetObjectField(GetWorld()->GetOutermost()->GetName(),NativeLights))
        {Error=TEXT("熾天使本地圖的原生燈光綁定未核實");return false;}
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
                            SeraphSceneLights.Add({C,C->Intensity,Role.Value});
            }
        }
    }

    const FVector CamLoc=Camera->GetActorLocation();
    const FVector CamRight2D=Camera->GetActorRightVector().GetSafeNormal2D();
    auto CamDir2D=[&](const FVector& P)
    {
        FVector D(CamLoc.X-P.X,CamLoc.Y-P.Y,0.);
        D=D.GetSafeNormal();
        return D.IsNearlyZero()?FVector(0.,-1.,0.):D;
    };

    // Validate committed Fd2Core SummonTail receipts (never alters HP, MP, or RNG).
    TArray<FDragonSeraphMoment> Rows;
    for(const auto& R:Results)
    {
        AActor* const* A=Actors.Find(R.Slot);
        double Slot=-1,Before=0,After=0,Disp=0;
        int32 NumberKind=-1;
        bool Complete=false,Miss=false;
        if(!A||!*A||!R.Unit||!R.SourceReceipt||
           !R.SourceReceipt->TryGetNumberField(TEXT("target"),Slot)||int32(Slot)!=R.Slot||
           !R.SourceReceipt->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
           !R.SourceReceipt->TryGetBoolField(TEXT("miss"),Miss)||Miss!=R.bMiss||
           !R.SourceReceipt->TryGetNumberField(TEXT("number_kind"),NumberKind)||NumberKind!=(R.bMiss?2:1)||
           !R.SourceReceipt->TryGetNumberField(TEXT("display_amount"),Disp)||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_before"),Before)||int64(Before)!=R.HpBefore||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_after"),After)||int64(After)!=R.HpAfter)
        {Error=TEXT("熾天使地圖版只接受原版一次提交的召喚傷害回執");return false;}

        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
        const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
        if(FMath::Abs(Tile.X)+FMath::Abs(Tile.Y)>3)
        {Error=TEXT("熾天使目標超出原版25格菱形範圍");return false;}

        FDragonSeraphMoment M;
        M.Slot=R.Slot;
        M.Tile=Tile;
        M.Position=(*A)->GetActorLocation();
        if(const float* Z=TileGround.Find(Tile))M.Position.Z=*Z;
        M.bMiss=R.bMiss;
        M.bLethal=(!R.bMiss&&R.HpAfter<=0);
        M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,CamRight2D)/300.,-.8,.8);
        Rows.Add(M);

        RecipientLocations.Add(Tile,M.Position);
        RecipientSlots.Add(Tile,R.Slot);
        RecipientMeshes.Add(R.Slot,(*A)->FindComponentByClass<USkeletalMeshComponent>());
    }

    FVector CenterGround=Center;
    if(const float* CenterZ=TileGround.Find(FIntPoint::ZeroValue))CenterGround.Z=*CenterZ;

    if(!Seraph.Build(CenterGround,MoveTemp(Rows),&TileGround,Basis))
    {Error=TEXT("熾天使原版有效目標時序建立失敗");return false;}
    DurationFrames=Seraph.Frames;

    // Populate Targets for HUD Optima numerals & diagnostics.
    for(const auto& R:Results)
    {
        AActor* UnitActor=Actors.FindChecked(R.Slot);
        const auto* M=Seraph.Find(R.Slot);
        if(!M){Error=TEXT("熾天使目標時序查找失敗");return false;}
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
        U.DisplayAmount=R.bMiss?0:int64(R.SourceReceipt->GetNumberField(TEXT("display_amount")));
        Targets.Add(U);
    }

    // Disable decal reception on map character primitives; restore in RestoreSeraph().
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))
    {
        TInlineComponentArray<UPrimitiveComponent*> Prims(Pair.Value);
        for(auto* Prim:Prims)if(Prim)
        {
            SeraphBodyDecals.Add({Prim,bool(Prim->bReceivesDecals)});
            Prim->SetReceivesDecals(false);
        }
    }

    // Orient chibi caster toward cast center (biased slightly toward camera if facing away).
    AActor* CasterActor=CasterMesh->GetOwner();
    SeraphCasterTransform=CasterActor->GetActorTransform();
    bSeraphCasterCaptured=true;
    const FVector CasterLoc=CasterActor->GetActorLocation();
    FVector FwdC=(CenterGround-CasterLoc).GetSafeNormal2D();
    if(FwdC.IsNearlyZero())FwdC=CamDir2D(CasterLoc);
    {
        FVector Face=FwdC;
        const FVector CamFront=CamDir2D(CasterLoc);
        if(FVector::DotProduct(Face,CamFront)<0.5)
        {
            FVector Lat=CamFront-FwdC*FVector::DotProduct(CamFront,FwdC);
            if(Lat.SizeSquared()>1e-4)
            {
                Lat.Normalize();
                const double BiasRad=FMath::DegreesToRadians(28.);
                Face=(FwdC*FMath::Cos(BiasRad)+Lat*FMath::Sin(BiasRad)).GetSafeNormal();
            }
        }
        FRotator NewRot=CasterActor->GetActorRotation();
        NewRot.Yaw=FMath::RadiansToDegrees(FMath::Atan2(-Face.X,Face.Y));
        CasterActor->SetActorRotation(NewRot);
    }

    // Resolve preloaded shared assets from Data->assets.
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
    auto* MatHandOrb=LoadMat(TEXT("hand_orb_material"));
    auto* MatGCMain=LoadMat(TEXT("gc_main_material"));
    auto* MatGCRing=LoadMat(TEXT("gc_ring_material"));
    auto* MatBand=LoadMat(TEXT("band_material"));
    auto* MatStarY=LoadMat(TEXT("star_yellow_material"));
    auto* MatDeathGlow=LoadMat(TEXT("death_glow_material"));
    auto* MatDeathStar=LoadMat(TEXT("death_star_material"));

    TArray<UMaterialInterface*> FeatherMats;
    for(const auto& V:Assets->GetArrayField(TEXT("feather_materials")))
        if(auto* M=Cast<UMaterialInterface>(FSoftObjectPath(V->AsString()).ResolveObject()))
        {Materials.AddUnique(M);FeatherMats.Add(M);}

    TArray<double> FeatherAspects;
    for(const auto& V:Assets->GetArrayField(TEXT("feather_aspects")))FeatherAspects.Add(V->AsNumber());

    auto* MeshQuad=LoadMesh(TEXT("quad_mesh"));
    auto* MeshBand=LoadMesh(TEXT("band_mesh"));
    auto* MeshPlane=LoadMesh(TEXT("plane_mesh"));

    auto* SysBeam=LoadNS(TEXT("beam_system"));
    auto* SysStrike=LoadNS(TEXT("strike_system"));
    auto* SysSkeletalArc=LoadNS(TEXT("skeletal_arc_system"));
    auto* SysAoE=LoadNS(TEXT("aoe_system"));
    auto* SysWave=LoadNS(TEXT("wave_system"));
    auto* SysDeathEmber=LoadNS(TEXT("death_ember_system"));

    if(!MatPad||!MatHandOrb||!MatGCMain||!MatGCRing||!MatBand||!MatStarY||!MatDeathGlow||!MatDeathStar||
       FeatherMats.Num()!=3||FeatherAspects.Num()!=3||
       !MeshQuad||!MeshBand||!MeshPlane||
       !SysBeam||!SysStrike||!SysSkeletalArc||!SysAoE||!SysWave||!SysDeathEmber)
    {Error=TEXT("熾天使地圖共享特效資產未完成預載");return false;}

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags|=RF_Transient;
    SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    auto SpawnMeshActor=[&](UStaticMesh* Mesh,UMaterialInterface* Mat,int32 SortPriority,float BoundsScale=1.f)->AStaticMeshActor*
    {
        auto* A=GetWorld()->SpawnActor<AStaticMeshActor>(FVector(0,0,-5000),FRotator::ZeroRotator,SpawnParams);
        auto* C=A->GetStaticMeshComponent();
        C->SetMobility(EComponentMobility::Movable);
        C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        C->SetStaticMesh(Mesh);
        C->SetMaterial(0,Mat);
        C->SetCastShadow(false);
        C->SetReceivesDecals(false);
        C->TranslucencySortPriority=SortPriority;
        if(BoundsScale>1.f)C->SetBoundsScale(BoundsScale);
        Materials.AddUnique(Mat);
        C->PrecachePSOs();
        A->SetActorHiddenInGame(true);
        SeraphActors.Add(A);
        return A;
    };

    auto AddQuad=[&](UMaterialInterface* Mat,int32 SortPriority,TArray<FDragonBlazeQuadKey>&& Keys)
    {
        FDragonBlazeQuad Q;
        Q.Actor=SpawnMeshActor(MeshQuad,Mat,SortPriority);
        Q.Keys=MoveTemp(Keys);
        SeraphQuads.Add(MoveTemp(Q));
    };

    auto SpawnNiagaraRaw=[&](UNiagaraSystem* System,const FVector& Loc,const FRotator& Rot,double Scale,double StartFrame,double EndFrame)->UNiagaraComponent*
    {
        auto* A=GetWorld()->SpawnActor<ANiagaraActor>(Loc,Rot,SpawnParams);
        A->SetDestroyOnSystemFinish(false);
        auto* N=A->GetNiagaraComponent();
        N->SetMobility(EComponentMobility::Movable);
        N->bAutoActivate=false;
        N->SetAsset(System);
        A->SetActorScale3D(FVector(Scale));
        N->SetForceSolo(true);
        N->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        N->SetSeekDelta(1.f/24.f);
        N->SetAllowScalability(false);
        N->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
        N->DeactivateImmediate();
        N->SetRenderingEnabled(false);
        SeraphActors.Add(A);
        SeraphNiagaras.Add({N,StartFrame,EndFrame,false});
        return N;
    };

    const FLinearColor LGold(1.f,.56f,.08f,1.f);
    const FLinearColor PureGold(1.f,.74f,.32f,1.f);

    auto SpawnBeam=[&](const FVector& O,const FVector& B,double StartFrame,double DurFrames,float Brightness,float Width)
    {
        auto* N=SpawnNiagaraRaw(SysBeam,O,FRotator::ZeroRotator,1.,StartFrame,StartFrame+DurFrames);
        const FVector Delta=B-O;
        N->SetVariableVec3(FName(TEXT("User.TARGET")),Delta);
        N->SetVariableLinearColor(FName(TEXT("User.Color")),LGold);
        N->SetVariableFloat(FName(TEXT("User.Brightness")),Brightness);
        N->SetVariableFloat(FName(TEXT("User.MainBeamWidth")),Width);
        N->PrecachePSOs();
    };

    // 1. 25-tile platinum-gold diamond range pads (|dx|+|dy| <= 3).
    int32 AreaRadius=3;
    Data->TryGetNumberField(TEXT("area"),AreaRadius);
    const double PadOffBase=double(FDragonSeraphMapTimeline::Strike0+10);
    for(int32 DX=-AreaRadius;DX<=AreaRadius;++DX)
    {
        for(int32 DY=-AreaRadius;DY<=AreaRadius;++DY)
        {
            const int32 Dist=FMath::Abs(DX)+FMath::Abs(DY);
            if(Dist>AreaRadius)continue;
            const FIntPoint Tile(DX,DY);
            const float* PadZ=TileGround.Find(Tile);
            if(!PadZ)continue;
            const FVector WorldXY=CenterGround+Basis.RotateVector(FVector(DX*100.,DY*100.,0.));
            const double On=double(FDragonSeraphMapTimeline::RangeOn+FMath::RoundToInt(1.2*Dist));
            const double Off=PadOffBase+2.*Dist;
            FDragonBlazePad Pad;
            Pad.Actor=SpawnMeshActor(MeshPlane,MatPad,2);
            Pad.Location=FVector(WorldXY.X,WorldXY.Y,double(*PadZ)+2.);
            Pad.OnFrame=On;
            Pad.OffFrame=Off+5.;
            Pad.Keys.Add(FVector2D(On,.2));
            Pad.Keys.Add(FVector2D(On+4.,.97));
            int32 BreathIdx=0;
            for(double F=On+12.;F<Off;F+=8.,++BreathIdx)
                Pad.Keys.Add(FVector2D(F,(BreathIdx%2==0)?.93:.98));
            Pad.Keys.Add(FVector2D(Off,.95));
            Pad.Keys.Add(FVector2D(Off+5.,.2));
            Pad.Actor->SetActorLocationAndRotation(Pad.Location,FRotator::ZeroRotator);
            SeraphPads.Add(MoveTemp(Pad));
        }
    }

    // 2. Caster hand gold orb + release flash + skyward summoning beam (SkyCall).
    const FVector HPos=CasterLoc+FwdC*22.+FVector(0.,0.,78.);
    {
        TArray<FDragonBlazeQuadKey> OrbKeys;
        OrbKeys.Add({double(FDragonSeraphMapTimeline::CastStart-1),HPos,.001});
        for(int32 F=FDragonSeraphMapTimeline::CastStart;F<=FDragonSeraphMapTimeline::Release+1;++F)
        {
            const double Sz=.13+.09*SeraphSS((F-FDragonSeraphMapTimeline::CastStart)/8.)+.012*FMath::Sin(F*2.1);
            OrbKeys.Add({double(F),HPos,Sz});
        }
        OrbKeys.Add({double(FDragonSeraphMapTimeline::Release+4),HPos,.001});
        AddQuad(MatHandOrb,6,MoveTemp(OrbKeys));
    }
    AddQuad(MatHandOrb,7,{
        {double(FDragonSeraphMapTimeline::Release-1),HPos,.001},
        {double(FDragonSeraphMapTimeline::Release),HPos,.45},
        {double(FDragonSeraphMapTimeline::Release+3),HPos,.22},
        {double(FDragonSeraphMapTimeline::Release+8),HPos,.001}
    });
    SpawnBeam(HPos,HPos+FVector(0.,0.,900.)+FwdC*120.,double(FDragonSeraphMapTimeline::Release-1),8.,.8f,60.f);

    // 3. Central 3D Judgment Circle (2 counter-rotating ground discs + 2 rising rune hoops).
    SeraphCircleCenter=FVector(CenterGround.X,CenterGround.Y,CenterGround.Z+2.5);
    SeraphCircleMain=SpawnMeshActor(MeshQuad,MatGCMain,1,4.f);
    SeraphCircleRing=SpawnMeshActor(MeshQuad,MatGCRing,1,5.f);
    SeraphHoopA=SpawnMeshActor(MeshBand,MatBand,3,4.f);
    SeraphHoopB=SpawnMeshActor(MeshBand,MatBand,3,4.f);

    // 4. Translucent swaying gold feathers: 2*N lightning-rod feathers + 16 decorative feathers.
    SeraphSwayRight=FVector::CrossProduct(CamDir2D(CenterGround),FVector::UpVector).GetSafeNormal();
    if(SeraphSwayRight.IsNearlyZero())SeraphSwayRight=CamRight2D;

    // Replay the exact seed=32 RNG prefix consumed by RODS, then draw feather parameters identically to ue_gsm2_vfx32.py.
    FDragonCCVisualRandom MainRng(32);
    for(int32 I=0;I<Seraph.Rods.Num();++I)
    {
        (void)MainRng.Uniform(0.,SeraphTau);
        (void)MainRng.RandInt(-1,1);
    }

    auto SpawnFeather=[&](const FVector& G,double LandFrame,double H0,double Vel,double BurnFrame,double FadeFrames,uint32 FeatherSeed)
    {
        FDragonCCVisualRandom FRng(FeatherSeed);
        FDragonSeraphFeather F;
        F.Phase=FRng.Uniform(0.,6.28);
        F.Amp=FRng.Uniform(14.,24.);
        F.Period=FRng.Uniform(26.,36.);
        F.FallFrames=FMath::Max(8,FMath::RoundToInt(H0/Vel));
        F.StartFrame=LandFrame-double(F.FallFrames);
        F.LandFrame=LandFrame;
        F.H0=H0;
        F.BurnFrame=BurnFrame;
        F.FadeFrames=FadeFrames;
        F.Yaw0=FRng.Uniform(0.,360.);
        const int32 MatIdx=int32(FRng.Below(uint32(FeatherMats.Num())));
        F.LengthM=FRng.Uniform(80.,110.)/100.;
        F.WidthM=F.LengthM/FMath::Max(.1,FeatherAspects[MatIdx]);
        F.GroundPos=G;
        F.Actor=SpawnMeshActor(MeshPlane,FeatherMats[MatIdx],4);
        SeraphFeathers.Add(MoveTemp(F));
    };

    for(const auto& Rod:Seraph.Rods)
    {
        const double H0=MainRng.Uniform(260.,340.);
        SpawnFeather(Rod.GroundPos,Rod.StrikeFrame-2.,H0,6.,Rod.StrikeFrame,4.,uint32(100+Rod.Index));
    }
    for(int32 I=0;I<16;++I)
    {
        const double RR=360.*FMath::Sqrt(MainRng.Random());
        const double AA=MainRng.Uniform(0.,SeraphTau);
        FVector G(CenterGround.X+RR*FMath::Cos(AA),CenterGround.Y+RR*FMath::Sin(AA),CenterGround.Z+2.);
        const FVector Local=Basis.UnrotateVector(G-CenterGround);
        const FIntPoint NearTile(FMath::RoundToInt(Local.X/100.),FMath::RoundToInt(Local.Y/100.));
        if(const float* Z=TileGround.Find(NearTile))G.Z=double(*Z)+2.;
        const double H0=MainRng.Uniform(240.,360.);
        const double Vel=MainRng.Uniform(4.,5.5);
        const int32 MinLand=FMath::Max(FDragonSeraphMapTimeline::Strike0-20,int32(H0/Vel)+24);
        const int32 MaxLand=FMath::Max(MinLand,int32(Seraph.Erupt)+20);
        const double LandF=double(MainRng.RandInt(MinLand,MaxLand));
        SpawnFeather(G,LandF,H0,Vel,-1.,12.,uint32(200+I));
    }

    // 5. Golden lightning strikes onto each rod feather + star/orb impact flashes.
    for(const auto& Rod:Seraph.Rods)
    {
        const double Ts=Rod.StrikeFrame;
        auto* StrikeFX=SpawnNiagaraRaw(SysStrike,Rod.GroundPos,FRotator::ZeroRotator,1.,Ts-3.,Ts+6.);
        StrikeFX->SetVariableLinearColor(FName(TEXT("User.Color")),LGold);
        StrikeFX->SetVariableFloat(FName(TEXT("User.Brightness")),.5f);
        StrikeFX->SetVariableFloat(FName(TEXT("User.RayHeight")),800.f);
        StrikeFX->SetVariableFloat(FName(TEXT("User.RayWidth")),70.f);
        StrikeFX->SetVariableFloat(FName(TEXT("User.DecalLifetime")),.5f);
        StrikeFX->SetVariableBool(FName(TEXT("User.Debris")),false);
        StrikeFX->SetVariableBool(FName(TEXT("User.LightEnable")),false);
        StrikeFX->PrecachePSOs();

        const FVector Gs=Rod.GroundPos+FVector(0.,0.,18.);
        AddQuad(MatStarY,7,{{Ts-1.,Gs,.001},{Ts,Gs,.7},{Ts+2.,Gs,.35},{Ts+7.,Gs,.001}});
        AddQuad(MatHandOrb,6,{{Ts-1.,Gs,.001},{Ts,Gs,.5},{Ts+3.,Gs,.2},{Ts+8.,Gs,.001}});
    }

    // 6. Per-recipient golden skeletal body arcs (NS_Lightnings_Skeletal_01_NoLight_U3818).
    for(const auto& M:Seraph.Recipients)
    {
        auto* SkelMesh=RecipientMeshes.FindRef(M.Slot).Get();
        if(!SkelMesh||!SkelMesh->GetSkeletalMeshAsset())
        {Error=TEXT("熾天使受術者缺少骨骼網格組件");return false;}
        const auto* Render=SkelMesh->GetSkeletalMeshAsset()->GetResourceForRendering();
        if(!Render||Render->LODRenderData.IsEmpty()||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())
        {Error=TEXT("熾天使受術者骨骼網格未開啟CPU頂點取樣");return false;}

        const auto Bounds=SkelMesh->GetSkeletalMeshAsset()->GetBounds();
        const double CharHeight=FMath::Max(60.,(Bounds.Origin.Z+Bounds.BoxExtent.Z)*SkelMesh->GetComponentScale().Z);
        const float ArcScale=FMath::Max(1.f,float(CharHeight/170.));

        const double StartF=FMath::Min(M.RodFrames[0],M.RodFrames[1]);
        const double EndF=M.bMiss?(M.RodFrames[1]+12.):(M.bLethal?(M.Vanish+1.):(M.Erupt+18.));

        auto* ArcActor=GetWorld()->SpawnActor<ANiagaraActor>(FVector::ZeroVector,FRotator::ZeroRotator,SpawnParams);
        ArcActor->SetDestroyOnSystemFinish(false);
        ArcActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
        if(!ArcActor->AttachToComponent(SkelMesh,FAttachmentTransformRules::KeepRelativeTransform))
        {Error=TEXT("熾天使貼身金色電弧掛載失敗");return false;}
        ArcActor->GetRootComponent()->SetRelativeTransform(FTransform::Identity);

        auto* FX=ArcActor->GetNiagaraComponent();
        FX->SetMobility(EComponentMobility::Movable);
        FX->bAutoActivate=false;
        FX->SetAsset(SysSkeletalArc);
        if(!DragonBindSkeletalSurface(FX,SkelMesh,Error))return false;
        ++SkeletalBindings;

        FX->SetVariableLinearColor(FName(TEXT("User.Color")),FLinearColor(1.f,.72f,.2f,1.f));
        FX->SetVariableFloat(FName(TEXT("User.Scale")),ArcScale);
        FX->SetVariableFloat(FName(TEXT("User.SpawnRate")),1.4f*FMath::Pow(ArcScale,1.5f));
        FX->SetForceSolo(true);
        FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
        FX->SetSeekDelta(1.f/24.f);
        FX->SetAllowScalability(false);
        FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
        FX->DeactivateImmediate();
        FX->SetRenderingEnabled(false);
        FX->PrecachePSOs();
        SeraphActors.Add(ArcActor);

        FDragonSeraphArc Arc;
        Arc.Component=FX;
        Arc.StartFrame=StartF;
        Arc.EndFrame=EndF+2.;
        Arc.Windows.Add(FVector2D(M.RodFrames[0],M.RodFrames[0]+12.));
        Arc.Windows.Add(FVector2D(M.RodFrames[1],M.RodFrames[1]+12.));
        if(!M.bMiss)Arc.Windows.Add(FVector2D(M.Erupt,EndF));
        SeraphArcs.Add(MoveTemp(Arc));
    }

    // 7. Central Judgment Eruption: 2 sky pillars + core AoE burst + core wave + core flash + radial web beams to hit targets.
    const double PillarDX[2]={-18.,22.};
    for(int32 J=0;J<2;++J)
    {
        const FVector PO(CenterGround.X+PillarDX[J],CenterGround.Y+.6*PillarDX[J],CenterGround.Z+20.);
        SpawnBeam(PO,PO+FVector(0.,0.,900.),Seraph.Erupt-3.+J,14.,.6f,70.f);
    }

    const FVector WebO(CenterGround.X,CenterGround.Y,CenterGround.Z+45.);
    for(const auto& M:Seraph.Recipients)
    {
        if(M.bMiss)continue;
        const FVector Chest=M.Position+FVector(0.,0.,72.)+CamDir2D(M.Position)*6.;
        SpawnBeam(WebO,Chest,M.Erupt-1.,12.,.6f,30.f);
        AddQuad(MatStarY,9,{{M.Erupt-1.,Chest,.001},{M.Erupt+1.,Chest,.85},{M.Erupt+4.,Chest,.4},{M.Erupt+10.,Chest,.001}});
    }

    {
        auto* CoreBurst=SpawnNiagaraRaw(SysAoE,SeraphCircleCenter,FRotator::ZeroRotator,1.,Seraph.Erupt,Seraph.Erupt+18.);
        CoreBurst->SetVariableLinearColor(FName(TEXT("User.Color")),LGold);
        CoreBurst->SetVariableFloat(FName(TEXT("User.Brightness")),.45f);
        CoreBurst->SetVariableFloat(FName(TEXT("User.Radius")),190.f);
        CoreBurst->SetVariableFloat(FName(TEXT("User.ZOffset")),50.f);
        CoreBurst->SetVariableBool(FName(TEXT("User.LightEnable")),false);
        CoreBurst->PrecachePSOs();
    }
    {
        auto* CoreWave=SpawnNiagaraRaw(SysWave,SeraphCircleCenter,FRotator::ZeroRotator,1.,Seraph.Erupt+1.,Seraph.Erupt+17.);
        CoreWave->SetVariableLinearColor(FName(TEXT("User.Color")),LGold);
        CoreWave->SetVariableFloat(FName(TEXT("User.Brightness")),.45f);
        CoreWave->SetVariableFloat(FName(TEXT("User.Radius")),300.f);
        CoreWave->SetVariableBool(FName(TEXT("User.DecalWave")),false);
        CoreWave->PrecachePSOs();
    }
    const FVector CoreFlashPos=SeraphCircleCenter+FVector(0.,0.,60.);
    AddQuad(MatHandOrb,8,{
        {Seraph.Erupt-2.,CoreFlashPos,.001},
        {Seraph.Erupt,CoreFlashPos,1.3},
        {Seraph.Erupt+4.,CoreFlashPos,.5},
        {Seraph.Erupt+12.,CoreFlashPos,.001}
    });

    // 8. Lethal-only purification vanish FX (Pure star + PureGlow + NS_Holy_Potion golden embers).
    for(const auto& M:Seraph.Recipients)
    {
        if(!M.bLethal)continue;
        const FVector P=M.Position+FVector(0.,0.,70.);
        const double VEnd=M.Vanish;
        AddQuad(MatDeathStar,9,{{VEnd-5.,P,.001},{VEnd-2.,P,.8},{VEnd+1.,P,.5},{VEnd+7.,P,.001}});
        AddQuad(MatDeathGlow,8,{{VEnd-6.,P,.001},{VEnd-2.,P,.7},{VEnd+3.,P,.3},{VEnd+9.,P,.001}});
        auto* Ember=SpawnNiagaraRaw(SysDeathEmber,M.Position+FVector(0.,0.,20.),FRotator::ZeroRotator,.1,VEnd-4.,VEnd+22.);
        Ember->SetVariableLinearColor(FName(TEXT("User.All Change Color")),PureGold);
        Ember->PrecachePSOs();
    }

    UpdateSeraph(0.);
    return true;
}

void UDragonMapSpellVfx::UpdateSeraph(double Frame)
{
    const double EndF=DurationFrames;
    const FVector CamLoc=Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector;
    const double GC0=double(FDragonSeraphMapTimeline::CircleOn);
    const double Rel=double(FDragonSeraphMapTimeline::Release);
    const double S0=double(FDragonSeraphMapTimeline::Strike0);
    const double GZ=Seraph.Center.Z;

    // 1. 25-tile diamond range pads.
    for(const auto& Pad:SeraphPads)if(Pad.Actor.IsValid()&&!Pad.Keys.IsEmpty())
    {
        if(Frame<Pad.OnFrame||Frame>Pad.OffFrame)
        {Pad.Actor->SetActorHiddenInGame(true);continue;}
        double S=Pad.Keys.Last().Y;
        if(Frame<=Pad.Keys[0].X)S=Pad.Keys[0].Y;
        else
        {
            for(int32 I=0;I+1<Pad.Keys.Num();++I)if(Frame>=Pad.Keys[I].X&&Frame<=Pad.Keys[I+1].X)
            {S=FMath::Lerp(Pad.Keys[I].Y,Pad.Keys[I+1].Y,(Frame-Pad.Keys[I].X)/FMath::Max(1e-6,Pad.Keys[I+1].X-Pad.Keys[I].X));break;}
        }
        Pad.Actor->SetActorHiddenInGame(false);
        Pad.Actor->SetActorScale3D(FVector(S,S,1.));
    }

    // 2. Central 3D Judgment Circle (2 discs + 2 rising rune hoops).
    auto EvalDisc=[&](AStaticMeshActor* Disc,const FVector& C,double DiaCm,double DegPerSec,double FOn,double FOff)
    {
        if(!Disc)return;
        if(Frame<FOn||Frame>FOff+14.)
        {Disc->SetActorHiddenInGame(true);return;}
        const double UIn=SeraphSS((Frame-FOn)/14.);
        const double UOut=1.-SeraphSS((Frame-FOff)/14.);
        double K=FMath::Max(.001,DiaCm/100.*(.35+.65*UIn)*UOut);
        K*=1.+.08*FMath::Exp(-FMath::Abs(Frame-Seraph.Erupt)/4.);
        if(K<=.0015){Disc->SetActorHiddenInGame(true);return;}
        Disc->SetActorHiddenInGame(false);
        const double Rad=FMath::DegreesToRadians(DegPerSec*(Frame-FOn)/24.);
        Disc->SetActorLocationAndRotation(C,SeraphFlatRot(Rad));
        Disc->SetActorScale3D(FVector(K,1.,K));
    };
    EvalDisc(SeraphCircleMain.Get(),SeraphCircleCenter,340.,12.,GC0,Seraph.Exit0+4.);
    EvalDisc(SeraphCircleRing.Get(),SeraphCircleCenter+FVector(0.,0.,.5),340.*1.26,-18.,GC0+2.,Seraph.Exit0+6.);

    auto EvalHoop=[&](AStaticMeshActor* Hoop,double DiaCm,double HgtCm,double Z0,double Z1,double DegPerSec,double FOn,double FOff)
    {
        if(!Hoop)return;
        if(Frame<FOn||Frame>FOff+14.)
        {Hoop->SetActorHiddenInGame(true);return;}
        const double UIn=SeraphSS((Frame-FOn)/12.);
        const double UOut=1.-SeraphSS((Frame-FOff)/14.);
        const double K=FMath::Max(.001,(.4+.6*UIn)*UOut);
        if(UOut<=.0015){Hoop->SetActorHiddenInGame(true);return;}
        Hoop->SetActorHiddenInGame(false);
        const FVector Loc(SeraphCircleCenter.X,SeraphCircleCenter.Y,Z0+(Z1-Z0)*UIn);
        const FRotator Rot(0.,DegPerSec*(Frame-FOn)/24.,0.);
        Hoop->SetActorLocationAndRotation(Loc,Rot);
        Hoop->SetActorScale3D(FVector(DiaCm/100.*K,DiaCm/100.*K,HgtCm/100.*FMath::Max(UOut,.001)));
    };
    EvalHoop(SeraphHoopA.Get(),340.*.84,30.,GZ,GZ+35.,24.,GC0+4.,Seraph.Exit0+2.);
    EvalHoop(SeraphHoopB.Get(),340.*.58,24.,GZ,GZ+90.,-34.,GC0+7.,Seraph.Exit0);

    // 3. Falling translucent gold feathers.
    for(const auto& F:SeraphFeathers)if(F.Actor.IsValid())
    {
        const double FirstF=FMath::Max(0.,F.StartFrame);
        const double EndHold=(F.BurnFrame>=0.)?(F.BurnFrame+1.):(F.LandFrame+4.);
        const double FinalF=EndHold+F.FadeFrames;
        if(Frame<FirstF||Frame>=FinalF)
        {F.Actor->SetActorHiddenInGame(true);continue;}

        FVector Loc=F.GroundPos+FVector(0.,0.,1.5);
        FRotator Rot(-3.,FMath::Fmod(F.Yaw0+3.*double(F.FallFrames),360.),4.);
        FVector Scale(F.LengthM,F.WidthM,1.);

        if(Frame<=F.LandFrame)
        {
            const double T=Frame-F.StartFrame;
            const double U=FMath::Clamp(T/double(F.FallFrames),0.,1.);
            const double Ang=F.Phase+SeraphTau*T/F.Period;
            const double Sway=FMath::Sin(Ang);
            Loc=F.GroundPos+FVector(0.,0.,F.H0*(1.-U))+SeraphSwayRight*(F.Amp*Sway*(1.-.7*U));
            Rot=FRotator(16.*FMath::Cos(Ang),FMath::Fmod(F.Yaw0+3.*T,360.),28.*Sway);
            const double K=FMath::Min(1.,.3+.7*SeraphSS(T/5.));
            Scale=FVector(F.LengthM*K,F.WidthM*K,1.);
        }
        else if(Frame<F.LandFrame+1.)
        {
            const double Alpha=Frame-F.LandFrame;
            const double T=double(F.FallFrames);
            const double Ang=F.Phase+SeraphTau*T/F.Period;
            const double Sway=FMath::Sin(Ang);
            const FVector AirLoc=F.GroundPos+SeraphSwayRight*(F.Amp*Sway*.3);
            const FRotator AirRot(16.*FMath::Cos(Ang),FMath::Fmod(F.Yaw0+3.*T,360.),28.*Sway);
            Loc=FMath::Lerp(AirLoc,Loc,Alpha);
            Rot=FMath::Lerp(AirRot,Rot,Alpha);
        }
        else if(Frame>EndHold)
        {
            const double Alpha=FMath::Clamp((Frame-EndHold)/FMath::Max(1.,F.FadeFrames),0.,1.);
            Loc.Z+=4.*Alpha;
            Scale=FMath::Lerp(FVector(F.LengthM,F.WidthM,1.),FVector(.001,.001,.001),Alpha);
        }

        if(Scale.X<=.0015||Scale.Y<=.0015){F.Actor->SetActorHiddenInGame(true);continue;}
        F.Actor->SetActorHiddenInGame(false);
        F.Actor->SetActorLocationAndRotation(Loc,Rot);
        F.Actor->SetActorScale3D(Scale);
    }

    // 4. Camera-facing quads (CastOrb, CastFlash, StrikeY/G, WebHit, CoreFlash, Pure/PureGlow).
    for(const auto& Q:SeraphQuads)if(Q.Actor.IsValid()&&!Q.Keys.IsEmpty())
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
        Q.Actor->SetActorLocationAndRotation(P,SeraphFaceCamQuad(P,CamLoc));
        Q.Actor->SetActorScale3D(FVector(Sz,1.,Sz));
    }

    // 5. World Niagara systems (SkyCall, Strikes, Pillars, Webs, CoreBurst, CoreWave, DeathEmbers).
    for(auto& NS:SeraphNiagaras)if(NS.Component.IsValid())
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

    // 6. Skeletal body golden arcs with multi-window visibility (2 rod impacts + eruption window).
    for(auto& Arc:SeraphArcs)if(Arc.Component.IsValid())
    {
        auto* N=Arc.Component.Get();
        bool bWindowVis=false;
        for(const auto& W:Arc.Windows)if(Frame>=W.X&&Frame<W.Y){bWindowVis=true;break;}
        if(Frame<Arc.StartFrame||!bWindowVis)
        {
            N->SetRenderingEnabled(false);
            if(Frame<Arc.StartFrame)N->DeactivateImmediate();
            continue;
        }
        if(auto* Owner=N->GetOwner())Owner->SetActorHiddenInGame(false);
        N->SetRenderingEnabled(true);
        if(!Arc.bActivated){N->Activate(true);Arc.bActivated=true;}
        if(auto Controller=N->GetSystemInstanceController();Controller.IsValid()&&Controller->IsValid())
        {
            Controller->SetRequestedExecutionState_Deferred(Frame<Arc.EndFrame?ENiagaraExecutionState::Active:ENiagaraExecutionState::Inactive);
            if(!Controller->IsComplete())
            {
                const float Age=FMath::RoundToFloat(float((Frame-Arc.StartFrame)/24.)*10000.f)/10000.f;
                N->SetDesiredAge(Age);
            }
        }
    }

    // 7. Scene light dimming (0.74) & fixed-camera PostProcess bloom (zero camera rotation/lens/shake on map).
    const double Dim=SeraphSmoothCtrl(Frame,{
        {0.,1.},{Rel,1.},{S0-16.,.74},{Seraph.Erupt+12.,.74},{Seraph.Exit0+6.,1.},{EndF,1.}
    });
    for(const auto& SL:SeraphSceneLights)if(SL.Component.IsValid())
        SeraphSetSceneLight(SL.Component.Get(),float(SL.Original*(1.-(1.-Dim)*SL.Weight)));

    if(Camera.IsValid())
    {
        auto& Post=Camera->GetCineCameraComponent()->PostProcessSettings;
        Post.bOverride_BloomThreshold=true;Post.BloomThreshold=1.f;
        Post.bOverride_BloomSizeScale=true;Post.BloomSizeScale=4.f;
        Post.bOverride_VignetteIntensity=true;Post.VignetteIntensity=0.f;
        double Bloom=SeraphEnvAt(Frame,{{0.,0.},{Rel,.06},{S0-10.,.08},{Seraph.Erupt,.10},{Seraph.Erupt+16.,.08},{Seraph.Exit1+10.,0.}});
        for(const auto& Rod:Seraph.Rods)
            Bloom=FMath::Max(Bloom,SeraphEnvAt(Frame,{{Rod.StrikeFrame-1.,0.},{Rod.StrikeFrame,.06},{Rod.StrikeFrame+4.,0.}}));
        Post.bOverride_BloomIntensity=true;Post.BloomIntensity=float(Bloom);
    }
}

void UDragonMapSpellVfx::RestoreSeraph()
{
    for(const auto& D:SeraphBodyDecals)if(D.Component.IsValid())
        D.Component->SetReceivesDecals(D.bReceivesDecals);
    SeraphBodyDecals.Empty();

    for(const auto& SL:SeraphSceneLights)if(SL.Component.IsValid())
        SeraphSetSceneLight(SL.Component.Get(),SL.Original);

    if(bSeraphCasterCaptured&&CasterMesh.IsValid()&&CasterMesh->GetOwner())
        CasterMesh->GetOwner()->SetActorTransform(SeraphCasterTransform);
    bSeraphCasterCaptured=false;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::SeraphDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("recipients"),Seraph.Recipients.Num());
    O->SetNumberField(TEXT("rods"),Seraph.Rods.Num());
    O->SetNumberField(TEXT("feathers"),SeraphFeathers.Num());
    O->SetNumberField(TEXT("hit_count"),Seraph.HitCount);
    O->SetNumberField(TEXT("miss_count"),Seraph.MissCount);
    O->SetNumberField(TEXT("lethal_count"),Seraph.LethalCount);
    O->SetNumberField(TEXT("ts_last"),Seraph.TsLast);
    O->SetNumberField(TEXT("erupt"),Seraph.Erupt);
    O->SetNumberField(TEXT("last_vanish"),Seraph.LastVanish);
    O->SetNumberField(TEXT("exit0"),Seraph.Exit0);
    O->SetNumberField(TEXT("exit1"),Seraph.Exit1);
    O->SetNumberField(TEXT("frames"),Seraph.Frames);
    O->SetNumberField(TEXT("spawned_actors"),SeraphActors.Num());
    O->SetNumberField(TEXT("range_pads"),SeraphPads.Num());
    O->SetNumberField(TEXT("niagaras"),SeraphNiagaras.Num());
    O->SetNumberField(TEXT("skeletal_arcs"),SeraphArcs.Num());
    O->SetNumberField(TEXT("scene_lights_bound"),SeraphSceneLights.Num());
    return O;
}
