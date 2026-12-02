#include "DragonMapSpellVfx.h"
#include "Animation/AnimSingleNodeInstance.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/LightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DragonSfx.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LevelSequencePlayer.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"
#include "NiagaraSystemInstanceController.h"

namespace {
double GargoylePadScale(const TArray<FVector2D>& Keys,double Frame)
{
    if(Keys.IsEmpty())return 0.;
    if(Frame<=Keys[0].X)return Keys[0].Y;
    for(int32 I=1;I<Keys.Num();++I)
    {
        if(Frame<=Keys[I].X)
            return FMath::Lerp(Keys[I-1].Y,Keys[I].Y,(Frame-Keys[I-1].X)/FMath::Max(1e-6,Keys[I].X-Keys[I-1].X));
    }
    return Keys.Last().Y;
}

void GargoyleResetLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}

double PositiveModPhase(USkeletalMeshComponent* Mesh,double CurPos,double InitialLocalFrame)
{
    double PlayLen=1.;
    if(Mesh)
        if(const auto* Single=Mesh->GetSingleNodeInstance())
            if(const auto* Anim=Single->GetAnimationAsset())
                PlayLen=FMath::Max(1e-3,double(Anim->GetPlayLength()));
    double Shifted=FMath::Fmod(CurPos-InitialLocalFrame/24.,PlayLen);
    if(Shifted<0.)Shifted+=PlayLen;
    return Shifted;
}
}

bool UDragonMapSpellVfx::PrepareGargoyle(const TArray<FDragonCastTarget>& Results,const TArray<FDragonCastPass>* GroupPasses,
    const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,FIntPoint CasterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=35||!Camera.IsValid()||!CasterMesh.IsValid()||TileGround.IsEmpty())
    {
        Error=TEXT("暗邪鬼地圖版缺少固定機位、施法者或13格地面高度");
        return false;
    }
    if(!GroupPasses||GroupPasses->Num()!=3||
       (*GroupPasses)[0].SpellId!=26||(*GroupPasses)[1].SpellId!=22||(*GroupPasses)[2].SpellId!=27)
    {
        Error=TEXT("暗邪鬼地圖版只接受原版一次提交的26->22->27三段召喚異常回執");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* PassDefs=nullptr;
    if(!Data->TryGetArrayField(TEXT("passes"),PassDefs)||PassDefs->Num()!=3)
    {
        Error=TEXT("暗邪鬼地圖版缺少三段共享子法術配置");
        return false;
    }

    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;
    const FVector CamLoc=Camera->GetActorLocation();
    const FVector CamRight2D=Camera->GetActorRightVector().GetSafeNormal2D();
    auto CamDir2D=[&](const FVector& P)
    {
        FVector D(CamLoc.X-P.X,CamLoc.Y-P.Y,0.);
        D=D.GetSafeNormal();
        return D.IsNearlyZero()?FVector(0.,-1.,0.):D;
    };

    FVector CenterGround=Center;
    if(const float* CenterZ=TileGround.Find(FIntPoint::ZeroValue))CenterGround.Z=*CenterZ;

    // Validate all 3 passes' committed receipts & build FDragonGargoyleMapTimeline.
    TArray<FDragonForbidMoment> PassMoments[3];
    for(int32 P=0;P<3;++P)
    {
        const auto& PRows=(*GroupPasses)[P].Targets;
        if(PRows.Num()!=Results.Num())
        {
            Error=TEXT("暗邪鬼三段異常回執目標數不一致");
            return false;
        }
        for(int32 I=0;I<PRows.Num();++I)
        {
            const auto& R=PRows[I];
            AActor* const* A=Actors.Find(R.Slot);
            if(!A||!*A||!R.Unit||!R.SourceReceipt||R.Slot!=Results[I].Slot)
            {
                Error=TEXT("暗邪鬼地圖目標棋子或原版分組回執缺失");
                return false;
            }
            const int32 NumberKind=R.SourceReceipt->GetIntegerField(TEXT("number_kind"));
            if(NumberKind!=(R.bMiss?2:1)||!R.SourceReceipt->HasField(TEXT("display_amount")))
            {
                Error=TEXT("暗邪鬼分組回執類型不符");
                return false;
            }
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
            const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
            if(FMath::Abs(Tile.X)+FMath::Abs(Tile.Y)>2)
            {
                Error=TEXT("暗邪鬼目標超出原版13格菱形範圍");
                return false;
            }
            FVector Loc=(*A)->GetActorLocation();
            if(const float* Z=TileGround.Find(Tile))Loc.Z=*Z;
            FDragonForbidMoment M;
            M.Slot=R.Slot;
            M.Tile=Tile;
            M.Position=Loc;
            M.bMiss=R.bMiss;
            M.Pan=FMath::Clamp(FVector::DotProduct(Loc-CenterGround,CamRight2D)/200.,-.8,.8);
            PassMoments[P].Add(M);

            if(P==0)
            {
                auto* UnitMesh=(*A)->FindComponentByClass<USkeletalMeshComponent>();
                RecipientLocations.Add(Tile,Loc);
                RecipientSlots.Add(Tile,R.Slot);
                RecipientMeshes.Add(R.Slot,UnitMesh);

                FDragonGargoyleUnitState State;
                State.Slot=R.Slot;
                State.Actor=*A;
                State.Mesh=UnitMesh;
                State.HomeTransform=(*A)->GetActorTransform();
                State.InitialAnimPos=UnitMesh?double(UnitMesh->GetPosition()):0.;
                State.bPauseBefore=UnitMesh?bool(UnitMesh->bPauseAnims):false;
                State.FinalHpAfter=(*GroupPasses)[2].Targets[I].HpAfter;
                GargoyleUnitStates.Add(State);
            }
        }
    }

    if(!Gargoyle.Build(MoveTemp(PassMoments[0]),MoveTemp(PassMoments[1]),MoveTemp(PassMoments[2]),CenterGround))
    {
        Error=TEXT("暗邪鬼三段異常時序建立失敗");
        return false;
    }
    DurationFrames=Gargoyle.TotalFrames;

    // Populate parent Targets summary for top-level Diagnostics().
    for(int32 I=0;I<Results.Num();++I)
    {
        const auto& R=Results[I];
        AActor* UnitActor=Actors.FindChecked(R.Slot);
        const auto* M0=Gargoyle.Passes[0].Find(R.Slot);
        if(!M0){Error=TEXT("暗邪鬼首段目標時序缺失");return false;}
        FDragonMapSpellUnit U;
        U.Result=R;
        U.Actor=UnitActor;
        U.HomeTransform=UnitActor->GetActorTransform();
        U.Home=U.HomeTransform.GetLocation();
        U.Ground=M0->Position;
        U.Tile=M0->Tile;
        U.HitFrame=M0->Hit;
        U.NumberFrame=M0->Hit+2.;
        U.NumberStaggerZ=30.*double(FMath::Abs(M0->Tile.X)%2);
        U.DisplayAmount=int64(R.SourceReceipt->GetNumberField(TEXT("display_amount")));
        Targets.Add(U);
    }

    // Disable decal reception on all map character primitives so ground magic circles stay on terrain.
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))
    {
        TInlineComponentArray<UPrimitiveComponent*> Prims(Pair.Value);
        for(auto* Prim:Prims)if(Prim)
        {
            GargoyleBodyDecals.Add({Prim,bool(Prim->bReceivesDecals)});
            Prim->SetReceivesDecals(false);
        }
    }

    // Orient chibi caster toward cast center (or toward camera when self-centered).
    AActor* CasterActor=CasterMesh->GetOwner();
    GargoyleCasterTransform=CasterActor->GetActorTransform();
    bGargoyleCasterCaptured=true;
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

    // Spawn 13-tile area=2 diamond range pads for Pass 0 opening (M_GSM26_RangePad).
    auto* MatPad=Cast<UMaterialInterface>(FSoftObjectPath(Data->GetStringField(TEXT("pad_material"))).ResolveObject());
    auto* MeshPlane=Cast<UStaticMesh>(FSoftObjectPath(Data->GetStringField(TEXT("plane_mesh"))).ResolveObject());
    if(!MatPad||!MeshPlane)
    {
        Error=TEXT("暗邪鬼13格範圍地面材質未完成預載");
        return false;
    }
    Materials.AddUnique(MatPad);

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags|=RF_Transient;
    SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    int32 AreaRadius=2;
    Data->TryGetNumberField(TEXT("area"),AreaRadius);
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
            double On=0.,Off=0.;
            FDragonGargoyleMapTimeline::ComputePadWindow(Dist,On,Off);

            auto* A=GetWorld()->SpawnActor<AStaticMeshActor>(FVector(0,0,-5000),FRotator::ZeroRotator,SpawnParams);
            auto* C=A->GetStaticMeshComponent();
            C->SetMobility(EComponentMobility::Movable);
            C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
            C->SetStaticMesh(MeshPlane);
            C->SetMaterial(0,MatPad);
            C->SetCastShadow(false);
            C->SetReceivesDecals(false);
            C->TranslucencySortPriority=2;
            C->PrecachePSOs();
            A->SetActorHiddenInGame(true);
            GargoyleActors.Add(A);

            FDragonBlazePad Pad;
            Pad.Actor=A;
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
            A->SetActorLocationAndRotation(Pad.Location,FRotator::ZeroRotator);
            GargoylePads.Add(MoveTemp(Pad));
        }
    }

    // Create & initialize all 3 child hostile-status subpasses (26 Poison, 22 Forbid, 27 Paralysis) up front.
    // Restore clean HomeTransform & bPauseBefore after each subpass Initialize so Forbid(0)/Paralysis(0) cannot contaminate subsequent passes.
    ActiveGargoylePass=-1;
    for(int32 P=0;P<3;++P)
    {
        auto* Sub=NewObject<UDragonMapSpellVfx>(GetOwner());
        Sub->bGargoyleSubpass=true;
        Sub->bGargoyleFinalPass=(P==2);
        GetOwner()->AddInstanceComponent(Sub);
        Sub->RegisterComponent();
        if(!Sub->Initialize((*PassDefs)[P]->AsObject(),(*GroupPasses)[P].Targets,Actors,CasterMesh.Get(),Camera.Get(),
            Center,Caster,Basis,CenterCell,TileGround,Error,CasterCell))
        {
            Sub->DestroyComponent();
            return false;
        }
        for(auto& U:Sub->Targets)
        {
            if(const auto* St=GargoyleUnitStates.FindByPredicate([&](const auto& S){return S.Slot==U.Result.Slot;}))
            {
                U.ForbidVisual.bPauseBefore=St->bPauseBefore;
                U.ParalysisVisual.bPauseBefore=St->bPauseBefore;
            }
        }
        for(const auto& St:GargoyleUnitStates)
        {
            if(St.Actor.IsValid())St.Actor->SetActorTransform(St.HomeTransform);
            if(auto* M=St.Mesh.Get())
            {
                M->bPauseAnims=St.bPauseBefore;
                if(auto* Single=M->GetSingleNodeInstance())
                {
                    Single->SetPosition(float(St.InitialAnimPos),false);
                    M->TickAnimation(0.f,false);
                    M->RefreshBoneTransforms();
                }
            }
        }
        Sub->SetGargoyleSubpassActive(false,Gargoyle.PassStartLocal[P]);
        GargoylePasses.Add(Sub);
    }
    return true;
}

void UDragonMapSpellVfx::SetGargoyleSubpassActive(bool bActive,double InitialLocalFrame)
{
    if(!bActive)
    {
        bStarted=false;
        for(auto P:Players)if(P)P->Pause();
        for(auto& E:Effects)if(E.Actor.IsValid())
        {
            E.Actor->SetActorHiddenInGame(true);
            if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
                N->SetRenderingEnabled(false);
        }
        for(auto& U:Targets)
            if(U.Actor.IsValid())
                U.Actor->SetActorTransform(U.HomeTransform);
        for(const auto& L:Lights)if(auto* C=L.Component.Get())
            GargoyleResetLight(C,L.Original);
        if(Camera.IsValid())
            Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
        return;
    }

    bStarted=true;
    bFinished=false;
    Time=InitialLocalFrame/24.;
    for(auto& U:Targets)
    {
        if(U.Actor.IsValid())
            U.Actor->SetActorTransform(U.HomeTransform);
        if(auto* M=RecipientMeshes.FindRef(U.Result.Slot).Get())
        {
            if(bPoison)
            {
                M->bPauseAnims=false;
            }
            else if(bParalysis)
            {
                U.ParalysisVisual.Phase=PositiveModPhase(M,double(M->GetPosition()),InitialLocalFrame);
            }
            else if(bForbid)
            {
                U.ForbidVisual.Phase=PositiveModPhase(M,double(M->GetPosition()),InitialLocalFrame);
            }
        }
    }

    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        if(E.bRecipientAbsent||E.bHiddenForMiss)
        {
            E.Actor->SetActorHiddenInGame(true);
            TInlineComponentArray<USceneComponent*> Comps(E.Actor.Get());
            for(auto* C:Comps)C->SetVisibility(false,true);
        }
        else
        {
            E.Actor->SetActorHiddenInGame(false);
            if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
                N->SetRenderingEnabled(true);
        }
    }
}

void UDragonMapSpellVfx::StopGargoyleSubpass()
{
    SetGargoyleSubpassActive(false,0.);
    bFinished=true;
    for(auto P:Players)if(P)P->Stop();
}

bool UDragonMapSpellVfx::AdvanceGargoyleSubpass(double LocalFrame,double PassEndLocal,bool bJump,FString& Error)
{
    Time=LocalFrame/24.;
    const double SeqMax=Data->GetNumberField(TEXT("frames"))-1.01;
    const double ClampedNative=FMath::Clamp(Forbid.NativeFrame(LocalFrame),0.,SeqMax);
    const EUpdatePositionMethod Method=bJump?EUpdatePositionMethod::Jump:EUpdatePositionMethod::Play;

    if(Players.IsValidIndex(0)&&Players[0])
        Players[0]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(ClampedNative/24.),Method));
    UpdateArea(ClampedNative);

    auto* Sfx=GetWorld()&&GetWorld()->GetGameInstance()?GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>():nullptr;
    for(auto& U:Targets)
    {
        if(!U.Actor.IsValid())
        {
            Error=TEXT("暗邪鬼地圖法術目標提前釋放");
            return false;
        }
        if(U.Player>=0&&Players.IsValidIndex(U.Player)&&Players[U.Player])
        {
            const double ProtoHit=Data->GetObjectField(U.Result.bMiss?TEXT("recipient_miss"):TEXT("recipient"))->GetObjectField(TEXT("hostile_status"))->GetNumberField(TEXT("prototype_hit"));
            const double ForbidLocal=FMath::Clamp(LocalFrame-U.HitFrame+ProtoHit,0.,SeqMax);
            Players[U.Player]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(ForbidLocal/24.),Method));
        }
        if(LocalFrame>=U.NumberFrame&&!U.bNumberSent)
        {
            U.bNumberSent=true;
            if(!U.Result.bMiss&&U.Result.HpBefore!=U.Result.HpAfter&&Sfx)
                Sfx->PlayUI(TEXT("num_dmg"));
        }
        // FD2.EXE defers death sweep across all 3 passes (26->22->27). Only hide lethal proxies in Pass 2.
        if(bGargoyleFinalPass&&U.Result.HpAfter<=0&&(LocalFrame-U.HitFrame)>=43.)
            U.Actor->SetActorHiddenInGame(true);
    }

    if(bPoison)UpdatePoison(LocalFrame);
    else if(bParalysis)UpdateParalysis(LocalFrame);
    else UpdateForbid(LocalFrame);

    const double StopEmitPois=PassEndLocal-55.; // 95.0 for 4 targets (GSM_POIS_END=95)
    const double StopEmitBand=PassEndLocal-41.; // 115.0 for 4 targets (GSM_BAND_END=115)
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        if(E.bRecipientAbsent||E.bHiddenForMiss)
        {
            E.Actor->SetActorHiddenInGame(true);
            continue;
        }
        if(bPoison&&LocalFrame>=StopEmitPois)
        {
            FString Role;
            if(E.Definition->TryGetStringField(TEXT("poison_role"),Role)&&Role==TEXT("GSFX_Pois_Tox00"))
            {
                if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
                    if(auto Inst=N->GetSystemInstanceController();Inst.IsValid()&&Inst->IsValid())
                        Inst->SetRequestedExecutionState_Deferred(ENiagaraExecutionState::Inactive);
            }
        }
        else if(!bPoison&&!bParalysis&&LocalFrame>=StopEmitBand)
        {
            FString Role;
            if(E.Definition->TryGetStringField(TEXT("hostile_status_role"),Role)&&(Role.Contains(TEXT("Band"))||Role.Contains(TEXT("Wind"))))
            {
                if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
                    if(auto Inst=N->GetSystemInstanceController();Inst.IsValid()&&Inst->IsValid())
                        Inst->SetRequestedExecutionState_Deferred(ENiagaraExecutionState::Inactive);
            }
        }
    }
    return true;
}

bool UDragonMapSpellVfx::UpdateGargoyle(double GlobalFrame,FString& Error)
{
    // 1. Update 13-tile diamond range pads during Pass 0 [6 .. 83].
    for(auto& Pad:GargoylePads)
    {
        AStaticMeshActor* A=Pad.Actor.Get();
        if(!IsValid(A))continue;
        if(GlobalFrame<Pad.OnFrame||GlobalFrame>Pad.OffFrame)
        {
            A->SetActorHiddenInGame(true);
            continue;
        }
        const double Sc=FMath::Max(.001,GargoylePadScale(Pad.Keys,GlobalFrame));
        A->SetActorHiddenInGame(false);
        A->SetActorLocation(Pad.Location);
        A->SetActorScale3D(FVector(Sc,Sc,1.));
    }

    // 2. Switch & advance the active subpass (0: GS26 Poison, 1: GS22 Forbid, 2: GS27 Paralysis).
    double LocalFrame=0.;
    const int32 DesiredPass=Gargoyle.ResolveActivePass(GlobalFrame,LocalFrame);
    const bool bSwitched=(DesiredPass!=ActiveGargoylePass);
    if(bSwitched)
    {
        if(GargoylePasses.IsValidIndex(ActiveGargoylePass)&&IsValid(GargoylePasses[ActiveGargoylePass]))
            GargoylePasses[ActiveGargoylePass]->SetGargoyleSubpassActive(false,LocalFrame);
        ActiveGargoylePass=DesiredPass;
        if(!GargoylePasses.IsValidIndex(ActiveGargoylePass)||!IsValid(GargoylePasses[ActiveGargoylePass]))
        {
            Error=TEXT("暗邪鬼子段播放器無效");
            return false;
        }
        GargoylePasses[ActiveGargoylePass]->SetGargoyleSubpassActive(true,LocalFrame);
    }

    if(!GargoylePasses[ActiveGargoylePass]->AdvanceGargoyleSubpass(LocalFrame,Gargoyle.PassEndLocal[ActiveGargoylePass],bSwitched,Error))
        return false;

    for(auto& U:Targets)
        if(GlobalFrame>=U.NumberFrame&&!U.bNumberSent)
            U.bNumberSent=true;
    return true;
}

void UDragonMapSpellVfx::RestoreGargoyle()
{
    for(auto Sub:GargoylePasses)
        if(IsValid(Sub))
            Sub->StopGargoyleSubpass();
    for(AActor* A:GargoyleActors)
        if(IsValid(A))
            A->SetActorHiddenInGame(true);
    for(const auto& St:GargoyleUnitStates)
    {
        if(St.Actor.IsValid())
        {
            St.Actor->SetActorTransform(St.HomeTransform);
            if(St.FinalHpAfter<=0)
                St.Actor->SetActorHiddenInGame(true);
        }
        if(auto* M=St.Mesh.Get())
            M->bPauseAnims=St.bPauseBefore;
    }
    for(const auto& Entry:GargoyleBodyDecals)
        if(auto* Prim=Entry.Component.Get())
            Prim->SetReceivesDecals(Entry.bReceivesDecals);
    GargoyleBodyDecals.Empty();
    if(bGargoyleCasterCaptured&&CasterMesh.IsValid()&&IsValid(CasterMesh->GetOwner()))
        CasterMesh->GetOwner()->SetActorTransform(GargoyleCasterTransform);
    bGargoyleCasterCaptured=false;
    if(Camera.IsValid())
        Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::GargoyleDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("active_pass"),ActiveGargoylePass);
    O->SetNumberField(TEXT("active_spell"),(ActiveGargoylePass==0)?26:(ActiveGargoylePass==1)?22:(ActiveGargoylePass==2)?27:-1);
    O->SetNumberField(TEXT("total_frames"),Gargoyle.TotalFrames);

    int32 VisiblePads=0;
    for(const auto& Pad:GargoylePads)
        if(Pad.Actor.IsValid()&&!Pad.Actor->IsHidden())
            ++VisiblePads;
    O->SetNumberField(TEXT("range_pads_spawned"),GargoylePads.Num());
    O->SetNumberField(TEXT("range_pads_visible"),VisiblePads);

    TArray<TSharedPtr<FJsonValue>> BoundsArr,PassDiags;
    for(int32 P=0;P<3;++P)
    {
        auto B=MakeShared<FJsonObject>();
        B->SetNumberField(TEXT("spell"),Gargoyle.Passes[P].Spell);
        B->SetNumberField(TEXT("start_global"),Gargoyle.PassStartGlobal[P]);
        B->SetNumberField(TEXT("end_global"),Gargoyle.PassEndGlobal[P]);
        B->SetNumberField(TEXT("start_local"),Gargoyle.PassStartLocal[P]);
        B->SetNumberField(TEXT("end_local"),Gargoyle.PassEndLocal[P]);
        BoundsArr.Add(MakeShared<FJsonValueObject>(B));

        if(GargoylePasses.IsValidIndex(P)&&IsValid(GargoylePasses[P]))
            PassDiags.Add(MakeShared<FJsonValueObject>(GargoylePasses[P]->Diagnostics()));
    }
    O->SetArrayField(TEXT("pass_windows"),BoundsArr);
    O->SetArrayField(TEXT("passes"),PassDiags);
    return O;
}
