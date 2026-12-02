#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "DragonMapSpellVfx.h"
#include "DragonResidencySubsystem.h"
#include "Dom/JsonObject.h"
#include "Animation/SkeletalMeshActor.h"

void AStoryDirector::PrepareMapSpell()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();
    if(!GI||!GI->MapCastBusy()||MapSpellVfx)return;
    auto Fail=[&](const FString& Error){TacticalError=Error;GI->FlowError=Error;};
    bool Dragon=false,Lightning=false,Rock=false,Blaze=false,Sonic=false,Seraph=false,Fairy=false,Odin=false,Gargoyle=false;
    GI->MapSpellData()->TryGetBoolField(TEXT("dragon_fire"),Dragon);
    GI->MapSpellData()->TryGetBoolField(TEXT("lightning"),Lightning);
    GI->MapSpellData()->TryGetBoolField(TEXT("rock"),Rock);
    GI->MapSpellData()->TryGetBoolField(TEXT("blaze"),Blaze);
    GI->MapSpellData()->TryGetBoolField(TEXT("sonic"),Sonic);
    GI->MapSpellData()->TryGetBoolField(TEXT("seraph"),Seraph);
    GI->MapSpellData()->TryGetBoolField(TEXT("fairy"),Fairy);
    GI->MapSpellData()->TryGetBoolField(TEXT("odin"),Odin);
    GI->MapSpellData()->TryGetBoolField(TEXT("gargoyle"),Gargoyle);
    if((Dragon||Lightning||Rock||Blaze||Sonic||Seraph||Fairy||Odin||Gargoyle)&&(!bMapCastView||FVector::DistSquared(CamTarget,MapCastGoal)>=.25))return;
    auto& Receipt=GI->CastReceipt();
    if(!Receipt.SourceFinished()||Receipt.MapConsumed())
    {Fail(TEXT("地圖法術要求尚未展示的完整原版回執"));return;}
    TArray<FDragonCastTarget> Results;TMap<int32,AActor*> Actors;
    for(const auto& R:Receipt.Results())
    {
        const int32* Index=TacticalSlots.Find(R.Slot);
        if(!Index||!Units.IsValidIndex(*Index)||!Units[*Index].Actor.IsValid())
        {Fail(TEXT("地圖法術目標尚未準備完成"));return;}
        Results.Add(R);Actors.Add(R.Slot,Units[*Index].Actor.Get());
    }
    if(GI->MapSpellData()->GetIntegerField(TEXT("spell"))==11||GI->MapSpellData()->GetIntegerField(TEXT("spell"))==12||Blaze||Sonic||Seraph||Fairy||Odin||Gargoyle)
        for(const auto& Pair:TacticalSlots)if(Units.IsValidIndex(Pair.Value)&&Units[Pair.Value].Actor.IsValid())
            Actors.Add(Pair.Key,Units[Pair.Value].Actor.Get()); // Occupancy only; Results still contains original committed targets.
    const FIntPoint CenterCell=GI->CastCenter();
    FVector Center=CellToWorld(CenterCell.X,CenterCell.Y);Center.Z=GroundZ(CenterCell.X,CenterCell.Y);
    const auto CastUnit=GI->CastCaster();if(!CastUnit){Fail(TEXT("地圖施法者快照遺失"));return;}
    const auto Cell=CastUnit->GetObjectField(TEXT("cell"));
    const FIntPoint CasterCell(Cell->GetIntegerField(TEXT("x")),Cell->GetIntegerField(TEXT("y")));
    FVector Caster=CellToWorld(CasterCell.X,CasterCell.Y);Caster.Z=GroundZ(CasterCell.X,CasterCell.Y);
    const int32* CasterIndex=TacticalSlots.Find(CastUnit->GetIntegerField(TEXT("slot")));
    if(!CasterIndex||!Units.IsValidIndex(*CasterIndex)||!Units[*CasterIndex].Actor.IsValid())
    {Fail(TEXT("地圖施法者的共享棋子尚未準備完成"));return;}
    // CC's native tile coordinates are the reverse of original map indices.
    // This placement basis never touches the fixed map camera.
    const FQuat Basis=FRotationMatrix::MakeFromXY(FVector(-AxisGX.X,-AxisGX.Y,0),FVector(-AxisGY.X,-AxisGY.Y,0)).ToQuat();
    TMap<FIntPoint,float> Ground;
    if(Sonic)
    {
        const FIntPoint RayStep=(CenterCell.X==CasterCell.X)?FIntPoint(0,CenterCell.Y<CasterCell.Y?-1:1):FIntPoint(CenterCell.X<CasterCell.X?-1:1,0);
        auto InMapBounds=[&](const FIntPoint& C)
        {
            return CellZ.Num()>0&&CellZ[0].Num()>0?(C.X>=0&&C.X<CellZ[0].Num()&&C.Y>=0&&C.Y<CellZ.Num()):(C.X>=0&&C.Y>=0);
        };
        for(int32 StepIdx=0;StepIdx<=4;++StepIdx)
        {
            const FIntPoint RayCell=CasterCell+RayStep*StepIdx;
            if(!InMapBounds(RayCell))break;
            Ground.Add(FIntPoint(CenterCell.X-RayCell.X,CenterCell.Y-RayCell.Y),GroundZ(RayCell.X,RayCell.Y));
        }
    }
    else
    {
        int32 Radius=1;GI->MapSpellData()->TryGetNumberField(TEXT("ground_radius"),Radius);
        for(int32 X=-Radius;X<=Radius;++X)for(int32 Y=-Radius;Y<=Radius;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=Radius)
            Ground.Add(FIntPoint(X,Y),GroundZ(CenterCell.X-X,CenterCell.Y-Y));
    }
    auto* Effect=NewObject<UDragonMapSpellVfx>(this);AddInstanceComponent(Effect);Effect->RegisterComponent();
    if(!Effect->Initialize(GI->MapSpellData(),Results,Actors,Units[*CasterIndex].Actor->GetSkeletalMeshComponent(),Cam.Get(),Center,Caster,Basis,CenterCell,Ground,TacticalError,CasterCell,&Receipt.GroupResults()))
    {Effect->DestroyComponent();Fail(TacticalError);return;}
    if(Rock&&!Effect->ConfigureRockViews(MapCastPages,TacticalError)){Effect->DestroyComponent();Fail(TacticalError);return;}
    // Consume only after every visual dependency and recipient is available.
    // Repeated ticks can never submit a second cast or replay this result.
    Receipt.ConsumeMapResults();MapSpellVfx=Effect;
}

void AStoryDirector::PrepareTurnPoison()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();if(!GI||!GI->TurnPoisonBusy()||PoisonTickVfx)return;
    auto Fail=[&](const FString& E){TacticalError=E;GI->FlowError=E;};
    auto* Residency=GI->GetSubsystem<UDragonResidencySubsystem>();
    if(!Residency->Error(TEXT("TurnPoison")).IsEmpty()){Fail(Residency->Error(TEXT("TurnPoison")));return;}
    if(!Residency->IsReady(TEXT("TurnPoison")))return;
    if(!PoisonPages.IsValidIndex(PoisonPageIndex)||!TurnPoisonCameraReady())return;
    TArray<FDragonCastTarget> Results;
    for(const auto& R:GI->TurnPoisonTargets())if(PoisonPages[PoisonPageIndex].Contains(R.Slot))Results.Add(R);
    TMap<int32,AActor*> Actors;TMap<FIntPoint,float> Ground;
    for(const auto& R:Results)
    {
        const int32* I=TacticalSlots.Find(R.Slot);
        if(!I||!Units.IsValidIndex(*I)||!Units[*I].Actor.IsValid()){Fail(TEXT("回合毒傷受術者棋子遺失"));return;}
        Actors.Add(R.Slot,Units[*I].Actor.Get());
        const auto C=R.Unit->GetObjectField(TEXT("cell"));Ground.Add(FIntPoint(-C->GetIntegerField(TEXT("x")),-C->GetIntegerField(TEXT("y"))),GroundZ(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y"))));
    }
    const FQuat Basis=FRotationMatrix::MakeFromXY(FVector(-AxisGX.X,-AxisGX.Y,0),FVector(-AxisGY.X,-AxisGY.Y,0)).ToQuat();
    auto* Effect=NewObject<UDragonMapSpellVfx>(this);AddInstanceComponent(Effect);Effect->RegisterComponent();
    if(!Effect->Initialize(GI->TurnPoisonData(),Results,Actors,nullptr,Cam.Get(),FVector::ZeroVector,FVector::ZeroVector,Basis,FIntPoint::ZeroValue,Ground,TacticalError))
    {Effect->DestroyComponent();Fail(TacticalError);return;}
    PoisonTickVfx=Effect;
}
