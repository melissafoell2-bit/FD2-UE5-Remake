#include "DragonAssetManager.h"
#if WITH_EDITOR
#include "Dom/JsonObject.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "HAL/FileManager.h"

namespace
{
void Gather(const TSharedPtr<FJsonValue>& V,TSet<FName>& Out)
{
    if(V->Type==EJson::String)
    {
        const FString P=V->AsString();
        // Action VFX also uses the engine's canonical primitive meshes. JSON
        // references need explicit roots even if another world happens to use one.
        if(!P.StartsWith(TEXT("/Game/"))&&!P.StartsWith(TEXT("/Engine/")))return;
        const FString Package=FPackageName::ObjectPathToPackageName(P);
        if(!FPackageName::DoesPackageExist(Package))
            UE_LOG(LogTemp,Fatal,TEXT("Cook registry references a missing native asset: %s"),*P);
        Out.Add(FName(*Package));
    }
    else if(V->Type==EJson::Object)for(const auto& Pair:V->AsObject()->Values)Gather(Pair.Value,Out);
    else if(V->Type==EJson::Array)for(const auto& Child:V->AsArray())Gather(Child,Out);
}
}
void UDragonAssetManager::ModifyCook(TConstArrayView<const ITargetPlatform*> Platforms,TArray<FName>& PackagesToCook,TArray<FName>& PackagesToNeverCook)
{
    Super::ModifyCook(Platforms,PackagesToCook,PackagesToNeverCook);
    // Native dependencies are followed by the cooker. JSON strings are not, so
    // explicitly seed only the registered runtime consumers, never Shared/**.
    int32 AuditChapter=-1;FParse::Value(FCommandLine::Get(),TEXT("DragonCookChapter="),AuditChapter);
    FString AuditFormText;TArray<FString> AuditForms;
    if(FParse::Value(FCommandLine::Get(),TEXT("DragonCookForms="),AuditFormText,false))
    {
        if(AuditChapter<1)UE_LOG(LogTemp,Fatal,TEXT("A limited form cook requires an explicit audit chapter"));
        AuditFormText.ParseIntoArray(AuditForms,TEXT(","),true);
        if(AuditForms.IsEmpty())UE_LOG(LogTemp,Fatal,TEXT("The audit form list cannot be empty"));
    }
    TSet<FName> Roots;
    for(const TCHAR* Name:{TEXT("tactical-registry.json"),TEXT("battle-environments.json"),TEXT("battle-character-index.json"),TEXT("global-spells-index.json"),TEXT("opening-preload.json"),TEXT("ui-audio.json"),TEXT("music.json"),TEXT("combat-audio.json"),TEXT("places.json"),TEXT("sky-key.json"),TEXT("ending-data.json")})
    {
        FString Text;TSharedPtr<FJsonObject> Data;
        if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/Data")/Name))||
           !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data)||!Data)
            UE_LOG(LogTemp,Fatal,TEXT("Cannot read required cook registry: %s"),Name);
        if(FString(Name)==TEXT("battle-character-index.json")||FString(Name)==TEXT("global-spells-index.json"))
        {
            const TCHAR* TableKey=FString(Name)==TEXT("battle-character-index.json")?TEXT("forms"):TEXT("spells");
            for(const auto& Pair:Data->GetObjectField(TableKey)->Values)
            {
                const auto Meta=Pair.Value->AsObject();
                const FString ShardPath=FPaths::ProjectContentDir()/TEXT("Remake/Data")/Meta->GetStringField(TEXT("shard"));
                if(!IFileManager::Get().FileExists(*ShardPath))
                    UE_LOG(LogTemp,Fatal,TEXT("Cook index %s references missing shard: %s"),Name,*ShardPath);
                Gather(MakeShared<FJsonValueArray>(Meta->GetArrayField(TEXT("native_references"))),Roots);
            }
            continue;
        }
        if(AuditChapter>=0&&FString(Name)==TEXT("tactical-registry.json"))
        {
            bool Found=false;
            for(const auto& Map:Data->GetObjectField(TEXT("maps"))->Values)
                if(Map.Value->AsObject()->GetIntegerField(TEXT("chapter"))==AuditChapter)
                {
                    const auto M=Map.Value->AsObject();Found=true;
                    for(const auto& Field:M->Values)
                    {
                        if(Field.Key!=TEXT("forms")||AuditForms.IsEmpty()){Gather(Field.Value,Roots);continue;}
                        // A diagnostic package may include a named roster. The full
                        // cook has no filter and always keeps every registered form.
                        TArray<FString> Required=AuditForms;
                        for(const auto& Form:M->GetArrayField(TEXT("preload_forms")))Required.AddUnique(Form->AsString());
                        for(const FString& Form:Required)
                        {
                            const auto Value=Field.Value->AsObject()->TryGetField(Form);
                            if(!Value)UE_LOG(LogTemp,Fatal,TEXT("Unknown audit map form: %s"),*Form);
                            Gather(Value,Roots);
                        }
                    }
                }
            if(!Found)UE_LOG(LogTemp,Fatal,TEXT("No tactical map registered for audit chapter %d"),AuditChapter);
        }
        else if(FString(Name)==TEXT("battle-environments.json"))
        {
            bool Found=false;
            for(const auto& Pair:Data->GetObjectField(TEXT("chapters"))->Values)
            {
                if(AuditChapter>=0&&FCString::Atoi(*Pair.Key)!=AuditChapter)continue;
                Found=true;const auto Chapter=Pair.Value->AsObject();
                // Formation anchors retain old mesh paths for provenance only.
                // The cleaned worlds own all live environment dependencies.
                Gather(MakeShared<FJsonValueArray>(Chapter->GetArrayField(TEXT("variants"))),Roots);
                for(const auto& Variant:Chapter->GetObjectField(TEXT("variant_data"))->Values)
                {
                    const auto VarObj=Variant.Value->AsObject();
                    Gather(MakeShared<FJsonValueArray>(VarObj->GetArrayField(TEXT("sequences"))),Roots);
                    const TArray<TSharedPtr<FJsonValue>>* ImpactSeqs=nullptr;
                    if(VarObj->TryGetArrayField(TEXT("impact_sequences"),ImpactSeqs)&&ImpactSeqs)
                        Gather(MakeShared<FJsonValueArray>(*ImpactSeqs),Roots);
                }
            }
            if(!Found)
                UE_LOG(LogTemp,Fatal,TEXT("No battle environment registered for audit chapter %d"),AuditChapter);
        }
        else if(FString(Name)==TEXT("combat-audio.json"))
        {
            Gather(MakeShared<FJsonValueArray>(Data->GetArrayField(TEXT("roots"))),Roots);
            // All accepted cue plans are catalogued, but only bound runtime
            // consumers are cooked. Merely importing a library is not a cook root.
            for(const TCHAR* Category:{TEXT("forms"),TEXT("spells")})for(const auto& P:Data->GetObjectField(Category)->Values)
            {
                const auto D=P.Value->AsObject();if(!D->GetBoolField(TEXT("runtime_bound")))continue;
                Gather(MakeShared<FJsonValueArray>(D->GetArrayField(TEXT("dependencies"))),Roots);
            }
        }
        else Gather(MakeShared<FJsonValueObject>(Data),Roots);
    }
    // Opening worlds are selected by string in StoryDirector's maps.json.
    // The actor/UI preload manifest intentionally contains only preload assets;
    // it cannot make these OpenLevel destinations reachable by the cooker.
    FString OpeningMapText;TSharedPtr<FJsonObject> OpeningMaps;
    if(!FFileHelper::LoadFileToString(OpeningMapText,*(FPaths::ProjectContentDir()/TEXT("Prologue/Data/maps.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(OpeningMapText),OpeningMaps)||!OpeningMaps)
        UE_LOG(LogTemp,Fatal,TEXT("Cannot read the runtime prologue map registry"));
    TArray<TSharedPtr<FJsonValue>> OpeningLevels;
    for(const auto& Pair:OpeningMaps->Values)
    {
        const FString Level=Pair.Value->AsObject()->GetStringField(TEXT("level"));
        const auto Value=MakeShared<FJsonValueString>(Level);
        Gather(Value,Roots);OpeningLevels.Add(Value);
    }
    for(const TCHAR* UiManifest:{TEXT("Remake/UI/DialoguePortraits/manifest.json"),TEXT("Remake/UI/Town/manifest.json")})
    {
        FString UiText;TSharedPtr<FJsonObject> UiData;
        if(!FFileHelper::LoadFileToString(UiText,*(FPaths::ProjectContentDir()/UiManifest))||
           !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(UiText),UiData)||!UiData)
            UE_LOG(LogTemp,Fatal,TEXT("Cannot read required UI cook manifest: %s"),UiManifest);
        Gather(MakeShared<FJsonValueObject>(UiData),Roots);
    }
    Roots.Add(TEXT("/Engine/Maps/Entry")); // Original skip-town callers have a black presentation world.
    for(const TCHAR* OpenChest:{TEXT("/Game/Shared/Chests/SM_Chest_BlueLeather_LP_Open"),TEXT("/Game/Shared/Chests/SM_Chest_Oak_LP_Open"),TEXT("/Game/Shared/Chests/SM_Chest_RedLeather_LP_Open")})
    {
        if(!FPackageName::DoesPackageExist(OpenChest))UE_LOG(LogTemp,Fatal,TEXT("Missing opened chest mesh package: %s"),OpenChest);
        Roots.Add(OpenChest);
    }
    for(const TCHAR* DeathVfx:{TEXT("/Game/Shared/StaticMesh/a8e629056a79/SM_SYGemCore"),TEXT("/Game/Shared/MaterialInstanceConstant/415df51623a7/MI_SYStar_yellow"),TEXT("/Game/Shared/MaterialInstanceConstant/ef427fa4f311/MI_GSMDeath_Glow_ffbc51"),TEXT("/Game/Shared/NiagaraSystem/a305fa34830e/NS_Holy_Potion_NoLight_U5222")})
    {
        if(!FPackageName::DoesPackageExist(DeathVfx))UE_LOG(LogTemp,Fatal,TEXT("Missing tactical unit death VFX package: %s"),DeathVfx);
        Roots.Add(DeathVfx);
    }
    // Batch 150: Explicit cook roots for 8K Red Dragon + 21-way Pyro fluid flame 3D Title screen,
    // C++ string-loaded Retina UI menu textures, and cross-package Pyro SubUV/flow textures.
    for(const TCHAR* TitlePkg:{
        TEXT("/Game/Title/L_Title"),
        TEXT("/Game/Title/LS_TitleRender"),
        TEXT("/Game/Title/MPC_Title"),
        TEXT("/Game/Title/Mat/M_DS_Plate"),
        TEXT("/Game/Title/Mat/M_DS_Body"),
        TEXT("/Game/Title/Mat/M_DS_Sword"),
        TEXT("/Game/Title/Mat/M_DS_VFX_Fire"),
        TEXT("/Game/Title/Tex/T_DS_Plates_C"),
        TEXT("/Game/Title/Tex/T_DS_Plates_N"),
        TEXT("/Game/Title/Tex/T_DS_Plates_ORM"),
        TEXT("/Game/Title/Tex/T_DS_Body_C"),
        TEXT("/Game/Title/Tex/T_DS_Body_N"),
        TEXT("/Game/Title/Tex/T_DS_Noise"),
        TEXT("/Game/Title/UI/T_Menu_start"),
        TEXT("/Game/Title/UI/T_Menu_start_hi"),
        TEXT("/Game/Title/UI/T_Menu_load"),
        TEXT("/Game/Title/UI/T_Menu_load_hi"),
        TEXT("/Game/Title/UI/T_Menu_continue"),
        TEXT("/Game/Title/UI/T_Menu_continue_hi"),
        TEXT("/Game/Title/UI/T_Menu_settings"),
        TEXT("/Game/Title/UI/T_Menu_settings_hi"),
        TEXT("/Game/Title/UI/T_Menu_mark"),
        TEXT("/Game/MegaMagicVFXBundle/VFX/MagicalExplosionsVFX/Essentials/Textures/T_TiledFire"),
        TEXT("/Game/ThrusterVFX/Resource/Texture/T_oilFire_01_4k"),
        TEXT("/Game/UltraFXWarrior/FX/Resource/Textures/T_Fire_SubUV_01"),
        TEXT("/Game/UltraFXWarrior/FX/Resource/Textures/T_Fire_SubUV_02")})
    {
        if(!FPackageName::DoesPackageExist(TitlePkg))UE_LOG(LogTemp,Fatal,TEXT("Missing 3D Title or Pyro VFX package: %s"),TitlePkg);
        Roots.Add(TitlePkg);
    }
    for(int32 FireIdx=0;FireIdx<10;++FireIdx)
    {
        const FString SwordFirePkg=FString::Printf(TEXT("/Game/Title/Mat/MI_DS_SwordFire_%d"),FireIdx);
        if(!FPackageName::DoesPackageExist(SwordFirePkg))UE_LOG(LogTemp,Fatal,TEXT("Missing Title sword Pyro MI package: %s"),*SwordFirePkg);
        Roots.Add(FName(*SwordFirePkg));
    }
    for(int32 FireIdx=0;FireIdx<11;++FireIdx)
    {
        const FString DragonFirePkg=FString::Printf(TEXT("/Game/Title/Mat/MI_DS_DragonFire_%d"),FireIdx);
        if(!FPackageName::DoesPackageExist(DragonFirePkg))UE_LOG(LogTemp,Fatal,TEXT("Missing Title dragon Pyro MI package: %s"),*DragonFirePkg);
        Roots.Add(FName(*DragonFirePkg));
    }
    for(const TCHAR* Batch151Pkg:{
        TEXT("/Game/Shared/NiagaraSystem/b81e034cbb70/NS_Lightnings_Skeletal_01_NoLight_U9873"),
        TEXT("/Game/Shared/NiagaraSystem/5335b7cafd5a/NS_Lightnings_Skeletal_01_NoLight_U4806"),
        TEXT("/Game/Shared/NiagaraSystem/f03521527b47/NS_Trail_Soul_Move_NoLight_Off6717_U1471_NoLight"),
        TEXT("/Game/Shared/NiagaraSystem/435f29acc707/NS_Soul_Ring_NoLight_U7686"),
        TEXT("/Game/Shared/NiagaraSystem/dea05167ff99/NS_Trail_Soul_Move_NoLight_Off5433_U2374_NoLight"),
        TEXT("/Game/Shared/MaterialInstanceConstant/2f030e22728b/MI09_lawn_MI_Grass_10cm_1"),
        TEXT("/Game/Shared/MaterialInstanceConstant/675dd1c85fb5/MI09_lawn_MI_Grass_10cm_2"),
        TEXT("/Game/Shared/MaterialInstanceConstant/da98fbe07f07/MI09_lawn_MI_Grass_15cm_1"),
        TEXT("/Game/Shared/MaterialInstanceConstant/6e3b74e3dfe6/MI09_lawn_MI_Grass_15cm_2"),
        TEXT("/Game/Shared/MaterialInstanceConstant/c771dbe99923/MI09_lawn_MI_Grass_10cm_Rough_1"),
        TEXT("/Game/Shared/MaterialInstanceConstant/4c326a7ae70c/MI09_lawn_MI_Grass_10cm_Rough_2"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Dry_1"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Dry_2"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_1"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_2"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Medium_1"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Medium_2"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_Rough_1"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_10cm_Dense_Green_Rough_2"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Dense_Medium_1"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Dense_Medium_2"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Sparse_Medium_1"),
        TEXT("/Game/Chapters/Ch09/Battle/StaticMesh/SM09B_Grass_15cm_Sparse_Medium_2"),
        TEXT("/Game/Shared/SFX/S_cdcf2cf8ff81b9ebeabb"),
        TEXT("/Game/Shared/SFX/S_f578defa3183b44da116"),
        TEXT("/Game/Shared/SFX/S_6feed22587971e4db7de"),
        TEXT("/Game/Remake/UI/M_PhaseMosaic")})
    {
        if(!FPackageName::DoesPackageExist(Batch151Pkg))UE_LOG(LogTemp,Fatal,TEXT("Missing runtime package: %s"),Batch151Pkg);
        Roots.Add(Batch151Pkg);
    }
    TArray<FName> Sorted=Roots.Array();Sorted.Sort(FNameLexicalLess());
    TArray<TSharedPtr<FJsonValue>> JsonRoots;
    for(FName Package:Sorted)
    {
        if(PackagesToNeverCook.Contains(Package))UE_LOG(LogTemp,Fatal,TEXT("Runtime asset is excluded from cooking: %s"),*Package.ToString());
        PackagesToCook.AddUnique(Package);JsonRoots.Add(MakeShared<FJsonValueString>(Package.ToString()));
    }
    auto Receipt=MakeShared<FJsonObject>();Receipt->SetNumberField(TEXT("audit_chapter"),AuditChapter);
    Receipt->SetStringField(TEXT("audit_forms"),AuditFormText);
    Receipt->SetArrayField(TEXT("prologue_levels"),OpeningLevels);
    Receipt->SetBoolField(TEXT("limited_audit_package"),AuditChapter>=0);
    Receipt->SetArrayField(TEXT("requested_native_roots"),JsonRoots);Receipt->SetBoolField(TEXT("complete_game"),AuditChapter<0&&AuditForms.IsEmpty());
    FString Text;FJsonSerializer::Serialize(Receipt,TJsonWriterFactory<>::Create(&Text));
    IFileManager::Get().MakeDirectory(*(FPaths::ProjectSavedDir()/TEXT("Checks")),true);
    FFileHelper::SaveStringToFile(Text,*(FPaths::ProjectSavedDir()/TEXT("Checks/cook-runtime-roots.json")));
    UE_LOG(LogTemp,Display,TEXT("Dragon cook: %d canonical registry roots; audit chapter %d"),Sorted.Num(),AuditChapter);
}
#endif
