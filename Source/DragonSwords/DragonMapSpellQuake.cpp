#include "DragonMapSpellVfx.h"
#include "QuakePresentation.h"
#include "FissurePresentation.h"
#include "CCVisualRandom.h"
#include "StormSpellGeometry.h"
#include "NiagaraComponent.h"
#include "NiagaraSystemInstanceController.h"
#include "Components/StaticMeshComponent.h"
#include "CineCameraActor.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace {
constexpr double Tau=6.283185307179586476925286766559;
FVector Direction(double Angle){return FVector(FMath::Cos(Angle),FMath::Sin(Angle),0);}
double Degrees(double Angle){return Angle*180./3.1415926535897932384626433832795;}
void Position(FDragonMapSpellActor& Effect,FVector P,double Yaw,double Scale)
{
    Effect.RockSamples={{0,P,FVector(0,0,float(Yaw)),FVector(float(Scale))}};
    Effect.bRockGroundSkipped=false;
}
}

bool UDragonMapSpellVfx::PrepareQuakeEffects(FString& Error)
{
    check(bRock&&(Rock.SpellId==11||Rock.SpellId==12));
    const bool bFissure=Rock.SpellId==12;const int32 FirstBeat=bFissure?60:56;
    const auto RingArrival=[&](double Wave,double Radius){return 27.+Wave*3.+(bFissure?FMath::Max(0.,(Radius-120.)/45.):Radius/30.);};
    const int32 End=Rock.Frames-1,Count=Rock.Recipients.Num();
    const auto Bank=Data->GetObjectField(TEXT("quake_visual_bank"));
    const FVector LocalCamera=Basis.UnrotateVector(Camera->GetActorLocation()-Center);
    const FVector LocalCaster=Basis.UnrotateVector(Caster-Center);
    const FVector Away=(-LocalCamera).GetSafeNormal2D();
    const auto Ground=[&](const FVector& P){return RockGroundZ(P);};
    const auto Flat=[&](const FVector& P){return FMath::Abs(Ground(P))<12.;};
    const auto Free=[&](const FVector& P,double Radius,bool Strict=false)
    {for(const auto& A:QuakeOccupied){const double D=FVector::Dist2D(P,A);if(Strict?D<=Radius:D<Radius)return false;}return true;};
    auto Common=[&](const TCHAR* Name,int32 A,int32 B=-1)->FDragonMapSpellActor*
    {
        for(auto& E:Effects)
        {
            if(E.RecipientSlot>=0)continue;
            int32 Index=-1;const TSharedPtr<FJsonObject>* Meta=nullptr;
            if(B<0&&E.Definition->TryGetNumberField(Name,Index)&&Index==A)return &E;
            if(B>=0&&E.Definition->TryGetObjectField(Name,Meta))
            {
                const TCHAR* First=FCString::Strstr(Name,TEXT("ring"))?TEXT("ring"):TEXT("beat");
                if((*Meta)->GetIntegerField(First)==A&&(*Meta)->GetIntegerField(TEXT("index"))==B)return &E;
            }
        }
        return nullptr;
    };
    auto Recipient=[&](int32 Slot,const TCHAR* Kind,int32 Index=-1)->FDragonMapSpellActor*
    {
        for(auto& E:Effects)if(E.RecipientSlot==Slot)
        {
            const TSharedPtr<FJsonObject>* Meta=nullptr;
            if(E.Definition->TryGetObjectField(TEXT("quake_recipient"),Meta)&&(*Meta)->GetStringField(TEXT("kind"))==Kind&&
                (Index<0||(*Meta)->GetIntegerField(TEXT("index"))==Index))return &E;
        }
        return nullptr;
    };
    auto Mesh=[&](FDragonMapSpellActor* E)->UStaticMeshComponent*
    {return E&&E->Actor.IsValid()?E->Actor->FindComponentByClass<UStaticMeshComponent>():nullptr;};
    auto Dust=[&](FDragonMapSpellActor* E,FVector P,int32 Start,int32 Duration,double Yaw,double Scale)->bool
    {
        if(!E||!E->Actor.IsValid()||!E->Actor->FindComponentByClass<UNiagaraComponent>())return false;
        P.Z=Ground(P)+2.;Position(*E,P,Yaw,Scale*100./212.76);E->QuakeStart=Start;E->QuakeEnd=Start+Duration;return true;
    };
    for(auto& E:Effects)
    {
        if(!E.Actor.IsValid()){Error=TEXT("地系法術原生效果實例遺失");return false;}
        const TSharedPtr<FJsonObject>* Life=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("quake_niagara_lifecycle"),Life))
        {
            auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>();
            if(!N){Error=TEXT("地系法術粒子生命週期綁定缺失");return false;}
            E.QuakeStart=(*Life)->GetNumberField(TEXT("start"));E.QuakeEnd=(*Life)->GetNumberField(TEXT("end"));
            N->SetForceSolo(true);N->SetAgeUpdateMode(ENiagaraAgeUpdateMode::DesiredAge);
            N->SetSeekDelta(1.f/24.f);N->SetAllowScalability(false);
            N->SetLockDesiredAgeDeltaTimeToSeekDelta(Data->GetStringField(TEXT("native_sequence_evaluation_type")).Contains(TEXT("FRAME_LOCKED")));
            N->DeactivateImmediate();
        }
        if(E.Definition->HasField(TEXT("fissure_branch_effect"))||E.Definition->HasField(TEXT("quake_ring_dust"))||E.Definition->HasField(TEXT("quake_beat_dust"))||E.Definition->HasField(TEXT("quake_caster_pebble")))E.bRockGroundSkipped=true;
        const TSharedPtr<FJsonObject>* R=nullptr;
        if(E.Definition->TryGetObjectField(TEXT("quake_recipient"),R))
        {
            const FString Kind=(*R)->GetStringField(TEXT("kind"));
            if(Kind==TEXT("Crack")||Kind==TEXT("Pebble"))E.bRockGroundSkipped=true;
        }
    }
    for(int32 I=0;I<8;++I)
    {
        auto* E=Common(TEXT("quake_float"),I);auto* C=Mesh(E);
        if(!C||!C->GetStaticMesh()){Error=TEXT("地系法術浮石網格缺失");return false;}
        E->RockSamples=DragonRock::Float(Bank->GetArrayField(TEXT("floats"))[I]->AsObject(),End,C->GetStaticMesh()->GetBounds().BoxExtent.GetMax(),Ground);
    }
    FDragonCCVisualRandom Ring(1120);
    const double Radii[]={180.,380.,580.};const int32 Numbers[]={5,7,9};
    for(int32 R=0;R<3;++R)for(int32 I=0;I<Numbers[R];++I)
    {
        auto* E=Common(TEXT("quake_ring_dust"),R,I);
        if(!E){Error=TEXT("地系法術地面煙塵候選缺失");return false;}
        const double Angle=Tau*(I+Ring.Uniform(-.3,.3))/Numbers[R];const FVector P=LocalCaster+Direction(Angle)*Radii[R];
        if(!Flat(P)||!Free(P,60.))continue;
        if(!Dust(E,P,int32(RingArrival(0,Radii[R])),32,Degrees(Angle),Ring.Uniform(.55,.8)))return false;
    }
    FDragonCCVisualRandom Spots(1150);
    for(int32 Spot=0;Spot<=Count;++Spot)
    {
        const auto* M=Spot?&Rock.Recipients[Spot-1]:nullptr;
        const FVector C=M?Basis.UnrotateVector(M->Position-Center):LocalCaster;
        for(int32 I=0;I<(Spot?4:6);++I)
        {
            auto* E=M?Recipient(M->Slot,TEXT("Pebble"),I):Common(TEXT("quake_caster_pebble"),I);auto* CMesh=Mesh(E);
            if(!CMesh||!CMesh->GetStaticMesh()){Error=TEXT("地系法術震動碎石模板缺失");return false;}
            FVector P;bool Found=false;
            for(int32 Attempt=0;Attempt<30;++Attempt)
            {
                const double Angle=Spots.Uniform(0,Tau),Radius=Spots.Uniform(32,75);P=C+Direction(Angle)*Radius;
                if(Flat(P)&&Free(P,28.,true)){Found=true;break;}
            }
            if(!Found)continue;
            const bool Medium=I==0;const double Diameter=Medium?Spots.Uniform(9,14):Spots.Uniform(4,8);
            const double Distance=FVector::Dist2D(P,LocalCaster);const int32 Start=int32(RingArrival(0,Distance));
            TArray<DragonQuake::FImpulse> Events;
            auto AddImpulse=[&](int32 Frame,double Vertical,double Bound)
            {
                const double X=Spots.Uniform(-Bound,Bound),Y=Spots.Uniform(-Bound,Bound);
                Events.Add({Frame,Vertical,FVector(X,Y,0)});
            };
            AddImpulse(Start,Spots.Uniform(140,220),15);
            for(const auto& Wave:TArray<FVector2D>{{3.,120.},{6.,90.}})
            {
                const double Arrival=RingArrival(Wave.X,Distance);
                if(Arrival<FirstBeat+2.)AddImpulse(int32(Arrival),Wave.Y*Spots.Uniform(.75,1.15),12);
            }
            for(int32 J=0;J<8;++J)
            {
                const int32 Frame=FirstBeat+8*J+Spots.RandInt(0,1);
                const double Vertical=Spots.Uniform(110,230)*(Medium?.75:1.);
                AddImpulse(Frame,Vertical,20);
            }
            E->bRockGroundSkipped=false;
            E->RockSamples=DragonQuake::Pebble(Diameter,CMesh->GetStaticMesh()->GetBounds().BoxExtent.GetMax(),P,MoveTemp(Events),1160+17*Spot+I,Start,End,0.,Ground,0.,bFissure);
        }
    }
    FDragonCCVisualRandom Beats(1130);
    for(int32 J=0;J<8;++J)
    {
        const int32 Frame=FirstBeat+8*J;
        for(int32 K:{J,J+8})if(!bFissure&&K<Count)
        {
            const auto& M=Rock.Recipients[K];auto* E=Recipient(M.Slot,TEXT("Crack"));
            if(!E){Error=TEXT("地系法術裂紋模板缺失");return false;}
            FVector P=Basis.UnrotateVector(RockBursts[M.Slot]-Center);if(!Flat(P))continue;
            // Native actor readback proves this constructor's third Python
            // argument became yaw (first accepted crack:195.27713 degrees).
            P.Z=Ground(P)+2.;Position(*E,P,Beats.Uniform(0,360),.4);E->QuakeStart=Frame;E->QuakeEnd=M.Hit+30;
        }
        for(int32 I=0;I<2;++I)
        {
            const auto& M=Rock.Recipients[Beats.Below(Count)];
            const double Angle=Beats.Uniform(0,Tau);const FVector P=Basis.UnrotateVector(M.Position-Center)+Direction(Angle)*70.;
            if(Flat(P)&&!Dust(Common(TEXT("quake_beat_dust"),J,I),P,Frame,30,Degrees(Angle),Beats.Uniform(.5,.7)))return false;
        }
    }
    TArray<UStaticMesh*> Spikes;
    for(const auto& P:Data->GetArrayField(TEXT("quake_spike_meshes")))
    {
        auto* M=Cast<UStaticMesh>(FSoftObjectPath(P->AsString()).ResolveObject());
        if(!M){Error=TEXT("地系法術共用尖岩網格未預載");return false;}Spikes.Add(M);
    }
    if(Spikes.Num()!=3){Error=TEXT("地系法術三種尖岩身份不完整");return false;}
    FDragonCCVisualRandom Eruption(4400);
    for(const auto& M:Rock.Recipients)
    {
        const FVector Burst=Basis.UnrotateVector(RockBursts[M.Slot]-Center);const int32 Hit=M.Hit;
        if(!Dust(Recipient(M.Slot,TEXT("EDust")),Burst,Hit+1,35,Eruption.Uniform(0,360),.9))return false;
        auto* E=Recipient(M.Slot,TEXT("Erupt"));if(!E)return false;
        Position(*E,Burst+FVector(0,0,2),0,1.1);E->QuakeStart=Hit;E->QuakeEnd=Hit+40;
        if(!bFissure)
        {
            TArray<double> Angles;
            for(int32 I=0;I<3;++I)
            {
                double Angle=0;FVector D;
                for(int32 Attempt=0;Attempt<60;++Attempt)
                {
                    Angle=Eruption.Uniform(0,Tau);D=Direction(Angle);
                    if(FVector::DotProduct(D,Away)<=-.5)continue;
                    bool Clear=true;for(double A:Angles)if(FMath::Abs(FMath::Atan2(FMath::Sin(Angle-A),FMath::Cos(Angle-A)))<=1.2)Clear=false;
                    if(Clear)break;
                }
                Angles.Add(Angle);
                const double Radius=M.bMiss?Eruption.Uniform(30,38):Eruption.Uniform(38,50);
                const double Scale=Eruption.Uniform(1.15,1.45),Lean=Eruption.Uniform(12,24),Roll=Eruption.Uniform(-6,6);
                E=Recipient(M.Slot,TEXT("Spike"),I);auto* C=Mesh(E);if(!C)return false;
                C->SetStaticMesh(Spikes[(M.Ordinal+I)%3]);C->PrecachePSOs();
                E->RockSamples=DragonQuake::Spike(Burst+D*Radius,Scale,Lean,Roll,Degrees(Angle),I,Hit,End,Ground);
            }
        }
        else
        {
            struct FTier { const TCHAR* Kind;int32 Count;double MinScale,MaxScale,MinRadius,MaxRadius;int32 StartOffset,Hold,Sink; };
            const FTier Tiers[]={{TEXT("SpikeB"),2,1.6,2.2,45.,70.,0,18,36},{TEXT("SpikeM"),3,.8,1.2,40.,75.,1,16,32},{TEXT("SpikeS"),6,.25,.55,28.,95.,-1,12,26}};
            TArray<TPair<double,int32>> Angles;
            for(int32 Tier=0;Tier<3;++Tier)for(int32 I=0;I<Tiers[Tier].Count;++I)
            {
                const auto& T=Tiers[Tier];double Angle=0,Radius=0;FVector D;
                for(int32 Attempt=0;Attempt<60;++Attempt)
                {
                    Angle=Eruption.Uniform(0,Tau);D=Direction(Angle);Radius=Eruption.Uniform(T.MinRadius,T.MaxRadius)*(M.bMiss?.75:1.);
                    const double Facing=FVector::DotProduct(D,Away);
                    if(Tier==0&&Facing<-.5)continue;
                    if(Tier!=0&&Facing<-.8&&Radius<(Tier==1?60.:40.))continue;
                    bool Clear=true;for(const auto& A:Angles)if((A.Value==Tier||Tier==0)&&FMath::Abs(FMath::Atan2(FMath::Sin(Angle-A.Key),FMath::Cos(Angle-A.Key)))<=(Tier==0?.9:.35))Clear=false;
                    if(Clear)break;
                }
                Angles.Add({Angle,Tier});const FVector P=Burst+D*Radius;
                const double Scale=Eruption.Uniform(T.MinScale,T.MaxScale),Lean=Tier==0?Eruption.Uniform(8,16):Eruption.Uniform(14,32);
                const double Yaw=Degrees(Angle)+(Tier==0?0:Eruption.Uniform(-25,25));const double Roll=Eruption.Uniform(-8,8);
                const int32 Start=Hit+T.StartOffset+(Tier==2?int32(Radius/50.):I%2);
                E=Recipient(M.Slot,T.Kind,I);auto* C=Mesh(E);if(!C)return false;
                C->SetStaticMesh(Spikes[(M.Ordinal+I)%3]);C->PrecachePSOs();
                E->RockSamples=DragonFissure::Spike(P,Scale,Lean,Roll,Yaw,Start,Hit,T.Hold,T.Sink,End,Ground);
            }
        }
        for(int32 I=0;I<6;++I)
        {
            const double Angle=Eruption.Uniform(0,Tau),Elevation=Eruption.Uniform(.7,1.3),Velocity=Eruption.Uniform(320,600);
            const double Diameter=I%3==0?Eruption.Uniform(22,30):Eruption.Uniform(14,22);
            const FVector V=FVector(FMath::Cos(Angle)*FMath::Cos(Elevation),FMath::Sin(Angle)*FMath::Cos(Elevation),FMath::Sin(Elevation))*Velocity;
            E=Recipient(M.Slot,TEXT("Rock"),I);auto* C=Mesh(E);if(!C||!C->GetStaticMesh())return false;
            E->RockSamples=DragonQuake::Pebble(Diameter,C->GetStaticMesh()->GetBounds().BoxExtent.GetMax(),Burst+Direction(Angle)*12.,{{Hit,V.Z,FVector(V.X,V.Y,0)}},4500+13*M.Ordinal+I,Hit,End,15.,Ground,0.,bFissure);
        }
        for(int32 I=0;I<12;++I)
        {
            E=Recipient(M.Slot,TEXT("Ember"),I);if(!E)return false;
            const auto Seed=Bank->GetArrayField(TEXT("recipients"))[M.Ordinal]->AsObject()->GetArrayField(TEXT("embers"))[I]->AsObject();
            // CC sparks stop at the shared map ground plane GZ+2, while
            // the solid pebbles collide with each actual sampled terrain point.
            E->RockSamples=DragonRock::Ember(Seed,Burst,Hit,LocalCamera,[](const FVector&){return 0.;});
        }
    }
    for(auto& U:Targets)
    {
        const auto* M=Rock.Find(U.Result.Slot);if(!M)return false;
        const uint32 Seed=Bank->GetArrayField(TEXT("recipients"))[M->Ordinal]->AsObject()->GetIntegerField(TEXT("body_seed"));
        U.RockBodySamples=DragonQuake::Body(Seed,Basis.UnrotateVector(U.Home-Center),LocalCaster,Basis.UnrotateVector(RockBursts[M->Slot]-Center),M->bMiss,M->Hit,End,bFissure?120.:0.,bFissure?45.:30.,FirstBeat);
    }
    if(bFissure&&!PrepareFissureEffects(Error))return false;
    UpdateRock(0.);return true;
}

void UDragonMapSpellVfx::UpdateQuakeParticles(double Frame)
{
    for(auto& E:Effects)
    {
        if(E.QuakeStart<0||!E.Actor.IsValid())continue;
        auto* N=E.Actor->FindComponentByClass<UNiagaraComponent>();if(!N)continue;
        if(E.bRockGroundSkipped||Frame<E.QuakeStart)
        {N->DeactivateImmediate();N->SetRenderingEnabled(false);continue;}
        N->SetRenderingEnabled(true);
        if(!E.bQuakeActivated){N->Activate(true);E.bQuakeActivated=true;}
        if(auto Controller=N->GetSystemInstanceController();Controller.IsValid()&&Controller->IsValid())
        {
            // Match the source's SET_SYSTEM_INACTIVE: stop emission but allow
            // living particles to finish. DeactivateImmediate would cut tails.
            Controller->SetRequestedExecutionState_Deferred(Frame<E.QuakeEnd?ENiagaraExecutionState::Active:ENiagaraExecutionState::Inactive);
            if(!Controller->IsComplete())
            {
                const float Age=FMath::RoundToFloat(float((Frame-E.QuakeStart)/24.)*10000.f)/10000.f;
                N->SetDesiredAge(Age+(N->GetLockDesiredAgeDeltaTimeToSeekDelta()?N->GetSeekDelta()/4.f:0.f));
            }
        }
    }
}
