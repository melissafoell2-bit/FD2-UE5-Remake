#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Camera/CameraActor.h"
#include "CineCameraActor.h"
#include "CineCameraComponent.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "LevelSequence.h"
#include "Materials/Material.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/AutomationTest.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace
{
FString BattleAuditToObjectPath(const FString& PkgPath)
{
    return PkgPath.Contains(TEXT(".")) ? PkgPath : PkgPath + TEXT(".") + FPaths::GetBaseFilename(PkgPath);
}

struct FBattleUmapBinarySummary
{
    int64 FileSizeBytes = 0;
    int32 WorldPartitionExports = 0;
    int32 CineCameras = 0;
    int32 PostProcessVolumes = 0;
    int32 DirectionalLights = 0;
    int32 SkyLights = 0;
    int32 PointLights = 0;
    int32 SpotLights = 0;
    int32 RectLights = 0;
    int32 StaticMeshComponents = 0;
    int32 HismComponents = 0;
    TArray<FString> UnmountedPluginNames;
};

bool ScanBattleUmapBinary(const FString& PackagePath, FBattleUmapBinarySummary& Out, FString& OutError)
{
    FString Filename;
    if (!FPackageName::DoesPackageExist(PackagePath, &Filename))
    {
        OutError = FString::Printf(TEXT("Missing battle .umap on disk: %s"), *PackagePath);
        return false;
    }
    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *Filename) || Bytes.Num() < 128)
    {
        OutError = FString::Printf(TEXT("Unable to read battle .umap bytes: %s"), *Filename);
        return false;
    }
    Out = FBattleUmapBinarySummary{};
    Out.FileSizeBytes = Bytes.Num();

    auto ReadI32 = [&](int64 Offset) -> int32
    {
        int32 Val = 0;
        if (Offset >= 0 && Offset + 4 <= Bytes.Num())
        {
            FMemory::Memcpy(&Val, Bytes.GetData() + Offset, 4);
        }
        return Val;
    };
    auto ReadU32 = [&](int64 Offset) -> uint32
    {
        uint32 Val = 0;
        if (Offset >= 0 && Offset + 4 <= Bytes.Num())
        {
            FMemory::Memcpy(&Val, Bytes.GetData() + Offset, 4);
        }
        return Val;
    };
    auto ReadFStr = [&](int64& Pos, FString& StrOut) -> bool
    {
        if (Pos + 4 > Bytes.Num())
        {
            return false;
        }
        const int32 Len = ReadI32(Pos);
        Pos += 4;
        if (Len == 0)
        {
            StrOut.Empty();
            return true;
        }
        if (Len > 0)
        {
            if (Pos + Len > Bytes.Num())
            {
                return false;
            }
            FUTF8ToTCHAR Conv(reinterpret_cast<const ANSICHAR*>(Bytes.GetData() + Pos), Len - 1);
            StrOut = FString(Conv.Length(), Conv.Get());
            Pos += Len;
            return true;
        }
        const int32 WideCount = -Len;
        if (Pos + WideCount * 2 > Bytes.Num())
        {
            return false;
        }
        StrOut.Empty(WideCount);
        for (int32 I = 0; I < WideCount - 1; ++I)
        {
            uint16 Ch = 0;
            FMemory::Memcpy(&Ch, Bytes.GetData() + Pos + I * 2, 2);
            StrOut.AppendChar(TCHAR(Ch));
        }
        Pos += int64(WideCount) * 2;
        return true;
    };

    if (ReadU32(0) != 0x9E2A83C1u || ReadI32(4) != -9)
    {
        OutError = FString::Printf(TEXT("Unexpected UE5 package header in %s"), *Filename);
        return false;
    }

    int64 Pos = 48;
    const int32 CustomVerCount = ReadI32(Pos);
    Pos += 4 + int64(CustomVerCount) * 20;
    FString Tmp;
    if (!ReadFStr(Pos, Tmp))
    {
        OutError = TEXT("Failed reading package name");
        return false;
    }
    Pos += 4;
    const int32 NameCount = ReadI32(Pos);
    const int32 NameOffset = ReadI32(Pos + 4);
    Pos += 16;
    if (!ReadFStr(Pos, Tmp))
    {
        OutError = TEXT("Failed reading localization id");
        return false;
    }
    Pos += 8;
    const int32 ExportCount = ReadI32(Pos);
    const int32 ExportOffset = ReadI32(Pos + 4);
    Pos += 8;
    const int32 ImportCount = ReadI32(Pos);
    const int32 ImportOffset = ReadI32(Pos + 4);

    TArray<FString> Names;
    Names.Reserve(NameCount);
    int64 NamePos = NameOffset;
    for (int32 I = 0; I < NameCount; ++I)
    {
        FString Entry;
        if (!ReadFStr(NamePos, Entry))
        {
            OutError = TEXT("Failed reading NameMap");
            return false;
        }
        NamePos += 4;
        if (Entry.StartsWith(TEXT("/FD2Ch")) || Entry.StartsWith(TEXT("/FD2Env")))
        {
            Out.UnmountedPluginNames.AddUnique(Entry);
        }
        Names.Add(MoveTemp(Entry));
    }

    auto ResolveFName = [&](int32 Idx, int32 Num) -> FString
    {
        if (!Names.IsValidIndex(Idx))
        {
            return FString();
        }
        return Num > 0 ? FString::Printf(TEXT("%s_%d"), *Names[Idx], Num - 1) : Names[Idx];
    };

    TArray<FString> ImportObjectNames;
    ImportObjectNames.Reserve(ImportCount);
    for (int32 I = 0; I < ImportCount; ++I)
    {
        const int64 Off = int64(ImportOffset) + int64(I) * 40;
        ImportObjectNames.Add(ResolveFName(ReadI32(Off + 20), ReadI32(Off + 24)));
    }

    TArray<FString> ExportObjectNames;
    ExportObjectNames.Reserve(ExportCount);
    for (int32 I = 0; I < ExportCount; ++I)
    {
        const int64 Off = int64(ExportOffset) + int64(I) * 112;
        ExportObjectNames.Add(ResolveFName(ReadI32(Off + 16), ReadI32(Off + 20)));
    }

    for (int32 I = 0; I < ExportCount; ++I)
    {
        const int64 Off = int64(ExportOffset) + int64(I) * 112;
        const int32 ClassIdx = ReadI32(Off);
        const uint32 ObjFlags = ReadU32(Off + 24);
        if ((ObjFlags & 0x30u) != 0)
        {
            continue;
        }
        FString ClassName;
        if (ClassIdx < 0 && ImportObjectNames.IsValidIndex(-ClassIdx - 1))
        {
            ClassName = ImportObjectNames[-ClassIdx - 1];
        }
        else if (ClassIdx > 0 && ExportObjectNames.IsValidIndex(ClassIdx - 1))
        {
            ClassName = ExportObjectNames[ClassIdx - 1];
        }

        if (ClassName == TEXT("WorldPartition") || ClassName == TEXT("WorldPartitionRuntimeSpatialHash") || ClassName == TEXT("WorldPartitionRuntimeHashSet"))
        {
            ++Out.WorldPartitionExports;
        }
        else if (ClassName == TEXT("CineCameraActor"))
        {
            ++Out.CineCameras;
        }
        else if (ClassName == TEXT("PostProcessVolume"))
        {
            ++Out.PostProcessVolumes;
        }
        else if (ClassName == TEXT("DirectionalLightComponent"))
        {
            ++Out.DirectionalLights;
        }
        else if (ClassName == TEXT("SkyLightComponent"))
        {
            ++Out.SkyLights;
        }
        else if (ClassName == TEXT("PointLightComponent"))
        {
            ++Out.PointLights;
        }
        else if (ClassName == TEXT("SpotLightComponent"))
        {
            ++Out.SpotLights;
        }
        else if (ClassName == TEXT("RectLightComponent"))
        {
            ++Out.RectLights;
        }
        else if (ClassName == TEXT("StaticMeshComponent"))
        {
            ++Out.StaticMeshComponents;
        }
        else if (ClassName == TEXT("HierarchicalInstancedStaticMeshComponent") || ClassName == TEXT("InstancedStaticMeshComponent"))
        {
            ++Out.HismComponents;
        }
    }
    return true;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonAllChaptersBattleSceneAuditTest,
    "DragonSwords.BattleScene.All30ChaptersCompletenessAndCh13Hasmir",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonAllChaptersBattleSceneAuditTest::RunTest(const FString&)
{
    IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
    AssetRegistry.WaitForCompletion();
    AssetRegistry.ScanPathsSynchronous({
        TEXT("/Game/Chapters"),
        TEXT("/Game/Shared/LevelSequence"),
        TEXT("/Game/Shared/MaterialParameterCollection")}, true);

    // 1. Validate Batch 155 required renderer settings in DefaultEngine.ini
    bool bVelResp = false;
    GConfig->GetBool(TEXT("/Script/Engine.RendererSettings"), TEXT("r.Velocity.TemporalResponsiveness.Supported"), bVelResp, GEngineIni);
    TestTrue(TEXT("DefaultEngine.ini enables r.Velocity.TemporalResponsiveness.Supported"), bVelResp);

    int32 Clustered = 0, SsgiQuality = 0, NaniteTess = 0, NaniteDicing = 0;
    GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.UseClusteredDeferredShading_ToBeRemoved"), Clustered, GEngineIni);
    GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.SSGI.Quality"), SsgiQuality, GEngineIni);
    GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.Nanite.Tessellation"), NaniteTess, GEngineIni);
    GConfig->GetInt(TEXT("SystemSettings"), TEXT("r.Nanite.DicingRate"), NaniteDicing, GEngineIni);
    TestEqual(TEXT("SystemSettings r.UseClusteredDeferredShading_ToBeRemoved=1"), Clustered, 1);
    TestEqual(TEXT("SystemSettings r.SSGI.Quality=2"), SsgiQuality, 2);
    TestEqual(TEXT("SystemSettings r.Nanite.Tessellation=1"), NaniteTess, 1);
    TestEqual(TEXT("SystemSettings r.Nanite.DicingRate=16"), NaniteDicing, 16);

    // 2. Audit all 30 chapters (32 battle .umap variants) in battle-environments.json
    const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
    FString EnvJsonText;
    TSharedPtr<FJsonObject> EnvRoot;
    if (!TestTrue(TEXT("Load battle-environments.json"), FFileHelper::LoadFileToString(EnvJsonText, *(DataDir / TEXT("battle-environments.json")))) ||
        !TestTrue(TEXT("Parse battle-environments.json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(EnvJsonText), EnvRoot) && EnvRoot.IsValid()))
    {
        return false;
    }

    const TSharedPtr<FJsonObject> ChaptersObj = EnvRoot->GetObjectField(TEXT("chapters"));
    int32 TotalVariantsAudited = 0;
    const TSet<int32> CaveChapters = {10, 25, 26, 27};

    for (int32 Chap = 1; Chap <= 30; ++Chap)
    {
        const TSharedPtr<FJsonObject>* ChPtr = nullptr;
        if (!TestTrue(FString::Printf(TEXT("Chapter %d registered in battle-environments.json"), Chap),
                      ChaptersObj->TryGetObjectField(FString::FromInt(Chap), ChPtr) && ChPtr && ChPtr->IsValid()))
        {
            return false;
        }
        const TSharedPtr<FJsonObject> ChObj = *ChPtr;
        const TArray<TSharedPtr<FJsonValue>>& Variants = ChObj->GetArrayField(TEXT("variants"));
        const TSharedPtr<FJsonObject> VariantData = ChObj->GetObjectField(TEXT("variant_data"));
        TestTrue(FString::Printf(TEXT("Ch%02d has >= 1 battle variant"), Chap), Variants.Num() >= 1);

        for (int32 VarIdx = 0; VarIdx < Variants.Num(); ++VarIdx)
        {
            const FString MapPkg = Variants[VarIdx]->AsString();
            FBattleUmapBinarySummary Summary;
            FString ScanErr;
            if (!TestTrue(FString::Printf(TEXT("Ch%02d(v%d) binary scan %s"), Chap, VarIdx, *MapPkg),
                          ScanBattleUmapBinary(MapPkg, Summary, ScanErr)))
            {
                AddError(ScanErr);
                return false;
            }
            ++TotalVariantsAudited;

            TestTrue(FString::Printf(TEXT("Ch%02d(v%d) non-empty .umap (%lld bytes)"), Chap, VarIdx, Summary.FileSizeBytes),
                     Summary.FileSizeBytes > 50000);
            TestEqual(FString::Printf(TEXT("Ch%02d(v%d) zero unmounted /FD2Ch* plugin references"), Chap, VarIdx),
                      Summary.UnmountedPluginNames.Num(), 0);
            TestEqual(FString::Printf(TEXT("Ch%02d(v%d) WorldPartition disabled (prevents standalone black screen)"), Chap, VarIdx),
                      Summary.WorldPartitionExports, 0);
            TestTrue(FString::Printf(TEXT("Ch%02d(v%d) has >= 1 CineCameraActor"), Chap, VarIdx), Summary.CineCameras >= 1);
            TestTrue(FString::Printf(TEXT("Ch%02d(v%d) has >= 1 PostProcessVolume"), Chap, VarIdx), Summary.PostProcessVolumes >= 1);
            TestTrue(FString::Printf(TEXT("Ch%02d(v%d) has scene geometry components"), Chap, VarIdx),
                     (Summary.StaticMeshComponents + Summary.HismComponents) >= 10);

            if (CaveChapters.Contains(Chap))
            {
                const int32 LocalAndSky = Summary.SkyLights + Summary.PointLights + Summary.SpotLights + Summary.RectLights;
                TestTrue(FString::Printf(TEXT("Ch%02d(v%d) cave/corridor scene has valid illumination (%d lights)"), Chap, VarIdx, LocalAndSky),
                         LocalAndSky >= 2);
            }
            else
            {
                TestTrue(FString::Printf(TEXT("Ch%02d(v%d) outdoor scene has DirectionalLight and SkyLight"), Chap, VarIdx),
                         Summary.DirectionalLights >= 1 && Summary.SkyLights >= 1);
            }

            // AssetRegistry hard package dependency closure check
            TArray<FName> HardDeps;
            AssetRegistry.GetDependencies(FName(*MapPkg), HardDeps, UE::AssetRegistry::EDependencyCategory::Package);
            int32 GameDepCount = 0;
            for (const FName& Dep : HardDeps)
            {
                const FString DepStr = Dep.ToString();
                if (DepStr.StartsWith(TEXT("/FD2Ch")) || DepStr.StartsWith(TEXT("/FD2Env")))
                {
                    AddError(FString::Printf(TEXT("Ch%02d(v%d) %s still depends on unmounted plugin package %s"), Chap, VarIdx, *MapPkg, *DepStr));
                    return false;
                }
                if (DepStr.StartsWith(TEXT("/Game/")))
                {
                    ++GameDepCount;
                    if (!FPackageName::DoesPackageExist(DepStr))
                    {
                        AddError(FString::Printf(TEXT("Ch%02d(v%d) %s references missing /Game/ package %s"), Chap, VarIdx, *MapPkg, *DepStr));
                        return false;
                    }
                }
            }
            TestTrue(FString::Printf(TEXT("Ch%02d(v%d) %s has >= 5 live /Game/ asset dependencies (got %d)"), Chap, VarIdx, *MapPkg, GameDepCount),
                     GameDepCount >= 5);

            // Validate variant_data sequences & impact_sequences
            const TSharedPtr<FJsonObject> VarObj = VariantData->GetObjectField(MapPkg);
            if (!TestTrue(FString::Printf(TEXT("Ch%02d(v%d) variant_data present for %s"), Chap, VarIdx, *MapPkg), VarObj.IsValid()))
            {
                return false;
            }
            auto VerifySeqArray = [&](const TArray<TSharedPtr<FJsonValue>>& SeqArr, const TCHAR* KindLabel) -> bool
            {
                for (const auto& SeqVal : SeqArr)
                {
                    const FString SeqPkg = SeqVal->AsString();
                    if (!TestTrue(FString::Printf(TEXT("Ch%02d %s exists: %s"), Chap, KindLabel, *SeqPkg), FPackageName::DoesPackageExist(SeqPkg)))
                    {
                        return false;
                    }
                    auto* SeqObj = LoadObject<ULevelSequence>(nullptr, *BattleAuditToObjectPath(SeqPkg));
                    if (!TestNotNull(FString::Printf(TEXT("Ch%02d %s loads: %s"), Chap, KindLabel, *SeqPkg), SeqObj))
                    {
                        return false;
                    }
                }
                return true;
            };
            if (!VerifySeqArray(VarObj->GetArrayField(TEXT("sequences")), TEXT("loop sequence")))
            {
                return false;
            }
            const TArray<TSharedPtr<FJsonValue>>* ImpactSeqs = nullptr;
            if (VarObj->TryGetArrayField(TEXT("impact_sequences"), ImpactSeqs) && ImpactSeqs)
            {
                if (!VerifySeqArray(*ImpactSeqs, TEXT("impact sequence")))
                {
                    return false;
                }
            }
        }
    }
    TestEqual(TEXT("All 32 battle .umap variants across 30 chapters audited"), TotalVariantsAudited, 32);

    // 3. Validate battle-bridge-sway.json for Ch15 & Ch18
    FString SwayJsonText;
    TSharedPtr<FJsonObject> SwayRoot;
    if (!TestTrue(TEXT("Load battle-bridge-sway.json"), FFileHelper::LoadFileToString(SwayJsonText, *(DataDir / TEXT("battle-bridge-sway.json")))) ||
        !TestTrue(TEXT("Parse battle-bridge-sway.json"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(SwayJsonText), SwayRoot) && SwayRoot.IsValid()))
    {
        return false;
    }
    const TSharedPtr<FJsonObject> SwayMaps = SwayRoot->GetObjectField(TEXT("maps"));
    TestTrue(TEXT("battle-bridge-sway.json covers Ch15_Battle"), SwayMaps->HasField(TEXT("/Game/Chapters/Ch15/Battle/Maps/Ch15_Battle")));
    TestTrue(TEXT("battle-bridge-sway.json covers Ch18_Battle"), SwayMaps->HasField(TEXT("/Game/Chapters/Ch18/Battle/Maps/Ch18_Battle")));

    // 4. Deep Live UWorld Inspection across all 7 Batch 155 rebuilt chapters (Ch13..Ch19), with full Hasmir village audit on Ch13
    for (int32 Chap = 13; Chap <= 19; ++Chap)
    {
        const FString MapPkg = ChaptersObj->GetObjectField(FString::FromInt(Chap))->GetStringField(TEXT("level"));
        UPackage* LoadedPkg = LoadPackage(nullptr, *MapPkg, LOAD_None);
        UWorld* World = LoadedPkg ? UWorld::FindWorldInPackage(LoadedPkg) : nullptr;
        if (!TestNotNull(FString::Printf(TEXT("Ch%02d UWorld loads from %s"), Chap, *MapPkg), World) ||
            !TestNotNull(FString::Printf(TEXT("Ch%02d PersistentLevel valid"), Chap), World->PersistentLevel.Get()))
        {
            return false;
        }
        TestNull(FString::Printf(TEXT("Ch%02d WorldPartition is nullptr"), Chap), World->GetWorldPartition());

        int32 ValidSm = 0, NullSm = 0, NullSmMat = 0, DefaultSmMat = 0;
        int32 ValidHism = 0, NullHism = 0, NullHismMat = 0, DefaultHismMat = 0, TotalHismInstances = 0;
        int32 ActiveDirLights = 0, ActiveSkyLights = 0, ActivePointLights = 0, ValidCams = 0, ValidPpvs = 0;
        int32 Ch13BeamActors = 0, Ch13PreserveAreaGrass = 0, Ch19HiddenEventBirds = 0;

        for (AActor* Actor : World->PersistentLevel->Actors)
        {
            if (!IsValid(Actor))
            {
                continue;
            }
            if (auto* CineCam = Cast<ACineCameraActor>(Actor))
            {
                ++ValidCams;
                const auto* CineComp = CineCam->GetCineCameraComponent();
                if (CineComp && CineComp->PostProcessSettings.bOverride_AutoExposureMethod)
                {
                    TestFalse(FString::Printf(TEXT("Ch%02d CineCamera does not force dead-black manual exposure"), Chap),
                              CineComp->PostProcessSettings.AutoExposureMethod == EAutoExposureMethod::AEM_Manual &&
                              CineComp->PostProcessSettings.AutoExposureBias < -5.0f);
                }
            }
            if (auto* Ppv = Cast<APostProcessVolume>(Actor))
            {
                ++ValidPpvs;
                if (Ppv->Settings.bOverride_AutoExposureBias)
                {
                    TestTrue(FString::Printf(TEXT("Ch%02d PostProcessVolume AutoExposureBias finite and > -5"), Chap),
                             FMath::IsFinite(Ppv->Settings.AutoExposureBias) && Ppv->Settings.AutoExposureBias > -5.0f);
                }
            }
            if (auto* Dir = Cast<ADirectionalLight>(Actor))
            {
                if (Dir->GetLightComponent() && Dir->GetLightComponent()->Intensity > 0.05f)
                {
                    ++ActiveDirLights;
                }
            }
            if (auto* Sky = Cast<ASkyLight>(Actor))
            {
                if (Sky->GetLightComponent() && Sky->GetLightComponent()->Intensity > 0.01f)
                {
                    ++ActiveSkyLights;
                }
            }
            if (auto* Pt = Cast<APointLight>(Actor))
            {
                if (Pt->GetLightComponent())
                {
                    ++ActivePointLights;
                }
            }

            if (Actor->IsA<ACameraActor>())
            {
                continue;
            }

            TInlineComponentArray<UHierarchicalInstancedStaticMeshComponent*> HismComps(Actor);
            bool bHasValidHism = false;
            for (UHierarchicalInstancedStaticMeshComponent* Hism : HismComps)
            {
                if (!Hism)
                {
                    continue;
                }
                UStaticMesh* Mesh = Hism->GetStaticMesh();
                if (!Mesh)
                {
                    ++NullHism;
                    continue;
                }
                bHasValidHism = true;
                ++ValidHism;
                TotalHismInstances += Hism->GetInstanceCount();
#if WITH_EDITORONLY_DATA
                if (Chap == 13 && Mesh->IsNaniteEnabled() && Mesh->GetNaniteSettings().ShapePreservation == ENaniteShapePreservation::PreserveArea)
                {
                    ++Ch13PreserveAreaGrass;
                }
#endif
                const int32 NumMats = FMath::Max(Hism->GetNumMaterials(), Mesh->GetStaticMaterials().Num());
                for (int32 MIdx = 0; MIdx < NumMats; ++MIdx)
                {
                    UMaterialInterface* Mat = Hism->GetMaterial(MIdx);
                    if (!Mat)
                    {
                        ++NullHismMat;
                    }
                    else if (UMaterial* BaseMat = Mat->GetMaterial())
                    {
                        if (BaseMat->IsDefaultMaterial())
                        {
                            ++DefaultHismMat;
                        }
                    }
                }
            }

            TInlineComponentArray<UStaticMeshComponent*> SmComps(Actor);
            for (UStaticMeshComponent* Sm : SmComps)
            {
                if (!Sm || Sm->IsA<UInstancedStaticMeshComponent>() || Sm->IsVisualizationComponent())
                {
                    continue;
                }
                UStaticMesh* Mesh = Sm->GetStaticMesh();
                if (!Mesh)
                {
                    if (bHasValidHism && Sm == Actor->GetRootComponent())
                    {
                        continue;
                    }
                    ++NullSm;
                    continue;
                }
                ++ValidSm;
                const int32 NumMats = FMath::Max(Sm->GetNumMaterials(), Mesh->GetStaticMaterials().Num());
                for (int32 MIdx = 0; MIdx < NumMats; ++MIdx)
                {
                    UMaterialInterface* Mat = Sm->GetMaterial(MIdx);
                    if (!Mat)
                    {
                        ++NullSmMat;
                    }
                    else
                    {
                        if (Chap == 13 && Mat->GetName().Contains(TEXT("M13_Beam")))
                        {
                            ++Ch13BeamActors;
                        }
                        if (UMaterial* BaseMat = Mat->GetMaterial())
                        {
                            if (BaseMat->IsDefaultMaterial())
                            {
                                ++DefaultSmMat;
                            }
                        }
                    }
                }
            }

            if (Chap == 19 && Actor->IsHidden())
            {
                ++Ch19HiddenEventBirds;
            }
        }

        TestEqual(FString::Printf(TEXT("Ch%02d has 0 null StaticMeshComponents"), Chap), NullSm, 0);
        TestEqual(FString::Printf(TEXT("Ch%02d has 0 null HISM components"), Chap), NullHism, 0);
        TestEqual(FString::Printf(TEXT("Ch%02d has 0 null StaticMesh material slots"), Chap), NullSmMat, 0);
        TestEqual(FString::Printf(TEXT("Ch%02d has 0 null HISM material slots"), Chap), NullHismMat, 0);
        TestEqual(FString::Printf(TEXT("Ch%02d has 0 fallback DefaultMaterial StaticMesh slots"), Chap), DefaultSmMat, 0);
        TestEqual(FString::Printf(TEXT("Ch%02d has 0 fallback DefaultMaterial HISM slots"), Chap), DefaultHismMat, 0);
        TestTrue(FString::Printf(TEXT("Ch%02d has active DirectionalLight"), Chap), ActiveDirLights >= 1);
        TestTrue(FString::Printf(TEXT("Ch%02d has active SkyLight"), Chap), ActiveSkyLights >= 1);
        TestTrue(FString::Printf(TEXT("Ch%02d has CineCameraActor and PostProcessVolume"), Chap), ValidCams >= 1 && ValidPpvs >= 1);

        if (Chap == 13)
        {
            TestEqual(TEXT("Ch13_Battle has 153 valid StaticMeshComponents (lake, houses, cellar, birches, sky)"), ValidSm, 153);
            TestEqual(TEXT("Ch13_Battle has 150 valid HISM foliage/grass components"), ValidHism, 150);
            TestTrue(TEXT("Ch13_Battle has > 14,000 HISM instances (golden grass, flowers, ferns)"), TotalHismInstances > 14000);
            TestEqual(TEXT("Ch13_Battle has indoor breathing PointLight (PL13_Room)"), ActivePointLights, 1);
            TestEqual(TEXT("Ch13_Battle has merged M13_Beam Tyndall light-shaft mesh actor"), Ch13BeamActors, 1);
#if WITH_EDITORONLY_DATA
            TestTrue(TEXT("Ch13_Battle grass HISM meshes preserve blade area under Nanite"), Ch13PreserveAreaGrass >= 30);
#endif
        }
        if (Chap == 19)
        {
            const TArray<TSharedPtr<FJsonValue>>* Ch19Impact = nullptr;
            TestTrue(TEXT("Ch19_Battle registers impact_sequences (SEQ_Ch19_Birds)"),
                     ChaptersObj->GetObjectField(TEXT("19"))->TryGetArrayField(TEXT("impact_sequences"), Ch19Impact) &&
                     Ch19Impact && Ch19Impact->Num() == 1);
            TestTrue(TEXT("Ch19_Battle pre-hides EV19 startled bird actors before first hit"), Ch19HiddenEventBirds >= 30);
        }
    }

    return true;
}
#endif
