#include "DragonMapSpellVfx.h"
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
double FairySS(double X)
{
    const double U=FMath::Clamp(X,0.,1.);
    return U*U*(3.-2.*U);
}

double FairyLinear(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,(F-A->X)/FMath::Max(1e-6,B->X-A->X));
    return (Keys.end()-1)->Y;
}

double FairySmoothCtrl(double F,std::initializer_list<FVector2D> Keys)
{
    auto A=Keys.begin();
    if(F<=A->X)return A->Y;
    for(auto B=A+1;B!=Keys.end();++A,++B)
        if(F<=B->X)return FMath::Lerp(A->Y,B->Y,FairySS((F-A->X)/FMath::Max(1e-6,B->X-A->X)));
    return (Keys.end()-1)->Y;
}

double FairyEnvAt(double F,std::initializer_list<FVector2D> Keys)
{
    auto First=Keys.begin(),Last=Keys.end()-1;
    if(F<First->X||F>Last->X)return 0.;
    return FairyLinear(F,Keys);
}

void FairySetSceneLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}

FRotator FairyFaceCamPlane(const FVector& P,const FVector& CamLoc)
{
    return FRotationMatrix::MakeFromZ(CamLoc-P).Rotator();
}
}

bool UDragonMapSpellVfx::PrepareFairy(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,
    FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=33||!Camera.IsValid()||!CasterMesh.IsValid()||TileGround.IsEmpty())
    {Error=TEXT("風妖精地圖版缺少固定機位、施法者或範圍地面高度");return false;}

    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;

    // Bind chapter lights from lights_by_level (SUN k=1.0, SKYLIGHT k=0.8, CHAR_FILL k=0.6).
    if(Data->HasField(TEXT("lights_by_level")))
    {
        const TSharedPtr<FJsonObject>* NativeLights=nullptr;
        if(!Data->GetObjectField(TEXT("lights_by_level"))->TryGetObjectField(GetWorld()->GetOutermost()->GetName(),NativeLights))
        {Error=TEXT("風妖精本地圖的原生燈光綁定未核實");return false;}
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
                            FairySceneLights.Add({C,C->Intensity,Role.Value});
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

    // Validate committed Fd2Core SummonTail receipts & pre-cast adverse status snapshot (never alters HP, MP, status, or RNG).
    TArray<FDragonFairyMoment> Rows;
    for(const auto& R:Results)
    {
        AActor* const* A=Actors.Find(R.Slot);
        double Slot=-1,Before=0,After=0,Disp=0;
        int32 NumberKind=-1;
        bool Complete=false,Miss=false;
        if(!A||!*A||!R.Unit||!R.SourceReceipt||
           !R.SourceReceipt->TryGetNumberField(TEXT("target"),Slot)||int32(Slot)!=R.Slot||
           !R.SourceReceipt->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
           !R.SourceReceipt->TryGetBoolField(TEXT("miss"),Miss)||Miss||R.bMiss||
           !R.SourceReceipt->TryGetNumberField(TEXT("number_kind"),NumberKind)||NumberKind!=1||
           !R.SourceReceipt->TryGetNumberField(TEXT("display_amount"),Disp)||int64(Disp)<=0||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_before"),Before)||int64(Before)!=R.HpBefore||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_after"),After)||int64(After)!=R.HpAfter||
           R.HpAfter<R.HpBefore)
        {Error=TEXT("風妖精地圖版只接受原版一次提交的召喚淨化回血回執");return false;}

        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
        const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
        if(FMath::Abs(Tile.X)+FMath::Abs(Tile.Y)>3)
        {Error=TEXT("風妖精目標超出原版25格菱形範圍");return false;}

        FDragonFairyMoment M;
        M.Slot=R.Slot;
        M.Tile=Tile;
        M.Position=(*A)->GetActorLocation();
        if(const float* Z=TileGround.Find(Tile))M.Position.Z=*Z;
        M.DisplayAmount=int64(Disp);
        M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,CamRight2D)/300.,-.8,.8);

        const TArray<TSharedPtr<FJsonValue>>* PreStatus=nullptr;
        if(R.Unit->TryGetArrayField(TEXT("status"),PreStatus)&&PreStatus->Num()>=6)
        {
            M.bPrePoison=((*PreStatus)[3]->AsNumber()>0.);
            M.bPreParalysis=((*PreStatus)[4]->AsNumber()>0.);
            M.bPreForbid=((*PreStatus)[5]->AsNumber()>0.);
        }
        Rows.Add(M);

        RecipientLocations.Add(Tile,M.Position);
        RecipientSlots.Add(Tile,R.Slot);
        RecipientMeshes.Add(R.Slot,(*A)->FindComponentByClass<USkeletalMeshComponent>());
    }

    FVector CenterGround=Center;
    if(const float* CenterZ=TileGround.Find(FIntPoint::ZeroValue))CenterGround.Z=*CenterZ;

    if(!Fairy.Build(CenterGround,MoveTemp(Rows)))
    {Error=TEXT("風妖精原版有效目標時序建立失敗");return false;}
    DurationFrames=Fairy.Frames;

    // Populate Targets for HUD Optima green +HP numerals & diagnostics.
    for(const auto& R:Results)
    {
        AActor* UnitActor=Actors.FindChecked(R.Slot);
        const auto* M=Fairy.Find(R.Slot);
        if(!M){Error=TEXT("風妖精目標時序查找失敗");return false;}
        FDragonMapSpellUnit U;
        U.Result=R;
        U.Actor=UnitActor;
        U.HomeTransform=UnitActor->GetActorTransform();
        U.Home=U.HomeTransform.GetLocation();
        U.Ground=M->Position;
        U.Tile=M->Tile;
        U.HitFrame=M->WindFrame;
        U.NumberFrame=M->NumberFrame;
        U.DeathFrame=0.;
        U.NumberStaggerZ=30.*double(FMath::Abs(M->Tile.X)%2);
        U.DisplayAmount=M->DisplayAmount;
        Targets.Add(U);
    }

    // Disable decal reception on map character primitives; restore in RestoreFairy().
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))
    {
        TInlineComponentArray<UPrimitiveComponent*> Prims(Pair.Value);
        for(auto* Prim:Prims)if(Prim)
        {
            FairyBodyDecals.Add({Prim,bool(Prim->bReceivesDecals)});
            Prim->SetReceivesDecals(false);
        }
    }

    // Orient chibi caster toward cast center (or toward camera when self-centered).
    AActor* CasterActor=CasterMesh->GetOwner();
    FairyCasterTransform=CasterActor->GetActorTransform();
    bFairyCasterCaptured=true;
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
    auto* MatMote=LoadMat(TEXT("mote_material"));
    auto* MatFairyLight=LoadMat(TEXT("fairy_light_material"));
    auto* MeshPlane=LoadMesh(TEXT("plane_mesh"));

    auto* SysSkyCast=LoadNS(TEXT("sky_cast_system"));
    auto* SysSkyLoop=LoadNS(TEXT("sky_loop_system"));
    auto* SysSkyDisc=LoadNS(TEXT("sky_disc_system"));
    auto* SysFairyWings=LoadNS(TEXT("fairy_wings_system"));
    auto* SysLeafRing=LoadNS(TEXT("leaf_ring_system"));
    auto* SysNatureAura=LoadNS(TEXT("nature_aura_system"));
    auto* SysPoison=LoadNS(TEXT("poison_surface_system"));
    auto* SysParaArc=LoadNS(TEXT("paralysis_arc_system"));

    if(!MatPad||!MatHandOrb||!MatMote||!MatFairyLight||!MeshPlane||
       !SysSkyCast||!SysSkyLoop||!SysSkyDisc||!SysFairyWings||
       !SysLeafRing||!SysNatureAura||!SysPoison||!SysParaArc)
    {Error=TEXT("風妖精地圖共享特效資產未完成預載");return false;}

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags|=RF_Transient;
    SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    auto SpawnMeshActor=[&](UStaticMesh* Mesh,UMaterialInterface* Mat,int32 SortPriority)->AStaticMeshActor*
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
        Materials.AddUnique(Mat);
        C->PrecachePSOs();
        A->SetActorHiddenInGame(true);
        FairyActors.Add(A);
        return A;
    };

    auto AddQuad=[&](UMaterialInterface* Mat,int32 SortPriority,TArray<FDragonBlazeQuadKey>&& Keys)
    {
        FDragonBlazeQuad Q;
        Q.Actor=SpawnMeshActor(MeshPlane,Mat,SortPriority);
        Q.Keys=MoveTemp(Keys);
        FairyQuads.Add(MoveTemp(Q));
    };

    auto SpawnNiagaraRaw=[&](UNiagaraSystem* System,const FVector& Loc,const FRotator& Rot,double Scale,double StartFrame,double EndFrame,double HideAtFrame=-1.)->UNiagaraComponent*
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
        FairyActors.Add(A);
        FDragonFairyNiagara Entry;
        Entry.Component=N;
        Entry.StartFrame=StartFrame;
        Entry.EndFrame=EndFrame;
        Entry.HideAtFrame=(HideAtFrame>=0.)?HideAtFrame:(EndFrame+48.);
        FairyNiagaras.Add(Entry);
        return N;
    };

    // 1. 25-tile tender-green diamond range pads (|dx|+|dy| <= 3).
    int32 AreaRadius=3;
    Data->TryGetNumberField(TEXT("area"),AreaRadius);
    const double PadOffBase=double(FDragonFairyMapTimeline::FairyIn0+8);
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
            const double On=double(FDragonFairyMapTimeline::RangeOn+FMath::RoundToInt(1.2*Dist));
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
            FairyPads.Add(MoveTemp(Pad));
        }
    }

    // 2. Caster hand green orb + release flash + 4 rising green motes to sky circle.
    const FVector HPos=CasterLoc+FwdC*22.+FVector(0.,0.,78.);
    const FVector SkyP(CenterGround.X,CenterGround.Y,CenterGround.Z+260.);
    {
        TArray<FDragonBlazeQuadKey> OrbKeys;
        OrbKeys.Add({double(FDragonFairyMapTimeline::CastStart-1),HPos,.001});
        for(int32 F=FDragonFairyMapTimeline::CastStart;F<=FDragonFairyMapTimeline::Release+1;++F)
        {
            const double Sz=.13+.09*FairySS((F-FDragonFairyMapTimeline::CastStart)/8.)+.012*FMath::Sin(F*2.1);
            OrbKeys.Add({double(F),HPos,Sz});
        }
        OrbKeys.Add({double(FDragonFairyMapTimeline::Release+4),HPos,.001});
        AddQuad(MatHandOrb,6,MoveTemp(OrbKeys));
    }
    AddQuad(MatHandOrb,7,{
        {double(FDragonFairyMapTimeline::Release-1),HPos,.001},
        {double(FDragonFairyMapTimeline::Release),HPos,.42},
        {double(FDragonFairyMapTimeline::Release+3),HPos,.22},
        {double(FDragonFairyMapTimeline::Release+8),HPos,.001}
    });
    {
        static constexpr double MoteSizes[4]={.10,.07,.05,.04};
        constexpr int32 NB=FDragonFairyMapTimeline::Sky0+10-FDragonFairyMapTimeline::Release; // 8 frames
        for(int32 K=0;K<4;++K)
        {
            TArray<FDragonBlazeQuadKey> MKeys;
            MKeys.Add({double(FDragonFairyMapTimeline::Release+K-1),HPos,.001});
            for(int32 T=0;T<=NB;++T)
            {
                const double U=double(T)/double(NB);
                const FVector PathPt=HPos+(SkyP-HPos)*FairySS(U)+FVector(0.,0.,40.*FMath::Sin(PI*U));
                MKeys.Add({double(FDragonFairyMapTimeline::Release+K+T),PathPt,MoteSizes[K]});
            }
            MKeys.Add({double(FDragonFairyMapTimeline::Release+K+NB+1),SkyP,.001});
            AddQuad(MatMote,6,MoveTemp(MKeys));
        }
    }

    // 3. Sky Green Nature Circle (SkyCast + SkyLoop + horizontal green Soul MagicCircle).
    {
        FVector DH(CamLoc.X-SkyP.X,CamLoc.Y-SkyP.Y,0.);
        DH=DH.GetSafeNormal();
        if(DH.IsNearlyZero())DH=FVector(0.,-1.,0.);
        const double TiltRad=FMath::DegreesToRadians(12.);
        const FVector N(DH.X*FMath::Sin(TiltRad),DH.Y*FMath::Sin(TiltRad),FMath::Cos(TiltRad));
        const FRotator RSky=FRotationMatrix::MakeFromZ(-N).Rotator();

        const double PSC=440./3378.6;
        const FVector SkyCastLoc=SkyP-RSky.RotateVector(FVector(-75.2,49.2,1058.1)*PSC);
        SpawnNiagaraRaw(SysSkyCast,SkyCastLoc,RSky,PSC,double(FDragonFairyMapTimeline::Sky0),double(FDragonFairyMapTimeline::Sky0+30))->PrecachePSOs();

        const double PSL=440./3691.6;
        const FVector SkyLoopLoc=SkyP-RSky.RotateVector(FVector(10.5,-15.1,1001.3)*PSL);
        SpawnNiagaraRaw(SysSkyLoop,SkyLoopLoc,RSky,PSL,double(FDragonFairyMapTimeline::Sky0+18),Fairy.Sky1)->PrecachePSOs();

        SpawnNiagaraRaw(SysSkyDisc,SkyP,FRotator::ZeroRotator,1.,double(FDragonFairyMapTimeline::Sky0+6),FMath::Min(Fairy.Sky1,double(FDragonFairyMapTimeline::Sky0+76)))->PrecachePSOs();
    }

    // 4. Wind Fairy Spiral Flight (NS_Wing_10_NoLight_Off3728 + FairyLight + 6 trailing motes).
    {
        const double WSC=70./430.67;
        const FVector P0=Fairy.EvaluateFairyPosition(double(FDragonFairyMapTimeline::FairyIn0),CamLoc);
        const FVector PEnd=Fairy.EvaluateFairyPosition(Fairy.FairyOut1,CamLoc);
        auto* WingComp=SpawnNiagaraRaw(SysFairyWings,P0,FRotator::ZeroRotator,WSC,double(FDragonFairyMapTimeline::FairyIn0),Fairy.FairyOut1+2.);
        WingComp->PrecachePSOs();
        FairyWingsActor=Cast<ANiagaraActor>(WingComp->GetOwner());

        const int32 LastFairyInt=FMath::RoundToInt(Fairy.FairyOut1);
        TArray<FDragonBlazeQuadKey> LightKeys;
        LightKeys.Add({double(FDragonFairyMapTimeline::FairyIn0-1),P0,.001});
        for(int32 F=FDragonFairyMapTimeline::FairyIn0;F<=LastFairyInt;++F)
        {
            const FVector PF=Fairy.EvaluateFairyPosition(double(F),CamLoc);
            const double Sz=.20*(1.+.12*FMath::Sin(double(F)*1.3));
            LightKeys.Add({double(F),PF,Sz});
        }
        LightKeys.Add({Fairy.FairyOut1+2.,PEnd,.001});
        AddQuad(MatFairyLight,7,MoveTemp(LightKeys));

        for(int32 K=0;K<6;++K)
        {
            const int32 Lag=2+2*K;
            const double Sz=.07*(1.-double(K)/7.);
            TArray<FDragonBlazeQuadKey> TrailKeys;
            TrailKeys.Add({double(FDragonFairyMapTimeline::FairyIn0+Lag-1),P0,.001});
            for(int32 F=FDragonFairyMapTimeline::FairyIn0;F<=LastFairyInt;++F)
                TrailKeys.Add({double(F+Lag),Fairy.EvaluateFairyPosition(double(F),CamLoc),Sz});
            TrailKeys.Add({Fairy.FairyOut1+double(Lag)+1.,PEnd,.001});
            AddQuad(MatMote,6,MoveTemp(TrailKeys));
        }
    }

    // 5. Pre-existing adverse status visuals [0, WindFrame) cleared on green wind arrival.
    for(const auto& M:Fairy.Recipients)
    {
        auto* SkelMesh=RecipientMeshes.FindRef(M.Slot).Get();
        if(!SkelMesh||!SkelMesh->GetSkeletalMeshAsset())
        {Error=TEXT("風妖精受術者缺少骨骼網格組件");return false;}

        const auto Bounds=SkelMesh->GetSkeletalMeshAsset()->GetBounds();
        const double CharHeight=FMath::Max(60.,(Bounds.Origin.Z+Bounds.BoxExtent.Z)*SkelMesh->GetComponentScale().Z);

        if(M.bPrePoison||M.bPreParalysis)
        {
            const auto* Render=SkelMesh->GetSkeletalMeshAsset()->GetResourceForRendering();
            if(!Render||Render->LODRenderData.IsEmpty()||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())
            {Error=TEXT("風妖精預存狀態貼身特效要求骨骼網格開啟CPU頂點取樣");return false;}
        }

        if(M.bPrePoison)
        {
            auto* ToxActor=GetWorld()->SpawnActor<ANiagaraActor>(FVector::ZeroVector,FRotator::ZeroRotator,SpawnParams);
            ToxActor->SetDestroyOnSystemFinish(false);
            ToxActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
            if(!ToxActor->AttachToComponent(SkelMesh,FAttachmentTransformRules::KeepRelativeTransform))
            {Error=TEXT("風妖精預存中毒紫煙掛載失敗");return false;}
            ToxActor->GetRootComponent()->SetRelativeTransform(FTransform::Identity);
            auto* FX=ToxActor->GetNiagaraComponent();
            FX->SetMobility(EComponentMobility::Movable);
            FX->bAutoActivate=false;
            FX->SetAsset(SysPoison);
            if(!DragonBindSkeletalSurface(FX,SkelMesh,Error))return false;
            ++SkeletalBindings;
            FX->SetForceSolo(true);
            FX->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
            FX->SetSeekDelta(1.f/24.f);
            FX->SetAllowScalability(false);
            FX->SetLockDesiredAgeDeltaTimeToSeekDelta(false);
            FX->DeactivateImmediate();
            FX->SetRenderingEnabled(false);
            FX->PrecachePSOs();
            FairyActors.Add(ToxActor);
            FairyNiagaras.Add({FX,0.,M.WindFrame,M.WindFrame+6.,false});
        }

        if(M.bPreParalysis)
        {
            FairyAnimStates.Add({SkelMesh,bool(SkelMesh->bPauseAnims)});
            const float ArcScale=FMath::Max(.75f,float(CharHeight/185.));
            auto* ArcActor=GetWorld()->SpawnActor<ANiagaraActor>(FVector::ZeroVector,FRotator::ZeroRotator,SpawnParams);
            ArcActor->SetDestroyOnSystemFinish(false);
            ArcActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
            if(!ArcActor->AttachToComponent(SkelMesh,FAttachmentTransformRules::KeepRelativeTransform))
            {Error=TEXT("風妖精預存麻痺電弧掛載失敗");return false;}
            ArcActor->GetRootComponent()->SetRelativeTransform(FTransform::Identity);
            auto* FX=ArcActor->GetNiagaraComponent();
            FX->SetMobility(EComponentMobility::Movable);
            FX->bAutoActivate=false;
            FX->SetAsset(SysParaArc);
            if(!DragonBindSkeletalSurface(FX,SkelMesh,Error))return false;
            ++SkeletalBindings;
            FX->SetVariableLinearColor(FName(TEXT("User.Color")),FLinearColor(1.f,.78f,.2f,1.f));
            FX->SetVariableFloat(FName(TEXT("User.Brightness")),2.5f);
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
            FairyActors.Add(ArcActor);
            FairyNiagaras.Add({FX,0.,M.WindFrame+2.,M.WindFrame,false});
        }

        if(M.bPreForbid)
        {
            auto* SealComp=SpawnNiagaraRaw(SysSkyDisc,M.Position+FVector(0.,0.,FMath::Clamp(CharHeight*.88,95.,145.)),FRotator::ZeroRotator,1.,0.,M.WindFrame,M.WindFrame);
            SealComp->SetVariableLinearColor(FName(TEXT("User.Color")),FLinearColor(.58f,.18f,1.f,1.f));
            SealComp->SetVariableFloat(FName(TEXT("User.MagicCircle_size")),95.f);
            SealComp->PrecachePSOs();
        }
    }

    // 6. Central LeafRing + per-recipient rising N_NatureAura & chest green Flash.
    SpawnNiagaraRaw(SysLeafRing,FVector(CenterGround.X,CenterGround.Y,CenterGround.Z+2.),FRotator::ZeroRotator,2.4,double(FDragonFairyMapTimeline::Wind0),Fairy.LastWind+40.)->PrecachePSOs();

    for(const auto& M:Fairy.Recipients)
    {
        const double T=M.WindFrame;
        const FVector Feet(M.Position.X,M.Position.Y,M.Position.Z+2.);
        const double AurS=.42;
        const FVector AuraLoc=Feet+FVector(0.,0.,AurS*258.)-FVector(-3.8*AurS,-7.9*AurS,8.*AurS);
        SpawnNiagaraRaw(SysNatureAura,AuraLoc,FRotator::ZeroRotator,AurS,T-2.,T+60.)->PrecachePSOs();

        const FVector Chest=M.Position+FVector(0.,0.,72.)+CamDir2D(M.Position)*6.;
        AddQuad(MatHandOrb,8,{{T-1.,Chest,.001},{T+1.,Chest,.50},{T+4.,Chest,.28},{T+11.,Chest,.001}});
    }

    UpdateFairy(0.);
    return true;
}

void UDragonMapSpellVfx::UpdateFairy(double Frame)
{
    const double EndF=DurationFrames;
    const FVector CamLoc=Camera.IsValid()?Camera->GetActorLocation():FVector::ZeroVector;
    const double Sky0=double(FDragonFairyMapTimeline::Sky0);
    const double Rel=double(FDragonFairyMapTimeline::Release);
    const double FD1=double(FDragonFairyMapTimeline::FairyIn1);
    const double W0=double(FDragonFairyMapTimeline::Wind0);

    // 1. 25-tile tender-green diamond range pads.
    for(const auto& Pad:FairyPads)if(Pad.Actor.IsValid()&&!Pad.Keys.IsEmpty())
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

    // 2. Spiral flight transform on FairyWings (facing camera horizontally + gentle flight bank).
    if(FairyWingsActor.IsValid())
    {
        const double FStart=double(FDragonFairyMapTimeline::FairyIn0);
        const double FStop=Fairy.FairyOut1+2.;
        if(Frame>=FStart&&Frame<=FStop)
        {
            const double FC=FMath::Clamp(Frame,FStart,Fairy.FairyOut1);
            const FVector P=Fairy.EvaluateFairyPosition(FC,CamLoc);
            const FVector PPrev=Fairy.EvaluateFairyPosition(FMath::Max(FStart,FC-1.),CamLoc);
            const FVector PNext=Fairy.EvaluateFairyPosition(FMath::Min(Fairy.FairyOut1,FC+1.),CamLoc);
            FVector D(CamLoc.X-P.X,CamLoc.Y-P.Y,0.);
            D=D.GetSafeNormal();
            if(D.IsNearlyZero())D=FVector(0.,-1.,0.);
            const double Yaw=FMath::RadiansToDegrees(FMath::Atan2(D.Y,D.X));
            const FVector V=PNext-PPrev;
            const double Bank=FMath::Clamp(.25*(V.X*(-D.Y)+V.Y*D.X),-20.,20.);
            const FRotator WingRot(0.,Yaw,Bank);
            const double WSC=70./430.67;
            const FVector WingLoc=P-WingRot.RotateVector(FVector(29.3,5.7,16.6)*WSC);
            FairyWingsActor->SetActorLocationAndRotation(WingLoc,WingRot);
        }
    }

    // 3. Camera-facing Plane quads (CastOrb, CastFlash, Mote0..3, FairyLight, FairyTrail0..5, Flash_<slot>).
    for(const auto& Q:FairyQuads)if(Q.Actor.IsValid()&&!Q.Keys.IsEmpty())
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
        Q.Actor->SetActorLocationAndRotation(P,FairyFaceCamPlane(P,CamLoc));
        Q.Actor->SetActorScale3D(FVector(Sz,Sz,1.));
    }

    // 4. Niagara systems (SkyCast, SkyLoop, SkyDisc, FairyWings, LeafRing, NatureAura, pre-cast Poison/Paralysis/Forbid).
    for(auto& NS:FairyNiagaras)if(NS.Component.IsValid())
    {
        auto* N=NS.Component.Get();
        if(Frame<NS.StartFrame||Frame>=NS.HideAtFrame)
        {
            if(Frame<NS.StartFrame)N->DeactivateImmediate();
            N->SetRenderingEnabled(false);
            if(auto* Owner=N->GetOwner())Owner->SetActorHiddenInGame(true);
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

    // 5. Paralyzed recipient animation freeze before WindFrame & smooth unfreeze at WindFrame.
    for(const auto& AnimState:FairyAnimStates)if(AnimState.Mesh.IsValid())
    {
        AActor* Owner=AnimState.Mesh->GetOwner();
        bool bPausedNow=AnimState.bPauseBefore;
        for(const auto& M:Fairy.Recipients)
        {
            if(RecipientMeshes.FindRef(M.Slot).Get()==AnimState.Mesh.Get()&&M.bPreParalysis)
            {
                const auto Pose=FDragonFairyMapTimeline::EvaluateUnitPose(M,Frame);
                bPausedNow=Pose.bPauseAnim?true:AnimState.bPauseBefore;
                break;
            }
        }
        AnimState.Mesh->bPauseAnims=bPausedNow;
        (void)Owner;
    }

    // 6. Scene light dimming (0.86) & fixed-camera PostProcess bloom (zero camera rotation/lens/shake on map).
    const double Dim=FairySmoothCtrl(Frame,{
        {0.,1.},{Sky0,1.},{FD1,.86},{Fairy.LastWind+4.,.88},{Fairy.LastWind+24.,1.},{EndF,1.}
    });
    for(const auto& SL:FairySceneLights)if(SL.Component.IsValid())
        FairySetSceneLight(SL.Component.Get(),float(SL.Original*(1.-(1.-Dim)*SL.Weight)));

    if(Camera.IsValid())
    {
        auto& Post=Camera->GetCineCameraComponent()->PostProcessSettings;
        Post.bOverride_BloomThreshold=true;Post.BloomThreshold=1.f;
        Post.bOverride_BloomSizeScale=true;Post.BloomSizeScale=4.f;
        Post.bOverride_VignetteIntensity=true;Post.VignetteIntensity=0.f;
        const double Bloom=FairyEnvAt(Frame,{
            {0.,0.},{Rel,.05},{FD1,.08},{W0,.14},{Fairy.LastWind+10.,.10},{Fairy.Sky1+10.,0.}
        });
        Post.bOverride_BloomIntensity=true;Post.BloomIntensity=float(Bloom);
    }
}

void UDragonMapSpellVfx::RestoreFairy()
{
    for(const auto& AnimState:FairyAnimStates)if(AnimState.Mesh.IsValid())
        AnimState.Mesh->bPauseAnims=AnimState.bPauseBefore;
    FairyAnimStates.Empty();

    for(const auto& D:FairyBodyDecals)if(D.Component.IsValid())
        D.Component->SetReceivesDecals(D.bReceivesDecals);
    FairyBodyDecals.Empty();

    for(const auto& SL:FairySceneLights)if(SL.Component.IsValid())
        FairySetSceneLight(SL.Component.Get(),SL.Original);

    if(bFairyCasterCaptured&&CasterMesh.IsValid()&&CasterMesh->GetOwner())
        CasterMesh->GetOwner()->SetActorTransform(FairyCasterTransform);
    bFairyCasterCaptured=false;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::FairyDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("recipients"),Fairy.Recipients.Num());
    O->SetNumberField(TEXT("pads"),FairyPads.Num());
    O->SetNumberField(TEXT("quads"),FairyQuads.Num());
    O->SetNumberField(TEXT("niagaras"),FairyNiagaras.Num());
    O->SetNumberField(TEXT("cured_poison_count"),Fairy.CuredPoisonCount);
    O->SetNumberField(TEXT("cured_paralysis_count"),Fairy.CuredParalysisCount);
    O->SetNumberField(TEXT("cured_forbid_count"),Fairy.CuredForbidCount);
    O->SetNumberField(TEXT("first_wind_frame"),Fairy.FirstWind);
    O->SetNumberField(TEXT("last_wind_frame"),Fairy.LastWind);
    O->SetNumberField(TEXT("fairy_out0_frame"),Fairy.FairyOut0);
    O->SetNumberField(TEXT("fairy_out1_frame"),Fairy.FairyOut1);
    O->SetNumberField(TEXT("sky_end_frame"),Fairy.Sky1);
    return O;
}
