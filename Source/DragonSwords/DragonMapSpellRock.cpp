#include "DragonMapSpellVfx.h"
#include "DragonSfx.h"
#include "NiagaraComponent.h"
#include "StormSpellGeometry.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/LightComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace {
TSharedRef<FJsonObject> NativeCurve(const TArray<TSharedPtr<FJsonValue>>& Points)
{
    auto C=MakeShared<FJsonObject>();C->SetNumberField(TEXT("tick_rate"),24000);TArray<TSharedPtr<FJsonValue>> Keys;
    for(const auto& V:Points)
    {
        const auto& P=V->AsArray();auto K=MakeShared<FJsonObject>();K->SetNumberField(TEXT("tick"),P[0]->AsNumber()*1000);K->SetNumberField(TEXT("value"),float(P[1]->AsNumber()));
        for(const TCHAR* Name:{TEXT("interp"),TEXT("tangent_mode"),TEXT("arrive"),TEXT("leave"),TEXT("weight_mode"),TEXT("arrive_weight"),TEXT("leave_weight")})K->SetNumberField(Name,0);
        Keys.Add(MakeShared<FJsonValueObject>(K));
    }
    C->SetArrayField(TEXT("keys"),Keys);return C;
}
TSharedPtr<FJsonValue> Point(double Frame,double Value)
{return MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueNumber>(Frame),MakeShared<FJsonValueNumber>(Value)});}
int32 EvenRound(double X)
{const int32 L=FMath::FloorToInt(X);const double T=X-L;return T<.5?L:T>.5?L+1:L+(FMath::Abs(L)%2);}
}

bool UDragonMapSpellVfx::PrepareRockInputs(const TArray<FDragonCastTarget>& Results,const TMap<int32,AActor*>& Actors,FIntPoint CenterCell,const TMap<FIntPoint,float>& TileGround,FString& Error)
{
    const int32 Spell=Data->GetIntegerField(TEXT("spell"));
    if((Spell!=10&&Spell!=11&&Spell!=12)||!Camera.IsValid()||TileGround.IsEmpty())
    {Error=TEXT("碎岩術缺少實際地圖、固定機位或高度資料");return false;}
    OriginalPost=Camera->GetCineCameraComponent()->PostProcessSettings;RockTileGround=TileGround;TArray<FDragonRockMoment> Rows;
    if(Spell==11||Spell==12)for(const auto& Pair:Actors)if(IsValid(Pair.Value))QuakeOccupied.Add(Basis.UnrotateVector(Pair.Value->GetActorLocation()-Center));
    for(const auto& R:Results)
    {
        AActor* const* A=Actors.Find(R.Slot);double Slot=-1,Kind=-1,Amount=0,Before=0,After=0;bool Complete=false,Miss=false;
        if(!A||!*A||!R.Unit||!R.SourceReceipt||
           !R.SourceReceipt->TryGetNumberField(TEXT("target"),Slot)||Slot!=R.Slot||
           !R.SourceReceipt->TryGetBoolField(TEXT("complete"),Complete)||!Complete||
           !R.SourceReceipt->TryGetBoolField(TEXT("miss"),Miss)||Miss!=R.bMiss||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_before"),Before)||Before!=R.HpBefore||
           !R.SourceReceipt->TryGetNumberField(TEXT("hp_after"),After)||After!=R.HpAfter||
           !R.SourceReceipt->TryGetNumberField(TEXT("number_kind"),Kind)||Kind!=(R.bMiss?2:1)||
           !R.SourceReceipt->TryGetNumberField(TEXT("display_amount"),Amount)||!FMath::IsFinite(Amount))
        {Error=TEXT("碎岩術只接受原版一次提交的場地傷害或MISS回執");return false;}
        const auto Cell=R.Unit->GetObjectField(TEXT("cell"));FDragonRockMoment M;M.Slot=R.Slot;M.bMiss=R.bMiss;
        M.Tile=FIntPoint(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
        auto* Mesh=(*A)->FindComponentByClass<USkeletalMeshComponent>();const float* Z=TileGround.Find(M.Tile);
        if(!Mesh||!Z){Error=TEXT("碎岩術目標棋子或地面高度未就緒");return false;}
        M.Position=(*A)->GetActorLocation();M.Position.Z=*Z;
        M.Pan=FMath::Clamp(FVector::DotProduct(M.Position-Center,Camera->GetActorRightVector().GetSafeNormal2D())/500.,-.8,.8);
        Rows.Add(M);RecipientMeshes.Add(R.Slot,Mesh);RecipientLocations.Add(M.Tile,M.Position);RecipientSlots.Add(M.Tile,R.Slot);
    }
    if(!Rock.Build(MoveTemp(Rows),Spell)){Error=TEXT("碎岩術原版完整目標列表無效");return false;}
    DurationFrames=Rock.Frames;Data=MakeShared<FJsonObject>(*Data);
    RockControls=Data->GetObjectField(TEXT("rock_controls"))->GetObjectField(FString::FromInt(Rock.Recipients.Num()));
    if(RockControls->GetNumberField(TEXT("frames"))!=Rock.Frames||RockControls->GetNumberField(TEXT("last"))!=Rock.Last)
    {Error=TEXT("碎岩術原生人數時序不一致");return false;}
    auto Curves=MakeShared<FJsonObject>(*Data->GetObjectField(TEXT("native_material_curves")));
    Curves->SetObjectField(*FString::Printf(TEXT("GSM%dGlow"),Spell),NativeCurve(RockControls->GetArrayField(TEXT("glow"))));
    Curves->SetObjectField(*FString::Printf(TEXT("GSM%dRockHot"),Spell),NativeCurve(RockControls->GetArrayField(TEXT("hot"))));
    if(Spell==11||Spell==12)
    {
        Curves->SetObjectField(*FString::Printf(TEXT("GSM%dT"),Spell),NativeCurve(RockControls->GetArrayField(TEXT("ring_time"))));
        Curves->SetObjectField(*FString::Printf(TEXT("GSM%dRing"),Spell),NativeCurve(RockControls->GetArrayField(TEXT("ring"))));
        Curves->SetObjectField(*FString::Printf(TEXT("GSM%dSpikeHot"),Spell),NativeCurve(RockControls->GetArrayField(TEXT("spike_hot"))));
    }
    if(Spell==12&&!PrepareFissureInputs(Curves,Error))return false;
    Curves->SetObjectField(TEXT("EffectSeconds"),NativeCurve({Point(0,0),Point(Rock.Frames,Rock.Frames/24.)}));
    TArray<TSharedPtr<FJsonValue>> Flash;
    for(int32 F=0;F<Rock.Frames;++F)
    {
        double Value=0;
        for(const auto& M:Rock.Recipients)if(!M.bMiss)
        {
            const double T=F-M.Hit;
            Value=FMath::Max(Value,T< -1?0:T<0?.45*(T+1):T<2?.45-.15*T:T<4?.15*(4-T)/2:0.);
        }
        Flash.Add(Point(F,Value));
    }
    Curves->SetObjectField(TEXT("Flash"),NativeCurve(Flash));Data->SetObjectField(TEXT("native_material_curves"),Curves);
    for(const auto& M:Rock.Recipients)
    {
        FVector Local=Basis.UnrotateVector(M.Position-Center)+(M.bMiss?DragonRock::MissOffset(M.Tile):FVector::ZeroVector);
        Local.Z=RockGroundZ(Local);RockBursts.Add(M.Slot,Center+Basis.RotateVector(Local));
    }
    return true;
}

double UDragonMapSpellVfx::RockGroundZ(const FVector& Local)
{
    // Same20cm query cache as the accepted source; query current collision,
    // then fall back to the exact tactical cell-height data when unavailable.
    const FIntPoint Key(EvenRound(Local.X/20),EvenRound(Local.Y/20));if(const double* Z=RockGroundCache.Find(Key))return *Z;
    FCollisionQueryParams Query(SCENE_QUERY_STAT(FD2RockGround),true);Query.AddIgnoredActor(GetOwner());
    if(CasterMesh.IsValid())Query.AddIgnoredActor(CasterMesh->GetOwner());
    for(const auto& P:RecipientMeshes)if(P.Value.IsValid())Query.AddIgnoredActor(P.Value->GetOwner());
    for(const auto& E:Effects)if(E.Actor.IsValid())Query.AddIgnoredActor(E.Actor.Get());
    double Best=DBL_MAX,CellHeight=Center.Z;
    for(const auto& P:RockTileGround){const double D=FMath::Square(Local.X-P.Key.X*100.)+FMath::Square(Local.Y-P.Key.Y*100.);if(D<Best){Best=D;CellHeight=P.Value;}}
    // CC ground_z traces200..-300 and accepts only-80..80 around the
    // authored ground plane. Translate that exact window to this map cell;
    // tall roofs/trees must not become the recipient's ground or rock floor.
    const double GroundShift=CellHeight-Data->GetArrayField(TEXT("source_center"))[2]->AsNumber();
    const FVector At=Center+Basis.RotateVector(Local);TArray<FHitResult> Hits;
    GetWorld()->LineTraceMultiByObjectType(Hits,FVector(At.X,At.Y,GroundShift+200),FVector(At.X,At.Y,GroundShift-300),FCollisionObjectQueryParams(ECC_WorldStatic),Query);
    double Height=-DBL_MAX;
    for(const auto& H:Hits)if(H.bBlockingHit&&H.ImpactNormal.Z>.3&&H.ImpactPoint.Z>=GroundShift-80&&H.ImpactPoint.Z<=GroundShift+80)Height=FMath::Max(Height,H.ImpactPoint.Z);
    if(Height>-DBL_MAX)++RockGroundHits;
    else
    {
        Height=CellHeight;++RockGroundFallbacks;
    }
    const double Z=Height-Center.Z;RockGroundCache.Add(Key,Z);RockGroundMin=FMath::Min(RockGroundMin,Z);RockGroundMax=FMath::Max(RockGroundMax,Z);return Z;
}

bool UDragonMapSpellVfx::PrepareRockEffects(FString& Error)
{
    if(Rock.SpellId==11||Rock.SpellId==12)return PrepareQuakeEffects(Error);
    const auto Bank=Data->GetObjectField(TEXT("rock_visual_bank"));const auto& Seeds=Bank->GetArrayField(TEXT("recipients"));
    const FVector LocalCamera=Basis.UnrotateVector(Camera->GetActorLocation()-Center);const int32 End=Rock.Frames-1;
    const auto Ground=[&](const FVector& P){return RockGroundZ(P);};
    for(auto& U:Targets)
    {
        const auto* M=Rock.Find(U.Result.Slot);const auto Seed=Seeds[M->Ordinal]->AsObject();
        auto Add=[&](double Frame,FVector P){U.RockBodySamples.Add({Frame,P,FVector::ZeroVector,FVector::OneVector});};
        Add(0,FVector::ZeroVector);
        if(U.Result.bMiss)
        {
            const FVector Away=Basis.UnrotateVector(U.Home-RockBursts[U.Result.Slot]).GetSafeNormal2D();
            Add(M->Hit-1,FVector::ZeroVector);Add(M->Hit+2,Away*14);Add(M->Hit+8,FVector::ZeroVector);
        }
        else
        {
            const auto& Quake=Seed->GetArrayField(Rock.Recipients.Num()<=3?TEXT("quake_small"):TEXT("quake"));
            for(int32 F=28,I=0;F<M->Hit;F+=2,++I)Add(F,DragonStorm::V(Quake[I]->AsArray()));
            FVector Away=Basis.UnrotateVector(U.Home-Center).GetSafeNormal2D();if(Away.IsNearlyZero())Away=Basis.UnrotateVector(U.Home-Caster).GetSafeNormal2D();
            Add(M->Hit,FVector::ZeroVector);Add(M->Hit+1,Away*14+FVector(0,0,6));Add(M->Hit+3,Away*-4.2);Add(M->Hit+6,FVector::ZeroVector);
        }
        Add(End,FVector::ZeroVector);
    }
    for(auto& E:Effects)
    {
        auto* Actor=E.Actor.Get();if(!Actor){Error=TEXT("碎岩術原生效果實例遺失");return false;}
        const TSharedPtr<FJsonObject>* Recipient=nullptr;const TSharedPtr<FJsonObject>* Ring=nullptr;int32 FloatIndex=-1;
        if(E.Definition->TryGetObjectField(TEXT("rock_ring"),Ring))
        {
            const int32 R=(*Ring)->GetIntegerField(TEXT("ring")),Index=(*Ring)->GetIntegerField(TEXT("index"));TSharedPtr<FJsonObject> Seed;
            for(const auto& V:Bank->GetArrayField(TEXT("rings")))if(V->AsObject()->GetIntegerField(TEXT("ring"))==R&&V->AsObject()->GetIntegerField(TEXT("index"))==Index)Seed=V->AsObject();
            if(!Seed){Error=TEXT("碎岩術原生裂紋環位置缺失");return false;}
            const auto& XY=Seed->GetArrayField(TEXT("offset"));FVector P(XY[0]->AsNumber(),XY[1]->AsNumber(),0);P.Z=Ground(P);
            E.bRockGroundSkipped=FMath::Abs(P.Z)>25;P.Z+=2;
            E.Origin=Center+Basis.RotateVector(P-DragonStorm::V(E.Definition->GetObjectField(TEXT("native_transform")),TEXT("location")));
            E.Anchor->SetWorldTransform(FTransform(Basis,E.Origin));
        }
        else if(E.Definition->TryGetNumberField(TEXT("rock_float"),FloatIndex))
        {
            auto* Mesh=Actor->FindComponentByClass<UStaticMeshComponent>();
            if(!Mesh||!Mesh->GetStaticMesh()){Error=TEXT("碎岩術共用浮石網格遺失");return false;}
            E.RockSamples=DragonRock::Float(Bank->GetArrayField(TEXT("floats"))[FloatIndex]->AsObject(),End,Mesh->GetStaticMesh()->GetBounds().BoxExtent.GetMax(),Ground);
        }
        else if(E.Definition->TryGetObjectField(TEXT("rock_recipient"),Recipient))
        {
            const auto* M=Rock.Find(E.RecipientSlot);if(!M){Error=TEXT("碎岩術效果引用未提交目標");return false;}
            const auto Seed=Seeds[M->Ordinal]->AsObject();const FString Kind=(*Recipient)->GetStringField(TEXT("kind"));const int32 Index=(*Recipient)->GetIntegerField(TEXT("index"));
            const FVector Burst=Basis.UnrotateVector(RockBursts[E.RecipientSlot]-Center);
            if(Kind==TEXT("Rock"))
            {
                auto* Mesh=Actor->FindComponentByClass<UStaticMeshComponent>();
                if(!Mesh||!Mesh->GetStaticMesh()){Error=TEXT("碎岩術共用岩石網格遺失");return false;}
                E.RockSamples=DragonRock::Rock(Seed->GetArrayField(TEXT("rocks"))[Index]->AsObject(),Burst,M->Hit,End,Mesh->GetStaticMesh()->GetBounds().BoxExtent.GetMax(),Ground);
            }
            else if(Kind==TEXT("Ember"))E.RockSamples=DragonRock::Ember(Seed->GetArrayField(TEXT("embers"))[Index]->AsObject(),Burst,M->Hit,LocalCamera,Ground);
            else if(Kind==TEXT("EDust"))
            {
                // Native Niagara transform has no sequence rotation keys.
                auto Pose=Actor->GetRootComponent()->GetRelativeTransform();Pose.SetRotation(FRotator(0,float(Seed->GetNumberField(TEXT("dust_yaw"))),0).Quaternion());Actor->GetRootComponent()->SetRelativeTransform(Pose);
            }
        }
    }
    UpdateRock(0);return true;
}
FVector UDragonMapSpellVfx::RockReaction(const FDragonMapSpellUnit& U,double Frame)const
{return U.RockBodySamples.IsEmpty()?FVector::ZeroVector:Basis.RotateVector(DragonRock::Sample(U.RockBodySamples,Frame).GetLocation());}
void UDragonMapSpellVfx::UpdateRock(double Frame)
{
    const FTransform World(Basis,Center);
    for(auto& E:Effects)if(E.Actor.IsValid())
    {
        if(E.bRockGroundSkipped){TInlineComponentArray<USceneComponent*> C(E.Actor.Get());for(auto* P:C)P->SetVisibility(false,true);continue;}
        if(!E.RockSamples.IsEmpty()&&E.Anchor.IsValid())
        {
            const FTransform Native=E.Actor->GetRootComponent()->GetRelativeTransform();
            DragonStorm::ApplyParent(E.Anchor.Get(),Native,DragonRock::Sample(E.RockSamples,Frame)*World);
        }
        if(E.Definition->GetStringField(TEXT("label"))==TEXT("GSFX_LightSky"))
            if(auto* Light=E.Actor->FindComponentByClass<ULightComponent>())Light->SetIntensity(DragonStorm::Curve(RockControls->GetArrayField(TEXT("light")),Frame));
        for(const auto& B:E.NativeMaterialBindings)MaterialClock.Apply(B,Frame);
    }
    if(Rock.SpellId==11||Rock.SpellId==12)UpdateQuakeParticles(Frame);
    if(Camera.IsValid())
    {auto& P=Camera->GetCineCameraComponent()->PostProcessSettings;P.bOverride_BloomIntensity=true;P.BloomIntensity=DragonStorm::Curve(RockControls->GetArrayField(TEXT("bloom")),Frame);}
    for(auto& U:Targets)if(auto* Mesh=RecipientMeshes.FindRef(U.Result.Slot).Get())
    {
        if(U.Result.bMiss)Mesh->SetOverlayMaterial(U.OriginalLightningOverlay.Get());
        else if(auto* MID=U.LightningBody.Material.Get()){MaterialClock.Apply(U.LightningBody,Frame);Mesh->SetOverlayMaterial(MID);}
    }
}
bool UDragonMapSpellVfx::ConfigureRockViews(const TArray<TArray<int32>>& Pages,FString& Error)
{
    if(!bRock||Pages.IsEmpty()){Error=TEXT("碎岩術固定機位列表缺失");return false;}
    TSet<int32> Slots;
    for(const auto& Page:Pages)
    {
        if(Page.IsEmpty()){Error=TEXT("碎岩術不可建立空取景");return false;}
        for(int32 Slot:Page)
        {if(Slots.Contains(Slot)||!Rock.Find(Slot)){Error=TEXT("碎岩術取景目標重複或未提交");return false;}Slots.Add(Slot);}
    }
    if(Slots.Num()!=Rock.Recipients.Num()){Error=TEXT("碎岩術取景遺漏原版目標");return false;}
    RockPages=Pages;bRockViewsComplete=Pages.Num()==1;
    for(const auto& R:Rock.Recipients)RockViewHoldFrame=FMath::Max(RockViewHoldFrame,R.Number+5.);
    return true;
}

double UDragonMapSpellVfx::RockViewDelta(double Seconds)
{
    if(bRockViewsComplete||RockPages.Num()<=1)return Seconds;
    if(Time*24<RockViewHoldFrame-1.e-6)return FMath::Min(Seconds,RockViewHoldFrame/24.-Time);
    // Hold one visual/sound timeline while the fixed-angle map pans through
    // existing result numerals. No sequence or cue is started a second time.
    auto* Sfx=GetWorld()->GetGameInstance()->GetSubsystem<UDragonSfx>();
    Sfx->SetPresentationPaused(TEXT("map/spell"),true);bRockViewHolding=true;
    if(bRockViewReady)RockViewDwell+=FMath::Min(Seconds,.05);
    if(RockViewDwell>=.55)
    {
        RockViewDwell=0;
        if(RockPageIndex+1<RockPages.Num())++RockPageIndex;
        else {bRockViewsComplete=true;bRockViewHolding=false;Sfx->SetPresentationPaused(TEXT("map/spell"),false);}
    }
    return 0.;
}

TSharedRef<FJsonObject> UDragonMapSpellVfx::RockDiagnostics()const
{
    auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("recipients"),Rock.Recipients.Num());D->SetNumberField(TEXT("last"),Rock.Last);
    D->SetNumberField(TEXT("ground_physical_hits"),RockGroundHits);D->SetNumberField(TEXT("ground_cell_fallbacks"),RockGroundFallbacks);D->SetNumberField(TEXT("ground_height_min"),RockGroundMin);D->SetNumberField(TEXT("ground_height_max"),RockGroundMax);
    TArray<TSharedPtr<FJsonValue>> Pages;for(const auto& Page:RockPages)
    {TArray<TSharedPtr<FJsonValue>> Slots;for(int32 Slot:Page)Slots.Add(MakeShared<FJsonValueNumber>(Slot));Pages.Add(MakeShared<FJsonValueArray>(Slots));}
    D->SetArrayField(TEXT("camera_pages"),Pages);D->SetNumberField(TEXT("camera_page"),RockPageIndex);D->SetNumberField(TEXT("view_dwell"),RockViewDwell);
    D->SetBoolField(TEXT("view_holding"),bRockViewHolding);D->SetBoolField(TEXT("views_complete"),bRockViewsComplete);D->SetBoolField(TEXT("view_ready"),bRockViewReady);
    int32 Tracks=0,Skipped=0;double Maximum=0;TArray<TSharedPtr<FJsonValue>> Rows;
    for(const auto& E:Effects)if(E.Actor.IsValid())
    {
        Skipped+=E.bRockGroundSkipped;auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));R->SetNumberField(TEXT("slot"),E.RecipientSlot);
        R->SetBoolField(TEXT("ground_skipped"),E.bRockGroundSkipped);R->SetStringField(TEXT("location"),E.Actor->GetActorLocation().ToString());
        if(!E.RockSamples.IsEmpty())
        {++Tracks;const FTransform Wanted=DragonRock::Sample(E.RockSamples,Time*24)*FTransform(Basis,Center);const double Distance=FVector::Distance(E.Actor->GetActorLocation(),Wanted.GetLocation());Maximum=FMath::Max(Maximum,Distance);R->SetNumberField(TEXT("trajectory_error_cm"),Distance);R->SetStringField(TEXT("scale"),E.Actor->GetActorScale3D().ToString());}
        if(!E.NativeMaterialBindings.IsEmpty())R->SetObjectField(TEXT("material_clock"),MaterialClock.Inspect(E.NativeMaterialBindings,Time*24));
        if(Rock.SpellId==11||Rock.SpellId==12)if(auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>())
        {
            R->SetObjectField(TEXT("native_niagara_parameters"),E.NativeNiagaraParameters.Inspect());
            R->SetNumberField(TEXT("start"),E.QuakeStart);R->SetNumberField(TEXT("end"),E.QuakeEnd);
            R->SetBoolField(TEXT("activated"),E.bQuakeActivated);R->SetNumberField(TEXT("desired_age"),N->GetDesiredAge());
            R->SetBoolField(TEXT("complete"),N->IsComplete());
        }
        Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    D->SetNumberField(TEXT("dynamic_tracks"),Tracks);D->SetNumberField(TEXT("skipped_ring_effects"),Skipped);D->SetNumberField(TEXT("max_trajectory_error_cm"),Maximum);D->SetArrayField(TEXT("effects"),Rows);return D;
}
