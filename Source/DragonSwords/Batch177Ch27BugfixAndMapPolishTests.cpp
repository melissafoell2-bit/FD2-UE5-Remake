#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/LightComponent.h"
#include "Components/ReflectionCaptureComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Level.h"
#include "Engine/PointLight.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/SkyLight.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/Package.h"

namespace
{
void ScanJsonForInvalidActionVfxAssets(
    const TSharedPtr<FJsonValue>& Val,
    const FString& FileName,
    int32& OutNullMatCount,
    int32& OutVdbLabCount)
{
    if (!Val.IsValid())
    {
        return;
    }
    if (Val->Type == EJson::Object)
    {
        const auto Obj = Val->AsObject();
        FString Label;
        if (Obj->TryGetStringField(TEXT("label"), Label) && Label.StartsWith(TEXT("VDBLAB_")))
        {
            ++OutVdbLabCount;
        }
        const TSharedPtr<FJsonObject>* MatObj = nullptr;
        if (Obj->TryGetObjectField(TEXT("material"), MatObj) && MatObj && (*MatObj).IsValid())
        {
            if ((*MatObj)->HasField(TEXT("asset")))
            {
                FString AssetStr;
                if (!(*MatObj)->TryGetStringField(TEXT("asset"), AssetStr) || AssetStr.TrimStartAndEnd().IsEmpty())
                {
                    ++OutNullMatCount;
                }
            }
        }
        for (const auto& Pair : Obj->Values)
        {
            ScanJsonForInvalidActionVfxAssets(Pair.Value, FileName, OutNullMatCount, OutVdbLabCount);
        }
    }
    else if (Val->Type == EJson::Array)
    {
        for (const auto& Item : Val->AsArray())
        {
            ScanJsonForInvalidActionVfxAssets(Item, FileName, OutNullMatCount, OutVdbLabCount);
        }
    }
}
} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch177Ch27BugfixAndMapPolishTest,
    "DragonSwords.Batch177.Ch27BugfixAndMapPolish",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch177Ch27BugfixAndMapPolishTest::RunTest(const FString&)
{
    // -------------------------------------------------------------------------
    // 1. Bug #1 Contract: Zero null material.asset & Zero VDBLAB debug actors
    //    across ALL 125 Forms and ALL 35 Spells + clean form-114 index parity
    // -------------------------------------------------------------------------
    const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
    int32 TotalNullMat = 0;
    int32 TotalVdbLab = 0;
    int32 ScannedFiles = 0;

    for (const TCHAR* Sub : { TEXT("Forms"), TEXT("Spells") })
    {
        TArray<FString> Files;
        IFileManager::Get().FindFiles(Files, *(DataDir / Sub / TEXT("*.json")), true, false);
        for (const FString& Fn : Files)
        {
            FString Text;
            if (!TestTrue(FString::Printf(TEXT("Read %s/%s"), Sub, *Fn),
                    FFileHelper::LoadFileToString(Text, *(DataDir / Sub / Fn))))
            {
                return false;
            }
            TSharedPtr<FJsonObject> Root;
            if (!TestTrue(FString::Printf(TEXT("Parse %s/%s"), Sub, *Fn),
                    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) && Root.IsValid()))
            {
                return false;
            }
            ScanJsonForInvalidActionVfxAssets(MakeShared<FJsonValueObject>(Root), Fn, TotalNullMat, TotalVdbLab);
            ++ScannedFiles;
        }
    }
    TestTrue(FString::Printf(TEXT("Scanned >=160 Form+Spell shards (got %d)"), ScannedFiles), ScannedFiles >= 160);
    TestEqual(TEXT("Zero null/empty material.asset across all Forms & Spells"), TotalNullMat, 0);
    TestEqual(TEXT("Zero VDBLAB_ debug actors across all Forms & Spells"), TotalVdbLab, 0);

    {
        FString BciText;
        TSharedPtr<FJsonObject> Bci;
        if (TestTrue(TEXT("Read & parse battle-character-index.json"),
                FFileHelper::LoadFileToString(BciText, *(DataDir / TEXT("battle-character-index.json"))) &&
                FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(BciText), Bci) && Bci.IsValid()))
        {
            const auto F114 = Bci->GetObjectField(TEXT("forms"))->GetObjectField(TEXT("114"));
            bool bHasLabRef = false;
            for (const auto& V : F114->GetArrayField(TEXT("native_references")))
            {
                if (V->AsString().Contains(TEXT("MI_Lab_Firecamp_")))
                {
                    bHasLabRef = true;
                }
            }
            TestFalse(TEXT("battle-character-index form 114 has no stray MI_Lab_Firecamp_ references"), bHasLabRef);
        }
    }

    // -------------------------------------------------------------------------
    // 2. Ch27 Tactical Map Material & 4K Pool Texture Contracts
    // -------------------------------------------------------------------------
    UTexture2D* PoolTex = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Chapters/Ch27/Texture2D/df31fad679da/T27m_PoolCircuit.T27m_PoolCircuit"));
    if (TestNotNull(TEXT("T27m_PoolCircuit loads"), PoolTex))
    {
        const int32 W = PoolTex->Source.IsValid() ? PoolTex->Source.GetSizeX() : PoolTex->GetSizeX();
        const int32 H = PoolTex->Source.IsValid() ? PoolTex->Source.GetSizeY() : PoolTex->GetSizeY();
        TestTrue(FString::Printf(TEXT("T27m_PoolCircuit upgraded to 4K (got %dx%d)"), W, H), W >= 4096 && H >= 4096);
    }

    UMaterial* MScreen = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch27/Material/B177/B177_M27c_ScreenLive.B177_M27c_ScreenLive"));
    if (TestNotNull(TEXT("B177_M27c_ScreenLive loads"), MScreen))
    {
        UTexture* Atlas = nullptr;
        MScreen->GetTextureParameterValue(FMaterialParameterInfo(TEXT("Atlas")), Atlas);
        TestNotNull(TEXT("B177_M27c_ScreenLive binds T27_RuneAtlas"), Atlas);
        TestTrue(TEXT("B177_M27c_ScreenLive enables HasPixelAnimation for sharp TSR motion"), MScreen->HasPixelAnimation());
    }

    UMaterial* MPool = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch27/Material/1adfdbdabbce/M27c_Pool.M27c_Pool"));
    if (TestNotNull(TEXT("M27c_Pool loads"), MPool))
    {
        TestTrue(TEXT("M27c_Pool enables HasPixelAnimation"), MPool->HasPixelAnimation());
    }
    UMaterialInstanceConstant* MIPool = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Chapters/Ch27/MaterialInstanceConstant/93370f21428e/MI27c_Pool.MI27c_Pool"));
    if (TestNotNull(TEXT("MI27c_Pool loads"), MIPool))
    {
        float Rough = 0.0f, LineI = 99.0f;
        MIPool->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Rough")), Rough);
        MIPool->GetScalarParameterValue(FMaterialParameterInfo(TEXT("LineI")), LineI);
        TestTrue(FString::Printf(TEXT("MI27c_Pool Rough>=0.14 avoids studio reflection blob (got %.2f)"), Rough), Rough >= 0.14f);
        TestTrue(FString::Printf(TEXT("MI27c_Pool LineI<=2.2 preserves pulse contrast (got %.2f)"), LineI), LineI > 0.5f && LineI <= 2.2f);
    }

    UMaterialInstanceConstant* MIRock = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Chapters/Ch27/MaterialInstanceConstant/5536ba4524e8/MI27c_Rock.MI27c_Rock"));
    if (TestNotNull(TEXT("MI27c_Rock loads"), MIRock))
    {
        UTexture* RockN = nullptr;
        UTexture* RockM = nullptr;
        MIRock->GetTextureParameterValue(FMaterialParameterInfo(TEXT("T_N")), RockN);
        MIRock->GetTextureParameterValue(FMaterialParameterInfo(TEXT("T_M")), RockM);
        TestNotNull(TEXT("MI27c_Rock binds triplanar Normal map T_N"), RockN);
        TestNotNull(TEXT("MI27c_Rock binds triplanar MRAO map T_M"), RockM);
    }

    UMaterial* MLightTread = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch27/Material/8e157ab6b4a9/M27c_LightTread.M27c_LightTread"));
    if (TestNotNull(TEXT("M27c_LightTread loads"), MLightTread))
    {
        FLinearColor Glow = FLinearColor::White;
        MLightTread->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Glow")), Glow);
        UTexture* LTNorm = nullptr;
        MLightTread->GetTextureParameterValue(FMaterialParameterInfo(TEXT("NormalTex")), LTNorm);
        TestTrue(FString::Printf(TEXT("M27c_LightTread Glow.R<=0.15 prevents nuclear-white stairs (got %.2f)"), Glow.R), Glow.R <= 0.15f);
        TestNotNull(TEXT("M27c_LightTread binds brushed metal NormalTex"), LTNorm);
    }

    UMaterialInstanceConstant* MICrystal = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Chapters/Ch27/MaterialInstanceConstant/c4c544b13487/MI27c_Crystal.MI27c_Crystal"));
    if (TestNotNull(TEXT("MI27c_Crystal loads"), MICrystal))
    {
        float CrystI = 99.0f;
        MICrystal->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Intensity")), CrystI);
        TestTrue(FString::Printf(TEXT("MI27c_Crystal calibrated Intensity<=2.5 avoids white washout (got %.2f)"), CrystI), CrystI > 0.5f && CrystI <= 2.5f);
    }

    // -------------------------------------------------------------------------
    // 3. Ch27_TacticalMap Level Contracts (Live Screen, Holograms, PPV, Reflections, Rocks)
    // -------------------------------------------------------------------------
    UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch27/Maps/Ch27_TacticalMap"), LOAD_None);
    if (!TestNotNull(TEXT("Ch27_TacticalMap loads"), MapPkg))
    {
        return false;
    }
    UWorld* MapWorld = UWorld::FindWorldInPackage(MapPkg);
    if (!TestNotNull(TEXT("Ch27_TacticalMap UWorld valid"), MapWorld) || !TestNotNull(TEXT("PersistentLevel valid"), MapWorld->PersistentLevel.Get()))
    {
        return false;
    }

    bool bConsoleLiveScreen = false;
    bool bPpvAcesValid = false;
    bool bSkyCubemapValid = false;
    bool bHoloMainFound = false;
    bool bHoloColFound = false;
    int32 ReflCount = 0;
    int32 SubHoloCount = 0;
    int32 SteleHoloCount = 0;
    int32 MoteCount = 0;
    int32 ScanRockCount = 0;
    int32 TankCount = 0;
    int32 CollidingB177Props = 0;

    for (AActor* Actor : MapWorld->PersistentLevel->Actors)
    {
        if (!Actor)
        {
            continue;
        }
        const FString Label = Actor->GetActorLabel();
        if (Label == TEXT("M27_Console"))
        {
            if (AStaticMeshActor* SMA = Cast<AStaticMeshActor>(Actor))
            {
                UMaterialInterface* Mat3 = SMA->GetStaticMeshComponent()->GetMaterial(3);
                bConsoleLiveScreen = (Mat3 != nullptr && Mat3->GetName().Contains(TEXT("B177_M27c_ScreenLive")));
            }
        }
        else if (Label == TEXT("PPV"))
        {
            if (APostProcessVolume* PPV = Cast<APostProcessVolume>(Actor))
            {
                const FPostProcessSettings& S = PPV->Settings;
                const bool bFullAces = (!S.bOverride_ToneCurveAmount) || (S.ToneCurveAmount >= 0.99f);
                bPpvAcesValid = bFullAces && S.bOverride_BloomThreshold && S.BloomThreshold >= 1.0f && S.bOverride_BloomIntensity && S.BloomIntensity >= 0.15f;
            }
        }
        else if (Label == TEXT("SKYLIGHT"))
        {
            if (ASkyLight* SL = Cast<ASkyLight>(Actor))
            {
                USkyLightComponent* SLC = SL->GetLightComponent();
                bSkyCubemapValid = (SLC && SLC->SourceType == SLS_SpecifiedCubemap && SLC->Cubemap != nullptr);
            }
        }
        else if (Label.StartsWith(TEXT("B177_Map_Refl_")))
        {
            if (ASphereReflectionCapture* SRC = Cast<ASphereReflectionCapture>(Actor))
            {
                if (SRC->GetCaptureComponent() && SRC->GetCaptureComponent()->ReflectionSourceType == EReflectionSourceType::SpecifiedCubemap)
                {
                    ++ReflCount;
                }
            }
        }
        else if (Label == TEXT("B177_Map_HoloCircle_Main"))
        {
            bHoloMainFound = true;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
        else if (Label == TEXT("B177_Map_HoloColumn"))
        {
            bHoloColFound = true;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
        else if (Label.StartsWith(TEXT("B177_Map_SubHolo_")))
        {
            ++SubHoloCount;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
        else if (Label.StartsWith(TEXT("B177_Map_SteleHolo_")))
        {
            ++SteleHoloCount;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
        else if (Label.StartsWith(TEXT("B177_Map_Mote_")))
        {
            ++MoteCount;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
        else if (Label.StartsWith(TEXT("B177_Map_Rock_")))
        {
            ++ScanRockCount;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
        else if (Label.StartsWith(TEXT("B177_Map_Tank")))
        {
            ++TankCount;
            if (Actor->GetActorEnableCollision()) ++CollidingB177Props;
        }
    }

    TestTrue(TEXT("M27_Console slot 3 assigned live animated B177_M27c_ScreenLive"), bConsoleLiveScreen);
    TestTrue(TEXT("Ch27 PPV restored to full ACES filmic curve & calibrated bloom"), bPpvAcesValid);
    TestTrue(TEXT("Ch27 SKYLIGHT uses SPECIFIED_CUBEMAP (T_V126_StudioEnv)"), bSkyCubemapValid);
    TestTrue(TEXT("Ch27 has animated B177_Map_HoloCircle_Main"), bHoloMainFound);
    TestTrue(TEXT("Ch27 has translucent B177_Map_HoloColumn"), bHoloColFound);
    TestTrue(FString::Printf(TEXT("Ch27 has >=8 SPECIFIED_CUBEMAP SphereReflectionCaptures (got %d)"), ReflCount), ReflCount >= 8);
    TestEqual(TEXT("Ch27 has all 4 corner sub-pool rotating rune rings"), SubHoloCount, 4);
    TestEqual(TEXT("Ch27 has all 3 stele inlaid rune rings"), SteleHoloCount, 3);
    TestTrue(FString::Printf(TEXT("Ch27 has >=30 rising arcane energy motes (got %d)"), MoteCount), MoteCount >= 30);
    TestTrue(FString::Printf(TEXT("Ch27 has >=18 Poly Haven photogrammetry rocks (got %d)"), ScanRockCount), ScanRockCount >= 18);
    TestTrue(FString::Printf(TEXT("Ch27 has >=2 sci-fi flanking tanks (got %d)"), TankCount), TankCount >= 2);
    TestEqual(TEXT("All added B177 decorative/holographic actors have collision disabled"), CollidingB177Props, 0);

    AddInfo(FString::Printf(
        TEXT("[Batch177] Shards=%d NullMat=%d VdbLab=%d Pool4K=1 LiveScreen=%d Refls=%d SubHolo=%d SteleHolo=%d Motes=%d Rocks=%d Tanks=%d"),
        ScannedFiles, TotalNullMat, TotalVdbLab, bConsoleLiveScreen ? 1 : 0, ReflCount, SubHoloCount, SteleHoloCount, MoteCount, ScanRockCount, TankCount));

    return !HasAnyErrors();
}
#endif
