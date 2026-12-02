#include "Misc/AutomationTest.h"
#include "DragonLaserMapVfx.h"
#include "DragonGameInstance.h"
#include "DragonSfx.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Sound/SoundBase.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FBatch182LaserTurretBattleAndMapVfxTest,
	"DragonSwords.Batch182.LaserTurretBattleAndMapVfx",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FBatch182LaserTurretBattleAndMapVfxTest::RunTest(const FString&)
{
	// 1. Verify all shared meshes & form-113 battle-parity materials used by UDragonLaserMapVfx resolve cleanly.
	static const TCHAR* RequiredMeshes[] = {
		TEXT("/Engine/BasicShapes/Sphere.Sphere"),
		TEXT("/Engine/BasicShapes/Plane.Plane"),
		TEXT("/Engine/BasicShapes/Cube.Cube"),
	};
	for (const TCHAR* Path : RequiredMeshes)
	{
		UStaticMesh* Mesh = LoadObject<UStaticMesh>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Mesh loads: %s"), Path), Mesh);
	}

	static const TCHAR* RequiredMaterials[] = {
		TEXT("/Game/Shared/Material/cab88ca0f2fa/M_BFX_Charge.M_BFX_Charge"),
		TEXT("/Game/Shared/Material/af5cdc4816c0/M_BFX_ChargeCore.M_BFX_ChargeCore"),
		TEXT("/Game/Shared/Material/666b6a023511/M_BFX_ChargeHalo.M_BFX_ChargeHalo"),
		TEXT("/Game/Shared/Material/ccf9bdd82216/M_BFX_ChargeStreak.M_BFX_ChargeStreak"),
		TEXT("/Game/Shared/Material/9fb53967a1bc/M_BFX_Ring.M_BFX_Ring"),
		TEXT("/Game/Shared/MaterialInstanceConstant/876609d9eecb/MI_BFX_Ring_White.MI_BFX_Ring_White"),
		TEXT("/Game/Shared/Material/616fff042324/M_BFX_GroundGlow.M_BFX_GroundGlow"),
		TEXT("/Game/Shared/Material/3a0623f3fae1/M_BFX_Beam2.M_BFX_Beam2"),
		TEXT("/Game/Shared/MaterialInstanceConstant/8b4a39fdd5db/MI_BFX_BeamCore.MI_BFX_BeamCore"),
		TEXT("/Game/Shared/Material/2db07d52f1fa/M_BFX_Halo.M_BFX_Halo"),
		TEXT("/Game/Shared/Material/470529d629ba/M_BFX_Spiral.M_BFX_Spiral"),
		TEXT("/Game/Shared/MaterialInstanceConstant/9b58da34e616/MI_BFX_SpiralRev.MI_BFX_SpiralRev"),
		TEXT("/Game/Shared/MaterialInstanceConstant/a7d4a1337a5d/MI_BFX_MuzzleFlash.MI_BFX_MuzzleFlash"),
		TEXT("/Game/Shared/Material/5c725b934394/M_BFX_Flash.M_BFX_Flash"),
		TEXT("/Game/Shared/Material/93705d8712db/M_BFX_Core.M_BFX_Core"),
		TEXT("/Game/Shared/MaterialInstanceConstant/5f935beac0cc/MI_BFX_Star_White.MI_BFX_Star_White"),
		TEXT("/Game/Shared/MaterialInstanceConstant/1e55a767089f/MI_BFX_Scorch_main.MI_BFX_Scorch_main"),
		TEXT("/Game/Shared/MaterialInstanceConstant/e19b786ad0e3/MI_BFX_Dust_Soft.MI_BFX_Dust_Soft"),
		TEXT("/Game/Shared/Material/6fe96e538317/M_BFX_Ember.M_BFX_Ember"),
		TEXT("/Game/Shared/MaterialInstanceConstant/4813cc7466ea/MI_BFX_Spark_Orange.MI_BFX_Spark_Orange"),
		TEXT("/Game/Shared/Material/1b7aad37efea/M_BFX_Chunk.M_BFX_Chunk"),
		TEXT("/Game/Shared/Material/5ce4bb9c3f67/M_GSM29_RangePad.M_GSM29_RangePad"),
		TEXT("/Game/Shared/MaterialInstanceConstant/a033eebdd30c/MI_Explosion_11.MI_Explosion_11"),
	};
	for (const TCHAR* Path : RequiredMaterials)
	{
		UMaterialInterface* Mat = LoadObject<UMaterialInterface>(nullptr, Path);
		TestNotNull(FString::Printf(TEXT("Material loads: %s"), Path), Mat);
	}

	// 2. Verify form=113 battle definition & 5 attack SFX cues exist and load cleanly.
	FString FormText;
	const FString FormPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/Forms/form-113.json");
	if (!TestTrue(TEXT("form-113.json exists"), FFileHelper::LoadFileToString(FormText, *FormPath)))
	{
		return false;
	}
	TSharedPtr<FJsonObject> FormObj;
	if (!TestTrue(TEXT("form-113.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FormText), FormObj) && FormObj.IsValid()))
	{
		return false;
	}
	TestTrue(TEXT("form-113 has attack clip"), FormObj->GetObjectField(TEXT("clips"))->HasField(TEXT("attack")));
	TestTrue(TEXT("form-113 has vfx section"), FormObj->HasField(TEXT("vfx")));

	FString AudioText;
	const FString AudioPath = FPaths::ProjectContentDir() / TEXT("Remake/Data/combat-audio.json");
	if (!TestTrue(TEXT("combat-audio.json exists"), FFileHelper::LoadFileToString(AudioText, *AudioPath)))
	{
		return false;
	}
	TSharedPtr<FJsonObject> AudioObj;
	if (!TestTrue(TEXT("combat-audio.json parses"), FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(AudioText), AudioObj) && AudioObj.IsValid()))
	{
		return false;
	}
	const TSharedPtr<FJsonObject>* Form113Audio = nullptr;
	if (!TestTrue(TEXT("combat-audio has form 113"), AudioObj->GetObjectField(TEXT("forms"))->TryGetObjectField(TEXT("113"), Form113Audio) && Form113Audio && (*Form113Audio).IsValid()))
	{
		return false;
	}
	int32 AttackCueCount = 0;
	for (const TSharedPtr<FJsonValue>& V : (*Form113Audio)->GetArrayField(TEXT("cues")))
	{
		const TSharedPtr<FJsonObject> Obj = V->AsObject();
		if (!Obj || Obj->GetStringField(TEXT("phase")) != TEXT("attack")) continue;
		const FString AssetPath = Obj->GetStringField(TEXT("asset"));
		USoundBase* Sound = LoadObject<USoundBase>(nullptr, *AssetPath);
		TestNotNull(FString::Printf(TEXT("Form 113 attack SFX loads: %s"), *AssetPath), Sound);
		++AttackCueCount;
	}
	TestTrue(TEXT("Form 113 has >= 5 authored attack audio cues"), AttackCueCount >= 5);

	// 3. Verify timing contract invariants on UDragonLaserMapVfx.
	TestTrue(TEXT("ChargeEnd > 0.3s"), UDragonLaserMapVfx::DefaultChargeEnd > 0.3f);
	TestTrue(TEXT("BeamOffStart > ChargeEnd + 0.5s"), UDragonLaserMapVfx::DefaultBeamOffStart > UDragonLaserMapVfx::DefaultChargeEnd + 0.5f);
	TestTrue(TEXT("TotalDuration > BeamOffEnd + 0.4s"), UDragonLaserMapVfx::DefaultTotalDuration > UDragonLaserMapVfx::DefaultBeamOffEnd + 0.4f);
	TestTrue(TEXT("SkipUnlock >= ChargeEnd"), UDragonLaserMapVfx::DefaultSkipUnlock >= UDragonLaserMapVfx::DefaultChargeEnd);

	AddInfo(FString::Printf(TEXT("[Batch182] Verified 3 meshes, 23 materials, form-113 battle kit, and %d attack SFX cues."), AttackCueCount));
	return true;
}
