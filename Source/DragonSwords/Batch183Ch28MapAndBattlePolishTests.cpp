#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Materials/MaterialInterface.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBatch183Ch28MapAndBattlePolishTest,
	"DragonSwords.Batch183.Ch28MapAndBattlePolish",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch183Ch28MapAndBattlePolishTest::RunTest(const FString&)
{
	// 1. Verify all 8 rebuilt seamless Ch28 Tactical Map StaticMeshes load cleanly.
	static const TCHAR* RebuiltMeshes[] = {
		TEXT("/Game/Chapters/Ch28/StaticMesh/260bb899a734/SM_Map28_Glass.SM_Map28_Glass"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/68ab79f9a3ba/SM_Map28_Grate.SM_Map28_Grate"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/253bbf601798/SM_Map28_Fascia.SM_Map28_Fascia"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/ff6f3365120d/SM_Map28_Pads.SM_Map28_Pads"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/43e31faf83b9/SM_Map28_Props.SM_Map28_Props"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/f0a7c63d64b7/SM_Map28_Stairs.SM_Map28_Stairs"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/56fc6b8de096/SM_Map28_Channel.SM_Map28_Channel"),
		TEXT("/Game/Chapters/Ch28/StaticMesh/1dae3654a022/SM_Map28_FloorLight.SM_Map28_FloorLight"),
	};
	for (const TCHAR* Path : RebuiltMeshes)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Ch28 rebuilt mesh loads: %s"), Path), Mesh);
	}

	// Verify SM_Map28_Props carries the upgraded circular teleport node slot.
	if (UStaticMesh* PropsMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Game/Chapters/Ch28/StaticMesh/43e31faf83b9/SM_Map28_Props.SM_Map28_Props")))
	{
		bool bHasPadNodeSlot = false;
		for (const FStaticMaterial& SM : PropsMesh->GetStaticMaterials())
		{
			if (SM.MaterialSlotName.ToString().Contains(TEXT("pad node"), ESearchCase::IgnoreCase) ||
				SM.MaterialSlotName.ToString().Contains(TEXT("pad_node"), ESearchCase::IgnoreCase))
			{
				bHasPadNodeSlot = true;
				break;
			}
		}
		TestTrue(TEXT("SM_Map28_Props has upgraded M28 pad node material slot"), bHasPadNodeSlot);
	}

	// 2. Verify all 3 crisp 2K arcane teleport pad textures are linear & NeverStream.
	static const TCHAR* PadTextures[] = {
		TEXT("/Game/Chapters/Ch28/Texture2D/a5e25e617168/T28m_PadCircuit_T.T28m_PadCircuit_T"),
		TEXT("/Game/Chapters/Ch28/Texture2D/4e1aea57c398/T28m_PadCircuit_U.T28m_PadCircuit_U"),
		TEXT("/Game/Chapters/Ch28/Texture2D/B183/T28m_PadNode.T28m_PadNode"),
	};
	for (const TCHAR* Path : PadTextures)
	{
		UTexture2D* Tex = LoadObject<UTexture2D>(nullptr, Path);
		if (TestNotNull(FString::Printf(TEXT("Ch28 pad texture loads: %s"), Path), Tex))
		{
			TestFalse(FString::Printf(TEXT("Pad texture linear (sRGB=false): %s"), Path), Tex->SRGB);
			TestTrue(FString::Printf(TEXT("Pad texture NeverStream=true: %s"), Path), Tex->NeverStream);
		}
	}

	// 3. Verify upgraded & new Ch28 Tactical Map materials load cleanly.
	static const TCHAR* Ch28Materials[] = {
		TEXT("/Game/Chapters/Ch28/Material/ebaa6db6e25b/M28c_Grate.M28c_Grate"),
		TEXT("/Game/Chapters/Ch28/Material/b683fde9b6fc/M28c_Deck.M28c_Deck"),
		TEXT("/Game/Chapters/Ch28/Material/4a67d2e621de/M28c_LightTread.M28c_LightTread"),
		TEXT("/Game/Chapters/Ch28/Material/5051063a8419/M28c_Skylight.M28c_Skylight"),
		TEXT("/Game/Chapters/Ch28/Material/6bca17692976/M28c_Hole.M28c_Hole"),
		TEXT("/Game/Chapters/Ch28/Material/66fc7c23fc2e/M28c_PadT.M28c_PadT"),
		TEXT("/Game/Chapters/Ch28/Material/623bfdca1119/M28c_PadU.M28c_PadU"),
		TEXT("/Game/Chapters/Ch28/Material/77f574f19a52/M28c_Channel.M28c_Channel"),
		TEXT("/Game/Chapters/Ch28/Material/0c1e36e4f402/M28c_Energy.M28c_Energy"),
		TEXT("/Game/Chapters/Ch28/Material/b8ded6e7815f/M28c_Fret.M28c_Fret"),
		TEXT("/Game/Chapters/Ch28/Material/6a07abcf9def/M28c_Rock.M28c_Rock"),
		TEXT("/Game/Chapters/Ch28/Material/B183/B183_M28c_PadNode.B183_M28c_PadNode"),
		TEXT("/Game/Chapters/Ch28/Material/B183/B183_M28_HoloRing.B183_M28_HoloRing"),
	};
	for (const TCHAR* Path : Ch28Materials)
	{
		UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Ch28 material loads: %s"), Path), Mat);
	}

	// 4. Verify Ch28_Explorer battle scene far-center anti-whiteout material calibration & SM28_Pad elevation.
	static const TCHAR* FarPlatMaterials[] = {
		TEXT("/Game/Shared/MaterialInstanceConstant/a3c9e5c1414e/MI28_FarPlatSteel.MI28_FarPlatSteel"),
		TEXT("/Game/Shared/MaterialInstanceConstant/d12345f16a81/MI28_FarPlatDark.MI28_FarPlatDark"),
		TEXT("/Game/Shared/MaterialInstanceConstant/a8e3d1104d89/MI28_FarPlatEdge.MI28_FarPlatEdge"),
	};
	for (const TCHAR* Path : FarPlatMaterials)
	{
		UMaterialInstanceConstant* MI = LoadObject<UMaterialInstanceConstant>(nullptr, Path);
		if (TestNotNull(FString::Printf(TEXT("Ch28 far platform MI loads: %s"), Path), MI))
		{
			float HazeVal = 1.0f, HazeLow = 1.0f, HazeI = 1.0f;
			MI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Haze")), HazeVal);
			MI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HazeLow")), HazeLow);
			MI->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HazeI")), HazeI);
			TestTrue(FString::Printf(TEXT("%s Haze <= 0.12 (got %.3f)"), Path, HazeVal), HazeVal <= 0.12f);
			TestTrue(FString::Printf(TEXT("%s HazeLow <= 0.20 (got %.3f)"), Path, HazeLow), HazeLow <= 0.20f);
			TestTrue(FString::Printf(TEXT("%s HazeI <= 0.35 (got %.3f)"), Path, HazeI), HazeI <= 0.35f);
		}
	}

	if (UMaterialInstanceConstant* RockFar = LoadObject<UMaterialInstanceConstant>(nullptr, TEXT("/Game/Shared/MaterialInstanceConstant/e9e2d5c84f1b/MI28_RockFar.MI28_RockFar")))
	{
		float HazeVal = 1.0f, HazeI = 1.0f;
		RockFar->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Haze")), HazeVal);
		RockFar->GetScalarParameterValue(FMaterialParameterInfo(TEXT("HazeI")), HazeI);
		TestTrue(FString::Printf(TEXT("MI28_RockFar Haze <= 0.18 (got %.3f)"), HazeVal), HazeVal <= 0.18f);
		TestTrue(FString::Printf(TEXT("MI28_RockFar HazeI <= 0.35 (got %.3f)"), HazeI), HazeI <= 0.35f);
	}
	else
	{
		AddError(TEXT("MI28_RockFar failed to load"));
	}

	// Verify Ch28_Explorer SM28_Pad actor is elevated >= 1.5cm above coplanar platform recess floor.
	if (UPackage* BatPkg = LoadPackage(nullptr, TEXT("/Game/Chapters/Ch28/Battle/Maps/Ch28_Explorer"), LOAD_None))
	{
		if (UWorld* BatWorld = UWorld::FindWorldInPackage(BatPkg))
		{
			bool bFoundPad = false;
			for (TActorIterator<AStaticMeshActor> It(BatWorld); It; ++It)
			{
				const UStaticMeshComponent* MeshComp = It->GetStaticMeshComponent();
				const bool bIsPadMesh = MeshComp && MeshComp->GetStaticMesh() && MeshComp->GetStaticMesh()->GetName() == TEXT("SM28_Pad");
				if (It->GetActorLabel() == TEXT("SM28_Pad") || bIsPadMesh)
				{
					bFoundPad = true;
					const double Z = It->GetActorLocation().Z;
					TestTrue(FString::Printf(TEXT("Ch28_Explorer SM28_Pad Z >= 1.5cm (got %.2f)"), Z), Z >= 1.5);
					break;
				}
			}
			TestTrue(TEXT("Found SM28_Pad in Ch28_Explorer"), bFoundPad);
		}
		else
		{
			AddError(TEXT("Could not find UWorld in Ch28_Explorer package"));
		}
	}
	else
	{
		AddError(TEXT("Failed to load Ch28_Explorer package"));
	}

	AddInfo(TEXT("[Batch183] Verified 8 rebuilt Ch28 map meshes, 3 linear NeverStream pad textures, 13 Ch28 materials, anti-whiteout far MIs, and Ch28_Explorer SM28_Pad Z-offset."));
	return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
