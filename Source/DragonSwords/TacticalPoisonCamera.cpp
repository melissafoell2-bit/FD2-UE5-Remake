#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "DragonMapSpellVfx.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Dom/JsonObject.h"

void AStoryDirector::UpdateTurnPoisonCamera()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();
    if(!GI->TurnPoisonBusy())
    {PoisonPages.Reset();PoisonPageGoals.Reset();PoisonCompletedHidden.Reset();PoisonViewSerial=-1;PoisonPageIndex=0;bPoisonPageWaitingDeaths=false;return;}
    if(!bTacticalRosterReady||!Cam.IsValid())return;
    const int64 Serial=GI->OriginalPoisonReceipt()->GetNumberField(TEXT("serial"));
    if(Serial==PoisonViewSerial)return;
    const FVector Up2D=FVector(-AxisGY.X,-AxisGY.Y,0).GetSafeNormal();
    const double Pitch=FMath::DegreesToRadians(CamPitch),TanX=FMath::Tan(FMath::DegreesToRadians(CamFov*.5f));
    const FVector Forward=Up2D*FMath::Cos(Pitch)-FVector::UpVector*FMath::Sin(Pitch);
    const FVector Right=FVector::CrossProduct(FVector::UpVector,Up2D),Up=FVector::CrossProduct(Forward,Right);
    const auto* Camera=Cam->GetCineCameraComponent();
    const double Aspect=Camera->AspectRatio,TanY=TanX/Aspect;
    TMap<int32,FBox> Bounds;
    for(const auto& R:GI->TurnPoisonTargets())
    {
        const int32* I=TacticalSlots.Find(R.Slot);
        if(!I||!Units.IsValidIndex(*I)||!Units[*I].Actor.IsValid())return;
        const auto* Mesh=Units[*I].Actor->GetSkeletalMeshComponent();
        FBox Box=Mesh->Bounds.GetBox();
        // Include the accepted rising number and flash, not just the body.
        const FVector Ground=Units[*I].Actor->GetActorLocation();
        Box+=Ground+FVector(0,0,FMath::Max(250.,double(Box.Max.Z-Ground.Z+110.)));
        Bounds.Add(R.Slot,Box.ExpandBy(FVector(35,35,20)));
    }
    auto Fit=[&](const TArray<int32>& Slots,FVector& Goal)
    {
        FBox Box(ForceInit);for(const int32 Slot:Slots)Box+=Bounds[Slot];
        const FVector Center=Box.GetCenter();
        Goal=Center+Up2D*((Center.Z-CamZ)/FMath::Tan(Pitch));Goal.Z=CamZ;
        const FVector Location=Goal-Up2D*FMath::Cos(Pitch)*CamDist+FVector(0,0,FMath::Sin(Pitch)*CamDist);
        for(int32 I=0;I<8;++I)
        {
            const FVector Corner((I&1)?Box.Max.X:Box.Min.X,(I&2)?Box.Max.Y:Box.Min.Y,(I&4)?Box.Max.Z:Box.Min.Z);
            const FVector Delta=Corner-Location;const double Depth=FVector::DotProduct(Delta,Forward);
            if(Depth<=0||FMath::Abs(FVector::DotProduct(Delta,Right))>.86*Depth*TanX||
               FMath::Abs(FVector::DotProduct(Delta,Up))>.82*Depth*TanY)return false;
        }
        return true;
    };
    // Deterministic source order. Nearby recipients keep CC's simultaneous
    // tick; distant groups get their own visible page of the same receipt.
    TArray<TArray<int32>> Pages;TArray<FVector> Goals;
    for(const auto& R:GI->TurnPoisonTargets())
    {
        bool Added=false;
        for(int32 I=0;I<Pages.Num();++I)
        {
            auto Candidate=Pages[I];Candidate.Add(R.Slot);FVector Goal;
            if(Fit(Candidate,Goal)){Pages[I]=MoveTemp(Candidate);Goals[I]=Goal;Added=true;break;}
        }
        if(!Added)
        {
            TArray<int32> Single{R.Slot};FVector Goal;
            if(!Fit(Single,Goal)){GI->FlowError=TEXT("回合毒傷角色超出固定地圖機位的可見範圍");return;}
            Pages.Add(MoveTemp(Single));Goals.Add(Goal);
        }
    }
    PoisonPages=MoveTemp(Pages);PoisonPageGoals=MoveTemp(Goals);PoisonPageIndex=0;bPoisonPageWaitingDeaths=false;
    PoisonCompletedHidden.Reset();PoisonViewSerial=Serial;
}

bool AStoryDirector::TurnPoisonCameraReady()const
{
    return PoisonPageGoals.IsValidIndex(PoisonPageIndex)&&FVector::DistSquared(CamTarget,PoisonPageGoals[PoisonPageIndex])<.25;
}

void AStoryDirector::FinishTurnPoisonPage()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();
    for(const auto& R:GI->TurnPoisonTargets())
    {
        if(PoisonPages[PoisonPageIndex].Contains(R.Slot)&&!R.SourceReceipt->GetBoolField(TEXT("alive_after")))
        {
            PoisonCompletedHidden.Add(R.Slot);
            PoisonTriggeredDeaths.Add(R.Slot);
            StoryTriggeredSpins.Add(R.Slot);
            if(const int32* I=TacticalSlots.Find(R.Slot))
                if(Units.IsValidIndex(*I))BeginUnitDeath(R.Slot,Units[*I]);
        }
    }
    PoisonTickVfx->DestroyComponent();PoisonTickVfx=nullptr;
    if(HasBlockingUnitDeath())
    {
        bPoisonPageWaitingDeaths=true;
        return;
    }
    ++PoisonPageIndex;
    for(const int32 Slot:PoisonCompletedHidden)if(const int32* I=TacticalSlots.Find(Slot))
        if(Units.IsValidIndex(*I)&&Units[*I].Actor.IsValid()&&Units[*I].SpinT<0.f)Units[*I].Actor->SetActorHiddenInGame(true);
    // One acknowledgement only after every actual recipient's visual ends.
    if(PoisonPageIndex==PoisonPages.Num())GI->FinishTurnPoison();
}

TSharedRef<FJsonObject> AStoryDirector::TurnPoisonViewDiagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("serial"),PoisonViewSerial);
    O->SetNumberField(TEXT("page"),PoisonPageIndex);O->SetNumberField(TEXT("pages"),PoisonPages.Num());
    O->SetBoolField(TEXT("camera_ready"),TurnPoisonCameraReady());
    if(PoisonPageGoals.IsValidIndex(PoisonPageIndex))O->SetStringField(TEXT("goal"),PoisonPageGoals[PoisonPageIndex].ToString());
    TArray<TSharedPtr<FJsonValue>> Rows;
    if(PoisonPages.IsValidIndex(PoisonPageIndex))for(const int32 Slot:PoisonPages[PoisonPageIndex])Rows.Add(MakeShared<FJsonValueNumber>(Slot));
    O->SetArrayField(TEXT("slots"),Rows);return O;
}
