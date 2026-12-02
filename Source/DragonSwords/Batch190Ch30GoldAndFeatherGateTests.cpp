#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "CoreMinimal.h"
#include "Components/SkyLightComponent.h"
#include "Components/SphereReflectionCaptureComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/SkyLight.h"
#include "Engine/SphereReflectionCapture.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/AutomationTest.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FBatch190Ch30GoldAndFeatherGateTest,
    "DragonSwords.Batch190.Ch30GoldAndFeatherGate",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch190Ch30GoldAndFeatherGateTest::RunTest(const FString& Parameters)
{
    // =========================================================================
    // 1. CARGO 2K SCULPTED GOLD PBR TEXTURES (FLIPPED GREEN NORMALS + NEVERSTREAM)
    // =========================================================================
    {
        struct FTexSpec { const TCHAR* Path; bool bIsNormal; bool bExpectSRGB; };
        const FTexSpec Specs[] = {
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldEngraved_BC.T30b190_GoldEngraved_BC"), false, true },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldEngraved_N.T30b190_GoldEngraved_N"),   true,  false },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldEngraved_R.T30b190_GoldEngraved_R"),   false, false },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldBoldHam_BC.T30b190_GoldBoldHam_BC"),   false, true },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldBoldHam_N.T30b190_GoldBoldHam_N"),     true,  false },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldBoldHam_R.T30b190_GoldBoldHam_R"),     false, false },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldAnvil_N.T30b190_GoldAnvil_N"),         true,  false },
            { TEXT("/Game/Chapters/Ch30/Texture2D/b190/T30b190_GoldAnvil_R.T30b190_GoldAnvil_R"),         false, false },
        };
        for (const FTexSpec& S : Specs)
        {
            UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, S.Path);
            if (TestNotNull(FString::Printf(TEXT("Load Cargo texture %s"), S.Path), Tex))
            {
                TestEqual(FString::Printf(TEXT("%s SRGB"), *Tex->GetName()), (bool)Tex->SRGB, S.bExpectSRGB);
                TestTrue(FString::Printf(TEXT("%s NeverStream"), *Tex->GetName()), (bool)Tex->NeverStream);
                if (S.bIsNormal)
                {
                    TestEqual(FString::Printf(TEXT("%s TC_Normalmap"), *Tex->GetName()), Tex->CompressionSettings.GetValue(), TC_Normalmap);
                    TestTrue(FString::Printf(TEXT("%s FlipGreenChannel (OpenGL->UE)"), *Tex->GetName()), (bool)Tex->bFlipGreenChannel);
                }
            }
        }
    }

    // =========================================================================
    // 2. WORLD-SPACE TRIPLANAR GOLD (M30c_Gold + M30c_Deck) & 3D CAST-GOLD RUNES (M30c_Glyph + M30c_Face)
    // =========================================================================
    {
        UMaterial* MGold = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch30/Material/17d1d20e051e/M30c_Gold.M30c_Gold"));
        if (TestNotNull(TEXT("Load M30c_Gold"), MGold))
        {
            TestFalse(TEXT("M30c_Gold uses true world-space normal (bTangentSpaceNormal=false) so UV-less stair bars get full relief"), (bool)MGold->bTangentSpaceNormal);
            bool bHasWSNorm = false;
            bool bHasEngraved = false;
            for (const UMaterialExpression* Expr : MGold->GetExpressions())
            {
                if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (Custom->Description == TEXT("GoldNormalWS") && Custom->Code.Contains(TEXT("T * n_ts.x"))) bHasWSNorm = true;
                    if (Custom->Description == TEXT("GoldBaseWS") && Custom->Code.Contains(TEXT("eng_cav"))) bHasEngraved = true;
                }
            }
            TestTrue(TEXT("M30c_Gold has GoldNormalWS world-space triplanar relief"), bHasWSNorm);
            TestTrue(TEXT("M30c_Gold has engraved/hammered cavity GoldBaseWS"), bHasEngraved);
        }

        UMaterial* MDeck = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch30/Material/a328c5988295/M30c_Deck.M30c_Deck"));
        if (TestNotNull(TEXT("Load M30c_Deck"), MDeck))
        {
            TestFalse(TEXT("M30c_Deck uses true world-space normal (bTangentSpaceNormal=false)"), (bool)MDeck->bTangentSpaceNormal);
            const UMaterialExpressionCustom* ActiveNormal = MDeck->GetEditorOnlyData()
                ? Cast<UMaterialExpressionCustom>(MDeck->GetEditorOnlyData()->Normal.Expression) : nullptr;
            const bool bHasDeckWS = ActiveNormal != nullptr
                && ActiveNormal->Description == TEXT("DeckNormalWS")
                && ActiveNormal->Code.Contains(TEXT("n_bar"))
                && ActiveNormal->Code.Contains(TEXT("n_riv"));
            const bool bNoDottedLink = ActiveNormal != nullptr && !ActiveNormal->Code.Contains(TEXT("n_link"));
            TestTrue(TEXT("M30c_Deck active MP_NORMAL has world-space beveled gold bar & domed stud relief"), bHasDeckWS);
            TestTrue(TEXT("M30c_Deck active MP_NORMAL removed synthetic dotted n_link dashes"), bNoDottedLink);
        }

        UMaterial* MGlyph = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch30/Material/c7ada0512fc0/M30c_Glyph.M30c_Glyph"));
        if (TestNotNull(TEXT("Load M30c_Glyph"), MGlyph))
        {
            TestTrue(TEXT("M30c_Glyph OpacityMaskClipValue <= 0.20 to preserve carved bronze outline"), MGlyph->OpacityMaskClipValue <= 0.20f);
            bool bHasBevelLit = false;
            bool bHasCastNorm = false;
            for (const UMaterialExpression* Expr : MGlyph->GetExpressions())
            {
                if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (Custom->Code.Contains(TEXT("bevel_lit"))) bHasBevelLit = true;
                    if (Custom->Description == TEXT("GlyphCastNorm") && Custom->Code.Contains(TEXT("2.85"))) bHasCastNorm = true;
                }
            }
            TestTrue(TEXT("M30c_Glyph has directional 3D bevel relief shading"), bHasBevelLit);
            TestTrue(TEXT("M30c_Glyph has 2.85x deep cast-gold relief normal"), bHasCastNorm);
        }

        UMaterial* MFace = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch30/Material/60d744c5ccab/M30c_Face.M30c_Face"));
        if (TestNotNull(TEXT("Load M30c_Face"), MFace))
        {
            bool bHasFaceNormV2 = false;
            for (const UMaterialExpression* Expr : MFace->GetExpressions())
            {
                if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
                {
                    if (Custom->Description == TEXT("FaceNormalV2") && Custom->Code.Contains(TEXT("2.80"))) bHasFaceNormV2 = true;
                }
            }
            TestTrue(TEXT("M30c_Face has upgraded 2.80x carved gold rune & frieze normal"), bHasFaceNormV2);
        }
    }

    // =========================================================================
    // 3. CH30 TACTICAL MAP HDR METALLIC REFLECTION ENVIRONMENT
    // =========================================================================
    {
        UPackage* MapPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch30/Maps/Ch30_TacticalMap"), LOAD_None);
        UWorld* MapW = MapPkg ? UWorld::FindWorldInPackage(MapPkg) : nullptr;
        if (TestNotNull(TEXT("Load Ch30_TacticalMap"), MapW))
        {
            bool bSkyCubemap = false;
            int32 ReflCaps = 0;
            for (AActor* A : MapW->PersistentLevel->Actors)
            {
                if (!A) continue;
                const FString L = A->GetActorLabel();
                if (ASkyLight* SL = Cast<ASkyLight>(A))
                {
                    if (L == TEXT("SKYLIGHT") && SL->GetLightComponent())
                    {
                        USkyLightComponent* SC = SL->GetLightComponent();
                        bSkyCubemap = (SC->SourceType == SLS_SpecifiedCubemap)
                            && SC->Cubemap != nullptr
                            && SC->Cubemap->GetName().Contains(TEXT("T_V126_StudioEnv"));
                    }
                }
                else if (ASphereReflectionCapture* RC = Cast<ASphereReflectionCapture>(A))
                {
                    if (L.StartsWith(TEXT("B190_Refl_")))
                    {
                        USphereReflectionCaptureComponent* Comp = Cast<USphereReflectionCaptureComponent>(RC->GetCaptureComponent());
                        if (Comp && Comp->ReflectionSourceType == EReflectionSourceType::SpecifiedCubemap && Comp->Cubemap != nullptr)
                        {
                            ++ReflCaps;
                        }
                    }
                }
            }
            TestTrue(TEXT("Ch30_TacticalMap SKYLIGHT uses T_V126_StudioEnv SpecifiedCubemap"), bSkyCubemap);
            TestEqual(TEXT("Ch30_TacticalMap has 7 B190_Refl_* SPECIFIED_CUBEMAP SphereReflectionCaptures"), ReflCaps, 7);
        }
    }

    // =========================================================================
    // 4. CH30 GALAXY HALL: ALL 9 BLACK FEATHER ACTORS MATCH RUNTIME FILTER (NO EDITOR LABEL DEPENDENCY)
    // =========================================================================
    {
        UPackage* BattlePkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch30/Battle/Maps/Ch30_GalaxyHall"), LOAD_None);
        UWorld* BattleW = BattlePkg ? UWorld::FindWorldInPackage(BattlePkg) : nullptr;
        if (TestNotNull(TEXT("Load Ch30_GalaxyHall"), BattleW))
        {
            int32 RuntimeMatchedFeathers = 0;
            for (AActor* A : BattleW->PersistentLevel->Actors)
            {
                AStaticMeshActor* SMA = Cast<AStaticMeshActor>(A);
                if (!SMA) continue;
                UStaticMeshComponent* SMC = SMA->GetStaticMeshComponent();
                UStaticMesh* SM = SMC ? SMC->GetStaticMesh() : nullptr;
                const FString MeshName = SM ? SM->GetName() : FString();
                const FString MatName = (SMC && SMC->GetNumMaterials() > 0 && SMC->GetMaterial(0))
                    ? SMC->GetMaterial(0)->GetName() : FString();
                // Must match purely via packaged-safe MeshName or MatName (never editor-only GetActorLabel)!
                const bool bRuntimeMatch = MeshName.Contains(TEXT("SM_feather"), ESearchCase::IgnoreCase)
                    || MatName.Contains(TEXT("MI30V_Feather"), ESearchCase::IgnoreCase)
                    || MatName.Contains(TEXT("V126_Feather"), ESearchCase::IgnoreCase);
                if (bRuntimeMatch)
                {
                    ++RuntimeMatchedFeathers;
                }
            }
            TestEqual(TEXT("Ch30_GalaxyHall has exactly 9 runtime-filter-matched VoidFiend126 feather actors"), RuntimeMatchedFeathers, 9);
        }
    }

    AddInfo(TEXT("[Batch190] Ch30 Cargo 2K Sculpted Gold + World-Space Normals + Cast-Gold Runes + 7 HDR Reflection Captures + VoidFiend126-Only Feather Gate Verified"));
    return !HasAnyErrors();
}
#endif
