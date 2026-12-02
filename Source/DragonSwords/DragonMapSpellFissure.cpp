#include "DragonMapSpellVfx.h"
#include "QuakePresentation.h"
#include "CCVisualRandom.h"
#include "NiagaraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/DecalComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInstanceDynamic.h"
#include <map>

namespace {
int32 RoundEven(double X)
{const int32 L=FMath::FloorToInt(X);const double D=X-L;return D<.5?L:D>.5?L+1:L+(FMath::Abs(L)%2);}
TSharedRef<FJsonObject> Curve(const std::map<double,double>& Source)
{
    // CC sorts its source keys before rounding frame numbers. Preserve that
    // order when two fractional tear keys become the same native frame.
    std::map<int32,double> Rounded;for(const auto& P:Source)Rounded[RoundEven(P.first)]=P.second;
    auto Result=MakeShared<FJsonObject>();Result->SetNumberField(TEXT("tick_rate"),24000);
    TArray<TSharedPtr<FJsonValue>> Keys;
    for(const auto& P:Rounded)
    {
        auto K=MakeShared<FJsonObject>();K->SetNumberField(TEXT("tick"),1000*P.first);K->SetNumberField(TEXT("value"),float(P.second));
        for(const TCHAR* N:{TEXT("interp"),TEXT("tangent_mode"),TEXT("arrive"),TEXT("leave"),TEXT("weight_mode"),TEXT("arrive_weight"),TEXT("leave_weight")})K->SetNumberField(N,0);
        Keys.Add(MakeShared<FJsonValueObject>(K));
    }
    Result->SetArrayField(TEXT("keys"),Keys);return Result;
}
}

bool UDragonMapSpellVfx::PrepareFissureInputs(TSharedPtr<FJsonObject> Curves,FString& Error)
{
    const FVector Origin=Basis.UnrotateVector(Caster-Center);std::vector<DragonFissure::FTarget> Positions;
    for(const auto& R:Rock.Recipients)
    {const FVector P=Basis.UnrotateVector(R.Position-Center);Positions.push_back({R.Ordinal,P.X,P.Y});}
    FissureBranches=DragonFissure::Group(Positions,Origin.X,Origin.Y);
    double TearEnd=36.;const int32 End=Rock.Frames-1;
    for(int32 I=0;I<6;++I)
    {
        std::map<double,double> Keys{{0.,0.},{double(End),0.}};
        if(I<int32(FissureBranches.size()))
        {
            const auto& F=FissureBranches[I];const double Last=DragonFissure::Arrival(F,F.Length);
            if(int32(F.Length/26.)>36||int32(F.Length/70.)>13||F.Length>975.)
            {Error=TEXT("裂地術範圍與已提交原版九格地圖座標不符");return false;}
            Keys={{0.,0.},{F.StartFrame,0.},{Last,F.Length},{double(End),F.Length}};
            TearEnd=FMath::Max(TearEnd,Last);
        }
        Curves->SetObjectField(*FString::Printf(TEXT("GSM12Tear%c"),'A'+I),Curve(Keys));
    }
    std::map<double,double> Open{{0.,.78},{59.,.78}};double Previous=.78;
    std::map<double,double> Glow{{0.,0.},{35.,0.},{36.,1.},{TearEnd,1.},{TearEnd+6.,.25}};
    for(int32 I=0;I<8;++I)
    {
        const double Beat=60.+8.*I,Next=.78+.06*(I+1);
        Open[Beat-1]=Previous;Open[Beat+1]=Next+.04;Open[Beat+4]=Next;Previous=Next;
        Glow[Beat-1]=.25;Glow[Beat]=1.3;Glow[Beat+2]=.65;Glow[Beat+5]=.25;
    }
    Open[125]=Previous;Open[128]=Previous+.1;Open[End]=Previous+.1;
    Glow[125]=.3;Glow[126]=.9;Glow[Rock.Last+4]=.8;Glow[Rock.Last+16]=.15;Glow[End-20]=0.;Glow[End]=0.;
    Curves->SetObjectField(TEXT("GSM12Open"),Curve(Open));Curves->SetObjectField(TEXT("GSM12FisGlow"),Curve(Glow));
    Curves->SetObjectField(TEXT("GSM12Fade"),Curve({{0.,1.},{double(End-24),1.},{double(End-10),0.},{double(End),0.}}));
    return true;
}

bool UDragonMapSpellVfx::PrepareFissureEffects(FString& Error)
{
    const int32 End=Rock.Frames-1;const FVector Origin=Basis.UnrotateVector(Caster-Center);
    const auto Ground=[&](const FVector& P){return RockGroundZ(P);};
    const auto Flat=[&](const FVector& P){return FMath::Abs(Ground(P))<12.;};
    const auto Free=[&](const FVector& P,double Radius)
    {for(const auto& Q:QuakeOccupied)if(FVector::Dist2D(P,Q)<Radius)return false;return true;};
    const auto Position=[&](const DragonFissure::FBranch& F,double Along,double Across)
    {
        FVector P=Origin+FVector(F.DirectionX,F.DirectionY,0)*Along+FVector(-F.DirectionY,F.DirectionX,0)*(DragonFissure::Bend(F,Along)+Across);
        P.Z=Ground(P);return P;
    };
    const auto Effect=[&](int32 Branch,const TCHAR* Kind,int32 Index)->FDragonMapSpellActor*
    {
        for(auto& E:Effects)if(E.FissureBranch==Branch)
        {
            const TSharedPtr<FJsonObject>* M=nullptr;
            if(E.Definition->TryGetObjectField(TEXT("fissure_branch_effect"),M)&&(*M)->GetStringField(TEXT("kind"))==Kind&&(*M)->GetIntegerField(TEXT("index"))==Index)return &E;
        }
        return nullptr;
    };
    TArray<UStaticMesh*> Clods;
    for(const auto& P:Data->GetArrayField(TEXT("fissure_clod_meshes")))
    {
        auto* M=Cast<UStaticMesh>(FSoftObjectPath(P->AsString()).ResolveObject());
        if(!M){Error=TEXT("裂地術共用土塊網格未預載");return false;}Clods.Add(M);
    }
    if(Clods.Num()!=4)return false;
    const auto Mesh=[&](FDragonMapSpellActor* E,int32 Index)->UStaticMeshComponent*
    {
        auto* C=E&&E->Actor.IsValid()?E->Actor->FindComponentByClass<UStaticMeshComponent>():nullptr;
        if(C){C->SetStaticMesh(Clods[Index%4]);C->PrecachePSOs();E->bRockGroundSkipped=false;}return C;
    };
    // Both decals use the same actual branch parameters. The existing world
    // adapter supplies camera position after each allowed XY map pan.
    double Half=120.;for(const auto& F:FissureBranches)Half=FMath::Max(Half,F.Length+120.);
    for(auto& E:Effects)
    {
        const FString Label=E.Definition->GetStringField(TEXT("label"));
        if(Label!=TEXT("GSFX_FisWall")&&Label!=TEXT("GSFX_FisGlow"))continue;
        auto* M=E.WorldMaterial.Get();auto* Decal=E.Actor.IsValid()?E.Actor->FindComponentByClass<UDecalComponent>():nullptr;
        if(!M||!Decal){Error=TEXT("裂地術裂縫材質或貼花實例缺失");return false;}
        const auto& Source=Data->GetArrayField(TEXT("source_center"));
        M->SetVectorParameterValue(TEXT("O"),FLinearColor(Source[0]->AsNumber()+Origin.X,Source[1]->AsNumber()+Origin.Y,Source[2]->AsNumber()));
        for(int32 I=0;I<6;++I)
        {
            const bool Active=I<int32(FissureBranches.size());const auto F=Active?FissureBranches[I]:DragonFissure::FBranch{};
            M->SetVectorParameterValue(FName(*FString::Printf(TEXT("D%d"),I)),FLinearColor(Active?F.DirectionX:1.,F.DirectionY,Active?F.Length:1.));
            M->SetVectorParameterValue(FName(*FString::Printf(TEXT("Wd%d"),I)),FLinearColor(F.WidthStart,F.WidthGrowth,0));
            M->SetVectorParameterValue(FName(*FString::Printf(TEXT("K%d"),I)),FLinearColor(.6,F.Phase,0));
            M->SetScalarParameterValue(FName(*FString::Printf(TEXT("TE%d"),I)),Active?DragonFissure::Arrival(F,F.Length)-27.:0.);
        }
        Decal->DecalSize=FVector(80.,Half,Half);
        // Preserve the accepted decal orientation; relocate its center only.
        const FVector R=E.NativePose.Rotator().Euler();
        E.RockSamples={{0,Origin+FVector(0,0,10.),R,E.NativePose.GetScale3D()}};
    }
    FDragonCCVisualRandom Random(1230);int32 RubbleCount=0;
    for(int32 Branch=0;Branch<int32(FissureBranches.size());++Branch)
    {
        const auto& F=FissureBranches[Branch];const FVector Along(F.DirectionX,F.DirectionY,0),Across(-F.DirectionY,F.DirectionX,0);
        for(int32 I=0;I<int32(F.Length/26.);++I)
        {
            const double X=12.+(F.Length-12.)*Random.Random(),Width=DragonFissure::Width(F,X,.78);
            double Y;
            if(Random.Random()<.7){const double Sign=Random.Random()<.5?1.:-1.;Y=Sign*(Width+Random.Uniform(-8.,8.));}
            else Y=Random.Uniform(-.6,.6)*Width;
            const double SizeChoice=Random.Random();
            const double Scale=SizeChoice<.6?.06+.07*Random.Random():SizeChoice<.9?.13+.07*Random.Random():.2+.08*Random.Random();
            const FVector P=Position(F,X,Y);if(!Free(P,35.))continue;
            const double Outward=Random.Uniform(40.,180.),Forward=Random.Uniform(15.,120.);
            const FVector Velocity=Across*((Y>=0?1.:-1.)*Outward)+Along*Forward;
            const int32 Start=int32(DragonFissure::Arrival(F,X)+Random.Uniform(-.5,2.));const double Vertical=Random.Uniform(180.,380.);
            auto* E=Effect(Branch,TEXT("Clod"),I);auto* C=Mesh(E,I);if(!C)return false;
            E->RockSamples=DragonQuake::Pebble(120.*Scale,C->GetStaticMesh()->GetBounds().BoxExtent.GetMax(),P,{{Start,Vertical,Velocity}},1400+97*Branch+I,Start,End,0.,Ground,Scale,true);
        }
        int32 LocalRubble=0;
        for(double X=30.;X<F.Length;X+=45.)for(double Sign:{1.,-1.})
        {
            if(Random.Random()<.4)continue;
            const double Advance=X+Random.Uniform(-8.,8.),Side=Sign*(DragonFissure::Width(F,X,1.15)+Random.Uniform(6.,22.));
            const FVector P=Position(F,Advance,Side);if(!Free(P,40.))continue;
            const double Scale=Random.Uniform(.07,.15);const int32 Start=int32(DragonFissure::Arrival(F,X)+Random.Uniform(0.,1.5));
            const double Roll=Random.Uniform(0,360),Pitch=Random.Uniform(0,360),Yaw=Random.Uniform(0,360);
            const double Final=P.Z-18.*Scale,Base=P.Z-50.*Scale;
            auto* E=Effect(Branch,TEXT("Rubble"),LocalRubble++);if(!Mesh(E,RubbleCount++))return false;
            const int32 Frames[]={0,Start-1,Start+1,Start+3,Start+6,End-22,End-10};
            const double Z[]={Base,Base,Final+8.*Scale,Final+12.*Scale,Final,Final,Base};
            const double S[]={.001,.001,Scale*.7,Scale,Scale,Scale,.001};
            for(int32 I=0;I<7;++I)E->RockSamples.Add({double(Frames[I]),FVector(P.X,P.Y,Z[I]),FVector(Roll,Pitch,Yaw),FVector(float(S[I]))});
        }
        for(int32 I=0;I<int32(F.Length/70.);++I)for(int32 Side=0;Side<2;++Side)
        {
            const double X=25.+70.*I,Sign=Side==0?1.:-1.;const FVector P=Position(F,X,Sign*DragonFissure::Width(F,X,.78));
            if(!Flat(P))continue;
            const FVector D=(Across*Sign-Along*.45).GetSafeNormal();const double Scale=Random.Uniform(.5,.7);
            auto* E=Effect(Branch,TEXT("TearDust"),2*I+Side);
            if(!E||!E->Actor.IsValid()||!E->Actor->FindComponentByClass<UNiagaraComponent>())return false;
            E->bRockGroundSkipped=false;E->QuakeStart=int32(DragonFissure::Arrival(F,X));E->QuakeEnd=E->QuakeStart+32;
            E->RockSamples={{0,P+FVector(0,0,2.),FVector(0,0,float(FMath::RadiansToDegrees(FMath::Atan2(D.Y,D.X)))),FVector(float(Scale*100./212.76))}};
        }
    }
    return true;
}
