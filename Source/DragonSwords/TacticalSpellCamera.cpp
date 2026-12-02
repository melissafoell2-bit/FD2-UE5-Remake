#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Engine/SkeletalMesh.h"
#include "Dom/JsonObject.h"
#include "FixedMapFraming.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "DragonCanvas.h"
#include "StormSpellGeometry.h"
#include "RockPresentation.h"
#include "DragonMapSpellVfx.h"

void AStoryDirector::UpdateMapCastCamera()
{
    auto* GI=GetGameInstance<UDragonGameInstance>();
    if(!GI->MapCastBusy()){bMapCastView=false;MapCastPages.Empty();MapCastPageGoals.Empty();return;}
    if(bMapCastView)
    {
        if(MapSpellVfx&&MapSpellVfx->RockViewHolding()&&MapCastPageGoals.IsValidIndex(MapSpellVfx->RockViewIndex()))MapCastGoal=MapCastPageGoals[MapSpellVfx->RockViewIndex()];
        return;
    }
    if(!bTacticalRosterReady||!Cam.IsValid())return;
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
    if(!Dragon&&!Lightning&&!Rock&&!Blaze&&!Sonic&&!Seraph&&!Fairy&&!Odin&&!Gargoyle)return;
    const bool Storm=GI->CastReceipt().SpellId()==6||GI->CastReceipt().SpellId()==7;
    const FVector Up2D=FVector(-AxisGY.X,-AxisGY.Y,0).GetSafeNormal();
    const double Pitch=FMath::DegreesToRadians(CamPitch),TanX=FMath::Tan(FMath::DegreesToRadians(CamFov*.5));
    const double TanY=TanX/Cam->GetCineCameraComponent()->AspectRatio;
    const FVector Forward=Up2D*FMath::Cos(Pitch)-FVector::UpVector*FMath::Sin(Pitch);
    const FVector Right=FVector::CrossProduct(FVector::UpVector,Up2D),Up=FVector::CrossProduct(Forward,Right);
    const FQuat Basis=FRotationMatrix::MakeFromXY(FVector(-AxisGX.X,-AxisGX.Y,0),FVector(-AxisGY.X,-AxisGY.Y,0)).ToQuat();
    FBox Bounds(ForceInit);TArray<FVector> Points;TArray<FString> UnitBounds;TMap<int32,TArray<FVector>> UnitPoints;
    auto BoxPoints=[&](const FBox& Box)
    {
        Bounds+=Box;
        for(int32 K=0;K<8;++K)Points.Add(FVector((K&1)?Box.Max.X:Box.Min.X,(K&2)?Box.Max.Y:Box.Min.Y,(K&4)?Box.Max.Z:Box.Min.Z));
    };
    auto Add=[&](int32 Slot,const FDragonCastTarget* Recipient)
    {
        const int32* I=TacticalSlots.Find(Slot);if(!I||!Units.IsValidIndex(*I)||!Units[*I].Actor.IsValid())return false;
        const int32 FirstPoint=Points.Num();
        auto Remember=[&](){auto& Out=UnitPoints.FindOrAdd(Slot);for(int32 K=FirstPoint;K<Points.Num();++K)Out.Add(Points[K]);};
        auto* Actor=Units[*I].Actor.Get();auto* Mesh=Actor->GetSkeletalMeshComponent();
        FBox Box=Mesh->GetSkeletalMeshAsset()->GetImportedBounds().GetBox().TransformBy(Mesh->GetComponentTransform());
        const FVector Ground=Actor->GetActorLocation();
        if(!Units[*I].PresentationFocusSocket.IsNone())
        {
            // CC declares a head focus for full-size map dragons. At the
            // fixed map lens their long tail can extend beyond the viewport;
            // keep the actual head/contact and every result visible without
            // changing the accepted model, angle, height or focal length.
            auto* Render=Mesh->GetSkeletalMeshRenderData();auto* Weights=Mesh->GetSkinWeightBuffer(0);
            if(!Render||Render->LODRenderData.IsEmpty()||!Weights||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())
            {GI->FlowError=TEXT("巨型地圖角色缺少已保留的蒙皮取景資料");return false;}
            Mesh->RefreshBoneTransforms();TArray<FMatrix44f> Matrices;TArray<FVector3f> Vertices;
            Mesh->GetCurrentRefToLocalMatrices(Matrices,0);
            USkinnedMeshComponent::ComputeSkinnedPositions(Mesh,Vertices,Matrices,Render->LODRenderData[0],*Weights);
            if(Vertices.IsEmpty()){GI->FlowError=TEXT("巨型地圖角色的當前姿態為空");return false;}
            const TSharedPtr<FJsonObject>* Rigs=nullptr;const TSharedPtr<FJsonObject>* Rig=nullptr;
            TSet<int32> HeadMaterials;
            if(GI->MapSpellData()->TryGetObjectField(TEXT("body_contact_rigs"),Rigs)&&(*Rigs)->TryGetObjectField(Mesh->GetSkeletalMeshAsset()->GetPathName(),Rig))
                for(const auto& M:(*Rig)->GetArrayField(TEXT("framing_material_indices")))HeadMaterials.Add(M->AsNumber());
            int32 Included=0;
            for(const auto& Section:Render->LODRenderData[0].RenderSections)
            {
                if(!HeadMaterials.IsEmpty()&&!HeadMaterials.Contains(Section.MaterialIndex))continue;
                for(uint32 V=Section.BaseVertexIndex;V<Section.BaseVertexIndex+Section.NumVertices;++V)
                {
                    const FVector P=Mesh->GetComponentTransform().TransformPosition(FVector(Vertices[V]));Bounds+=P;++Included;
                    for(int32 K=0;K<8;++K)Points.Add(P+FVector((K&1)?35:-35,(K&2)?35:-35,(K&4)?20:-20));
                }
            }
            if(!Included){GI->FlowError=TEXT("巨型地圖角色缺少已核實的取景材質區域");return false;}
            Box=FBox(Ground,Ground); // Below, keep the same numeral/impact reserve.
        }
        if(Storm||Rock||Blaze||Sonic||Seraph||Fairy||Odin||Gargoyle)
        {
            Box=Box.ExpandBy(FVector(35,35,20));BoxPoints(Box);
            // Contacts are near the ground; numerals are camera-facing
            // billboards. Do not combine their different extrema into a
            // tall200cm-deep volume at every cell of the13-cell diamond.
            const auto Cell=Recipient?Recipient->Unit->GetObjectField(TEXT("cell")):nullptr;
            const FIntPoint CenterCell=GI->CastCenter();
            const FIntPoint Tile=Cell?FIntPoint(CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y"))):FIntPoint::ZeroValue;
            const FVector Contact=Ground+FVector(0,0,50)+(Rock&&Recipient&&Recipient->bMiss?Basis.RotateVector(DragonRock::MissOffset(Tile)):FVector::ZeroVector);
            BoxPoints(FBox(Contact-FVector(75,35,70),Contact+FVector(75,35,70)));
            if(Recipient)
            {
                const auto Style=GI->MapSpellData()->GetObjectField(TEXT("number_style"));
                const FString Key=FString::Printf(TEXT("%d,%d"),CenterCell.X-Cell->GetIntegerField(TEXT("x")),CenterCell.Y-Cell->GetIntegerField(TEXT("y")));
                const double Stagger=(Fairy||Odin||Gargoyle)?(30.*double(FMath::Abs(Tile.X)%2)):(Blaze||Sonic||Seraph)?0.:Rock?DragonRock::NumberStagger(Tile):GI->MapSpellData()->GetObjectField(TEXT("source_targets"))->GetObjectField(Key)->GetNumberField(TEXT("number_stagger_z"));
                const FString Text=Recipient->bMiss?TEXT("MISS"):(Fairy||Odin)?FString::Printf(TEXT("+%lld"),int64(Recipient->SourceReceipt->GetNumberField(TEXT("display_amount")))):FString::Printf(TEXT("-%lld"),(Rock||Seraph||Gargoyle)?int64(Recipient->SourceReceipt->GetNumberField(TEXT("display_amount"))):FMath::Max(int64(0),Recipient->HpBefore-Recipient->HpAfter));
                const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();const auto Font=DragonFonts::Numeral(75);
                const FVector2D Extent=Measure->Measure(Text,Font);
                const double Baseline=FMath::CeilToFloat(Font.Size*(4.f/3.f)*.921f)-Measure->GetMaxCharacterHeight(Font)-Measure->GetBaseline(Font);
                TSet<double> Ages;for(const TCHAR* Curve:{TEXT("rise_curve"),TEXT("scale_curve")})for(const auto& K:Style->GetArrayField(Curve))Ages.Add(K->AsArray()[0]->AsNumber());
                for(double Age:Ages)
                {
                    const double Size=Style->GetNumberField(TEXT("world_size"))*DragonStorm::Curve(Style->GetArrayField(TEXT("scale_curve")),Age)*(Recipient->bBoss?1.2:1.);
                    const FVector Position=Ground+Basis.RotateVector(FVector(0,Style->GetNumberField(TEXT("offset_y")),Style->GetNumberField(TEXT("base_z"))+Stagger+DragonStorm::Curve(Style->GetArrayField(TEXT("rise_curve")),Age)));
                    const double HalfWidth=Extent.X*Size/200.+12+(Odin?28.:0.),Top=Size*.5-Baseline*Size/100.+12,Bottom=Top-Extent.Y*Size/100.-24;
                    for(double X:{-HalfWidth,HalfWidth})for(double Y:{Bottom,Top}){const FVector Point=Position+Right*X+Up*Y;Points.Add(Point);Bounds+=Point;}
                }
            }
            UnitBounds.Add(FString::Printf(TEXT("slot%d:body%s+nativeCCnumeral"),Slot,*Box.ToString()));
            Remember();return true;
        }
        // Include the entire CC numeral at its peak bounce/rise, plus the
        // local impact. Accepted GS05 sky bolts enter through the top edge;
        // fitting their entire aerial origin changes that composition.
        // Mesh bounds still include large bodies; live checks also cover
        // every actual CC numeral, including its last rising frame.
        Box+=Ground+FVector(-100,-100,0);Box+=Ground+FVector(100,100,Recipient?350:240);
        Box=Box.ExpandBy(FVector(35,35,20));
        UnitBounds.Add(FString::Printf(TEXT("slot%d:%s"),Slot,*Box.ToString()));
        // Preserve which height belongs to which unit. A single union box
        // invents tall corners over distant short units and can falsely
        // reject a dragon that fits with a simple horizontal translation.
        BoxPoints(Box);
        Remember();return true;
    };
    for(const auto& R:GI->CastReceipt().Results())if(!Add(R.Slot,&R))return;
    if(!GI->CastCaster()||!Add(GI->CastCaster()->GetIntegerField(TEXT("slot")),nullptr))return;
    if(Sonic)
    {
        const auto Cell=GI->CastCaster()->GetObjectField(TEXT("cell"));
        const FIntPoint CasterCell(Cell->GetIntegerField(TEXT("x")),Cell->GetIntegerField(TEXT("y")));
        const FIntPoint CenterCell=GI->CastCenter();
        const FIntPoint RayStep=(CenterCell.X==CasterCell.X)?FIntPoint(0,CenterCell.Y<CasterCell.Y?-1:1):FIntPoint(CenterCell.X<CasterCell.X?-1:1,0);
        auto InMapBounds=[&](const FIntPoint& C)
        {
            return CellZ.Num()>0&&CellZ[0].Num()>0?(C.X>=0&&C.X<CellZ[0].Num()&&C.Y>=0&&C.Y<CellZ.Num()):(C.X>=0&&C.Y>=0);
        };
        for(int32 StepIdx=1;StepIdx<=4;++StepIdx)
        {
            const FIntPoint RayCell=CasterCell+RayStep*StepIdx;
            if(!InMapBounds(RayCell))break;
            FVector RayGround=CellToWorld(RayCell.X,RayCell.Y);RayGround.Z=GroundZ(RayCell.X,RayCell.Y);
            BoxPoints(FBox(RayGround-FVector(45,45,0),RayGround+FVector(45,45,115)));
        }
    }
    auto FitWithMargin=[&](const TArray<FVector>& ViewPoints,FVector& Goal,double Margin)
    {
        if(ViewPoints.IsEmpty())return false;
        FBox ViewBounds(ForceInit);for(const auto& Point:ViewPoints)ViewBounds+=Point;
        const FVector Center=ViewBounds.GetCenter();Goal=Center+Up2D*((Center.Z-CamZ)/FMath::Tan(Pitch));Goal.Z=CamZ;
        FVector Location=Goal-Up2D*FMath::Cos(Pitch)*CamDist+FVector(0,0,FMath::Sin(Pitch)*CamDist);const FVector Before=Location;
        if(!DragonFitFixedMap(ViewPoints,Location,Forward,Right,Up,TanX,TanY,Margin))return false;
        Goal+=Location-Before;
        for(const auto& Corner:ViewPoints)
        {
            const FVector Delta=Corner-Location;const double Depth=FVector::DotProduct(Delta,Forward);
            if(Depth<=0||FMath::Abs(FVector::DotProduct(Delta,Right))>Margin*Depth*TanX+.00001||FMath::Abs(FVector::DotProduct(Delta,Up))>Margin*Depth*TanY+.00001)return false;
        }
        return true;
    };
    auto Fit=[&](const TArray<FVector>& ViewPoints,FVector& Goal){return FitWithMargin(ViewPoints,Goal,.9);};
    FVector Goal;
    if(Fit(Points,Goal))
    {
        TArray<int32> Slots;for(const auto& R:GI->CastReceipt().Results())Slots.Add(R.Slot);
        MapCastPages.Add(MoveTemp(Slots));MapCastPageGoals.Add(Goal);
    }
    else if(Rock)
    {
        // Earth spell ranges can exceed the fixed viewport. Partition only the views,
        // never the committed roster, sequence instances, damage or sound cues.
        const int32 CasterSlot=GI->CastCaster()->GetIntegerField(TEXT("slot"));
        TArray<int32> Slots;for(const auto& R:GI->CastReceipt().Results())Slots.Add(R.Slot);
        Slots.StableSort([&](int32 A,int32 B){return FVector::DotProduct(UnitPoints[A][0],Up2D)<FVector::DotProduct(UnitPoints[B][0],Up2D);});
        TArray<FVector> ViewPoints=UnitPoints[CasterSlot];TArray<int32> Page;
        for(int32 Slot:Slots)
        {
            auto Candidate=ViewPoints;Candidate.Append(UnitPoints[Slot]);FVector CandidateGoal;
            if(!Fit(Candidate,CandidateGoal)&&!Page.IsEmpty())
            {
                MapCastPages.Add(Page);MapCastPageGoals.Add(Goal);Page.Empty();
                ViewPoints=UnitPoints[CasterSlot];Candidate=ViewPoints;Candidate.Append(UnitPoints[Slot]);
            }
            if(!Fit(Candidate,CandidateGoal))
            {
                // A distant recipient need not share every view with the
                // caster. Follow its body/contact/CC numeral using XY only.
                Candidate=UnitPoints[Slot];
                if(!Fit(Candidate,CandidateGoal)&&!FitWithMargin(Candidate,CandidateGoal,.97))
                {
                    FBox SubBounds(ForceInit);for(const auto& Pt:Candidate)SubBounds+=Pt;
                    const FVector SubCenter=SubBounds.GetCenter();
                    CandidateGoal=SubCenter+Up2D*((SubCenter.Z-CamZ)/FMath::Tan(Pitch));CandidateGoal.Z=CamZ;
                }
            }
            Page.Add(Slot);ViewPoints=MoveTemp(Candidate);Goal=CandidateGoal;
        }
        if(!Page.IsEmpty()){MapCastPages.Add(MoveTemp(Page));MapCastPageGoals.Add(Goal);}
    }
    else
    {
        // When caster + distant target cluster exceed the .9 margin (e.g. Uni's range-4/5 炎龍術 / 雷擊術 / 暴風術 / 召喚術),
        // first try a slightly wider .96 margin with both caster and recipients; if still separated across the map,
        // pan XY to frame all committed recipients and floating numerals cleanly without changing angle, height or lens.
        TArray<int32> Slots;TArray<FVector> RecipientView;
        for(const auto& R:GI->CastReceipt().Results()){Slots.Add(R.Slot);RecipientView.Append(UnitPoints[R.Slot]);}
        if(!FitWithMargin(Points,Goal,.96))
        {
            if(RecipientView.IsEmpty())RecipientView=Points;
            if(!Fit(RecipientView,Goal)&&!FitWithMargin(RecipientView,Goal,.97))
            {
                FBox RecBounds(ForceInit);for(const auto& Pt:RecipientView)RecBounds+=Pt;
                const FVector Center=RecBounds.GetCenter();
                Goal=Center+Up2D*((Center.Z-CamZ)/FMath::Tan(Pitch));Goal.Z=CamZ;
            }
        }
        MapCastPages.Add(MoveTemp(Slots));MapCastPageGoals.Add(Goal);
    }
    // Angle, height, lens and distance stay fixed throughout every XY pan.
    MapCastGoal=MapCastPageGoals[0];
    if(Rock&&MapCastPages.Num()>1)
    {
        // Show the caster's gathering and release before following the
        // already committed recipients at the one shared numeral hold.
        const int32 CasterSlot=GI->CastCaster()->GetIntegerField(TEXT("slot"));
        if(!Fit(UnitPoints[CasterSlot],MapCastGoal)){GI->FlowError=TEXT("地系法術施法者在固定機位下無法完整取景");return;}
    }
    bMapCastView=true;
}
