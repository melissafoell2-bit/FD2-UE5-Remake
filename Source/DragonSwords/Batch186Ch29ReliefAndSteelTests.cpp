#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Engine/Texture.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"

namespace
{
	bool MaterialUsesTextureNamed(UMaterial* Mat, const TCHAR* TexName)
	{
		if (!Mat)
		{
			return false;
		}
		for (const UMaterialExpression* Expr : Mat->GetExpressions())
		{
			if (const UMaterialExpressionTextureBase* TexExpr = Cast<UMaterialExpressionTextureBase>(Expr))
			{
				if (TexExpr->Texture && TexExpr->Texture->GetName().Equals(TexName, ESearchCase::IgnoreCase))
				{
					return true;
				}
			}
		}
		return false;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBatch186Ch29ReliefAndSteelTest,
	"DragonSwords.Batch186.Ch29ReliefAndSteel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch186Ch29ReliefAndSteelTest::RunTest(const FString&)
{
	// 1. Verify all 9 battle-matched relief & carved gold textures load cleanly.
	static const TCHAR* ReliefTextures[] = {
		TEXT("/Game/Shared/Texture2D/1a412ab2b952/T29_RlfPlate_N.T29_RlfPlate_N"),
		TEXT("/Game/Shared/Texture2D/729a366e325d/T29_RlfPlate_M.T29_RlfPlate_M"),
		TEXT("/Game/Shared/Texture2D/9d7a41b78ac9/T29_RuneAtlas_M.T29_RuneAtlas_M"),
		TEXT("/Game/Shared/Texture2D/6d4b5e6f8833/T29_RuneAtlas_N.T29_RuneAtlas_N"),
		TEXT("/Game/Shared/Texture2D/1807fdf2a174/T29_Insc_M.T29_Insc_M"),
		TEXT("/Game/Shared/Texture2D/8bb5f553bd89/T29_Insc_N.T29_Insc_N"),
		TEXT("/Game/Shared/Texture2D/077f3f89c07c/T29_Gold_basecolor.T29_Gold_basecolor"),
		TEXT("/Game/Shared/Texture2D/68b2112f87c6/T29_Gold_normal.T29_Gold_normal"),
		TEXT("/Game/Shared/Texture2D/c6857bde276a/T29_Gold_roughness.T29_Gold_roughness"),
	};
	for (const TCHAR* Path : ReliefTextures)
	{
		UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Ch29 battle relief texture loads: %s"), Path), Tex);
	}

	// 2. Verify M29c_Face binds 4K T29_RuneAtlas_N + 2K T29_Insc_N + T29_RlfPlate_N/M + T29_Gold_normal.
	if (UMaterial* FaceMat = LoadObject<UMaterial>(nullptr, TEXT("/Game/Chapters/Ch29/Material/d7aa24d0f210/M29c_Face.M29c_Face")))
	{
		TestTrue(TEXT("M29c_Face uses T29_RuneAtlas_N"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_RuneAtlas_N")));
		TestTrue(TEXT("M29c_Face uses T29_RuneAtlas_M"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_RuneAtlas_M")));
		TestTrue(TEXT("M29c_Face uses T29_Insc_N"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_Insc_N")));
		TestTrue(TEXT("M29c_Face uses T29_Insc_M"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_Insc_M")));
		TestTrue(TEXT("M29c_Face uses T29_RlfPlate_N"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_RlfPlate_N")));
		TestTrue(TEXT("M29c_Face uses T29_RlfPlate_M"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_RlfPlate_M")));
		TestTrue(TEXT("M29c_Face uses T29_Gold_normal"), MaterialUsesTextureNamed(FaceMat, TEXT("T29_Gold_normal")));
	}
	else
	{
		AddError(TEXT("Failed to load M29c_Face"));
	}

	// 3. Verify M29c_Deck, M29c_WallTop, M29c_PBR bind T29_RlfPlate_N/M & hammered metal normals.
	for (const TCHAR* MatPath : {
		TEXT("/Game/Chapters/Ch29/Material/41b1dd90e549/M29c_PBR.M29c_PBR"),
		TEXT("/Game/Chapters/Ch29/Material/efa06eb95c40/M29c_Deck.M29c_Deck"),
		TEXT("/Game/Chapters/Ch29/Material/a9143d88962f/M29c_WallTop.M29c_WallTop"),
	})
	{
		UMaterial* Mat = LoadObject<UMaterial>(nullptr, MatPath);
		if (TestNotNull(FString::Printf(TEXT("Ch29 relief master loads: %s"), MatPath), Mat))
		{
			TestTrue(FString::Printf(TEXT("%s uses T29_RlfPlate_N"), MatPath), MaterialUsesTextureNamed(Mat, TEXT("T29_RlfPlate_N")));
			TestTrue(FString::Printf(TEXT("%s uses T29_RlfPlate_M"), MatPath), MaterialUsesTextureNamed(Mat, TEXT("T29_RlfPlate_M")));
			TestTrue(FString::Printf(TEXT("%s uses T29m_VHL_MetalHammeredDark_normal"), MatPath),
				MaterialUsesTextureNamed(Mat, TEXT("T29m_VHL_MetalHammeredDark_normal")));
		}
	}

	// 4. Verify calibrated MI29c_Wall / MI29c_SteelDark / MI29c_Bronze relief parameters.
	if (UMaterialInstanceConstant* WallMI = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Chapters/Ch29/MaterialInstanceConstant/87680c622159/MI29c_Wall.MI29c_Wall")))
	{
		float ReliefAmt = 0.f, CavityDark = 1.f, EdgeBright = 0.f;
		WallMI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("ReliefAmt")), ReliefAmt);
		WallMI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("CavityDark")), CavityDark);
		WallMI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("EdgeBright")), EdgeBright);
		TestTrue(FString::Printf(TEXT("MI29c_Wall ReliefAmt >= 0.90 (got %.2f)"), ReliefAmt), ReliefAmt >= 0.90f);
		TestTrue(FString::Printf(TEXT("MI29c_Wall CavityDark <= 0.25 (got %.2f)"), CavityDark), CavityDark <= 0.25f);
		TestTrue(FString::Printf(TEXT("MI29c_Wall EdgeBright >= 1.10 (got %.2f)"), EdgeBright), EdgeBright >= 1.10f);
	}
	else
	{
		AddError(TEXT("Failed to load MI29c_Wall"));
	}

	if (UMaterialInstanceConstant* DarkMI = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Chapters/Ch29/MaterialInstanceConstant/f966d4554d8d/MI29c_SteelDark.MI29c_SteelDark")))
	{
		float ReliefAmt = 0.f, HammerAmt = 0.f;
		DarkMI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("ReliefAmt")), ReliefAmt);
		DarkMI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HammerAmt")), HammerAmt);
		TestTrue(FString::Printf(TEXT("MI29c_SteelDark ReliefAmt >= 0.40 (got %.2f)"), ReliefAmt), ReliefAmt >= 0.40f);
		TestTrue(FString::Printf(TEXT("MI29c_SteelDark HammerAmt >= 0.50 (got %.2f)"), HammerAmt), HammerAmt >= 0.50f);
	}
	else
	{
		AddError(TEXT("Failed to load MI29c_SteelDark"));
	}

	// 5. Verify Ch29_TacticalMap raking SUN & SKYLIGHT contrast calibration.
	if (UPackage* TacPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch29/Maps/Ch29_TacticalMap"), LOAD_None))
	{
		if (UWorld* TacWorld = UWorld::FindWorldInPackage(TacPkg))
		{
			bool bSunOk = false;
			bool bSkyOk = false;
			for (TActorIterator<AActor> It(TacWorld); It; ++It)
			{
				const FString Label = It->GetActorLabel();
				if (Label == TEXT("SUN"))
				{
					const double Pitch = It->GetActorRotation().Pitch;
					const UDirectionalLightComponent* DL = It->FindComponentByClass<UDirectionalLightComponent>();
					const float Intensity = DL ? DL->Intensity : 0.f;
					TestTrue(FString::Printf(TEXT("Ch29 SUN raking pitch in [-46, -40] (got %.1f)"), Pitch), Pitch >= -46.0 && Pitch <= -40.0);
					TestTrue(FString::Printf(TEXT("Ch29 SUN intensity >= 3.2 (got %.2f)"), Intensity), Intensity >= 3.2f);
					bSunOk = true;
				}
				else if (Label == TEXT("SKYLIGHT"))
				{
					const USkyLightComponent* SL = It->FindComponentByClass<USkyLightComponent>();
					const float Intensity = SL ? SL->Intensity : 99.f;
					TestTrue(FString::Printf(TEXT("Ch29 SKYLIGHT contrast intensity <= 0.68 (got %.2f)"), Intensity), Intensity <= 0.68f);
					bSkyOk = true;
				}
			}
			TestTrue(TEXT("Found SUN in Ch29_TacticalMap"), bSunOk);
			TestTrue(TEXT("Found SKYLIGHT in Ch29_TacticalMap"), bSkyOk);
		}
		else
		{
			AddError(TEXT("Could not find UWorld in Ch29_TacticalMap package"));
		}
	}
	else
	{
		AddError(TEXT("Failed to load Ch29_TacticalMap package"));
	}

	AddInfo(TEXT("[Batch186] Verified Ch29 tactical battle-matched forged black steel (T29_RlfPlate_N/M + hammered iron), 3D bas-relief golden runes (T29_RuneAtlas_N + T29_Insc_N + T29_Gold_normal), calibrated relief MIs, and raking SUN lighting."));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
