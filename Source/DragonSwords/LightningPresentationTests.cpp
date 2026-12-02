#if WITH_DEV_AUTOMATION_TESTS
#include "LightningMapPresentation.h"
#include "TeleportNativeCurve.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

namespace {
TSharedPtr<FJsonObject> ReadLightningReference(const TCHAR* Relative)
{
    FString Text;TSharedPtr<FJsonObject> Data;
    if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/Relative)))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data);
    return Data;
}
double NativeLightningPosition(const TArray<TSharedPtr<FJsonValue>>& Keys,double Frame)
{
    const auto* Previous=&Keys[0]->AsArray();
    if(Frame<=(*Previous)[0]->AsNumber())return (*Previous)[1]->AsNumber();
    for(int32 I=1;I<Keys.Num();++I)
    {
        const auto& Next=Keys[I]->AsArray();
        if(Frame<=Next[0]->AsNumber())return FMath::Lerp((*Previous)[1]->AsNumber(),Next[1]->AsNumber(),(Frame-(*Previous)[0]->AsNumber())/(Next[0]->AsNumber()-(*Previous)[0]->AsNumber()));
        Previous=&Next;
    }
    return (*Previous)[1]->AsNumber();
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonLightningSourceTest,"DragonSwords.Presentation.LightningNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonLightningSourceTest::RunTest(const FString&)
{
    const auto Data=ReadLightningReference(TEXT("Tests/Presentation/lightning118-native-curves.json"));
    if(!Data){AddError(TEXT("Missing accepted GS04 native samples"));return false;}
    int32 Count=0;double Maximum=0;FString Error;
    for(const auto& Pair:Data->GetObjectField(TEXT("material_curves"))->Values)
    {
        const auto R=Pair.Value->AsObject();FDragonTeleportNativeCurve Curve;
        if(!Curve.Read(R,Error)){AddError(Error);return false;}
        const double Rate=R->GetNumberField(TEXT("sample_fps"));const auto& Samples=R->GetArrayField(TEXT("native_samples"));
        for(int32 I=0;I<Samples.Num();++I)
        {
            const double Expected=Samples[I]->AsNumber();const double Difference=FMath::Abs(Curve.AtFrame(I*24./Rate)-Expected);
            Maximum=FMath::Max(Maximum,Difference);++Count;
            if(Difference>FMath::Max(.0001,FMath::Abs(Expected)*.000002))
            {AddError(FString::Printf(TEXT("GS04 %s sample %d differs from its accepted curve"),*Pair.Key,I));return false;}
        }
    }
    TestEqual(TEXT("All five native controls plus two sequence clocks at 192 Hz"),Count,6144);
    const auto& Bodies=Data->GetArrayField(TEXT("map_bodies"));TestEqual(TEXT("All five source recipient paths"),Bodies.Num(),5);
    for(const auto& Value:Bodies)
    {
        const auto B=Value->AsObject();const auto& Start=B->GetArrayField(TEXT("start"));const auto& Direction=B->GetArrayField(TEXT("away"));
        const auto Curves=B->GetObjectField(TEXT("curves"));const bool Miss=B->GetBoolField(TEXT("miss"));
        for(int32 I=0;I<104*8;++I)
        {
            const double Frame=I/8.;const auto Offset=DragonLightningMap::Reaction(Frame,Miss);
            const double Actual[]={Start[0]->AsNumber()+Direction[0]->AsNumber()*Offset.X,Start[1]->AsNumber()+Direction[1]->AsNumber()*Offset.X,Start[2]->AsNumber()+Offset.Y};
            const TCHAR* Names[]={TEXT("Location.X"),TEXT("Location.Y"),TEXT("Location.Z")};
            for(int32 Axis=0;Axis<3;++Axis)
                if(FMath::Abs(Actual[Axis]-NativeLightningPosition(Curves->GetArrayField(Names[Axis]),Frame))>.001)
                {AddError(TEXT("Two-round map reaction differs from the accepted source transform"));return false;}
        }
    }
    TestEqual(TEXT("Source MISS tile can now be a successful real target"),DragonLightningMap::StrikeOffset(false,45),-45.);
    TestEqual(TEXT("Any formerly successful tile can now MISS"),DragonLightningMap::StrikeOffset(true,0),45.);
    AddInfo(FString::Printf(TEXT("GS04 native shader samples %d, max error %.9f; five two-round source paths matched"),Count,Maximum));
    return true;
}
#endif
