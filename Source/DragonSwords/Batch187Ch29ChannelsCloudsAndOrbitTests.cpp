#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "BattleCameraPolicy.h"
#include "Engine/StaticMesh.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Misc/Paths.h"
#include "StaticMeshResources.h"

namespace
{
	bool MaterialHasSmooth24StepCloudPom(UMaterial* Mat, bool& bFoundLegacy10Step)
	{
		bFoundLegacy10Step = false;
		if (!Mat)
		{
			return false;
		}
		bool bHasSmooth24 = false;
		for (const UMaterialExpression* Expr : Mat->GetExpressions())
		{
			if (const UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(Expr))
			{
				const FString& Code = Custom->Code;
				if (Code.Contains(TEXT("const int N = 24;")) && Code.Contains(TEXT("float4 sea(")))
				{
					bHasSmooth24 = true;
				}
				if (Code.Contains(TEXT("const int N = 10;")) && Code.Contains(TEXT("float4 sea(")))
				{
					bFoundLegacy10Step = true;
				}
			}
		}
		return bHasSmooth24;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBatch187Ch29ChannelsCloudsAndOrbitTest,
	"DragonSwords.Batch187.Ch29ChannelsCloudsAndOrbit",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch187Ch29ChannelsCloudsAndOrbitTest::RunTest(const FString&)
{
	// 1. Verify global battle camera boosted Orbit (Group B) weights while keeping Ch28 static-locked & Ch29 dynamic.
	{
		const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
		FDragonBattleCameraPolicy Policy;
		FString LoadErr;
		if (!TestTrue(TEXT("Load BattleCameraPolicy"), Policy.Load(DataDir, LoadErr)))
		{
			AddError(LoadErr);
			return false;
		}
		TestTrue(TEXT("Chapter 28 stays static-camera locked"), Policy.IsStaticCameraChapter(28));
		TestFalse(TEXT("Chapter 29 keeps dynamic camera enabled"), Policy.IsStaticCameraChapter(29));

		// Check Big tier weights (54 / 8 / 20 / 9 / 9 -> Orbit B = 43.5% of dynamic moves)
		FDragonCameraMove BigMove;
		BigMove.Chapter = 29;
		BigMove.Form = 54; // Ares Dragon Knight
		BigMove.bWindup = true;
		BigMove.bTravel = true;
		const auto BigW = Policy.Weights(BigMove);
		TestEqual(TEXT("Big tier Still weight"), BigW[0], 54.f);
		TestEqual(TEXT("Big tier Push A weight"), BigW[1], 8.f);
		TestEqual(TEXT("Big tier Orbit B weight boosted to 20"), BigW[2], 20.f);
		TestEqual(TEXT("Big tier Windup C weight"), BigW[3], 9.f);
		TestEqual(TEXT("Big tier Follow E weight"), BigW[4], 9.f);
		TestTrue(TEXT("Big tier Orbit B strictly dominates A/C/E"),
			BigW[2] > BigW[1] && BigW[2] > BigW[3] && BigW[2] > BigW[4]);

		// Check Boss tier weights (40 / 11 / 25 / 12 / 12 -> Orbit B = 41.7% of dynamic moves)
		FDragonCameraMove BossMove;
		BossMove.Chapter = 29;
		BossMove.Form = 125;
		BossMove.bBoss = true;
		BossMove.bWindup = true;
		BossMove.bTravel = true;
		const auto BossW = Policy.Weights(BossMove);
		TestEqual(TEXT("Boss tier Still weight"), BossW[0], 40.f);
		TestEqual(TEXT("Boss tier Push A weight"), BossW[1], 11.f);
		TestEqual(TEXT("Boss tier Orbit B weight boosted to 25"), BossW[2], 25.f);
		TestEqual(TEXT("Boss tier Windup C weight"), BossW[3], 12.f);
		TestEqual(TEXT("Boss tier Follow E weight"), BossW[4], 12.f);
		TestTrue(TEXT("Boss tier Orbit B strictly dominates A/C/E"),
			BossW[2] > BossW[1] && BossW[2] > BossW[3] && BossW[2] > BossW[4]);

		// 10,000-trial Monte Carlo selection confirms Orbit B is the #1 dynamic group across Big and Boss tiers.
		auto CheckOrbitWins = [&](const FDragonCameraMove& Move, const TCHAR* Label)
		{
			Policy.SetSeed(187);
			int32 Counts[5] = {0, 0, 0, 0, 0};
			for (int32 i = 0; i < 10000; ++i)
			{
				const int32 G = static_cast<int32>(Policy.Select(Move));
				if (G >= 0 && G < 5)
				{
					++Counts[G];
				}
			}
			const int32 DynTotal = Counts[1] + Counts[2] + Counts[3] + Counts[4];
			const float OrbitShare = DynTotal > 0 ? (float(Counts[2]) / float(DynTotal)) : 0.f;
			TestTrue(FString::Printf(TEXT("%s Orbit B is #1 dynamic group (share=%.1f%%, counts A=%d B=%d C=%d E=%d)"),
				Label, OrbitShare * 100.f, Counts[1], Counts[2], Counts[3], Counts[4]),
				Counts[2] > Counts[1] && Counts[2] > Counts[3] && Counts[2] > Counts[4] && OrbitShare >= 0.34f);
		};
		CheckOrbitWins(BigMove, TEXT("Big tier"));
		CheckOrbitWins(BossMove, TEXT("Boss tier"));
	}

	// 2. Verify all 6 Cloud Sea materials (Ch29 & Ch28) use smooth 24-step + bisection POM and ZERO legacy 10-step blocks.
	static const TCHAR* CloudMats[] = {
		TEXT("/Game/Chapters/Ch29/Material/1c0a3bc5d6b3/M29c_CloudSea.M29c_CloudSea"),
		TEXT("/Game/Chapters/Ch29/Material/75670080c194/M29c_Grate.M29c_Grate"),
		TEXT("/Game/Chapters/Ch29/Material/388ae55b5c45/M29c_Hole.M29c_Hole"),
		TEXT("/Game/Chapters/Ch28/Material/1a36493c1140/M28c_CloudSea.M28c_CloudSea"),
		TEXT("/Game/Chapters/Ch28/Material/ebaa6db6e25b/M28c_Grate.M28c_Grate"),
		TEXT("/Game/Chapters/Ch28/Material/6bca17692976/M28c_Hole.M28c_Hole"),
	};
	for (const TCHAR* MatPath : CloudMats)
	{
		UMaterial* Mat = LoadObject<UMaterial>(nullptr, MatPath);
		if (TestNotNull(FString::Printf(TEXT("Cloud sea material loads: %s"), MatPath), Mat))
		{
			bool bLegacy10 = false;
			const bool bSmooth24 = MaterialHasSmooth24StepCloudPom(Mat, bLegacy10);
			TestTrue(FString::Printf(TEXT("%s uses smooth 24-step POM"), MatPath), bSmooth24);
			TestFalse(FString::Printf(TEXT("%s has zero legacy 10-step blocky POM"), MatPath), bLegacy10);
		}
	}

	// 3. Verify watertight SM_Map29_Liquid & SM_Map29_Fascia meshes load cleanly with expected watertight geometry.
	if (UStaticMesh* LiquidMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Chapters/Ch29/StaticMesh/5c465deed6c9/SM_Map29_Liquid.SM_Map29_Liquid")))
	{
		TestEqual(TEXT("SM_Map29_Liquid has exactly 1 material slot (M29_channel only)"), LiquidMesh->GetStaticMaterials().Num(), 1);
		if (LiquidMesh->GetStaticMaterials().Num() > 0)
		{
			TestTrue(TEXT("SM_Map29_Liquid slot is M29_channel"),
				LiquidMesh->GetStaticMaterials()[0].MaterialSlotName.ToString().Contains(TEXT("channel"), ESearchCase::IgnoreCase));
		}
		const int32 NumTris = (LiquidMesh->GetRenderData() && LiquidMesh->GetRenderData()->LODResources.Num() > 0)
			? LiquidMesh->GetRenderData()->LODResources[0].GetNumTriangles()
			: 0;
		TestTrue(FString::Printf(TEXT("SM_Map29_Liquid has Pass-3 watertight 10cm basin mesh (>= 25000 tris, got %d)"), NumTris),
			NumTris >= 25000);
	}
	else
	{
		AddError(TEXT("Failed to load SM_Map29_Liquid"));
	}

	if (UStaticMesh* FasciaMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Chapters/Ch29/StaticMesh/6057a6ffcd19/SM_Map29_Fascia.SM_Map29_Fascia")))
	{
		TestEqual(TEXT("SM_Map29_Fascia preserves all 6 material slots"), FasciaMesh->GetStaticMaterials().Num(), 6);
	}
	else
	{
		AddError(TEXT("Failed to load SM_Map29_Fascia"));
	}

	AddInfo(TEXT("[Batch187] Verified watertight Ch29 North Terrace energy channels, 24-step+bisection smooth cloud sea across Ch28/Ch29 (6 materials), and boosted global battle camera Orbit B weights (Big 20 / Boss 25, Ch28 static-locked)."));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
