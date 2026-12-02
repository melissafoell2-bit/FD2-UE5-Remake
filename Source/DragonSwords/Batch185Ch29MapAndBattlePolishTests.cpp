#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "BattleCameraPolicy.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInterface.h"
#include "Misc/Paths.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBatch185Ch29MapAndBattlePolishTest,
	"DragonSwords.Batch185.Ch29MapAndBattlePolish",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch185Ch29MapAndBattlePolishTest::RunTest(const FString&)
{
	// 1. Verify Chapter 29 keeps full dynamic battle camera ENABLED (while Chapter 28 stays static-locked).
	{
		const FString DataDir = FPaths::ProjectContentDir() / TEXT("Remake/Data");
		FDragonBattleCameraPolicy Policy;
		FString LoadErr;
		if (!TestTrue(TEXT("Load BattleCameraPolicy"), Policy.Load(DataDir, LoadErr)))
		{
			AddError(LoadErr);
			return false;
		}
		TestFalse(TEXT("Chapter 29 keeps dynamic battle camera enabled"), Policy.IsStaticCameraChapter(29));
		TestTrue(TEXT("Chapter 28 remains static-camera locked"), Policy.IsStaticCameraChapter(28));

		for (int32 Form : {30, 54})
		{
			FDragonCameraMove M29;
			M29.Chapter = 29;
			M29.Form = Form;
			M29.bWindup = true;
			M29.bTravel = true;
			const auto W29 = Policy.Weights(M29);
			TestTrue(FString::Printf(TEXT("Ch29 Form %d retains dynamic camera weights"), Form),
				W29[0] < 100.f && (W29[1] + W29[2] + W29[3] + W29[4]) > 0.f);
		}
	}

	// 2. Verify all 8 rebuilt seamless Ch29 Tactical Map StaticMeshes load cleanly.
	static const TCHAR* RebuiltMeshes[] = {
		TEXT("/Game/Chapters/Ch29/StaticMesh/0b6851cd5db8/SM_Map29_Floors.SM_Map29_Floors"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/93e8c611ce19/SM_Map29_Grate.SM_Map29_Grate"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/6057a6ffcd19/SM_Map29_Fascia.SM_Map29_Fascia"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/418cd8f4fc29/SM_Map29_Walls.SM_Map29_Walls"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/5c465deed6c9/SM_Map29_Liquid.SM_Map29_Liquid"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/886c8d23902a/SM_Map29_Stairs.SM_Map29_Stairs"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/d19b4b2b9281/SM_Map29_Props.SM_Map29_Props"),
		TEXT("/Game/Chapters/Ch29/StaticMesh/20e4514f3729/SM_Map29_FloorLight.SM_Map29_FloorLight"),
	};
	for (const TCHAR* Path : RebuiltMeshes)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Ch29 rebuilt mesh loads: %s"), Path), Mesh);
	}

	// Verify SM_Map29_Liquid has ONLY enclosed channels and ZERO square South pool slabs.
	if (UStaticMesh* LiquidMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Chapters/Ch29/StaticMesh/5c465deed6c9/SM_Map29_Liquid.SM_Map29_Liquid")))
	{
		bool bHasChannel = false;
		bool bHasPool = false;
		for (const FStaticMaterial& SM : LiquidMesh->GetStaticMaterials())
		{
			const FString SlotName = SM.MaterialSlotName.ToString();
			if (SlotName.Contains(TEXT("channel"), ESearchCase::IgnoreCase))
			{
				bHasChannel = true;
			}
			if (SlotName.Contains(TEXT("pool"), ESearchCase::IgnoreCase))
			{
				bHasPool = true;
			}
		}
		TestTrue(TEXT("SM_Map29_Liquid keeps enclosed North channel slot"), bHasChannel);
		TestFalse(TEXT("SM_Map29_Liquid has zero hanging square pool slots"), bHasPool);
	}

	// 3. Verify all upgraded Ch29 tactical & battle materials load cleanly.
	static const TCHAR* Ch29Materials[] = {
		TEXT("/Game/Chapters/Ch29/Material/d7aa24d0f210/M29c_Face.M29c_Face"),
		TEXT("/Game/Chapters/Ch29/Material/a9143d88962f/M29c_WallTop.M29c_WallTop"),
		TEXT("/Game/Chapters/Ch29/Material/8c3dcf447a11/M29c_Lamp.M29c_Lamp"),
		TEXT("/Game/Chapters/Ch29/Material/75670080c194/M29c_Grate.M29c_Grate"),
		TEXT("/Game/Chapters/Ch29/Material/388ae55b5c45/M29c_Hole.M29c_Hole"),
		TEXT("/Game/Chapters/Ch29/Material/efa06eb95c40/M29c_Deck.M29c_Deck"),
		TEXT("/Game/Chapters/Ch29/Material/add9ab76d6da/M29c_LightTread.M29c_LightTread"),
		TEXT("/Game/Chapters/Ch29/Material/ab8cd3586db6/M29c_Channel.M29c_Channel"),
		TEXT("/Game/Chapters/Ch29/Material/c9a9a947ce4b/M29c_Energy.M29c_Energy"),
		TEXT("/Game/Shared/Material/612905e921b7/M29_FogImpostor.M29_FogImpostor"),
		TEXT("/Game/Shared/Material/faeabc86143e/M29_DragonLayerSmokeFog.M29_DragonLayerSmokeFog"),
	};
	for (const TCHAR* Path : Ch29Materials)
	{
		UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Ch29 material loads: %s"), Path), Mat);
	}

	// 4. Verify statue-free inpainted T29_SmokeFog_0 atlas (7968x2148, BC7, NeverStream, sRGB).
	if (UTexture2D* SmokeTex = LoadObject<UTexture2D>(nullptr, TEXT("/Game/Shared/Texture2D/73ba8d555736/T29_SmokeFog_0.T29_SmokeFog_0")))
	{
		const int32 W = SmokeTex->Source.IsValid() ? SmokeTex->Source.GetSizeX() : SmokeTex->GetSizeX();
		const int32 H = SmokeTex->Source.IsValid() ? SmokeTex->Source.GetSizeY() : SmokeTex->GetSizeY();
		TestEqual(TEXT("T29_SmokeFog_0 Width == 7968"), W, 7968);
		TestEqual(TEXT("T29_SmokeFog_0 Height == 2148"), H, 2148);
		TestTrue(TEXT("T29_SmokeFog_0 NeverStream == true"), SmokeTex->NeverStream);
		TestTrue(TEXT("T29_SmokeFog_0 SRGB == true"), SmokeTex->SRGB);
		TestEqual(TEXT("T29_SmokeFog_0 CompressionSettings == TC_BC7"),
			static_cast<int32>(SmokeTex->CompressionSettings.GetValue()),
			static_cast<int32>(TC_BC7));
	}
	else
	{
		AddError(TEXT("Failed to load T29_SmokeFog_0"));
	}

	// 5. Verify Ch29_TacticalMap has 30 harmonized M29_Lamp_* actors (Yaw=0) and 6 B185_ReflCap_* actors.
	if (UPackage* TacPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch29/Maps/Ch29_TacticalMap"), LOAD_None))
	{
		if (UWorld* TacWorld = UWorld::FindWorldInPackage(TacPkg))
		{
			int32 LampCount = 0;
			int32 ReflCapCount = 0;
			for (TActorIterator<AActor> It(TacWorld); It; ++It)
			{
				const FString Label = It->GetActorLabel();
				if (Label.StartsWith(TEXT("M29_Lamp_")))
				{
					++LampCount;
					const double Yaw = FMath::Abs(FMath::UnwindDegrees(It->GetActorRotation().Yaw));
					TestTrue(FString::Printf(TEXT("Lamp %s aligned Yaw<=0.5 (got %.2f)"), *Label, Yaw), Yaw <= 0.5);
				}
				else if (Label.StartsWith(TEXT("B185_ReflCap_")))
				{
					++ReflCapCount;
				}
			}
			TestEqual(TEXT("Ch29_TacticalMap harmonized lamp count == 30"), LampCount, 30);
			TestEqual(TEXT("Ch29_TacticalMap B185 SphereReflectionCapture count == 6"), ReflCapCount, 6);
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

	// 6. Verify Ch29_Darkness expanded dynamic-camera-safe baked cards.
	if (UPackage* BatPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch29/Battle/Maps/Ch29_Darkness"), LOAD_None))
	{
		if (UWorld* BatWorld = UWorld::FindWorldInPackage(BatPkg))
		{
			int32 CardsFound = 0;
			for (TActorIterator<AActor> It(BatWorld); It; ++It)
			{
				const FString Label = It->GetActorLabel();
				const FVector Loc = It->GetActorLocation();
				const FVector Scl = It->GetActorScale3D();
				if (Label == TEXT("FOGCARD_front"))
				{
					++CardsFound;
					TestTrue(TEXT("FOGCARD_front expanded Scale.X >= 150"), Scl.X >= 150.0);
					TestTrue(TEXT("FOGCARD_front expanded Scale.Y >= 44"), Scl.Y >= 44.0);
					TestTrue(TEXT("FOGCARD_front elevated Location.Z >= 2000"), Loc.Z >= 2000.0);
				}
				else if (Label == TEXT("FOGCARD_back"))
				{
					++CardsFound;
					TestTrue(TEXT("FOGCARD_back expanded Scale.X >= 280"), Scl.X >= 280.0);
					TestTrue(TEXT("FOGCARD_back expanded Scale.Y >= 80"), Scl.Y >= 80.0);
					TestTrue(TEXT("FOGCARD_back elevated Location.Z >= 2200"), Loc.Z >= 2200.0);
				}
				else if (Label == TEXT("FOGCARD_sea"))
				{
					++CardsFound;
					TestTrue(TEXT("FOGCARD_sea expanded Scale.X >= 250"), Scl.X >= 250.0);
					TestTrue(TEXT("FOGCARD_sea expanded Scale.Y >= 190"), Scl.Y >= 190.0);
				}
				else if (Label == TEXT("DRAGON_LAYER_smoke_0") || Label == TEXT("DRAGON_LAYER_smoke_1"))
				{
					++CardsFound;
					TestTrue(FString::Printf(TEXT("%s depth-aligned Y >= 8400 (got %.1f)"), *Label, Loc.Y), Loc.Y >= 8400.0);
					TestTrue(FString::Printf(TEXT("%s expanded Scale.X >= 100 (got %.1f)"), *Label, Scl.X), Scl.X >= 100.0);
					TestTrue(FString::Printf(TEXT("%s expanded Scale.Y >= 40 (got %.1f)"), *Label, Scl.Y), Scl.Y >= 40.0);
				}
			}
			TestEqual(TEXT("Ch29_Darkness found all 5 expanded baked cards"), CardsFound, 5);
		}
		else
		{
			AddError(TEXT("Could not find UWorld in Ch29_Darkness package"));
		}
	}
	else
	{
		AddError(TEXT("Failed to load Ch29_Darkness package"));
	}

	AddInfo(TEXT("[Batch185] Verified Ch29 dynamic battle camera enabled, 8 rebuilt map meshes (zero pool slabs), 11 Ch29 materials, statue-free 7968x2148 T29_SmokeFog_0, 30 harmonized lamps + 6 reflection captures, and 5 expanded Ch29_Darkness cards."));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
