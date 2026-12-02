#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "CineCameraActor.h"
#include "Engine/World.h"
#include "Dom/JsonObject.h"
#include "Kismet/GameplayStatics.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "UnrealClient.h"
#include "Engine/LocalPlayer.h"
#include "SceneView.h"
#include "CineCameraComponent.h"
#include "GameFramework/PlayerController.h"

namespace {
FLinearColor RGB(int32 R,int32 G,int32 B,float A=1)
{auto C=FLinearColor::FromSRGBColor(FColor(R,G,B));C.A=A;return C;}
bool IsStoryCutsceneState(const TSharedPtr<FJsonObject>& State)
{
    if(!State)return false;
    const TSharedPtr<FJsonObject>* StoryPtr=nullptr;
    if(!State->TryGetObjectField(TEXT("story"),StoryPtr)||!StoryPtr||!(*StoryPtr).IsValid())return false;
    const auto& Story=*StoryPtr;
    const bool bHelper=Story->GetBoolField(TEXT("physical_cleanup_active"))
        ||Story->GetBoolField(TEXT("spell_cleanup_active"))
        ||Story->GetBoolField(TEXT("item_cleanup_active"))
        ||Story->GetBoolField(TEXT("external_source_focus"))
        ||Story->GetBoolField(TEXT("source_movement_active"))
        ||Story->GetBoolField(TEXT("source_end_phase_menu_active"))
        ||Story->GetBoolField(TEXT("source_end_phase_menu_frame_pending"));
    return Story->GetBoolField(TEXT("active"))&&!Story->GetBoolField(TEXT("ending_raster_active"))&&!bHelper;
}

void EnsureSectionCapacity(
    UProceduralMeshComponent* Mesh,
    int32 SectionIndex,
    int32 NeededQuads,
    int32 AlreadyWrittenQuads,
    int32 DefaultBucketQuads,
    const FVector& DegeneratePt,
    int32& InOutAllocatedQuads,
    int32& InOutActiveQuads,
    TArray<FVector>& Vertices,
    TArray<int32>& Triangles,
    TArray<FVector>& Normals,
    TArray<FVector2D>& UV,
    TArray<FLinearColor>& Colors,
    TArray<FProcMeshTangent>& Tangents,
    int64* OutRebuildCounter)
{
    if(NeededQuads<=InOutAllocatedQuads)return;
    int32 NewCap=FMath::Max(DefaultBucketQuads,InOutAllocatedQuads>0?InOutAllocatedQuads*2:DefaultBucketQuads);
    while(NewCap<NeededQuads)NewCap*=2;
    const int32 OldVerts=InOutAllocatedQuads*4;
    const int32 NewVerts=NewCap*4;
    Vertices.SetNumUninitialized(NewVerts);
    Normals.SetNumUninitialized(NewVerts);
    UV.SetNumUninitialized(NewVerts);
    Colors.SetNumUninitialized(NewVerts);
    Tangents.SetNumUninitialized(NewVerts);
    Triangles.SetNumUninitialized(NewCap*6);
    const FVector SafePt=DegeneratePt.ContainsNaN()?FVector::ZeroVector:DegeneratePt;
    const FLinearColor ZeroCol(0.f,0.f,0.f,0.f);
    const FProcMeshTangent Tan(1.f,0.f,0.f);
    const int32 ClearVertStart=FMath::Max(OldVerts,AlreadyWrittenQuads*4);
    for(int32 V=0;V<NewVerts;++V)
    {
        if(V>=ClearVertStart)
        {
            Vertices[V]=SafePt;
            Colors[V]=ZeroCol;
        }
        if(V>=OldVerts)
        {
            Normals[V]=FVector::UpVector;
            UV[V]=FVector2D::ZeroVector;
            Tangents[V]=Tan;
        }
    }
    for(int32 Q=InOutAllocatedQuads;Q<NewCap;++Q)
    {
        const int32 B=Q*4,T=Q*6;
        Triangles[T+0]=B;Triangles[T+1]=B+1;Triangles[T+2]=B+2;
        Triangles[T+3]=B;Triangles[T+4]=B+2;Triangles[T+5]=B+3;
    }
    InOutAllocatedQuads=NewCap;
    InOutActiveQuads=AlreadyWrittenQuads;
    if(OutRebuildCounter)++(*OutRebuildCounter);
    Mesh->CreateMeshSection_LinearColor(SectionIndex,Vertices,Triangles,Normals,UV,Colors,Tangents,false);
}

struct FFastQuadWriter
{
    TArray<FVector>& Vertices;
    TArray<FLinearColor>& Colors;
    int32 QuadCount=0;
    FORCEINLINE void Reset(){QuadCount=0;}
    FORCEINLINE void AddQuad(const FVector& P0,const FVector& P1,const FVector& P2,const FVector& P3,const FLinearColor& Color)
    {
        const int32 B=(QuadCount++)*4;
        if(B+4>Vertices.Num())
        {
            const int32 GrowVerts=FMath::Max(B+4,Vertices.Num()*2);
            Vertices.SetNumUninitialized(GrowVerts);
            Colors.SetNumUninitialized(GrowVerts);
        }
        Vertices[B+0]=P0;Vertices[B+1]=P1;Vertices[B+2]=P2;Vertices[B+3]=P3;
        Colors[B+0]=Color;Colors[B+1]=Color;Colors[B+2]=Color;Colors[B+3]=Color;
    }
};
}

void AStoryDirector::InitMapSelection()
{
    SelectionMesh=NewObject<UProceduralMeshComponent>(this,TEXT("MapSelection"));
    SelectionMesh->RegisterComponent();SelectionMesh->SetWorldLocation(FVector::ZeroVector);
    SelectionMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
    SelectionMesh->SetCastShadow(false);
    SelectionMesh->SetReceivesDecals(false);
    SelectionMesh->bAffectDynamicIndirectLighting=false;
    SelectionMesh->bAffectDistanceFieldLighting=false;
    SelectionMesh->bUseAsOccluder=false;
    SelectionMesh->SetBoundsScale(16.f);
    SelectionMesh->SetTranslucentSortPriority(100);
    UMaterialInterface* GroundUiMat=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/Shared/UI/M_DragonGroundUI.M_DragonGroundUI"));
    SelectionMesh->SetMaterial(0,GroundUiMat);
    SelectionMesh->SetMaterial(1,GroundUiMat);

    SelectionSec0Key=FSelectionRangeCacheKey{};
    SelectionSec0AllocatedQuads=0;SelectionSec0ActiveQuads=0;
    SelectionSec1AllocatedQuads=0;SelectionSec1ActiveQuads=0;
    const FVector RawDegeneratePt(Origin.X,Origin.Y,CamZ-500.f);
    const FVector DegeneratePt=RawDegeneratePt.ContainsNaN()?FVector::ZeroVector:RawDegeneratePt;
    EnsureSectionCapacity(SelectionMesh,0,2048,0,2048,DegeneratePt,SelectionSec0AllocatedQuads,SelectionSec0ActiveQuads,
        Sec0Vertices,Sec0Triangles,Sec0Normals,Sec0UV,Sec0Colors,Sec0Tangents,nullptr);
    EnsureSectionCapacity(SelectionMesh,1,2048,0,2048,DegeneratePt,SelectionSec1AllocatedQuads,SelectionSec1ActiveQuads,
        Sec1Vertices,Sec1Triangles,Sec1Normals,Sec1UV,Sec1Colors,Sec1Tangents,nullptr);

    TerrainTarget=NewObject<UTextureRenderTarget2D>(this);TerrainTarget->InitAutoFormat(192,192);
    TerrainCapture=NewObject<USceneCaptureComponent2D>(this,TEXT("TerrainPreview"));TerrainCapture->RegisterComponent();
    TerrainCapture->TextureTarget=TerrainTarget;TerrainCapture->CaptureSource=SCS_FinalColorLDR;
    TerrainCapture->bCaptureEveryFrame=false;TerrainCapture->bCaptureOnMovement=false;TerrainCapture->FOVAngle=42;
    TerrainCapture->bAlwaysPersistRenderingState=true;
    TerrainCapture->ShowFlags.SetDynamicShadows(false);
    TerrainCapture->ShowFlags.SetGlobalIllumination(false);
    TerrainCapture->ShowFlags.SetLumenGlobalIllumination(false);
    TerrainCapture->ShowFlags.SetLumenReflections(false);
    TerrainCapture->ShowFlags.SetReflectionEnvironment(false);
    TerrainCapture->ShowFlags.SetScreenSpaceReflections(false);
    TerrainCapture->ShowFlags.SetAmbientOcclusion(false);
    TerrainCapture->ShowFlags.SetDistanceFieldAO(false);
    TerrainCapture->ShowFlags.SetVolumetricFog(false);
    TerrainCapture->ShowFlags.SetFog(false);
    TerrainCapture->ShowFlags.SetAtmosphere(false);
    TerrainCapture->ShowFlags.SetBloom(false);
    TerrainCapture->ShowFlags.SetMotionBlur(false);
    TerrainCapture->ShowFlags.SetDepthOfField(false);
    TerrainCapture->ShowFlags.SetSeparateTranslucency(false);
    TerrainCapture->ShowFlags.SetParticles(false);
    TerrainCapture->HiddenComponents.Add(SelectionMesh);
    TerrainBrush.SetResourceObject(TerrainTarget);TerrainBrush.ImageSize=FVector2D(96,96);TerrainBrush.DrawAs=ESlateBrushDrawType::Image;
}
const FSlateBrush* AStoryDirector::TerrainPreviewBrush()const
{return TerrainTarget?&TerrainBrush:nullptr;}

void AStoryDirector::UpdateTerrainPreview(float Dt)
{
    if(!TerrainCapture || !TacticalState || !Cam.IsValid())return;
    TerrainCaptureClock+=Dt;
    if(bTacticalReady)
    {
        const TSharedPtr<FJsonObject>* StoryPtr=nullptr;
        if(TacticalState->TryGetObjectField(TEXT("story"),StoryPtr) && StoryPtr && (*StoryPtr).IsValid())
        {
            if((*StoryPtr)->GetBoolField(TEXT("source_movement_active")) ||
               (*StoryPtr)->GetBoolField(TEXT("external_source_focus")) ||
               (*StoryPtr)->GetBoolField(TEXT("source_reward_active")))
                return;
        }
        const TSharedPtr<FJsonObject>* MenuPtr=nullptr;
        if(TacticalState->TryGetObjectField(TEXT("source_menu"),MenuPtr) && MenuPtr && (*MenuPtr).IsValid() && (*MenuPtr)->GetBoolField(TEXT("active")))
        {
            const int32 MenuPage=(*MenuPtr)->GetIntegerField(TEXT("page"));
            if(MenuPage>=2)return;
        }
    }
    const auto Cursor=TacticalState->GetObjectField(TEXT("cursor"));
    const FIntPoint Cell(Cursor->GetIntegerField(TEXT("x")),Cursor->GetIntegerField(TEXT("y")));
    // Keep the tiny view current for character animation and initial shader/texture readiness.
    if(TerrainCaptureClock<(Cell==LastTerrainCell?.5f:.18f))return;
    LastTerrainCell=Cell;TerrainCaptureClock=0;
    auto* PC=GetWorld()?GetWorld()->GetFirstPlayerController():nullptr;
    auto* Viewport=(GEngine&&GEngine->GameViewport)?GEngine->GameViewport->Viewport:nullptr;
    if(!PC || !PC->GetLocalPlayer() || !Viewport)return;
    FSceneViewProjectionData Projection;if(!PC->GetLocalPlayer()->GetProjectionData(Viewport,Projection))return;
    const FMatrix ViewProj=Projection.ComputeViewProjectionMatrix();
    const FIntRect ViewRect=Projection.GetConstrainedViewRect();
    const double ViewW=FMath::Max(1,ViewRect.Width()),ViewH=FMath::Max(1,ViewRect.Height());
    auto ProjectFast=[&](const FVector& WorldPos)->FVector2D
    {
        const FPlane R=ViewProj.TransformFVector4(FVector4(WorldPos,1.0));
        if(R.W<=1e-6)return FVector2D::ZeroVector;
        const double InvW=1.0/R.W;
        return FVector2D(ViewRect.Min.X+(0.5+R.X*0.5*InvW)*ViewW,ViewRect.Min.Y+(0.5-R.Y*0.5*InvW)*ViewH);
    };
    FVector CenterWorld=CellToWorld(Cell.X,Cell.Y);CenterWorld.Z=CursorGroundZ(Cell.X,Cell.Y)+3.f;
    FVector2D Center=ProjectFast(CenterWorld);float MinX=MAX_flt,MaxX=-MAX_flt;
    const float CellBaseZ=CursorGroundZ(Cell.X,Cell.Y);
    for(const auto Offset:{FVector2D(-.5,-.5),FVector2D(.5,-.5),FVector2D(.5,.5),FVector2D(-.5,.5)})
    {
        FVector P=CellToWorld(Cell.X+Offset.X,Cell.Y+Offset.Y);P.Z=CellBaseZ;
        const FVector2D Screen=ProjectFast(P);
        MinX=FMath::Min(MinX,float(Screen.X));MaxX=FMath::Max(MaxX,float(Screen.X));
    }
    bool Occupied=false;for(const auto& V:TacticalState->GetArrayField(TEXT("units")))
    {const auto U=V->AsObject(),C=U->GetObjectField(TEXT("cell"));Occupied|=U->GetBoolField(TEXT("alive"))&&C->GetIntegerField(TEXT("x"))==Cell.X&&C->GetIntegerField(TEXT("y"))==Cell.Y;}
    const float Crop=FMath::Max(32.f,(MaxX-MinX)*(Occupied?1.7f:1.25f));if(Occupied)Center.Y-=Crop*.28f;
    const FVector2D Size(Viewport->GetSizeXY());
    if(Size.X<=1.f || Size.Y<=1.f)return;
    FMatrix CropMatrix=FMatrix::Identity;CropMatrix.M[0][0]=Size.X/Crop;CropMatrix.M[1][1]=Size.Y/Crop;
    CropMatrix.M[3][0]=-(Center.X*2/Size.X-1)*Size.X/Crop;
    CropMatrix.M[3][1]=-(1-Center.Y*2/Size.Y)*Size.Y/Crop;
    TerrainCapture->bUseCustomProjectionMatrix=true;TerrainCapture->CustomProjectionMatrix=Projection.ProjectionMatrix*CropMatrix;
    TerrainCapture->SetWorldLocationAndRotation(Cam->GetActorLocation(),Cam->GetActorRotation());
    TerrainCapture->FOVAngle=Cam->GetCineCameraComponent()->GetHorizontalFieldOfView();
    TerrainCapture->CaptureScene();
}

void AStoryDirector::UpdateMapSelection()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();
    if((GI && GI->MapEffectsBusy()) || IsStoryCutsceneState(TacticalState) || IsRitualActive())
    {
        if(SelectionMesh && SelectionMesh->IsVisible())SelectionMesh->SetVisibility(false);
        return;
    }
    if(SelectionMesh && !SelectionMesh->IsVisible())SelectionMesh->SetVisibility(true);
    if(!SelectionMesh || !TacticalState)return;

    FIntPoint ViewportSize(3840,2160);
    FIntRect ViewRect(0,0,3840,2160);
    FVector CamLoc=Cam.IsValid()?Cam->GetActorLocation():(CellToWorld(CamCell.X+6.f,CamCell.Y+3.5f)+FVector(-600.f,-600.f,1500.f));
    FRotator CamRot=Cam.IsValid()?Cam->GetActorRotation():FRotator(-CamPitch,0.f,0.f);
    float ActiveFov=Cam.IsValid()&&Cam->GetCineCameraComponent()?Cam->GetCineCameraComponent()->GetHorizontalFieldOfView():CamFov;
    FMatrix ViewProj=FMatrix::Identity;
    bool bGotEngineProjection=false;
    if(GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport && GetWorld())
    {
        FViewport* Viewport=GEngine->GameViewport->Viewport;
        const FIntPoint RawSize=Viewport->GetSizeXY();
        if(RawSize.X>0 && RawSize.Y>0)ViewportSize=RawSize;
        if(APlayerController* PC=GetWorld()->GetFirstPlayerController(); PC && PC->GetLocalPlayer())
        {
            FSceneViewProjectionData Projection;
            if(PC->GetLocalPlayer()->GetProjectionData(Viewport,Projection))
            {
                ViewProj=Projection.ComputeViewProjectionMatrix();
                ViewRect=Projection.GetConstrainedViewRect();
                bGotEngineProjection=true;
            }
        }
    }
    if(!bGotEngineProjection)
    {
        ViewRect=FIntRect(0,0,ViewportSize.X,ViewportSize.Y);
        const FMatrix ViewMatrix=FTranslationMatrix(-CamLoc)*FInverseRotationMatrix(CamRot)*FMatrix(
            FPlane(0,0,1,0),
            FPlane(1,0,0,0),
            FPlane(0,1,0,0),
            FPlane(0,0,0,1));
        const float HalfFovRad=FMath::DegreesToRadians(FMath::Max(1.f,ActiveFov)*0.5f);
        const float Aspect=float(ViewportSize.X)/FMath::Max(1.f,float(ViewportSize.Y));
        const FMatrix ProjMatrix=FReversedZPerspectiveMatrix(HalfFovRad,Aspect,1.0f,10.0f);
        ViewProj=ViewMatrix*ProjMatrix;
    }

    const double ViewW=FMath::Max(1,ViewRect.Width()),ViewH=FMath::Max(1,ViewRect.Height());
    const float Scale=float(ViewportSize.Y)/1080.f;
    auto ProjectFast=[&](const FVector& WorldPos)->FVector2D
    {
        const FPlane R=ViewProj.TransformFVector4(FVector4(WorldPos,1.0));
        if(R.W<=1e-6)return FVector2D::ZeroVector;
        const double InvW=1.0/R.W;
        return FVector2D(ViewRect.Min.X+(0.5+R.X*0.5*InvW)*ViewW,ViewRect.Min.Y+(0.5-R.Y*0.5*InvW)*ViewH);
    };
    auto MakeCellCorners=[&](int32 CX,int32 CY,float Inset,FVector OutCorners[4])
    {
        const float Ext=0.5f-Inset;
        const float BaseZ=CursorGroundZ(CX,CY);
        const float Blend=FMath::Clamp(Ext*2.f,0.f,1.f);
        static constexpr int32 CornerSign[4][2]={{-1,-1},{1,-1},{1,1},{-1,1}};
        for(int32 I=0;I<4;++I)
        {
            const int32 SX=CornerSign[I][0],SY=CornerSign[I][1];
            float SumZ=BaseZ;
            int32 CountZ=1;
            const float Z10=CursorGroundZ(CX+SX,CY);
            if(FMath::Abs(Z10-BaseZ)<=45.f){SumZ+=Z10;++CountZ;}
            const float Z01=CursorGroundZ(CX,CY+SY);
            if(FMath::Abs(Z01-BaseZ)<=45.f){SumZ+=Z01;++CountZ;}
            const float Z11=CursorGroundZ(CX+SX,CY+SY);
            if(FMath::Abs(Z11-BaseZ)<=45.f){SumZ+=Z11;++CountZ;}
            float AvgZ=SumZ/float(CountZ);
            if(bSnowGroundUi)AvgZ=FMath::Max(AvgZ,BaseZ-6.f);
            const float CornerZ=FMath::Lerp(BaseZ,AvgZ,Blend)+(bSnowGroundUi?8.5f:6.f);
            FVector P=CellToWorld(CX+float(SX)*Ext,CY+float(SY)*Ext);
            P.Z=CornerZ;
            OutCorners[I]=P;
        }
    };
    auto EmitLine=[&](FFastQuadWriter& Writer,const FVector& A,const FVector& B,float Width,const FLinearColor& Color)
    {
        const FVector Normal=FVector::CrossProduct((B-A).GetSafeNormal(),FVector::UpVector);
        const FVector Mid=(A+B)*0.5f;
        const FVector2D P0=ProjectFast(Mid),P1=ProjectFast(Mid+Normal);
        const FVector Side=Normal*(Width*Scale/float(FMath::Max(0.01,(P1-P0).Size())))*0.5f;
        Writer.AddQuad(A-Side,A+Side,B+Side,B-Side,Color);
    };
    auto EmitGlow=[&](FFastQuadWriter& Writer,FVector A,FVector B,float Width,FLinearColor Halo,FLinearColor Core,float K=1.f)
    {
        // CC hud_video.glowline: broad halo, inner halo, bright thin core.
        Halo.A=0.12f*K;EmitLine(Writer,A,B,Width+10.f,Halo);
        Halo.A=0.22f*K;EmitLine(Writer,A,B,Width+4.f,Halo);
        Core.A=K;A.Z+=0.05f;B.Z+=0.05f;EmitLine(Writer,A,B,Width,Core);
    };

    const auto Cursor=TacticalState->GetObjectField(TEXT("cursor"));
    const int32 X=Cursor->GetIntegerField(TEXT("x")),Y=Cursor->GetIntegerField(TEXT("y"));
    const bool bModalFx=(ItemFxUiDiagnostics&&ItemFxUiDiagnostics->GetBoolField(TEXT("active")))
        ||(LevelUpUiDiagnostics&&LevelUpUiDiagnostics->GetBoolField(TEXT("active")));
    int32 Mode=0;
    TacticalState->GetObjectField(TEXT("player_target_selection"))->TryGetNumberField(TEXT("source_cursor_mode"),Mode);
    if(bModalFx)Mode=0;
    const auto Field=TacticalState->GetObjectField(TEXT("field_presentation"));
    const auto Target=TacticalState->GetObjectField(TEXT("player_target_selection"));
    const bool Aiming=!bModalFx && Target->GetBoolField(TEXT("active"));
    int32 SelectorMode=0;Target->TryGetNumberField(TEXT("selector_mode"),SelectorMode);
    const bool bTeleportDestination=Aiming && SelectorMode==6;
    const bool bTeleportCursorInvalid=bTeleportDestination && Target->HasField(TEXT("cursor_accepted")) && !Target->GetBoolField(TEXT("cursor_accepted"));
    int32 Camp=0;Target->TryGetNumberField(TEXT("camp_selector"),Camp);
    bool Friendly=Aiming && (Camp!=0 || bTeleportDestination);
    const auto Menu=TacticalState->GetObjectField(TEXT("source_menu"));
    const bool Preview=!bModalFx && Menu->GetBoolField(TEXT("active"))&&Menu->GetIntegerField(TEXT("page"))==3;

    TArray<FIntPoint> SortedRange;
    TSet<FIntPoint> RangeSet;
    if(Preview)
    {
        const auto& Rows=Menu->GetArrayField(TEXT("rows"));const int32 Selected=Menu->GetIntegerField(TEXT("selected"));
        if(Rows.IsValidIndex(Selected) && Rows[Selected]->AsObject()->GetBoolField(TEXT("skill"))==bCastSkillsTab)
        {
            const auto Spell=Rows[Selected]->AsObject();Friendly=!Spell->GetBoolField(TEXT("enemy"));
            FIntPoint OriginCell(X,Y);
            for(const auto& V:TacticalState->GetArrayField(TEXT("units")))if(V->AsObject()->GetIntegerField(TEXT("slot"))==Menu->GetIntegerField(TEXT("runtime_slot")))
            {const auto C=V->AsObject()->GetObjectField(TEXT("cell"));OriginCell=FIntPoint(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));break;}
            const int32 Distance=Spell->GetIntegerField(TEXT("distance")),Width=TacticalState->GetIntegerField(TEXT("map_width")),Height=TacticalState->GetIntegerField(TEXT("map_height"));
            const auto& Terrain=Field->GetArrayField(TEXT("terrain_cells"));
            const bool bLine=Spell->GetBoolField(TEXT("line"));
            SortedRange.Reserve(FMath::Min(Width*Height,(2*Distance+1)*(2*Distance+1)));
            for(int32 RY=0;RY<Height;++RY)for(int32 RX=0;RX<Width;++RX)
            {
                const int32 DX=RX-OriginCell.X,DY=RY-OriginCell.Y,D=FMath::Abs(DX)+FMath::Abs(DY);
                if(D>Distance || (bLine && (D==0 || (DX!=0&&DY!=0))))continue;
                if(Terrain.IsValidIndex(RY*Width+RX)&&Terrain[RY*Width+RX]->AsNumber()!=1)
                {
                    const FIntPoint Pt(RX,RY);
                    SortedRange.Add(Pt);
                    RangeSet.Add(Pt);
                }
            }
        }
    }
    else if(bTeleportDestination)
    {
        const TArray<TSharedPtr<FJsonValue>>* ValidCells=nullptr;
        if(Target->TryGetArrayField(TEXT("valid_cells"),ValidCells) && ValidCells && ValidCells->Num()>0)
        {
            SortedRange.Reserve(ValidCells->Num());
            RangeSet.Reserve(ValidCells->Num());
            for(const auto& V:*ValidCells)
            {
                const auto C=V->AsObject();
                const FIntPoint Pt(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
                SortedRange.Add(Pt);
                RangeSet.Add(Pt);
            }
            SortedRange.Sort([](const FIntPoint& A,const FIntPoint& B){return A.Y!=B.Y?A.Y<B.Y:A.X<B.X;});
        }
    }
    else if(!bModalFx)
    {
        const auto& SelCells=Field->GetArrayField(TEXT("selected_cells"));
        if(SelCells.Num()>0)
        {
            SortedRange.Reserve(SelCells.Num());
            RangeSet.Reserve(SelCells.Num());
            for(const auto& V:SelCells)
            {
                const auto C=V->AsObject();
                const FIntPoint Pt(C->GetIntegerField(TEXT("x")),C->GetIntegerField(TEXT("y")));
                SortedRange.Add(Pt);
                RangeSet.Add(Pt);
            }
            SortedRange.Sort([](const FIntPoint& A,const FIntPoint& B){return A.Y!=B.Y?A.Y<B.Y:A.X<B.X;});
        }
    }

    // --- Section 0: Static/Cached Movement & Spell Range Fill + Perimeter ---
    // Batch 205: relax camera tolerance from 0.05 cm to 15 cm so smooth tactical camera settling
    // does not force redundant 8,192-vertex Section 0 re-uploads while preserving pixel-exact screen line widths.
    const bool bSec0Unchanged=SelectionSec0Key.bValid &&
        SelectionSec0Key.bAiming==Aiming &&
        SelectionSec0Key.bPreview==Preview &&
        SelectionSec0Key.bFriendly==Friendly &&
        SelectionSec0Key.bSnow==bSnowGroundUi &&
        SelectionSec0Key.ViewportSize==ViewportSize &&
        SelectionSec0Key.CamLoc.Equals(CamLoc,15.0f) &&
        SelectionSec0Key.CamRot.Equals(CamRot,0.15f) &&
        FMath::IsNearlyEqual(SelectionSec0Key.CamFov,ActiveFov,0.05f) &&
        SelectionSec0Key.SortedCells==SortedRange;

    const FVector RawDegPt(Origin.X,Origin.Y,CamZ-500.f);
    const FVector DegeneratePt=RawDegPt.ContainsNaN()?FVector::ZeroVector:RawDegPt;
    const FLinearColor ZeroCol(0.f,0.f,0.f,0.f);
    const FIntPoint Neighbors[4]={{0,-1},{1,0},{0,1},{-1,0}};

    if(!bSec0Unchanged)
    {
        SelectionSec0Key.bValid=true;
        SelectionSec0Key.SortedCells=SortedRange;
        SelectionSec0Key.bAiming=Aiming;
        SelectionSec0Key.bPreview=Preview;
        SelectionSec0Key.bFriendly=Friendly;
        SelectionSec0Key.bSnow=bSnowGroundUi;
        SelectionSec0Key.ViewportSize=ViewportSize;
        SelectionSec0Key.CamLoc=CamLoc;
        SelectionSec0Key.CamRot=CamRot;
        SelectionSec0Key.CamFov=ActiveFov;

        FFastQuadWriter Sec0Writer{Sec0Vertices,Sec0Colors,0};
        if(SortedRange.Num()>0)
        {
            if(bSnowGroundUi)
            {
                const float K=Aiming?0.72f:1.f;
                const FLinearColor FillColor=(Aiming||Preview)
                    ?(Friendly?RGB(12,158,88,0.38f*K):RGB(214,38,28,0.38f*K))
                    :RGB(14,78,208,0.36f);
                const FLinearColor GridLineColor=(Aiming||Preview)
                    ?(Friendly?RGB(6,92,50,0.34f*K):RGB(132,18,14,0.34f*K))
                    :RGB(8,48,148,0.34f);
                const FLinearColor OuterDarkColor=(Aiming||Preview)
                    ?(Friendly?RGB(4,38,22,0.78f*K):RGB(44,8,10,0.78f*K))
                    :RGB(6,18,54,0.78f*K);
                const FLinearColor OuterCoreColor=(Aiming||Preview)
                    ?(Friendly?RGB(46,228,138,0.98f*K):RGB(255,88,68,0.98f*K))
                    :RGB(42,156,255,0.98f*K);
                FVector InnerQ[4],OuterQ[4];
                for(const FIntPoint& Cell:SortedRange)
                {
                    MakeCellCorners(Cell.X,Cell.Y,0.065f,InnerQ);
                    Sec0Writer.AddQuad(InnerQ[0],InnerQ[1],InnerQ[2],InnerQ[3],FillColor);
                    for(int32 I=0;I<4;++I)
                    {
                        FVector GA=InnerQ[I],GB=InnerQ[(I+1)%4];
                        GA.Z+=0.02f;GB.Z+=0.02f;
                        EmitLine(Sec0Writer,GA,GB,1.25f,GridLineColor);
                    }
                    bool bHasOuterEdge=false;
                    for(int32 I=0;I<4;++I)if(!RangeSet.Contains(Cell+Neighbors[I])){bHasOuterEdge=true;break;}
                    if(bHasOuterEdge)
                    {
                        MakeCellCorners(Cell.X,Cell.Y,0.f,OuterQ);
                        for(int32 I=0;I<4;++I)
                            if(!RangeSet.Contains(Cell+Neighbors[I]))
                            {
                                FVector EA=OuterQ[I],EB=OuterQ[(I+1)%4];
                                EA.Z+=0.04f;EB.Z+=0.04f;
                                EmitLine(Sec0Writer,EA,EB,5.4f,OuterDarkColor);
                            }
                        for(int32 I=0;I<4;++I)
                            if(!RangeSet.Contains(Cell+Neighbors[I]))
                            {
                                FVector EA=OuterQ[I],EB=OuterQ[(I+1)%4];
                                EA.Z+=0.08f;EB.Z+=0.08f;
                                EmitLine(Sec0Writer,EA,EB,2.4f,OuterCoreColor);
                            }
                    }
                }
            }
            else
            {
                const float K=Aiming?0.6f:1.f;
                const FLinearColor FillColor=(Aiming||Preview)?(Friendly?RGB(100,230,165,84.f*K/255.f):RGB(255,110,80,84.f*K/255.f)):RGB(120,185,255,0.16f);
                FLinearColor EdgeColor=FillColor;EdgeColor.A=170.f*K/255.f;
                FVector InnerQ[4],OuterQ[4];
                for(const FIntPoint& Cell:SortedRange)
                {
                    MakeCellCorners(Cell.X,Cell.Y,0.07f,InnerQ);
                    Sec0Writer.AddQuad(InnerQ[0],InnerQ[1],InnerQ[2],InnerQ[3],FillColor);
                    bool bHasOuterEdge=false;
                    for(int32 I=0;I<4;++I)if(!RangeSet.Contains(Cell+Neighbors[I])){bHasOuterEdge=true;break;}
                    if(bHasOuterEdge)
                    {
                        MakeCellCorners(Cell.X,Cell.Y,0.f,OuterQ);
                        for(int32 I=0;I<4;++I)
                            if(!RangeSet.Contains(Cell+Neighbors[I]))
                                EmitLine(Sec0Writer,OuterQ[I],OuterQ[(I+1)%4],2.f,EdgeColor);
                    }
                }
            }
        }
        const int32 NewSec0Quads=Sec0Writer.QuadCount;
        const int32 PrevSec0Quads=SelectionSec0ActiveQuads;
        if(NewSec0Quads>SelectionSec0AllocatedQuads)
        {
            EnsureSectionCapacity(SelectionMesh,0,NewSec0Quads,NewSec0Quads,2048,DegeneratePt,SelectionSec0AllocatedQuads,SelectionSec0ActiveQuads,
                Sec0Vertices,Sec0Triangles,Sec0Normals,Sec0UV,Sec0Colors,Sec0Tangents,&SelectionSceneProxyRebuildCount);
        }
        else if(NewSec0Quads>0 || PrevSec0Quads>0)
        {
            for(int32 V=NewSec0Quads*4;V<PrevSec0Quads*4;++V)
            {
                Sec0Vertices[V]=DegeneratePt;
                Sec0Colors[V]=ZeroCol;
            }
            SelectionSec0ActiveQuads=NewSec0Quads;
            ++SelectionSection0UpdateCount;
            SelectionMesh->UpdateMeshSection_LinearColor(0,Sec0Vertices,Sec0Normals,Sec0UV,Sec0Colors,Sec0Tangents);
        }
    }

    // --- Section 1: Dynamic Breathing Cursor, AoE Pulse & Ground FX ---
    FFastQuadWriter Sec1Writer{Sec1Vertices,Sec1Colors,0};
    const float T=GetWorld()?GetWorld()->GetTimeSeconds():0.f;
    const float Pulse=0.5f+0.5f*FMath::Sin(2.f*PI*T*1.1f);

    if(Mode>=3 && Mode<=5)
    {
        const int32 R=Mode-2;TSet<FIntPoint> Cells;
        for(int32 DX=-R;DX<=R;++DX)for(int32 DY=-R;DY<=R;++DY)if(FMath::Abs(DX)+FMath::Abs(DY)<=R)Cells.Add(FIntPoint(X+DX,Y+DY));
        FVector Q[4];
        for(const auto& Cell:Cells)
        {
            MakeCellCorners(Cell.X,Cell.Y,0.f,Q);
            Sec1Writer.AddQuad(Q[0],Q[1],Q[2],Q[3],bSnowGroundUi?RGB(238,152,20,(108.f+58.f*Pulse)/255.f):RGB(255,226,110,(95.f+55.f*Pulse)/255.f));
            for(int32 I=0;I<4;++I)if(!Cells.Contains(Cell+Neighbors[I]))
            {
                const FVector A=Q[I],B=Q[(I+1)%4],D=(B-A).GetSafeNormal();const float Length=(B-A).Size();
                if(bSnowGroundUi)
                {
                    FVector DA=A,DB=B;DA.Z+=0.03f;DB.Z+=0.03f;
                    EmitLine(Sec1Writer,DA,DB,6.4f,RGB(8,16,44,0.82f));
                }
                EmitGlow(Sec1Writer,A,B,1.2f,bSnowGroundUi?RGB(245,156,22):RGB(255,200,90),RGB(255,240,200),bSnowGroundUi?0.72f:0.5f);
                const FVector2D PA=ProjectFast(A),PB=ProjectFast(B);
                const float WorldPerPixel=Length/float(FMath::Max(1.0,(PB-PA).Size()))*Scale;
                for(float Start=-FMath::Fmod(T*46.f,26.f)*WorldPerPixel;Start<Length;Start+=26.f*WorldPerPixel)
                {
                    const float End=FMath::Min(Length,Start+16.f*WorldPerPixel);
                    if(End>0.f)EmitGlow(Sec1Writer,A+D*FMath::Max(0.f,Start),A+D*End,3.6f,bSnowGroundUi?RGB(248,162,24):RGB(255,196,80),RGB(255,255,245));
                }
            }
        }
    }
    if(Mode>=1 && Mode<=5)
    {
        FVector Q[4];MakeCellCorners(X,Y,0.f,Q);
        const FVector Center=(Q[0]+Q[1]+Q[2]+Q[3])*0.25f;
        const float Breathing=1.04f+0.05f*FMath::Sin(2.f*PI*T*1.1f);
        for(int32 I=0;I<4;++I)Q[I]=Center+(Q[I]-Center)*Breathing;
        if(bSnowGroundUi)
        {
            // High-contrast FF7R snowfield cursor (Ch16 & Ch17):
            // Pass 1 draws continuous deep midnight-navy shadow & crisp dark casing across all 4 corners;
            // Pass 2 draws seamless warm amber-gold mid-glow & bright champagne-gold core on top, so L-corners
            // have zero dark overlap seams and pop cleanly on blinding snow, cobalt movement tiles, and dark ice.
            Sec1Writer.AddQuad(Q[0],Q[1],Q[2],Q[3],RGB(8,24,68,(48.f+24.f*Pulse)/255.f));
            auto EmitSegAtZ=[&](FVector A,FVector B,float ZOff,float W,const FLinearColor& Col)
            {
                A.Z+=ZOff;B.Z+=ZOff;
                EmitLine(Sec1Writer,A,B,W,Col);
            };
            const FLinearColor ShadowCol=RGB(4,12,36,0.38f);
            const FLinearColor CasingCol=bTeleportCursorInvalid?RGB(58,10,12,0.92f):RGB(6,18,54,0.92f);
            const FLinearColor AmberCol =bTeleportCursorInvalid?RGB(242,68,58,0.98f):RGB(246,160,20,0.98f);
            const FLinearColor GoldCore =bTeleportCursorInvalid?RGB(255,212,202,1.0f):RGB(255,242,155,1.0f);
            const float BaseW=3.2f;
            for(int32 Pass=0;Pass<2;++Pass)
            {
                for(int32 I=0;I<4;++I)
                {
                    const FVector P=Q[I],A=Q[(I+3)%4],B=Q[(I+1)%4];
                    if(Mode==2)
                    {
                        const FVector PExt=P+(P-A)*0.024f,BExt=B+(B-P)*0.024f;
                        if(Pass==0)
                        {
                            EmitSegAtZ(PExt,BExt,0.10f,BaseW+9.5f,ShadowCol);
                            EmitSegAtZ(PExt,BExt,0.14f,BaseW+4.8f,CasingCol);
                        }
                        else
                        {
                            EmitSegAtZ(P,B,0.18f,BaseW+1.6f,AmberCol);
                            EmitSegAtZ(P,B,0.22f,BaseW,GoldCore);
                        }
                    }
                    else
                    {
                        const FVector SA=FMath::Lerp(P,A,0.32f),SB=FMath::Lerp(P,B,0.32f);
                        const FVector PCornerA=P+(P-A)*0.022f,PCornerB=P+(P-B)*0.022f;
                        if(Pass==0)
                        {
                            EmitSegAtZ(SA,PCornerA,0.10f,BaseW+9.5f,ShadowCol);
                            EmitSegAtZ(PCornerB,SB,0.10f,BaseW+9.5f,ShadowCol);
                            EmitSegAtZ(SA,PCornerA,0.14f,BaseW+4.8f,CasingCol);
                            EmitSegAtZ(PCornerB,SB,0.14f,BaseW+4.8f,CasingCol);
                        }
                        else
                        {
                            EmitSegAtZ(SA,PCornerA,0.18f,BaseW+1.6f,AmberCol);
                            EmitSegAtZ(PCornerB,SB,0.18f,BaseW+1.6f,AmberCol);
                            EmitSegAtZ(SA,PCornerA,0.22f,BaseW,GoldCore);
                            EmitSegAtZ(PCornerB,SB,0.22f,BaseW,GoldCore);
                        }
                    }
                }
            }
        }
        else
        {
            const FLinearColor CursorFill=bTeleportCursorInvalid
                ?RGB(255,86,70,42.f/255.f)
                :(bTeleportDestination?RGB(108,242,174,40.f/255.f):RGB(150,205,255,34.f/255.f));
            const FLinearColor CursorHalo=bTeleportCursorInvalid
                ?RGB(255,76,62)
                :(bTeleportDestination?RGB(88,238,166):RGB(110,175,255));
            const FLinearColor CursorCore=bTeleportCursorInvalid
                ?RGB(255,218,210)
                :(bTeleportDestination?RGB(224,255,240):RGB(224,240,255));
            Sec1Writer.AddQuad(Q[0],Q[1],Q[2],Q[3],CursorFill);
            for(int32 I=0;I<4;++I)
            {
                const FVector P=Q[I],A=Q[(I+3)%4],B=Q[(I+1)%4];
                if(Mode==2)EmitGlow(Sec1Writer,P,B,3.f,CursorHalo,CursorCore);
                else
                {
                    EmitGlow(Sec1Writer,FMath::Lerp(P,A,0.3f),P,3.f,CursorHalo,CursorCore);
                    EmitGlow(Sec1Writer,P,FMath::Lerp(P,B,0.3f),3.f,CursorHalo,CursorCore);
                }
            }
        }
    }

    const float TreasureAge=T-TreasureFxAt;
    const bool bWantTreasureFx=(TreasureFxAt>=0.f && TreasureAge>=0.f && TreasureAge<0.9f);
    if(bWantTreasureFx || GroundFxEvents.Num()>0)
    {
        static const struct FCircleLut
        {
            float Cos[65];
            float Sin[65];
            FCircleLut()
            {
                for(int32 I=0;I<=64;++I)
                {
                    const float Ang=float(I)*(2.f*PI/64.f);
                    Cos[I]=FMath::Cos(Ang);
                    Sin[I]=FMath::Sin(Ang);
                }
            }
        } Lut;

        const FMatrix InvViewProj=ViewProj.InverseFast();
        auto DeprojectToZ=[&](double ScreenX,double ScreenY,double PlaneZ)->FVector
        {
            const double NX=((ScreenX-ViewRect.Min.X)/ViewW)*2.0-1.0;
            const double NY=1.0-((ScreenY-ViewRect.Min.Y)/ViewH)*2.0;
            const FVector4 NearH=InvViewProj.TransformFVector4(FVector4(NX,NY,1.0,1.0));
            const FVector4 FarH =InvViewProj.TransformFVector4(FVector4(NX,NY,0.01,1.0));
            const FVector Start=FVector(NearH)/FMath::Max(1e-8,double(NearH.W));
            const FVector End  =FVector(FarH)/FMath::Max(1e-8,double(FarH.W));
            const FVector Dir  =End-Start;
            if(FMath::IsNearlyZero(Dir.Z))return FVector(Start.X,Start.Y,PlaneZ);
            return Start+Dir*((PlaneZ-Start.Z)/Dir.Z);
        };
        auto Ease=[](float V){V=FMath::Clamp(V,0.f,1.f);return V*V*(3.f-2.f*V);};

        if(bWantTreasureFx)
        {
            const float U=1.f-FMath::Pow(1.f-FMath::Clamp(TreasureAge/0.7f,0.f,1.f),3.f);
            const float Alpha=(1.f-Ease((TreasureAge-0.35f)/0.55f))*FMath::Min(1.f,TreasureAge/0.08f);
            FVector Q[4];MakeCellCorners(TreasureFxCell.X,TreasureFxCell.Y,0.05f,Q);
            float Min=MAX_flt,Max=-MAX_flt;FVector2D Center=FVector2D::ZeroVector;
            for(int32 I=0;I<4;++I){const FVector2D S=ProjectFast(Q[I]);Center+=S*0.25f;Min=FMath::Min(Min,float(S.X));Max=FMath::Max(Max,float(S.X));}
            const float CW=(Max-Min)/FMath::Max(0.01f,Scale),Z=CursorGroundZ(TreasureFxCell.X,TreasureFxCell.Y)+6.2f;
            auto Ground=[&](float PX,float PY){return DeprojectToZ(Center.X+PX*Scale,Center.Y+PY*Scale,Z);};
            const float RX=CW*(0.22f+0.36f*U),RY=RX*0.42f;
            const FVector OriginGround=Ground(0.f,0.f);
            const FLinearColor DiscCol=RGB(255,200,90,0.035f*Alpha);
            for(int32 I=0;I<64;++I)
            {
                const float CA=Lut.Cos[I],SA=Lut.Sin[I],CB=Lut.Cos[I+1],SB=Lut.Sin[I+1];
                EmitGlow(Sec1Writer,Ground(RX*CA,RY*SA),Ground(RX*CB,RY*SB),4.f,RGB(255,200,90),RGB(255,244,214),0.9f*Alpha);
                for(int32 R=0;R<10;++R)
                {
                    const float Radius=1.f-R*0.075f;
                    const FVector P0=Ground(CW*0.42f*Radius*CA,CW*0.18f*Radius*SA);
                    const FVector P1=Ground(CW*0.42f*Radius*CB,CW*0.18f*Radius*SB);
                    Sec1Writer.AddQuad(OriginGround,P0,P1,OriginGround,DiscCol);
                }
            }
        }

        for(int32 EvIdx=GroundFxEvents.Num()-1;EvIdx>=0;--EvIdx)
        {
            const auto& Ev=GroundFxEvents[EvIdx];
            const float Age=T-Ev.StartAt;
            if(Ev.StartAt<0.f || Age>=0.92f){GroundFxEvents.RemoveAt(EvIdx);continue;}
            if(Age<0.f)continue;
            const float U=1.f-FMath::Pow(1.f-FMath::Clamp(Age/0.72f,0.f,1.f),3.f);
            const float Alpha=(1.f-Ease((Age-0.36f)/0.56f))*FMath::Min(1.f,Age/0.08f);
            FVector Q[4];MakeCellCorners(Ev.Cell.X,Ev.Cell.Y,0.05f,Q);
            float Min=MAX_flt,Max=-MAX_flt;FVector2D Center=FVector2D::ZeroVector;
            for(int32 I=0;I<4;++I){const FVector2D S=ProjectFast(Q[I]);Center+=S*0.25f;Min=FMath::Min(Min,float(S.X));Max=FMath::Max(Max,float(S.X));}
            const float CW=(Max-Min)/FMath::Max(0.01f,Scale),Z=CursorGroundZ(Ev.Cell.X,Ev.Cell.Y)+6.2f;
            auto Ground=[&](float PX,float PY){return DeprojectToZ(Center.X+PX*Scale,Center.Y+PY*Scale,Z);};
            const float RX=CW*(0.22f+0.38f*U),RY=RX*0.42f;
            const FVector OriginGround=Ground(0.f,0.f);
            FLinearColor DiscCol=Ev.Halo;DiscCol.A=0.038f*Alpha;
            for(int32 I=0;I<64;++I)
            {
                const float CA=Lut.Cos[I],SA=Lut.Sin[I],CB=Lut.Cos[I+1],SB=Lut.Sin[I+1];
                EmitGlow(Sec1Writer,Ground(RX*CA,RY*SA),Ground(RX*CB,RY*SB),4.f,Ev.Halo,Ev.Core,0.92f*Alpha);
                for(int32 R=0;R<10;++R)
                {
                    const float Radius=1.f-R*0.075f;
                    const FVector P0=Ground(CW*0.42f*Radius*CA,CW*0.18f*Radius*SA);
                    const FVector P1=Ground(CW*0.42f*Radius*CB,CW*0.18f*Radius*SB);
                    Sec1Writer.AddQuad(OriginGround,P0,P1,OriginGround,DiscCol);
                }
            }
        }
    }

    const int32 NewSec1Quads=Sec1Writer.QuadCount;
    const int32 PrevSec1Quads=SelectionSec1ActiveQuads;
    if(NewSec1Quads>SelectionSec1AllocatedQuads)
    {
        EnsureSectionCapacity(SelectionMesh,1,NewSec1Quads,NewSec1Quads,2048,DegeneratePt,SelectionSec1AllocatedQuads,SelectionSec1ActiveQuads,
            Sec1Vertices,Sec1Triangles,Sec1Normals,Sec1UV,Sec1Colors,Sec1Tangents,&SelectionSceneProxyRebuildCount);
    }
    else if(NewSec1Quads>0 || PrevSec1Quads>0)
    {
        for(int32 V=NewSec1Quads*4;V<PrevSec1Quads*4;++V)
        {
            Sec1Vertices[V]=DegeneratePt;
            Sec1Colors[V]=ZeroCol;
        }
        SelectionSec1ActiveQuads=NewSec1Quads;
        ++SelectionSection1UpdateCount;
        SelectionMesh->UpdateMeshSection_LinearColor(1,Sec1Vertices,Sec1Normals,Sec1UV,Sec1Colors,Sec1Tangents);
    }
}

int32 AStoryDirector::GetSelectionTranslucentSortPriorityForTest()const
{
    return SelectionMesh?SelectionMesh->TranslucencySortPriority:0;
}
