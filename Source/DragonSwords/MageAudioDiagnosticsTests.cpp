#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "HAL/FileManager.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "Sound/SoundConcurrency.h"
#include "Serialization/BulkData.h"
#include "Serialization/JsonSerializer.h"
#include "Audio.h"

// Read-only diagnostic for the canonical release wave. Explicitly invoked;
// never cooked into the game and never saves or reimports an asset.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMageAudioDataTest,"DragonSwords.Audio.MageCanonicalData",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FMageAudioDataTest::RunTest(const FString&)
{
    auto* Wave=LoadObject<USoundWave>(nullptr,TEXT("/Game/Shared/SFX/S_f37a89a1098a8e3ea4c9.S_f37a89a1098a8e3ea4c9"));
    if(!TestNotNull(TEXT("Canonical M090 release wave"),Wave))return false;
    if(!TestTrue(TEXT("Published exception uses PCM"),Wave->GetSoundAssetCompressionType()==ESoundAssetCompressionType::PCM))return false;
    if(!TestEqual(TEXT("Canonical combat class retained"),GetPathNameSafe(Wave->SoundClassObject),FString(TEXT("/Game/Shared/Audio/SC_CombatSFX.SC_CombatSFX"))))return false;
    if(!TestEqual(TEXT("Canonical combat submix retained"),GetPathNameSafe(Wave->SoundSubmixObject),FString(TEXT("/Game/Shared/Audio/SM_CombatSFX.SM_CombatSFX"))))return false;
    if(!TestEqual(TEXT("Canonical concurrency count retained"),Wave->ConcurrencySet.Num(),1))return false;
    if(!TestEqual(TEXT("Canonical concurrency retained"),GetPathNameSafe(*Wave->ConcurrencySet.begin()),FString(TEXT("/Game/Shared/Audio/SFX_Concurrency.SFX_Concurrency"))))return false;
    const FString Dir=FPaths::ProjectDir()/TEXT("work/mage-audio-diagnostic100h");
    IFileManager::Get().MakeDirectory(*Dir,true);
    TArray<uint8> Raw,File;uint32 Rate=0;uint16 Channels=0;
    if(!TestTrue(TEXT("Read original imported samples"),Wave->GetImportedSoundWaveData(Raw,Rate,Channels)))return false;
    SerializeWaveFile(File,Raw.GetData(),Raw.Num(),Channels,Rate);
    if(!TestTrue(TEXT("Save read-only imported PCM evidence"),FFileHelper::SaveArrayToFile(File,*(Dir/TEXT("imported.wav")))))return false;
    auto* Bulk=Wave->GetCompressedData(TEXT("PCM"));
    if(!TestNotNull(TEXT("Current native PCM payload"),Bulk))return false;
    const int64 Bytes=Bulk->GetBulkDataSize();
    if(!TestTrue(TEXT("Bounded nonempty native payload"),Bytes>0&&Bytes<MAX_int32))return false;
    const auto* Data=static_cast<const uint8*>(Bulk->LockReadOnly());File.Empty();File.Append(Data,int32(Bytes));Bulk->Unlock();
    if(!TestTrue(TEXT("Save native payload evidence"),FFileHelper::SaveArrayToFile(File,*(Dir/TEXT("native-pcm.wav")))))return false;
    auto O=MakeShared<FJsonObject>();O->SetBoolField(TEXT("complete"),true);
    O->SetNumberField(TEXT("source_rate"),Rate);O->SetNumberField(TEXT("channels"),Channels);O->SetNumberField(TEXT("imported_pcm_bytes"),Raw.Num());
    O->SetNumberField(TEXT("native_bytes"),Bytes);O->SetNumberField(TEXT("platform_rate"),Wave->GetSampleRateForCurrentPlatform());
    O->SetStringField(TEXT("compressed_guid"),Wave->CompressedDataGuid.ToString());O->SetBoolField(TEXT("asset_saved"),false);
    FString Text;FJsonSerializer::Serialize(O,TJsonWriterFactory<>::Create(&Text));
    return TestTrue(TEXT("Save diagnostic metadata"),FFileHelper::SaveStringToFile(Text,*(Dir/TEXT("result.json"))));
}
#endif
