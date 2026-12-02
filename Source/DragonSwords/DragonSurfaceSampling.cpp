#include "DragonSurfaceSampling.h"
#include "Engine/SkeletalMesh.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Rendering/SkeletalMeshRenderData.h"
#include "StaticParameterSet.h"
bool UDragonSurfaceSampling::ConfigureNativeSurfaceSampling(USkeletalMesh* Mesh,const TArray<bool>& OriginalUniformSampling)
{
#if WITH_EDITOR
    if(!Mesh||Mesh->GetLODNum()<1||Mesh->GetLODNum()!=OriginalUniformSampling.Num())return false;
    Mesh->Modify();Mesh->PreEditChange(nullptr);
    for(int32 I=0;I<Mesh->GetLODNum();++I)
    {
        auto* LOD=Mesh->GetLODInfo(I);if(!LOD)return false;
        LOD->bAllowCPUAccess=true;LOD->bSupportUniformlyDistributedSampling=OriginalUniformSampling[I];
    }
    Mesh->PostEditChange();return true;
#else
    return false;
#endif
}
bool UDragonSurfaceSampling::EnableNativeCpuAccess(USkeletalMesh* Mesh)
{
#if WITH_EDITOR
    if(!Mesh||Mesh->GetLODNum()<1)return false;
    bool bAllSet=HasNativeSurfaceSampling(Mesh);
    for(int32 I=0;bAllSet&&I<Mesh->GetLODNum();++I)
    {
        const auto* LOD=Mesh->GetLODInfo(I);
        if(!LOD||!LOD->bAllowCPUAccess)bAllSet=false;
    }
    if(bAllSet)return true;
    Mesh->Modify();Mesh->PreEditChange(nullptr);
    for(int32 I=0;I<Mesh->GetLODNum();++I)
    {
        auto* LOD=Mesh->GetLODInfo(I);if(!LOD)return false;
        LOD->bAllowCPUAccess=true;
    }
    Mesh->PostEditChange();
    return HasNativeSurfaceSampling(Mesh);
#else
    return false;
#endif
}
bool UDragonSurfaceSampling::HasNativeSurfaceSampling(const USkeletalMesh* Mesh)
{
    if(!Mesh)return false;
#if WITH_EDITOR
    const auto* Info=Mesh->GetLODInfo(0);
    if(!Info||!Info->bAllowCPUAccess)return false;
#endif
    const auto* Render=Mesh->GetResourceForRendering();
    return Render&&!Render->LODRenderData.IsEmpty()&&Render->LODRenderData[0].StaticVertexBuffers.PositionVertexBuffer.GetAllowCPUAccess();
}

int32 UDragonSurfaceSampling::StripRedundantStaticSwitches(UMaterialInstanceConstant* MIC)
{
#if WITH_EDITOR
    if(!MIC||!MIC->Parent)return 0;
    FStaticParameterSet Params=MIC->GetStaticParameters();
    int32 Removed=0;
    for(int32 I=Params.StaticSwitchParameters.Num()-1;I>=0;--I)
    {
        const FStaticSwitchParameter& P=Params.StaticSwitchParameters[I];
        if(!P.bOverride)
        {
            Params.StaticSwitchParameters.RemoveAt(I);
            ++Removed;
            continue;
        }
        bool ParentVal=false;
        FGuid ParentGuid;
        if(MIC->Parent->GetStaticSwitchParameterValue(FHashedMaterialParameterInfo(P.ParameterInfo),ParentVal,ParentGuid)&&ParentVal==P.Value)
        {
            Params.StaticSwitchParameters.RemoveAt(I);
            ++Removed;
        }
    }
    for(int32 I=Params.EditorOnly.StaticComponentMaskParameters.Num()-1;I>=0;--I)
    {
        if(!Params.EditorOnly.StaticComponentMaskParameters[I].bOverride)
        {
            Params.EditorOnly.StaticComponentMaskParameters.RemoveAt(I);
            ++Removed;
        }
    }
    FMaterialInstanceBasePropertyOverrides BPO=MIC->BasePropertyOverrides;
    bool bBpoChanged=false;
    if(BPO.bOverride_TwoSided && (BPO.TwoSided!=0)==MIC->Parent->IsTwoSided()){BPO.bOverride_TwoSided=0;bBpoChanged=true;++Removed;}
    if(BPO.bOverride_BlendMode && BPO.BlendMode==MIC->Parent->GetBlendMode()){BPO.bOverride_BlendMode=0;bBpoChanged=true;++Removed;}
    if(BPO.bOverride_DitheredLODTransition && (BPO.DitheredLODTransition!=0)==MIC->Parent->IsDitheredLODTransition()){BPO.bOverride_DitheredLODTransition=0;bBpoChanged=true;++Removed;}
    if(BPO.bOverride_OpacityMaskClipValue && FMath::IsNearlyEqual(BPO.OpacityMaskClipValue,MIC->Parent->GetOpacityMaskClipValue(),1e-4f)){BPO.bOverride_OpacityMaskClipValue=0;bBpoChanged=true;++Removed;}
    if(BPO.bOverride_ShadingModel && MIC->Parent->GetShadingModels().HasOnlyShadingModel(BPO.ShadingModel)){BPO.bOverride_ShadingModel=0;bBpoChanged=true;++Removed;}
    if(BPO.bOverride_CastDynamicShadowAsMasked && (BPO.bCastDynamicShadowAsMasked!=0)==MIC->Parent->GetCastDynamicShadowAsMasked()){BPO.bOverride_CastDynamicShadowAsMasked=0;bBpoChanged=true;++Removed;}
    if(Removed>0)
    {
        MIC->Modify();
        if(bBpoChanged)MIC->UpdateStaticPermutation(Params,BPO);
        else MIC->UpdateStaticPermutation(Params);
        MIC->MarkPackageDirty();
    }
    return Removed;
#else
    return 0;
#endif
}

FString UDragonSurfaceSampling::GetActiveStaticSwitchSignature(const UMaterialInstanceConstant* MIC)
{
#if WITH_EDITOR
    if(!MIC||!MIC->Parent)return FString();
    const FStaticParameterSet Params=MIC->GetStaticParameters();
    if(Params.bHasMaterialLayers||!Params.EditorOnly.TerrainLayerWeightParameters.IsEmpty())return TEXT("SKIP");
    for(const auto& P:Params.EditorOnly.StaticComponentMaskParameters)if(P.bOverride)return TEXT("SKIP");
    const auto& B=MIC->BasePropertyOverrides;
    if(B.bOverride_bIsThinSurface||B.bOverride_OutputTranslucentVelocity||B.bOverride_bHasPixelAnimation||
       B.bOverride_bEnableTessellation||B.bOverride_DisplacementScaling||B.bOverride_bEnableDisplacementFade||
       B.bOverride_DisplacementFadeRange||B.bOverride_MaxWorldPositionOffsetDisplacement||
       B.bOverride_CompatibleWithLumenCardSharing||B.bOverride_UsageFlags!=0)
    {
        return TEXT("SKIP");
    }
    TArray<FString> Parts;
    for(const FStaticSwitchParameter& P:Params.StaticSwitchParameters)
    {
        if(!P.bOverride)continue;
        Parts.Add(FString::Printf(TEXT("SW:%d:%d:%s=%d"),int32(P.ParameterInfo.Association),P.ParameterInfo.Index,*P.ParameterInfo.Name.ToString(),P.Value?1:0));
    }
    if(B.bOverride_TwoSided)Parts.Add(FString::Printf(TEXT("BPO:TwoSided=%d"),int32(B.TwoSided)));
    if(B.bOverride_BlendMode)Parts.Add(FString::Printf(TEXT("BPO:Blend=%d"),int32(B.BlendMode)));
    if(B.bOverride_ShadingModel)Parts.Add(FString::Printf(TEXT("BPO:Shading=%d"),int32(B.ShadingModel)));
    if(B.bOverride_DitheredLODTransition)Parts.Add(FString::Printf(TEXT("BPO:Dither=%d"),int32(B.DitheredLODTransition)));
    if(B.bOverride_CastDynamicShadowAsMasked)Parts.Add(FString::Printf(TEXT("BPO:CastMask=%d"),int32(B.bCastDynamicShadowAsMasked)));
    if(B.bOverride_OpacityMaskClipValue)Parts.Add(FString::Printf(TEXT("BPO:Clip=%.4f"),B.OpacityMaskClipValue));
    if(Parts.IsEmpty())return FString();
    Parts.Sort();
    return FString::Join(Parts,TEXT(";"));
#else
    return FString();
#endif
}

bool UDragonSurfaceSampling::CopyStaticSwitchesToSharedParent(UMaterialInstanceConstant* TargetSharedParent,const UMaterialInstanceConstant* SourceMIC)
{
#if WITH_EDITOR
    if(!TargetSharedParent||!SourceMIC||!SourceMIC->Parent)return false;
    TargetSharedParent->Modify();
    TargetSharedParent->SetParentEditorOnly(SourceMIC->Parent);
    FStaticParameterSet TargetParams=TargetSharedParent->GetStaticParameters();
    TargetParams.StaticSwitchParameters.Reset();
    for(const FStaticSwitchParameter& P:SourceMIC->GetStaticParameters().StaticSwitchParameters)
    {
        if(P.bOverride)TargetParams.StaticSwitchParameters.Add(P);
    }
    FMaterialInstanceBasePropertyOverrides TargetBPO;
    const auto& SB=SourceMIC->BasePropertyOverrides;
    if(SB.bOverride_TwoSided){TargetBPO.bOverride_TwoSided=1;TargetBPO.TwoSided=SB.TwoSided;}
    if(SB.bOverride_BlendMode){TargetBPO.bOverride_BlendMode=1;TargetBPO.BlendMode=SB.BlendMode;}
    if(SB.bOverride_ShadingModel){TargetBPO.bOverride_ShadingModel=1;TargetBPO.ShadingModel=SB.ShadingModel;}
    if(SB.bOverride_DitheredLODTransition){TargetBPO.bOverride_DitheredLODTransition=1;TargetBPO.DitheredLODTransition=SB.DitheredLODTransition;}
    if(SB.bOverride_CastDynamicShadowAsMasked){TargetBPO.bOverride_CastDynamicShadowAsMasked=1;TargetBPO.bCastDynamicShadowAsMasked=SB.bCastDynamicShadowAsMasked;}
    if(SB.bOverride_OpacityMaskClipValue){TargetBPO.bOverride_OpacityMaskClipValue=1;TargetBPO.OpacityMaskClipValue=SB.OpacityMaskClipValue;}
    TargetSharedParent->UpdateStaticPermutation(TargetParams,TargetBPO);
    TargetSharedParent->MarkPackageDirty();
    return true;
#else
    return false;
#endif
}
