#include "Fd2TownSourceClock.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonTownSourceClockTest,"DragonSwords.Presentation.TownSourceClock",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonTownSourceClockTest::RunTest(const FString&)
{
    const TCHAR* Files[]={TEXT("town-revival-source.json"),TEXT("town-promotion/town-promotion-source.json")};
    for(int32 Kind=0;Kind<2;++Kind)
    {
        FString Text;TSharedPtr<FJsonObject> Oracle;
        if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures")/Files[Kind]))||
           !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Oracle))
        {AddError(TEXT("Missing original instruction timing oracle"));return false;}
        for(const auto& Value:Oracle->GetArrayField(TEXT("cases")))
        {
            const auto Case=Value->AsObject();const double Start=Case->GetNumberField(TEXT("start_seconds"));
            const double Duration=Kind?Fd2TownSourceClock::Promotion(Start):Fd2TownSourceClock::Revival(Start);
            TestTrue(TEXT("Prediction matches original instructions, including fractional BIOS and counter wrap"),
                FMath::Abs(Duration-Case->GetNumberField(TEXT("duration_seconds")))<1.e-8);
        }
    }
    FString Text;TSharedPtr<FJsonObject> Cash;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Core/Fixtures/town-cash-source.json")))||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Cash))return false;
    for(const auto& Value:Cash->GetArrayField(TEXT("cases")))
    {
        const auto Case=Value->AsObject();
        TArray<int32> Before,After;
        auto Digits=[](int32 Gold,TArray<int32>& Out){const FString S=FString::Printf(TEXT("%08d"),Gold);for(int32 I=0;I<8;++I)Out.Add(S[I]-'0');};
        Digits(Case->GetIntegerField(TEXT("initial_gold")),Before);Digits(Case->GetIntegerField(TEXT("final_gold")),After);
        TestTrue(TEXT("Cash prediction matches source digit-roll instruction duration"),FMath::Abs(Fd2TownSourceClock::Cash(Before,After)-Case->GetNumberField(TEXT("duration_seconds")))<1.e-8);
    }
    return true;
}
