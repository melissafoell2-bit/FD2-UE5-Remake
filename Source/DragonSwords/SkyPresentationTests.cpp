#if WITH_DEV_AUTOMATION_TESTS
#include "BattleActionClock.h"
#include "AuthoredScalarCurve.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
TSharedPtr<FJsonObject> SkyJson(const FString& Path)
{
    FString Text;TSharedPtr<FJsonObject> O;
    if(FFileHelper::LoadFileToString(Text,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),O);
    return O;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSkyMarkersTest,"DragonSwords.Presentation.SkyGroupedMarkers",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSkyMarkersTest::RunTest(const FString&)
{
    const auto Db=SkyJson(FPaths::ProjectContentDir()/TEXT("Dos/db.json"));
    const auto Candidate=SkyJson(FPaths::ProjectDir()/TEXT("work/skydemon-action-adapter/character-candidate.json"));
    const auto Oracle=SkyJson(FPaths::ProjectDir()/TEXT("work/skydemon-action-adapter/curve-oracle87.json"));
    const auto Native=SkyJson(FPaths::ProjectDir()/TEXT("work/skydemon-action-adapter/native-controls87.json"));
    if(!TestTrue(TEXT("Original data and independent Sky evidence exist"),Db.IsValid()&&Candidate.IsValid()&&Oracle.IsValid()&&Native.IsValid()))return false;
    const double Bios=65536./1193182.;TArray<double> Markers;double Ticks=0;
    for(const auto& Value:Db->GetArrayField(TEXT("animations")))
    {
        const auto A=Value->AsObject();if(A->GetIntegerField(TEXT("id"))!=379)continue;
        for(const auto& Frame:A->GetArrayField(TEXT("frames")))
        {
            const auto F=Frame->AsObject();if(F->GetIntegerField(TEXT("hit_flag_raw")))Markers.Add(Ticks*Bios);
            Ticks+=F->GetNumberField(TEXT("latency"));
        }
    }
    if(!TestEqual(TEXT("Original fire attack owns five markers"),Markers.Num(),5))return false;
    for(const auto& Value:Candidate->GetObjectField(TEXT("126"))->GetArrayField(TEXT("attack_variants")))
    {
        const auto V=Value->AsObject(),P=V->GetObjectField(TEXT("profile"));TArray<double> Contacts;TArray<int32> Indices;
        for(const auto& X:P->GetArrayField(TEXT("hit_seconds")))Contacts.Add(X->AsNumber());
        for(const auto& X:P->GetArrayField(TEXT("source_marker_contact_indices")))Indices.Add(int32(X->AsNumber()));
        FDragonBattleActionClock Clock;FString Error;
        if(!TestTrue(TEXT("Accepted contact mapping builds"),Clock.Build(Ticks*Bios,Markers,0,P->GetNumberField(TEXT("attack_duration_seconds")),P->GetNumberField(TEXT("recovery_hold_seconds")),Contacts,Error,Indices)))return false;
        TestTrue(TEXT("No original marker fires before the final impact"),Clock.SourceAt(Contacts.Last()-.0001)<Markers[0]);
        TestTrue(TEXT("Final impact reaches the fifth original marker"),FMath::IsNearlyEqual(Clock.SourceAt(Contacts.Last()),Markers.Last(),1.e-9));
        for(double Rate:{3.,15.,30.,60.,240.})
        {
            TArray<int32> Counts;Counts.Init(0,5);double Previous=0;
            for(double Time=0;Time<Clock.Duration()+1/Rate;Time+=1/Rate)
            {
                const double Now=Clock.SourceAt(Time);
                for(int32 I=0;I<5;++I)if(Previous<Markers[I]&&Now>=Markers[I])++Counts[I];
                Previous=Now;
            }
            for(int32 Count:Counts)TestEqual(TEXT("Each original marker is consumed once, including a stalled frame"),Count,1);
        }
    }
    for(const auto& Pair:Oracle->GetObjectField(TEXT("curves"))->Values)
    {
        const auto C=Pair.Value->AsObject();const auto& Keys=C->GetArrayField(TEXT("keys"));const auto& Values=Native->GetObjectField(TEXT("curves"))->GetObjectField(Pair.Key)->GetArrayField(TEXT("ue_values_96hz"));double Maximum=0;
        if(!TestEqual(TEXT("Native oracle cannot be empty or truncated"),Values.Num(),C->GetIntegerField(TEXT("oracle_samples")))||!TestTrue(TEXT("Full film curve samples present"),Values.Num()>4000))return false;
        for(int32 I=0;I<Values.Num();++I)Maximum=FMath::Max(Maximum,FMath::Abs(FDragonAuthoredScalarCurve::Sample(Keys,I/4.)-Values[I]->AsNumber()));
        TestTrue(TEXT("Every control matches the native 96 Hz oracle"),Maximum<1.e-6);
    }
    return true;
}
#endif
