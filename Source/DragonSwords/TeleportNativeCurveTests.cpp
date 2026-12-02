#if WITH_DEV_AUTOMATION_TESTS
#include "TeleportNativeCurve.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonTeleportNativeCurveTest,"DragonSwords.Presentation.TeleportNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonTeleportNativeCurveTest::RunTest(const FString&)
{
    FString Text,Error;TSharedPtr<FJsonObject> Data;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Presentation/teleport115-native-curves.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data)){AddError(TEXT("Missing accepted native curve samples"));return false;}
    int32 Samples=0;double MaxError=0;
    for(const auto& Pair:Data->Values)
    {
        const auto R=Pair.Value->AsObject();FDragonTeleportNativeCurve Curve;
        if(!Curve.Read(R,Error)){AddError(Error);return false;}
        const double Rate=R->GetNumberField(TEXT("sample_fps"));const auto& Reference=R->GetArrayField(TEXT("native_samples"));
        for(int32 I=0;I<Reference.Num();++I)
        {
            const double Expected=Reference[I]->AsNumber(),Actual=Curve.AtFrame(I*24./Rate),Difference=FMath::Abs(Expected-Actual);
            MaxError=FMath::Max(MaxError,Difference);++Samples;
            if(Difference>FMath::Max(.0001,FMath::Abs(Expected)*.000002))
            {AddError(FString::Printf(TEXT("Native curve %s sample%d expected%.9f actual%.9f"),*Pair.Key,I,Expected,Actual));return false;}
        }
    }
    TestEqual(TEXT("Every native scalar and camera post curve at eight subframes"),Samples,14*1200);
    AddInfo(FString::Printf(TEXT("Accepted native16800 curve evaluations, max delta%.9f"),MaxError));return true;
}
#endif
