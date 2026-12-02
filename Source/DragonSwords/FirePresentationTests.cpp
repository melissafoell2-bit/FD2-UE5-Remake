#if WITH_DEV_AUTOMATION_TESTS
#include "BattleActionClock.h"
#include "AuthoredScalarCurve.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
namespace {
TSharedPtr<FJsonObject> FireJson(const FString& Path)
{
    FString Text;TSharedPtr<FJsonObject> O;
    if(FFileHelper::LoadFileToString(Text,*Path))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),O);
    return O;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonFireMarkersTest,"DragonSwords.Presentation.FireGroupedMarkers",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonFireMarkersTest::RunTest(const FString&)
{
    const auto Db=FireJson(FPaths::ProjectContentDir()/TEXT("Dos/db.json"));
    const auto Candidate=FireJson(FPaths::ProjectDir()/TEXT("work/fire-action-adapter/character-candidate.json"));
    const auto Oracle=FireJson(FPaths::ProjectDir()/TEXT("work/fire-action-adapter/cubic-curve-oracle86.json"));
    if(!TestTrue(TEXT("Original data and independent Fire evidence exist"),Db.IsValid()&&Candidate.IsValid()&&Oracle.IsValid()))return false;
    const double Bios=65536./1193182.;TArray<double> Markers;double Ticks=0;
    for(const auto& Value:Db->GetArrayField(TEXT("animations")))
    {
        const auto A=Value->AsObject();if(A->GetIntegerField(TEXT("id"))!=376)continue;
        for(const auto& Frame:A->GetArrayField(TEXT("frames")))
        {
            const auto F=Frame->AsObject();if(F->GetIntegerField(TEXT("hit_flag_raw")))Markers.Add(Ticks*Bios);
            Ticks+=F->GetNumberField(TEXT("latency"));
        }
    }
    if(!TestEqual(TEXT("Original fire attack owns six markers"),Markers.Num(),6))return false;
    for(const auto& Value:Candidate->GetObjectField(TEXT("125"))->GetArrayField(TEXT("attack_variants")))
    {
        const auto V=Value->AsObject(),P=V->GetObjectField(TEXT("profile"));TArray<double> Contacts;TArray<int32> Indices;
        for(const auto& X:P->GetArrayField(TEXT("hit_seconds")))Contacts.Add(X->AsNumber());
        for(const auto& X:P->GetArrayField(TEXT("source_marker_contact_indices")))Indices.Add(int32(X->AsNumber()));
        FDragonBattleActionClock Clock;FString Error;
        if(!TestTrue(TEXT("Accepted contact mapping builds"),Clock.Build(Ticks*Bios,Markers,0,P->GetNumberField(TEXT("attack_duration_seconds")),P->GetNumberField(TEXT("recovery_hold_seconds")),Contacts,Error,Indices)))return false;
        TestTrue(TEXT("No original marker fires before the final impact"),Clock.SourceAt(Contacts.Last()-.0001)<Markers[0]);
        TestTrue(TEXT("Final impact reaches the sixth original marker"),FMath::IsNearlyEqual(Clock.SourceAt(Contacts.Last()),Markers.Last(),1.e-9));
        for(double Rate:{3.,15.,30.,60.,240.})
        {
            TArray<int32> Counts;Counts.Init(0,6);double Previous=0;
            for(double Time=0;Time<Clock.Duration()+1/Rate;Time+=1/Rate)
            {
                const double Now=Clock.SourceAt(Time);
                for(int32 I=0;I<6;++I)if(Previous<Markers[I]&&Now>=Markers[I])++Counts[I];
                Previous=Now;
            }
            for(int32 Count:Counts)TestEqual(TEXT("Each original marker is consumed once, including a stalled frame"),Count,1);
        }
    }
    for(const auto& Pair:Oracle->GetObjectField(TEXT("curves"))->Values)
    {
        const auto C=Pair.Value->AsObject();const auto& Keys=C->GetArrayField(TEXT("keys"));const auto& Values=C->GetArrayField(TEXT("oracle"));double Maximum=0;
        for(int32 I=0;I<Values.Num();++I)Maximum=FMath::Max(Maximum,FMath::Abs(FDragonAuthoredScalarCurve::Sample(Keys,I/4.)-Values[I]->AsNumber()));
        TestTrue(TEXT("White flash matches every native 96 Hz sample"),Maximum<1.e-6);
    }
    return true;
}
#endif
