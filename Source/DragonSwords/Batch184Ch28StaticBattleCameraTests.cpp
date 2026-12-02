#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "BattleCameraPolicy.h"
#include "Dom/JsonObject.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBatch184Ch28StaticBattleCameraTest,
	"DragonSwords.Batch184.Ch28StaticBattleCamera",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch184Ch28StaticBattleCameraTest::RunTest(const FString&)
{
	const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
	FDragonBattleCameraPolicy Policy;
	FString LoadErr;
	if (!TestTrue(TEXT("Load BattleCameraPolicy"), Policy.Load(DataDir, LoadErr)))
	{
		AddError(LoadErr);
		return false;
	}

	// 1. Verify camera_rules_v1.json explicitly declares disabled_chapters = [28]
	{
		FString Text;
		TSharedPtr<FJsonObject> Root;
		TestTrue(TEXT("Load camera_rules_v1.json"),
			FFileHelper::LoadFileToString(Text, *(DataDir / TEXT("camera_rules_v1.json"))) &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Root) &&
			Root.IsValid());
		bool bHasCh28 = false;
		const TSharedPtr<FJsonObject>* RulesObj = nullptr;
		const TArray<TSharedPtr<FJsonValue>>* Disabled = nullptr;
		if (Root.IsValid() && Root->TryGetObjectField(TEXT("rules"), RulesObj) && (*RulesObj)->TryGetArrayField(TEXT("disabled_chapters"), Disabled))
		{
			TestEqual(TEXT("Only Chapter 28 is in disabled_chapters"), Disabled->Num(), 1);
			for (const auto& V : *Disabled)
			{
				if (V.IsValid() && FMath::RoundToInt(V->AsNumber()) == 28)
				{
					bHasCh28 = true;
				}
			}
		}
		TestTrue(TEXT("camera_rules_v1.json rules.disabled_chapters contains 28"), bHasCh28);
	}

	// 2. Verify IsStaticCameraChapter is true ONLY for Chapter 28 across all 30 chapters
	for (int32 Ch = 1; Ch <= 30; ++Ch)
	{
		if (Ch == 28)
		{
			TestTrue(TEXT("Chapter 28 is static-camera locked"), Policy.IsStaticCameraChapter(Ch));
		}
		else
		{
			TestFalse(FString::Printf(TEXT("Chapter %d keeps dynamic battle camera enabled"), Ch), Policy.IsStaticCameraChapter(Ch));
		}
	}

	// 3. Verify all big heroes, bosses, and big spells are 100% Still in Chapter 28 across 200 seeds,
	//    while remaining dynamically eligible in Chapters 27 and 29.
	const int32 TestForms[] = {30, 32, 34, 50, 54, 55, 56, 59, 62, 116, 125};
	const int32 TestSpells[] = {-1, 2, 3, 6, 7, 8, 9, 11, 12, 24, 28, 29, 30};
	for (int32 Form : TestForms)
	{
		for (int32 Spell : TestSpells)
		{
			FDragonCameraMove M28;
			M28.Chapter = 28;
			M28.Form = Form;
			M28.Spell = Spell;
			M28.bBoss = FDragonBattleCameraPolicy::IsBossForm(Form);
			M28.bWindup = true;
			M28.bTravel = (Spell != 11 && Spell != 12);
			const auto W28 = Policy.Weights(M28);
			TestEqual(TEXT("Ch28 Still weight == 100"), W28[0], 100.f);
			TestEqual(TEXT("Ch28 A weight == 0"), W28[1], 0.f);
			TestEqual(TEXT("Ch28 B weight == 0"), W28[2], 0.f);
			TestEqual(TEXT("Ch28 C weight == 0"), W28[3], 0.f);
			TestEqual(TEXT("Ch28 E weight == 0"), W28[4], 0.f);
		}
	}

	Policy.SetSeed(1350);
	for (int32 Trial = 0; Trial < 200; ++Trial)
	{
		FDragonCameraMove M28;
		M28.Chapter = 28;
		M28.Form = TestForms[Trial % UE_ARRAY_COUNT(TestForms)];
		M28.Spell = (Trial % 3 == 0) ? 7 : -1;
		M28.bBoss = FDragonBattleCameraPolicy::IsBossForm(M28.Form);
		M28.bWindup = true;
		M28.bTravel = true;
		if (Policy.Select(M28) != EDragonCameraGroup::Still)
		{
			AddError(FString::Printf(TEXT("Chapter 28 unexpectedly selected dynamic camera on trial %d"), Trial));
			return false;
		}
	}

	// Neighbor chapters 27 & 29 must still roll dynamic groups normally
	for (int32 NeighborCh : {27, 29})
	{
		FDragonCameraMove MN;
		MN.Chapter = NeighborCh;
		MN.Form = 50;
		MN.bWindup = true;
		MN.bTravel = true;
		const auto WN = Policy.Weights(MN);
		TestTrue(FString::Printf(TEXT("Chapter %d retains dynamic camera weights"), NeighborCh),
			WN[0] < 100.f && (WN[1] + WN[2] + WN[3] + WN[4]) > 0.f);
	}

	// 4. Verify Evaluate(A/B/C/E) returns exact CAM_Game_R06C base pose (0 drift) for Chapter 28
	FDragonCameraBase Ch28Cam;
	Ch28Cam.Location = FVector(20.0, -1450.0, 320.0);
	Ch28Cam.Rotation = FRotator(-8.04710483, 90.0, 0.0);
	Ch28Cam.Focal = 42.405342f;
	Ch28Cam.SensorWidth = 36.0f;

	FDragonCameraMove EvalMove;
	EvalMove.Chapter = 28;
	EvalMove.Form = 50;
	EvalMove.bBoss = true;
	EvalMove.bWindup = true;
	EvalMove.bTravel = true;
	EvalMove.Start = 0.f;
	EvalMove.Release = 1.5f;
	EvalMove.FirstHit = 2.0f;
	EvalMove.LastHit = 3.5f;
	EvalMove.End = 5.5f;
	EvalMove.Friendly = FVector(370.0, -21.0, 90.0);
	EvalMove.Enemy = FVector(-330.0, -34.0, 90.0);

	for (int32 Enemy = 0; Enemy < 2; ++Enemy)
	{
		EvalMove.bEnemyActing = (Enemy != 0);
		for (int32 G = 0; G < 5; ++G)
		{
			for (int32 F = 0; F <= 132; F += 6)
			{
				const FDragonCameraPose Pose = Policy.Evaluate((EDragonCameraGroup)G, EvalMove, Ch28Cam, F / 24.f);
				if (!Pose.Location.Equals(Ch28Cam.Location, 1.e-5) ||
					!Pose.Rotation.Equals(Ch28Cam.Rotation, 1.e-5) ||
					!FMath::IsNearlyEqual(Pose.Focal, Ch28Cam.Focal, 1.e-5f))
				{
					AddError(FString::Printf(TEXT("Ch28 Evaluate drifted on group %d frame %d"), G, F));
					return false;
				}
			}
		}
	}

	AddInfo(TEXT("[Batch184] Verified Chapter 28 exclusive static battle camera lock (zero A/B/C/E selection or pose drift) with all other 29 chapters preserved."));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
