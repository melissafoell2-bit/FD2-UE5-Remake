#include "DragonSpellVfx.h"
#include "StormSpellGeometry.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/SkeletalMesh.h"
#include "CineCameraActor.h"
#include "Rendering/SkeletalMeshRenderData.h"

bool UDragonSpellVfx::PrepareStorm(FString& Error)
{
    const TSharedPtr<FJsonObject>* Definition=nullptr;
    if(!Data->TryGetObjectField(TEXT("storm"),Definition))return true;
    StormData=*Definition;StormHome=Target->GetActorLocation();
    auto* Mesh=Target->GetSkeletalMeshComponent();const TSharedPtr<FJsonObject>* Rig=nullptr;
    if(!StormData->GetObjectField(TEXT("rigs"))->TryGetObjectField(Mesh->GetSkeletalMeshAsset()->GetPathName(),Rig))
    {Error=TEXT("轟雷術受擊角色尚未核實骨骼映射");return false;}
    for(const auto& P:(*Rig)->Values)
    {
        const FName Name(*P.Value->AsString());
        if(!Mesh->DoesSocketExist(Name)){Error=TEXT("轟雷術受擊掛點不存在：")+Name.ToString();return false;}
        StormBones.Add(FString(*P.Key),Name);
        StormLiveBones.Add(FString(*P.Key),Mesh->GetSocketLocation(Name));
    }
    return StormBones.Num()==16;
}

FVector UDragonSpellVfx::StormTargetOffset(double Seconds,bool bHit)const
{
    if(!StormData||!bHit)return FVector::ZeroVector;
    return Rotation.RotateVector(DragonStorm::Position(StormData->GetObjectField(TEXT("body_curves")),Seconds*24)-DragonStorm::V(StormData,TEXT("body_source")));
}

bool UDragonSpellVfx::AppendStormFramingPoints(TArray<FVector>& Points,const FQuat& ViewRotation)
{
    StormHeadFramingVertices=0;
    const TSharedPtr<FJsonObject>* Heads=nullptr;const TArray<TSharedPtr<FJsonValue>>* Slots=nullptr;
    const auto Framing=StormData?StormData:HolyData;
    if(!Framing||!Target.IsValid()||!Framing->TryGetObjectField(TEXT("head_framing"),Heads))return false;
    auto* Mesh=Target->GetSkeletalMeshComponent();auto* Asset=Mesh->GetSkeletalMeshAsset();
    if(!(*Heads)->TryGetArrayField(Asset->GetPathName(),Slots))return false;
    auto* Render=Mesh->GetSkeletalMeshRenderData();auto* Weights=Mesh->GetSkinWeightBuffer(0);
    if(!Render||Render->LODRenderData.IsEmpty()||!Weights||!Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess())return false;
    TSet<FName> Materials;for(const auto& S:*Slots)Materials.Add(FName(*S->AsString()));
    TArray<FMatrix44f> Matrices;Mesh->GetCurrentRefToLocalMatrices(Matrices,0);const auto& LOD=Render->LODRenderData[0];
    FBox ViewBox(ForceInit);
    // The accepted battle dragon is a head/neck composition. Fit the actual
    // animated head, eyes, horns and fur, not its intentionally offscreen tail.
    for(const auto& Section:LOD.RenderSections)
    {
        if(!Asset->GetMaterials().IsValidIndex(Section.MaterialIndex)||!Materials.Contains(Asset->GetMaterials()[Section.MaterialIndex].MaterialSlotName))continue;
        for(uint32 V=Section.BaseVertexIndex;V<Section.BaseVertexIndex+Section.NumVertices;++V)
        {
            const FVector P=Mesh->GetComponentTransform().TransformPosition(FVector(USkinnedMeshComponent::GetSkinnedVertexPosition(Mesh,V,LOD,*Weights,Matrices)));
            ViewBox+=ViewRotation.UnrotateVector(P);++StormHeadFramingVertices;
        }
    }
    if(!ViewBox.IsValid)return false;
    ViewBox=ViewBox.ExpandBy(12.);
    for(int32 K=0;K<8;++K)Points.Add(ViewRotation.RotateVector(FVector((K&1)?ViewBox.Max.X:ViewBox.Min.X,(K&2)?ViewBox.Max.Y:ViewBox.Min.Y,(K&4)?ViewBox.Max.Z:ViewBox.Min.Z)));
    return true;
}

void UDragonSpellVfx::UpdateStorm(bool bHit)
{
    if(!StormData||!Target.IsValid()||!Camera.IsValid())return;
    bStormHit=bHit;StormLiveBones.Empty();
    auto* Mesh=Target->GetSkeletalMeshComponent();
    for(const auto& P:StormBones)StormLiveBones.Add(P.Key,Mesh->GetSocketLocation(P.Value));
    const FTransform Field(Rotation,StormHome-Rotation.RotateVector(SourceTarget));
    const FVector View=Camera->GetActorLocation();
    auto BoneCorrection=[&](const TSharedPtr<FJsonObject>& S)
    {
        const FVector Actual=bHit?StormLiveBones.FindChecked(S->GetStringField(TEXT("bone"))):StormHome+Rotation.RotateVector(FVector(45,0,6));
        return Actual-Field.TransformPosition(DragonStorm::V(S,TEXT("source_bone")));
    };
    auto BeamSample=[&](int32 Index,double At)
    {
        const auto B=StormData->GetArrayField(TEXT("beams"))[Index]->AsObject();const auto& Samples=B->GetArrayField(TEXT("samples"));
        const int32 I=FMath::Clamp(FMath::FloorToInt(At)-B->GetIntegerField(TEXT("start")),0,Samples.Num()-1);
        return Samples[I]->AsObject();
    };
    auto BeamCorrection=[&](int32 Index,double At)
    {
        const double Floor=FMath::FloorToDouble(At);return FMath::Lerp(BoneCorrection(BeamSample(Index,Floor)),BoneCorrection(BeamSample(Index,Floor+1)),At-Floor);
    };
    for(auto& E:Effects)
    {
        const TSharedPtr<FJsonObject>* Desc=nullptr;
        if(!E.Actor.IsValid()||!E.Anchor.IsValid())continue;
        E.bStormAdapted=false;
        if(!E.Definition->TryGetObjectField(TEXT("storm_contact"),Desc))continue;
        const auto D=*Desc;const FString Kind=D->GetStringField(TEXT("kind"));const int32 I=D->GetIntegerField(TEXT("index"));
        const auto Native=E.NativePose;
        // These hidden native scales are a retained pool slot, not a new
        // one-millimetre visible bolt. Never expand them during retargeting.
        const bool bLine=Kind!=TEXT("light")&&(Kind!=TEXT("burst")||D->GetBoolField(TEXT("line")));
        if(bLine&&(Native.GetScale3D().Z<=.00101||Native.GetScale3D().X<=.00101))continue;
        FVector A=Field.TransformPosition(Native.GetLocation()),B=Field.TransformPosition(DragonStorm::End(Native));
        if(Kind==TEXT("beam")||Kind==TEXT("lead")||Kind==TEXT("fork")||Kind==TEXT("light"))
        {
            const double At=Kind==TEXT("lead")?StormData->GetArrayField(TEXT("beams"))[I]->AsObject()->GetNumberField(TEXT("start")):Frame;
            const FVector Delta=BeamCorrection(I,At);
            if(Kind==TEXT("light"))
            {FTransform Desired=Native*Field;Desired.AddToTranslation(Delta*.505);DragonStorm::ApplyParent(E.Anchor.Get(),Native,Desired);E.StormA=Desired.GetLocation();E.StormB=E.StormA;E.bStormAdapted=true;continue;}
            double U=0,V=0;
            if(Kind==TEXT("fork"))U=V=DragonStorm::Curve(D->GetArrayField(TEXT("weights")),Frame);
            else {U=D->GetNumberField(TEXT("a"));V=D->GetNumberField(TEXT("b"));if(Kind==TEXT("lead")){U*=.55;V*=.55;}}
            A+=Delta*U;B+=Delta*V;
        }
        else if(Kind==TEXT("burst"))
        {
            if(!bStormBurstCaptured)
            {
                const FVector Live=bHit?StormLiveBones.FindChecked(TEXT("chest")):StormHome+Rotation.RotateVector(FVector(45,0,6));
                StormBurstOffset=Live-Field.TransformPosition(DragonStorm::V(StormData,TEXT("burst_source_bone")));
                if(Frame>=116)bStormBurstCaptured=true;
            }
            A+=StormBurstOffset;B+=StormBurstOffset;
            if(!D->GetBoolField(TEXT("line")))
            {FTransform Desired=Native*Field;Desired.AddToTranslation(StormBurstOffset);DragonStorm::ApplyParent(E.Anchor.Get(),Native,Desired);continue;}
        }
        else if(Kind==TEXT("crawl"))
        {
            if(!bHit)continue;
            const auto& Samples=StormData->GetArrayField(TEXT("crawls"))[I]->AsObject()->GetArrayField(TEXT("samples"));
            int32 Index=0;
            while(Index+1<Samples.Num()&&Samples[Index+1]->AsObject()->GetNumberField(TEXT("film_frame"))<=Frame)++Index;
            const auto S=Samples[Index]->AsObject(),Next=Samples[FMath::Min(Index+1,Samples.Num()-1)]->AsObject();
            const double Mix=FMath::Clamp((Frame-S->GetNumberField(TEXT("film_frame")))/FMath::Max(1.,Next->GetNumberField(TEXT("film_frame"))-S->GetNumberField(TEXT("film_frame"))),0.,1.);
            auto Correction=[&](const TSharedPtr<FJsonObject>& Sample,int32 K)
            {
                if(!Sample->GetBoolField(TEXT("active")))
                {
                    // GS07 collapses inactive native arcs at the target's
                    // home field. Its active displacement interpolates back
                    // to zero; GS06 retains its accepted chest correction.
                    FString InactiveAnchor;
                    if(StormData->TryGetStringField(TEXT("inactive_crawl_anchor"),InactiveAnchor)&&InactiveAnchor==TEXT("target_home"))
                        return FVector::ZeroVector;
                    return StormLiveBones.FindChecked(TEXT("chest"))-Field.TransformPosition(DragonStorm::V(Sample,TEXT("source_chest")));
                }
                const auto& Pair=Sample->GetArrayField(TEXT("bones"));const FVector P=StormLiveBones.FindChecked(Pair[0]->AsString()),Q=StormLiveBones.FindChecked(Pair[1]->AsString());
                const FVector Axis=(Q-P).GetSafeNormal(),Sight=View-(P+Q)*.5,CV=(Sight-Axis*FVector::DotProduct(Sight,Axis)).GetSafeNormal(),SV=FVector::CrossProduct(Axis,CV);
                const double Scale=FMath::Clamp(FVector::Distance(P,Q)/Sample->GetNumberField(TEXT("source_length")),.4,4.);
                const FVector C=DragonStorm::V(Sample->GetArrayField(TEXT("coordinates"))[K]->AsArray());
                const FVector Live=P+(Q-P)*C.X+(CV*C.Y+SV*C.Z)*Scale;
                return Live-Field.TransformPosition(DragonStorm::V(Sample->GetArrayField(TEXT("source_path"))[K]->AsArray()));
            };
            // Interpolate displacement, retaining the native sequence's
            // collapsing width/length and its five-film-frame hold interval.
            const int32 J=D->GetIntegerField(TEXT("segment"));
            A+=FMath::Lerp(Correction(S,J),Correction(Next,J),Mix);
            B+=FMath::Lerp(Correction(S,J+1),Correction(Next,J+1),Mix);
        }
        else if(Kind==TEXT("spark"))
        {
            if(!bHit)continue;
            const auto& Births=StormData->GetArrayField(TEXT("sparks"))[I]->AsObject()->GetArrayField(TEXT("births"));TSharedPtr<FJsonObject> Birth;
            for(const auto& V:Births){const auto S=V->AsObject();if(S->GetNumberField(TEXT("film_frame"))<=Frame)Birth=S;else break;}
            if(!Birth)continue;
            const int32 F=Birth->GetIntegerField(TEXT("film_frame"));
            if(!StormSparkFrames.Contains(I)||StormSparkFrames[I]!=F)
            {StormSparkFrames.Add(I,F);StormSparkOffsets.Add(I,BoneCorrection(Birth));}
            A+=StormSparkOffsets[I];B+=StormSparkOffsets[I];
        }
        else if(Kind==TEXT("hand_link"))
        {
            if(!bStormHandCaptured){StormHand=CasterOutlet().GetLocation();if(Frame>=44)bStormHandCaptured=true;}
            const FVector Delta=StormHand-Field.TransformPosition(DragonStorm::V(D,TEXT("source_hand")));
            A+=Delta*D->GetNumberField(TEXT("a"));B+=Delta*D->GetNumberField(TEXT("b"));
        }
        else continue;
        if(FVector::DistSquared(A,B)<.000001)continue;
        const FTransform Desired=DragonStorm::Line(A,B,View,Native.GetScale3D().Z);
        DragonStorm::ApplyParent(E.Anchor.Get(),Native,Desired);
        E.StormA=A;E.StormB=B;E.bStormAdapted=true;
    }
}

TSharedRef<FJsonObject> UDragonSpellVfx::StormDiagnostics()const
{
    auto O=MakeShared<FJsonObject>(),Bones=MakeShared<FJsonObject>();O->SetBoolField(TEXT("hit"),bStormHit);O->SetNumberField(TEXT("frame"),Frame);
    O->SetStringField(TEXT("home"),StormHome.ToString());O->SetStringField(TEXT("body_offset"),StormTargetOffset(Frame/24,bStormHit).ToString());
    for(const auto& P:StormLiveBones)Bones->SetStringField(P.Key,P.Value.ToString());O->SetObjectField(TEXT("bones"),Bones);
    TArray<TSharedPtr<FJsonValue>> Lines;double Error=0;
    for(const auto& E:Effects)if(E.bStormAdapted&&E.Actor.IsValid())
    {
        const auto Actual=E.Actor->GetActorTransform();const bool Light=E.Definition->GetObjectField(TEXT("storm_contact"))->GetStringField(TEXT("kind"))==TEXT("light");
        const double Diff=FMath::Max(FVector::Distance(Actual.GetLocation(),E.StormA),Light?0.:FVector::Distance(DragonStorm::End(Actual),E.StormB));Error=FMath::Max(Error,Diff);
        auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("label"),E.Definition->GetStringField(TEXT("label")));R->SetStringField(TEXT("a"),E.StormA.ToString());R->SetStringField(TEXT("b"),E.StormB.ToString());R->SetNumberField(TEXT("error_cm"),Diff);Lines.Add(MakeShared<FJsonValueObject>(R));
    }
    O->SetArrayField(TEXT("lines"),Lines);O->SetNumberField(TEXT("max_transform_error_cm"),Error);O->SetNumberField(TEXT("spark_slots_born"),StormSparkFrames.Num());O->SetNumberField(TEXT("head_framing_vertices"),StormHeadFramingVertices);return O;
}
