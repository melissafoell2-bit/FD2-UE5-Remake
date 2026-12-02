#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "DragonTeleportVfx.h"
#include "DragonResidencySubsystem.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "CineCameraActor.h"
#include "Engine/SkeletalMesh.h"
#include "CineCameraComponent.h"
#include "Dom/JsonObject.h"
void AStoryDirector::UpdateTeleportCamera()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();
    if(!GI->TeleportBusy()){bTeleportView=false;return;}
    if(!TeleportVfx)
    {
        if(!bTacticalRosterReady||!bTacticalReady||!Cam.IsValid())return;
        auto* R=GI->GetSubsystem<UDragonResidencySubsystem>();
        if(!R->Error(TEXT("Teleport")).IsEmpty()){TacticalError=GI->FlowError=R->Error(TEXT("Teleport"));return;}
        if(!R->IsReady(TEXT("Teleport")))return;
        const auto& Target=GI->TeleportRecipient();const int32* Index=TacticalSlots.Find(Target.Slot);
        if(!Index||!Units.IsValidIndex(*Index)||!Units[*Index].Actor.IsValid()){GI->FlowError=TEXT("傳送地圖棋子未就緒");return;}
        const auto FromCell=Target.Unit->GetObjectField(TEXT("cell"));const FIntPoint From(FromCell->GetIntegerField(TEXT("x")),FromCell->GetIntegerField(TEXT("y"))),To=GI->TeleportDestination();
        FVector A=CellToWorld(From.X,From.Y),B=CellToWorld(To.X,To.Y);A.Z=GroundZ(From.X,From.Y);B.Z=GroundZ(To.X,To.Y);
        auto& U=Units[*Index];auto* Mesh=U.Actor->GetSkeletalMeshComponent();const FVector BodyDestination=U.Actor->GetActorLocation()+B-A;
        const FVector Up2D=FVector(-AxisGY.X,-AxisGY.Y,0).GetSafeNormal();const double Pitch=FMath::DegreesToRadians(CamPitch);
        const FVector Forward=Up2D*FMath::Cos(Pitch)-FVector::UpVector*FMath::Sin(Pitch),Right=FVector::CrossProduct(FVector::UpVector,Up2D),Up=FVector::CrossProduct(Forward,Right);
        const double TanX=FMath::Tan(FMath::DegreesToRadians(CamFov*.5)),TanY=TanX/Cam->GetCineCameraComponent()->AspectRatio;
        auto BoxAt=[&](FVector Ground){FBox Box=Mesh->GetSkeletalMeshAsset()->GetImportedBounds().GetBox().TransformBy(Mesh->GetComponentTransform()).ShiftBy(Ground-A);Box+=Ground+FVector(-120,-120,0);Box+=Ground+FVector(120,120,FMath::Max(350.,Box.Max.Z-Ground.Z+100.));return Box;};
        auto Fit=[&](const FBox& Box,FVector& Goal)
        {
            const FVector Center=Box.GetCenter();Goal=Center+Up2D*((Center.Z-CamZ)/FMath::Tan(Pitch));Goal.Z=CamZ;
            const FVector Location=Goal-Up2D*FMath::Cos(Pitch)*CamDist+FVector(0,0,FMath::Sin(Pitch)*CamDist);
            for(int32 I=0;I<8;++I)
            {
                const FVector Corner((I&1)?Box.Max.X:Box.Min.X,(I&2)?Box.Max.Y:Box.Min.Y,(I&4)?Box.Max.Z:Box.Min.Z);
                const FVector D=Corner-Location;const double Depth=FVector::DotProduct(D,Forward);
                if(Depth<=0||FMath::Abs(FVector::DotProduct(D,Right))>.86*Depth*TanX||FMath::Abs(FVector::DotProduct(D,Up))>.82*Depth*TanY)return false;
            }return true;
        };
        const FBox BA=BoxAt(A),BB=BoxAt(B);FBox Both=BA;Both+=BB;FVector Shared;
        const bool Far=!Fit(Both,Shared);
        if(Far)
        {if(!Fit(BA,TeleportGoals[0])||!Fit(BB,TeleportGoals[1])){GI->FlowError=TEXT("傳送特效超出固定地圖機位可見範圍");return;}}
        else TeleportGoals[0]=TeleportGoals[1]=Shared;
        auto* Fx=NewObject<UDragonTeleportVfx>(this);AddInstanceComponent(Fx);Fx->RegisterComponent();
        const FQuat Basis=FRotationMatrix::MakeFromXY(FVector(-AxisGX.X,-AxisGX.Y,0),FVector(-AxisGY.X,-AxisGY.Y,0)).ToQuat();
        if(!Fx->Initialize(GI->TeleportData(),Mesh,Cam.Get(),A,B,BodyDestination,Basis,Far,TacticalError))
        {GI->FlowError=TacticalError;Fx->DestroyComponent();return;}
        TeleportVfx=Fx;
    }
    bTeleportView=true;TeleportGoal=TeleportGoals[TeleportVfx->ArrivalView()?1:0];TeleportVfx->WarmupReady();
}
bool AStoryDirector::TeleportReadyForRules()const
{return TeleportVfx&&TeleportVfx->ReadyForRules();}
void AStoryDirector::AdvanceTeleportPresentation(float Dt)
{
    auto* GI=GetGameInstance<UDragonGameInstance>();if(!GI->TeleportBusy()||!TeleportVfx||View.Fade>0)return;
    const auto Source=GI->OriginalTeleportState();
    if(!TeleportVfx->Advance(Dt,FVector::DistSquared(CamTarget,TeleportGoal)<.25,Source->GetIntegerField(TEXT("cost_commits")),Source->GetIntegerField(TEXT("teleport_position_commits")),TacticalError))
    {GI->FlowError=TacticalError;return;}
    if(GI->OriginalTeleportActive()&&!GI->ReleaseTeleportPresentation(TeleportVfx->DepartureReleased(),TeleportVfx->ArrivalReleased(),TeleportVfx->CompleteReleased()))
        GI->FlowError=TEXT("傳送呈現邊界確認失敗");
}
bool AStoryDirector::FinishTeleportPresentation()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();if(!TeleportVfx||!TeleportVfx->CompleteReleased())return false;
    const auto Source=GI->OriginalTeleportState();
    if(Source->GetBoolField(TEXT("active"))||Source->GetIntegerField(TEXT("teleport_position_commits"))!=2)
    {GI->FlowError=TEXT("傳送原版坐標流程未完整結束");return false;}
    const int32* I=TacticalSlots.Find(GI->TeleportRecipient().Slot);
    if(!I||!Units.IsValidIndex(*I))return false;
    auto& U=Units[*I];U.Cell=GI->TeleportDestination();U.MoveFrom=U.Cell;U.MoveT=0;U.bMoving=false;SetWalk(U,false);
    // Restore only GS23 controls; no forced walk from the old cell on the
    // next roster refresh, and no change to the original acted flag.
    TeleportVfx->Restore();LastTeleportDiagnostics=TeleportVfx->Diagnostics();TeleportVfx->DestroyComponent();TeleportVfx=nullptr;bTeleportView=false;return true;
}
TSharedRef<FJsonObject> AStoryDirector::TeleportDiagnostics()const
{
    auto O=TeleportVfx?TeleportVfx->Diagnostics():LastTeleportDiagnostics.IsValid()?LastTeleportDiagnostics.ToSharedRef():MakeShared<FJsonObject>();
    O->SetBoolField(TEXT("view_active"),bTeleportView);O->SetBoolField(TEXT("camera_ready"),bTeleportView&&FVector::DistSquared(CamTarget,TeleportGoal)<.25);
    O->SetStringField(TEXT("camera_goal"),TeleportGoal.ToString());return O;
}
