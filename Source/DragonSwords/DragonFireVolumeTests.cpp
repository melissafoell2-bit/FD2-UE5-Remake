#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "SparseVolumeTexture/SparseVolumeTexture.h"
#include "PixelFormat.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonFireVolumeTest,"DragonSwords.Presentation.DragonFireVolumeMetadata",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonFireVolumeTest::RunTest(const FString&)
{
    const TCHAR* Assets[]={TEXT("/Game/Shared/AnimatedSparseVolumeTexture/22be812ff7c8/fire.fire"),TEXT("/Game/Shared/AnimatedSparseVolumeTexture/15bb13d13f5d/fire.fire")};
    auto Root=MakeShared<FJsonObject>();
    for(const TCHAR* Path:Assets)
    {
        auto* T=LoadObject<UStreamableSparseVolumeTexture>(nullptr,Path);
        if(!T){AddError(FString(TEXT("Missing GS02 shared SVT: "))+Path);return false;}
        auto D=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Counts;int32 Roots=0;
        for(int32 F=0;F<T->GetNumFrames();++F)
        {
            const auto* R=T->GetFrame(F)->GetResources();Counts.Add(MakeShared<FJsonValueNumber>(double(R->StreamingMetaData.GetNumTiles())));
            if(!R->Topology.MipInfo.IsEmpty()&&R->Topology.MipInfo.Last().PageCount>0)++Roots;
        }
        D->SetArrayField(TEXT("tiles"),Counts);D->SetNumberField(TEXT("roots"),Roots);
        D->SetNumberField(TEXT("format_a_bytes"),GPixelFormats[T->FormatA].BlockBytes);D->SetNumberField(TEXT("format_b_bytes"),GPixelFormats[T->FormatB].BlockBytes);
        D->SetNumberField(TEXT("source_pool_factor"),T->StreamingPoolSizeFactor);D->SetNumberField(TEXT("source_prefetch"),T->NumberOfPrefetchFrames);
        Root->SetObjectField(Path,D);TestTrue(TEXT("Accepted native frame count"),Counts.Num()==134||Counts.Num()==145);
    }
    FString Text;FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Text));
    TestTrue(TEXT("Actual native tile metadata saved"),FFileHelper::SaveStringToFile(Text,*(FPaths::ProjectDir()/TEXT("work/dragon-spell117/volume-metadata117.json"))));
    return true;
}
#endif
