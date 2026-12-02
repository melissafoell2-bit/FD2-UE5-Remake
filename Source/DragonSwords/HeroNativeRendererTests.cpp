#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "DragonDataRegistry.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "NiagaraSystem.h"
#include "NiagaraEmitter.h"
#include "NiagaraEmitterHandle.h"
#include "NiagaraMeshRendererProperties.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "Materials/Material.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonHeroNativeRenderer,"DragonSwords.Presentation.HeroNativeRenderer",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonHeroNativeRenderer::RunTest(const FString&)
{
    const auto Form50=FDragonDataRegistry::LoadFormFromDisk(50);
    if(!TestTrue(TEXT("Read live form 50 shard"),Form50.IsValid()))return false;
    const auto Effect=Form50->GetObjectField(TEXT("variant_vfx"))->GetObjectField(TEXT("attack2"));
    FString Path;for(const auto& V:Effect->GetArrayField(TEXT("actors")))if(V->AsObject()->HasField(TEXT("projectile")))Path=V->AsObject()->GetStringField(TEXT("system"));
    auto* System=LoadObject<UNiagaraSystem>(nullptr,*Path);if(!TestNotNull(TEXT("Native moon system"),System))return false;
    auto Report=MakeShared<FJsonObject>();Report->SetStringField(TEXT("system"),Path);TArray<TSharedPtr<FJsonValue>> Rows;
    auto MaterialInfo=[](UMaterialInterface* M)
    {
        auto O=MakeShared<FJsonObject>();O->SetStringField(TEXT("asset"),GetPathNameSafe(M));
        if(M){auto* Base=M->GetMaterial();O->SetStringField(TEXT("base"),GetPathNameSafe(Base));
            O->SetBoolField(TEXT("mesh_usage"),Base->GetUsageByFlag(MATUSAGE_NiagaraMeshParticles));
            O->SetNumberField(TEXT("blend_mode"),M->GetBlendMode());}
        return MakeShared<FJsonValueObject>(O);
    };
    for(const auto& Handle:System->GetEmitterHandles())
    {
        const auto* Emitter=Handle.GetInstance().GetEmitterData();if(!Emitter)continue;
        for(auto* R:Emitter->GetRenderers())if(auto* Mesh=Cast<UNiagaraMeshRendererProperties>(R))
        {
            auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("renderer"),Mesh->GetPathName());
            Row->SetStringField(TEXT("emitter"),Handle.GetName().ToString());Row->SetBoolField(TEXT("enabled"),Handle.GetIsEnabled());
            Row->SetBoolField(TEXT("override_materials"),Mesh->bOverrideMaterials);
            TArray<TSharedPtr<FJsonValue>> Used,Overrides,Meshes;TArray<UMaterialInterface*> Materials;Mesh->GetUsedMaterials(nullptr,Materials);
            for(auto* M:Materials)Used.Add(MaterialInfo(M));
            for(const auto& O:Mesh->OverrideMaterials)
            {auto V=MaterialInfo(O.ExplicitMat);V->AsObject()->SetStringField(TEXT("user_binding"),O.UserParamBinding.Parameter.GetName().ToString());Overrides.Add(V);}
            for(const auto& M:Mesh->Meshes)
            {auto V=MakeShared<FJsonObject>();V->SetStringField(TEXT("mesh"),GetPathNameSafe(M.Mesh));TArray<TSharedPtr<FJsonValue>> Slots;
                if(M.Mesh)
                {
                    for(const auto& Slot:M.Mesh->GetStaticMaterials())Slots.Add(MaterialInfo(Slot.MaterialInterface));
                    TArray<TSharedPtr<FJsonValue>> Lods;
                    if(const auto* RD=M.Mesh->GetRenderData())for(const auto& LOD:RD->LODResources)
                    {
                        TArray<TSharedPtr<FJsonValue>> Sections;
                        for(const auto& Section:LOD.Sections)Sections.Add(MakeShared<FJsonValueNumber>(Section.MaterialIndex));
                        Lods.Add(MakeShared<FJsonValueArray>(Sections));
                    }
                    V->SetArrayField(TEXT("lod_section_material_indices"),Lods);
                }
                V->SetArrayField(TEXT("slots"),Slots);Meshes.Add(MakeShared<FJsonValueObject>(V));}
            Row->SetArrayField(TEXT("used"),Used);Row->SetArrayField(TEXT("overrides"),Overrides);Row->SetArrayField(TEXT("meshes"),Meshes);Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    Report->SetArrayField(TEXT("renderers"),Rows);Report->SetBoolField(TEXT("complete"),!Rows.IsEmpty());
    FString Json;FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&Json));
    TestTrue(TEXT("Read native renderer bindings"),!Rows.IsEmpty());
    return TestTrue(TEXT("Save renderer evidence"),FFileHelper::SaveStringToFile(Json,*(FPaths::ProjectDir()/TEXT("work/hero-action-adapter/native-renderer-probe.json"))));
}
#endif
