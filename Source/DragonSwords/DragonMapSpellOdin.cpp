#include "DragonMapSpellVfx.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/LightComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "LevelSequencePlayer.h"
#include "Materials/MaterialInterface.h"
#include "NiagaraComponent.h"

namespace {
double OdinPadScale(const TArray<FVector2D>& Keys,double Frame)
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

void OdinResetLight(ULightComponentBase* C,float Value)
{
    if(auto* L=Cast<ULightComponent>(C))L->SetIntensity(Value);
    else if(auto* S=Cast<USkyLightComponent>(C))S->SetIntensity(Value);
}
}

bool UDragonMapSpellVfx::PrepareOdin(const TArray<FDragonCastTarget>& Results,const TArray<FDragonCastPass>* GroupPasses,
    const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,FIntPoint CasterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    if(!Data||Data->GetIntegerField(TEXT("spell"))!=34||!Camera.IsValid()||!CasterMesh.IsValid()||TileGround.IsEmpty())
    {
        Error=TEXT("破壞神地圖版缺少固定機位、施法者或25格地面高度");
        return false;
    }
    if(!GroupPasses||GroupPasses->Num()!=3||
       (*GroupPasses)[0].SpellId!=17||(*GroupPasses)[1].SpellId!=18||(*GroupPasses)[2].SpellId!=19)
    {
        Error=TEXT("破壞神地圖版只接受原版一次提交的17->18->19三段召喚增益回執");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* PassDefs=nullptr;
    if(!Data->TryGetArrayField(TEXT("passes"),PassDefs)||PassDefs->Num()!=3)
    {
        Error=TEXT("破壞神地圖版缺少三段共享子法術配置");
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

    // Validate all 3 passes' committed receipts & build FDragonOdinMapTimeline.
    TArray<FDragonBuffMoment> PassMoments[3];
    for(int32 P=0;P<3;++P)
    {
        const auto& PRows=(*GroupPasses)[P].Targets;
        if(PRows.Num()!=Results.Num())
        {
            Error=TEXT("破壞神三段增益回執目標數不一致");
            return false;
        }
        for(int32 I=0;I<PRows.Num();++I)
        {
            const auto& R=PRows[I];
            AActor* const* A=Actors.Find(R.Slot);
            if(!A||!*A||!R.Unit||!R.SourceReceipt||R.Slot!=Results[I].Slot)
            {
                Error=TEXT("破壞神地圖目標棋子或原版分組回執缺失");
                return false;
            }
            const int32 NumberKind=R.SourceReceipt->GetIntegerField(TEXT("number_kind"));
            if(NumberKind!=(R.bMiss?2:1)||R.HpBefore!=R.HpAfter||!R.SourceReceipt->HasField(TEXT("display_amount")))
            {
                Error=TEXT("破壞神分組回執類型不符");
                return false;
            }
            const auto Cell=R.Unit->GetObjectField(TEXT("cell"));
            const FIntPoint Tile(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
            if(FMath::Abs(Tile.X)+FMath::Abs(Tile.Y)>3)
            {
                Error=TEXT("破壞神目標超出原版25格菱形範圍");
                return false;
            }
            FVector Loc=(*A)->GetActorLocation();
            if(const float* Z=TileGround.Find(Tile))Loc.Z=*Z;
            FDragonBuffMoment M;
            M.Slot=R.Slot;
            M.Tile=Tile;
            M.Position=Loc;
            M.bMiss=R.bMiss;
            M.Pan=FMath::Clamp(FVector::DotProduct(Loc-CenterGround,CamRight2D)/200.,-.8,.8);
            PassMoments[P].Add(M);

            if(P==0)
            {
                RecipientLocations.Add(Tile,Loc);
                RecipientSlots.Add(Tile,R.Slot);
                RecipientMeshes.Add(R.Slot,(*A)->FindComponentByClass<USkeletalMeshComponent>());
            }
        }
    }

    if(!Odin.Build(MoveTemp(PassMoments[0]),MoveTemp(PassMoments[1]),MoveTemp(PassMoments[2]),CenterGround,Basis))
    {
        Error=TEXT("破壞神三段增益時序建立失敗");
        return false;
    }
    DurationFrames=Odin.TotalFrames;

    // Populate parent Targets summary for top-level Diagnostics().
    for(int32 I=0;I<Results.Num();++I)
    {
        const auto& R=Results[I];
        AActor* UnitActor=Actors.FindChecked(R.Slot);
        const auto* M0=Odin.Passes[0].Find(R.Slot);
        if(!M0){Error=TEXT("破壞神首段目標時序缺失");return false;}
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

    // Disable decal reception on all map character primitives so GS17/GS18 ground runes project onto terrain only.
    for(const auto& Pair:Actors)if(IsValid(Pair.Value))
    {
        TInlineComponentArray<UPrimitiveComponent*> Prims(Pair.Value);
        for(auto* Prim:Prims)if(Prim)
        {
            OdinBodyDecals.Add({Prim,bool(Prim->bReceivesDecals)});
            Prim->SetReceivesDecals(false);
        }
    }

    // Orient chibi caster toward cast center (or toward camera when self-centered).
    AActor* CasterActor=CasterMesh->GetOwner();
    OdinCasterTransform=CasterActor->GetActorTransform();
    bOdinCasterCaptured=true;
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

    // Spawn 25-tile area=3 diamond range pads for Pass 0 opening (M_GSM17_RangePad).
    auto* MatPad=Cast<UMaterialInterface>(FSoftObjectPath(Data->GetStringField(TEXT("pad_material"))).ResolveObject());
    auto* MeshPlane=Cast<UStaticMesh>(FSoftObjectPath(Data->GetStringField(TEXT("plane_mesh"))).ResolveObject());
    if(!MatPad||!MeshPlane)
    {
        Error=TEXT("破壞神25格範圍地面材質未完成預載");
        return false;
    }
    Materials.AddUnique(MatPad);

    FActorSpawnParameters SpawnParams;
    SpawnParams.ObjectFlags|=RF_Transient;
    SpawnParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

    int32 AreaRadius=3;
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
            FDragonOdinMapTimeline::ComputePadWindow(Dist,On,Off);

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
            OdinActors.Add(A);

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
            OdinPads.Add(MoveTemp(Pad));
        }
    }

    // Create & initialize all 3 child buff subpasses (17 Atk, 18 Def, 19 Spd) up front so PSOs warm before frame 0.
    ActiveOdinPass=-1;
    for(int32 P=0;P<3;++P)
    {
        auto* Sub=NewObject<UDragonMapSpellVfx>(GetOwner());
        Sub->bOdinSubpass=true;
        GetOwner()->AddInstanceComponent(Sub);
        Sub->RegisterComponent();
        if(!Sub->Initialize((*PassDefs)[P]->AsObject(),(*GroupPasses)[P].Targets,Actors,CasterMesh.Get(),Camera.Get(),
            Center,Caster,Basis,CenterCell,TileGround,Error,CasterCell))
        {
            Sub->DestroyComponent();
            return false;
        }
        Sub->SetOdinSubpassActive(false,Odin.PassStartLocal[P]);
        OdinPasses.Add(Sub);
    }
    return true;
}

void UDragonMapSpellVfx::SetOdinSubpassActive(bool bActive,double InitialLocalFrame)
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
        for(const auto& L:Lights)if(auto* C=L.Component.Get())
            OdinResetLight(C,L.Original);
        if(Camera.IsValid())
            Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
        return;
    }

    bStarted=true;
    bFinished=false;
    Time=InitialLocalFrame/24.;
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        if(E.bRecipientAbsent)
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

void UDragonMapSpellVfx::StopOdinSubpass()
{
    SetOdinSubpassActive(false,0.);
    bFinished=true;
    for(auto P:Players)if(P)P->Stop();
}

bool UDragonMapSpellVfx::AdvanceOdinSubpass(double LocalFrame,bool bJump,FString& Error)
{
    Time=LocalFrame/24.;
    const double SeqMax=Data->GetNumberField(TEXT("frames"))-1.000001;
    const double ClampedNative=FMath::Clamp(Buff.NativeFrame(LocalFrame),0.,SeqMax);
    const EUpdatePositionMethod Method=bJump?EUpdatePositionMethod::Jump:EUpdatePositionMethod::Play;

    if(Players.IsValidIndex(0)&&Players[0])
        Players[0]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(ClampedNative/24.),Method));
    UpdateArea(ClampedNative);

    for(auto& U:Targets)
    {
        if(!U.Actor.IsValid())
        {
            Error=TEXT("破壞神地圖法術目標提前釋放");
            return false;
        }
        if(U.Player>=0&&Players.IsValidIndex(U.Player)&&Players[U.Player])
        {
            const auto* M=Buff.Find(U.Result.Slot);
            if(!M){Error=TEXT("破壞神子段強化目標時序缺失");return false;}
            const double RecipLocal=FMath::Clamp(Buff.RecipientFrame(LocalFrame,*M,Data->GetNumberField(TEXT("prototype_hit"))),0.,SeqMax);
            Players[U.Player]->SetPlaybackPosition(FMovieSceneSequencePlaybackParams(float(RecipLocal/24.),Method));
        }
        if(LocalFrame>=U.NumberFrame&&!U.bNumberSent)
            U.bNumberSent=true;
    }

    UpdateBuff(LocalFrame);

    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        if(E.bRecipientAbsent)
        {
            E.Actor->SetActorHiddenInGame(true);
            continue;
        }
        // Prevent NS_MagicCircle_Soul in GS19 from re-looping after its first cycle fades at frame 109.
        if(Buff.Spell==19&&ClampedNative>=110.&&E.Definition->GetStringField(TEXT("label"))==TEXT("GSFX_PartyCircle"))
        {
            E.Actor->SetActorHiddenInGame(true);
            if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
                N->SetRenderingEnabled(false);
        }
    }
    return true;
}

bool UDragonMapSpellVfx::UpdateOdin(double GlobalFrame,FString& Error)
{
    // 1. Update 25-tile diamond range pads during Pass 0 opening [4 .. 52].
    for(auto& Pad:OdinPads)
    {
        AStaticMeshActor* A=Pad.Actor.Get();
        if(!IsValid(A))continue;
        if(GlobalFrame<Pad.OnFrame||GlobalFrame>Pad.OffFrame)
        {
            A->SetActorHiddenInGame(true);
            continue;
        }
        const double Sc=FMath::Max(.001,OdinPadScale(Pad.Keys,GlobalFrame));
        A->SetActorHiddenInGame(false);
        A->SetActorLocation(Pad.Location);
        A->SetActorScale3D(FVector(Sc,Sc,1.));
    }

    // 2. Switch & advance the active subpass (0: GS17 Atk, 1: GS18 Def, 2: GS19 Spd).
    double LocalFrame=0.;
    const int32 DesiredPass=Odin.ResolveActivePass(GlobalFrame,LocalFrame);
    const bool bSwitched=(DesiredPass!=ActiveOdinPass);
    if(bSwitched)
    {
        if(OdinPasses.IsValidIndex(ActiveOdinPass)&&IsValid(OdinPasses[ActiveOdinPass]))
            OdinPasses[ActiveOdinPass]->SetOdinSubpassActive(false,LocalFrame);
        ActiveOdinPass=DesiredPass;
        if(!OdinPasses.IsValidIndex(ActiveOdinPass)||!IsValid(OdinPasses[ActiveOdinPass]))
        {
            Error=TEXT("破壞神子段播放器無效");
            return false;
        }
        OdinPasses[ActiveOdinPass]->SetOdinSubpassActive(true,LocalFrame);
    }

    if(!OdinPasses[ActiveOdinPass]->AdvanceOdinSubpass(LocalFrame,bSwitched,Error))
        return false;

    for(auto& U:Targets)
        if(GlobalFrame>=U.NumberFrame&&!U.bNumberSent)
            U.bNumberSent=true;
    return true;
}

void UDragonMapSpellVfx::RestoreOdin()
{
    for(auto Sub:OdinPasses)
        if(IsValid(Sub))
            Sub->StopOdinSubpass();
    for(AActor* A:OdinActors)
        if(IsValid(A))
            A->SetActorHiddenInGame(true);
    for(const auto& Entry:OdinBodyDecals)
        if(auto* Prim=Entry.Component.Get())
            Prim->SetReceivesDecals(Entry.bReceivesDecals);
    OdinBodyDecals.Empty();
    if(bOdinCasterCaptured&&CasterMesh.IsValid()&&IsValid(CasterMesh->GetOwner()))
        CasterMesh->GetOwner()->SetActorTransform(OdinCasterTransform);
    bOdinCasterCaptured=false;
    if(Camera.IsValid())
        Camera->GetCineCameraComponent()->PostProcessSettings=OriginalPost;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::OdinDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();
    O->SetNumberField(TEXT("active_pass"),ActiveOdinPass);
    O->SetNumberField(TEXT("active_spell"),(ActiveOdinPass==0)?17:(ActiveOdinPass==1)?18:(ActiveOdinPass==2)?19:-1);
    O->SetNumberField(TEXT("total_frames"),Odin.TotalFrames);

    int32 VisiblePads=0;
    for(const auto& Pad:OdinPads)
        if(Pad.Actor.IsValid()&&!Pad.Actor->IsHidden())
            ++VisiblePads;
    O->SetNumberField(TEXT("range_pads_spawned"),OdinPads.Num());
    O->SetNumberField(TEXT("range_pads_visible"),VisiblePads);

    TArray<TSharedPtr<FJsonValue>> BoundsArr,PassDiags;
    for(int32 P=0;P<3;++P)
    {
        auto B=MakeShared<FJsonObject>();
        B->SetNumberField(TEXT("spell"),Odin.Passes[P].Spell);
        B->SetNumberField(TEXT("start_global"),Odin.PassStartGlobal[P]);
        B->SetNumberField(TEXT("end_global"),Odin.PassEndGlobal[P]);
        B->SetNumberField(TEXT("start_local"),Odin.PassStartLocal[P]);
        B->SetNumberField(TEXT("end_local"),Odin.PassEndLocal[P]);
        BoundsArr.Add(MakeShared<FJsonValueObject>(B));

        if(OdinPasses.IsValidIndex(P)&&IsValid(OdinPasses[P]))
            PassDiags.Add(MakeShared<FJsonValueObject>(OdinPasses[P]->Diagnostics()));
    }
    O->SetArrayField(TEXT("pass_windows"),BoundsArr);
    O->SetArrayField(TEXT("passes"),PassDiags);
    return O;
}
