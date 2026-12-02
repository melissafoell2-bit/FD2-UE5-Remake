#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "DragonDataRegistry.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/IConsoleManager.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneDepth.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FDragonBatch215Ch18YonaAndCh19Ch20FogCardsTest,
    "DragonSwords.Batch215.Ch18YonaAndCh19Ch20FogCards",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FDragonBatch215Ch18YonaAndCh19Ch20FogCardsTest::RunTest(const FString&)
{
    // 1. Cold-PSO SceneProxy guarantee (fixes Ch18 opening dialogue Jonah invisibility on Win D3D12)
    if (const IConsoleVariable* ProxyVar = IConsoleManager::Get().FindConsoleVariable(TEXT("r.PSOPrecache.ProxyCreationStrategy")))
    {
        TestEqual(TEXT("r.PSOPrecache.ProxyCreationStrategy must be 0 (AlwaysCreate)"), ProxyVar->GetInt(), 0);
    }
    else
    {
        AddError(TEXT("Missing CVar r.PSOPrecache.ProxyCreationStrategy"));
    }

    FString DefaultIni, WinIni;
    const FString DefaultIniPath = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("DefaultEngine.ini"));
    const FString WinIniPath = FPaths::Combine(FPaths::ProjectConfigDir(), TEXT("Windows/WindowsEngine.ini"));
    TestTrue(TEXT("Load DefaultEngine.ini"), FFileHelper::LoadFileToString(DefaultIni, *DefaultIniPath));
    TestTrue(TEXT("Load WindowsEngine.ini"), FFileHelper::LoadFileToString(WinIni, *WinIniPath));
    TestTrue(TEXT("DefaultEngine.ini sets ProxyCreationStrategy=0"), DefaultIni.Contains(TEXT("r.PSOPrecache.ProxyCreationStrategy=0")));
    TestFalse(TEXT("DefaultEngine.ini must not set ProxyCreationStrategy=1"), DefaultIni.Contains(TEXT("r.PSOPrecache.ProxyCreationStrategy=1")));
    TestTrue(TEXT("WindowsEngine.ini sets ProxyCreationStrategy=0"), WinIni.Contains(TEXT("r.PSOPrecache.ProxyCreationStrategy=0")));

    // Verify Ch18 Jonah (form 21) tactical-registry preload and mesh/material existence
    {
        const FString TacPath = FPaths::Combine(FDragonDataRegistry::DefaultDataDir(), TEXT("tactical-registry.json"));
        FString TacText;
        TSharedPtr<FJsonObject> TacJson;
        TestTrue(TEXT("Load tactical-registry.json"),
            FFileHelper::LoadFileToString(TacText, *TacPath) &&
            FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TacText), TacJson) &&
            TacJson.IsValid());
        if (TacJson.IsValid())
        {
            const TSharedPtr<FJsonObject>* MapsObj = nullptr;
            const TSharedPtr<FJsonObject>* Map17 = nullptr;
            if (TestTrue(TEXT("tactical-registry has maps.17 (Ch18)"),
                    TacJson->TryGetObjectField(TEXT("maps"), MapsObj) &&
                    (*MapsObj)->TryGetObjectField(TEXT("17"), Map17)))
            {
                bool bPreloadsYona = false;
                const TArray<TSharedPtr<FJsonValue>>* PreloadArr = nullptr;
                if ((*Map17)->TryGetArrayField(TEXT("preload_forms"), PreloadArr))
                {
                    for (const TSharedPtr<FJsonValue>& V : *PreloadArr)
                    {
                        if (int32(V->AsNumber()) == 21) { bPreloadsYona = true; break; }
                    }
                }
                TestTrue(TEXT("Ch18 (map 17) preloads Jonah form 21"), bPreloadsYona);
            }
            const TSharedPtr<FJsonObject>* FormsObj = nullptr;
            const TSharedPtr<FJsonObject>* Form21 = nullptr;
            if (TestTrue(TEXT("tactical-registry has forms.21 (Jonah)"),
                    TacJson->TryGetObjectField(TEXT("forms"), FormsObj) &&
                    (*FormsObj)->TryGetObjectField(TEXT("21"), Form21)))
            {
                FString MeshPath;
                if (TestTrue(TEXT("forms.21 has sk path"), (*Form21)->TryGetStringField(TEXT("sk"), MeshPath) && !MeshPath.IsEmpty()))
                {
                    const FString ObjPath = MeshPath.Contains(TEXT(".")) ? MeshPath : (MeshPath + TEXT(".") + FPaths::GetBaseFilename(MeshPath));
                    TestNotNull(FString::Printf(TEXT("Jonah skeletal mesh %s loads"), *ObjPath),
                        LoadObject<UObject>(nullptr, *ObjPath));
                }
            }
        }
    }

    // 2. Ch19 & Ch20 VolCard materials: no hard UV cutoff + M20_VolCard_far wired to SceneDepth (SD)
    struct FMatCheck
    {
        const TCHAR* AssetPath;
        const TCHAR* CustomDesc;
        bool bRequireSceneDepth;
    };
    const FMatCheck Checks[] = {
        { TEXT("/Game/Shared/Material/b15ce18b3b82/M19_VolCard_far.M19_VolCard_far"), TEXT("VolCard far"), true },
        { TEXT("/Game/Shared/Material/3b2530376a56/M19_FarCard.M19_FarCard"), TEXT("FarCard"), false },
        { TEXT("/Game/Shared/Material/a01c00a3fdd0/M20_VolCard_far.M20_VolCard_far"), TEXT("VolCard far"), true },
        { TEXT("/Game/Shared/Material/d696c8c6b59b/M20_VolCard_near.M20_VolCard_near"), TEXT("VolCard near"), false },
    };

    for (const FMatCheck& C : Checks)
    {
        UMaterial* Mat = LoadObject<UMaterial>(nullptr, C.AssetPath);
        if (!TestNotNull(FString::Printf(TEXT("Load material %s"), C.AssetPath), Mat))
        {
            continue;
        }
        UMaterialExpressionCustom* TargetCustom = nullptr;
        bool bHasSceneDepthNode = false;
        if (const UMaterialEditorOnlyData* Ed = Mat->GetEditorOnlyData())
        {
            for (UMaterialExpression* Expr : Ed->ExpressionCollection.Expressions)
            {
                if (UMaterialExpressionSceneDepth* SD = Cast<UMaterialExpressionSceneDepth>(Expr))
                {
                    bHasSceneDepthNode = true;
                }
                if (UMaterialExpressionCustom* Cust = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (Cust->Description.Contains(C.CustomDesc))
                    {
                        TargetCustom = Cust;
                    }
                }
            }
        }
        if (TestNotNull(FString::Printf(TEXT("%s has Custom node '%s'"), C.AssetPath, C.CustomDesc), TargetCustom))
        {
            TestTrue(FString::Printf(TEXT("%s carries Batch 215 shader"), C.AssetPath),
                TargetCustom->Code.Contains(TEXT("Batch 215")));
            TestFalse(FString::Printf(TEXT("%s must not hard-clip uv <= 0"), C.AssetPath),
                TargetCustom->Code.Contains(TEXT("if (uv.x <= 0.0f")));
            TestFalse(FString::Printf(TEXT("%s must not hard-clip OutA on uv.x"), C.AssetPath),
                TargetCustom->Code.Contains(TEXT("OutA = (uv.x > 0.0f")));
            if (C.bRequireSceneDepth)
            {
                TestTrue(FString::Printf(TEXT("%s has SceneDepth expression"), C.AssetPath), bHasSceneDepthNode);
                bool bHasSDInput = false;
                for (const FCustomInput& Inp : TargetCustom->Inputs)
                {
                    if (Inp.InputName == TEXT("SD") && Inp.Input.Expression != nullptr)
                    {
                        bHasSDInput = true;
                        break;
                    }
                }
                TestTrue(FString::Printf(TEXT("%s Custom node connects SD input"), C.AssetPath), bHasSDInput);
            }
        }
    }

    // 3. Reimported vol20_far clean textures keep exact dimensions and HDR/Alpha compression
    if (UTexture2D* TexRgb = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Shared/Texture2D/2c34e13c77e9/vol20_far_RGB.vol20_far_RGB")))
    {
        TestEqual(TEXT("vol20_far_RGB source width"), int32(TexRgb->Source.GetSizeX()), 5760);
        TestEqual(TEXT("vol20_far_RGB source height"), int32(TexRgb->Source.GetSizeY()), 7680);
        TestEqual(TEXT("vol20_far_RGB compression"), int32(TexRgb->CompressionSettings), int32(TC_HDR_Compressed));
        TestTrue(TEXT("vol20_far_RGB NeverStream"), bool(TexRgb->NeverStream));
    }
    else
    {
        AddError(TEXT("Failed to load vol20_far_RGB"));
    }

    if (UTexture2D* TexA = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Shared/Texture2D/ad9c04eacaff/vol20_far_A.vol20_far_A")))
    {
        TestEqual(TEXT("vol20_far_A source width"), int32(TexA->Source.GetSizeX()), 5760);
        TestEqual(TEXT("vol20_far_A source height"), int32(TexA->Source.GetSizeY()), 7680);
        TestEqual(TEXT("vol20_far_A compression"), int32(TexA->CompressionSettings), int32(TC_Alpha));
        TestTrue(TEXT("vol20_far_A NeverStream"), bool(TexA->NeverStream));
    }
    else
    {
        AddError(TEXT("Failed to load vol20_far_A"));
    }

    // 4. Expanded fog card quad scales in Ch19_Battle & Ch20_Battle
    auto CheckCardScale = [&](const TCHAR* WorldPath, const FString& ActorLabel, float MinScaleX, float MinScaleY)
    {
        UWorld* W = LoadObject<UWorld>(nullptr, WorldPath);
        if (!TestNotNull(FString::Printf(TEXT("Load world %s"), WorldPath), W) || !W->PersistentLevel)
        {
            return;
        }
        bool bFound = false;
        for (AActor* Actor : W->PersistentLevel->Actors)
        {
            if (Actor && Actor->GetActorLabel() == ActorLabel)
            {
                bFound = true;
                const FVector Scl = Actor->GetActorScale3D();
                TestTrue(FString::Printf(TEXT("%s scale.X %.2f >= %.2f"), *ActorLabel, Scl.X, MinScaleX), Scl.X >= MinScaleX);
                TestTrue(FString::Printf(TEXT("%s scale.Y %.2f >= %.2f"), *ActorLabel, Scl.Y, MinScaleY), Scl.Y >= MinScaleY);
                break;
            }
        }
        TestTrue(FString::Printf(TEXT("Found %s in %s"), *ActorLabel, WorldPath), bFound);
    };

    CheckCardScale(TEXT("/Game/Chapters/Ch19/Battle/Maps/Ch19_Battle.Ch19_Battle"), TEXT("VC19_far"), 75.f, 45.f);
    CheckCardScale(TEXT("/Game/Chapters/Ch20/Battle/Maps/Ch20_Battle.Ch20_Battle"), TEXT("VC20_far"), 75.f, 45.f);
    CheckCardScale(TEXT("/Game/Chapters/Ch20/Battle/Maps/Ch20_Battle.Ch20_Battle"), TEXT("VC20_near"), 20.f, 14.f);

    return true;
}

#endif
