#if WITH_DEV_AUTOMATION_TESTS
#include "LightningMapPresentation.h"
#include "SpellPresentationHolds.h"
#include "TeleportNativeCurve.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

namespace {
TSharedPtr<FJsonObject> ReadThunderReference(const TCHAR* Relative)
{
    FString Text;TSharedPtr<FJsonObject> Data;
    if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/Relative)))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data);
    return Data;
}
double NativeThunderPosition(const TArray<TSharedPtr<FJsonValue>>& Keys,double Frame)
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
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonThunderSourceTest,"DragonSwords.Presentation.ThunderNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonThunderSourceTest::RunTest(const FString&)
{
    const auto Data=ReadThunderReference(TEXT("Tests/Presentation/thunder119-native-curves.json"));
    if(!Data){AddError(TEXT("Missing accepted GS05 native samples"));return false;}
    int32 Count=0;double Maximum=0;FString Error;
    auto All=Data->GetObjectField(TEXT("material_curves"));
    for(const auto& Pair:Data->GetObjectField(TEXT("environment_curves"))->Values)All->SetField(Pair.Key,Pair.Value);
    for(const auto& Pair:All->Values)
    {
        const auto R=Pair.Value->AsObject();FDragonTeleportNativeCurve Curve;
        if(!Curve.Read(R,Error)){AddError(Error);return false;}
        const double Rate=R->GetNumberField(TEXT("sample_fps"));const auto& Samples=R->GetArrayField(TEXT("native_samples"));
        for(int32 I=0;I<Samples.Num();++I)
        {
            const double Expected=Samples[I]->AsNumber();const double Difference=FMath::Abs(Curve.AtFrame(I*24./Rate)-Expected);
            Maximum=FMath::Max(Maximum,Difference);++Count;
            if(Difference>FMath::Max(.0001,FMath::Abs(Expected)*.000002))
            {AddError(FString::Printf(TEXT("GS05 %s sample %d differs from its accepted curve"),*Pair.Key,I));return false;}
        }
    }
    TestEqual(TEXT("Eight native controls, two sequence clocks and two environment curves at 192 Hz"),Count,11488);
    const auto Pose=Data->GetObjectField(TEXT("pose_reference"));auto Definition=MakeShared<FJsonObject>();
    Definition->SetNumberField(TEXT("fps"),Pose->GetNumberField(TEXT("fps")));
    Definition->SetArrayField(TEXT("pose_holds"),Pose->GetArrayField(TEXT("holds")));
    if(!DragonValidateSpellHolds(Definition)){AddError(TEXT("Invalid accepted GS05 pose holds"));return false;}
    const auto& PoseSamples=Pose->GetArrayField(TEXT("samples"));
    TestEqual(TEXT("Native skeletal offsets and CC bounded hold samples"),PoseSamples.Num(),560);
    for(const auto& Sample:PoseSamples)
    {
        const auto& Pair=Sample->AsArray();
        if(FMath::Abs(DragonSpellPoseSeconds(Definition,Pair[0]->AsNumber()/24.)-Pair[1]->AsNumber())>1e-8)
        {AddError(TEXT("GS05 pose clock differs from native offsets and explicit CC hold durations"));return false;}
    }
    const auto& Hits=Pose->GetArrayField(TEXT("native_hits"));const auto& FilmHits=Pose->GetArrayField(TEXT("native_film_hits"));
    for(int32 I=0;I<Hits.Num();++I)
        TestTrue(TEXT("Native impact frame survives the inverse pose mapping"),FMath::Abs(DragonSpellFilmSeconds(Definition,Hits[I]->AsNumber()/24.)-FilmHits[I]->AsNumber()/24.)<1e-8);
    TestTrue(TEXT("Accepted cast end includes both pose holds"),FMath::Abs(DragonSpellFilmSeconds(Definition,Pose->GetNumberField(TEXT("game_end"))/24.)-Pose->GetNumberField(TEXT("film_end"))/24.)<1e-8);
    const auto& Bodies=Data->GetArrayField(TEXT("map_bodies"));TestEqual(TEXT("All five source recipient paths"),Bodies.Num(),5);
    for(const auto& Value:Bodies)
    {
        const auto B=Value->AsObject();const auto& Start=B->GetArrayField(TEXT("start"));const auto& Direction=B->GetArrayField(TEXT("away"));
        const auto Curves=B->GetObjectField(TEXT("curves"));const bool Miss=B->GetBoolField(TEXT("miss"));
        for(int32 I=0;I<108*8;++I)
        {
            const double Frame=I/8.;const auto Offset=DragonLightningMap::Reaction(Frame,Miss,FVector2D(30,46));
            const double Actual[]={Start[0]->AsNumber()+Direction[0]->AsNumber()*Offset.X,Start[1]->AsNumber()+Direction[1]->AsNumber()*Offset.X,Start[2]->AsNumber()+Offset.Y};
            const TCHAR* Names[]={TEXT("Location.X"),TEXT("Location.Y"),TEXT("Location.Z")};
            for(int32 Axis=0;Axis<3;++Axis)
                if(FMath::Abs(Actual[Axis]-NativeThunderPosition(Curves->GetArrayField(Names[Axis]),Frame))>.001)
                {AddError(TEXT("Two-round map reaction differs from the accepted source transform"));return false;}
        }
    }
    TestEqual(TEXT("Source MISS tile can now be a successful real target"),DragonLightningMap::StrikeOffset(false,45),-45.);
    TestEqual(TEXT("Any formerly successful tile can now MISS"),DragonLightningMap::StrikeOffset(true,0),45.);
    AddInfo(FString::Printf(TEXT("GS05 native shader samples %d, max error %.9f; five two-round source paths matched"),Count,Maximum));
    return true;
}
#endif
