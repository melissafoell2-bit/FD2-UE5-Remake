#if WITH_DEV_AUTOMATION_TESTS
#include "BattleMotionCurves.h"
#include "DragonDataRegistry.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonGaiaMotion,"DragonSwords.Presentation.GaiaMissSpacing",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonGaiaMotion::RunTest(const FString&)
{
    const auto Gaia=FDragonDataRegistry::LoadFormFromDisk(30);
    if(!Gaia)return AddError(TEXT("Runtime character shard 30 unavailable")),false;
    bool ReproducedOldCrossing=false;
    for(const auto& Variant:Gaia->GetArrayField(TEXT("attack_variants")))
    {
        const auto P=Variant->AsObject()->GetObjectField(TEXT("profile"));TArray<FVector4> Attack,Target;
        auto Read=[&](const TCHAR* Key,TArray<FVector4>& Out)
        {for(const auto& Value:P->GetArrayField(Key)){const auto& A=Value->AsArray();Out.Emplace(A[0]->AsNumber(),A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber());}};
        Read(TEXT("attack_root_cm"),Attack);Read(TEXT("attack_target_root_cm"),Target);
        const double Gap=P->GetNumberField(TEXT("attack_gap_cm")),Duration=P->GetNumberField(TEXT("attack_duration_seconds"));
        double Minimum=TNumericLimits<double>::Max();bool SameSpacing=true,Grounded=true;
        for(double T=0;T<=Duration;T+=1./120)
        {
            const FVector Hit=FDragonBattleMotion::AttackOffset(Attack,Target,T,true),Miss=FDragonBattleMotion::AttackOffset(Attack,Target,T,false);
            const FVector Recoil=FDragonBattleMotion::Sample(Target,T);
            const double HitGap=Gap+Recoil.Y-Hit.Y,MissGap=Gap-Miss.Y;
            SameSpacing&=FMath::Abs(HitGap-MissGap)<1.e-8;Minimum=FMath::Min(Minimum,MissGap);
            Grounded&=FMath::Abs(Hit.Z)<1.e-8&&FMath::Abs(Miss.Z)<1.e-8&&FMath::Abs(Recoil.Z)<1.e-8;
            ReproducedOldCrossing|=Gap-Hit.Y<0;
        }
        TestTrue(TEXT("Miss keeps the accepted successful combo's relative spacing"),SameSpacing);
        TestTrue(TEXT("Both variants retain at least the accepted 79cm root separation"),Minimum>79);
        TestTrue(TEXT("Presentation adaptation never launches the target"),Grounded);
    }
    TestTrue(TEXT("Actual Gaia A data reproduces the old crossing without miss compensation"),ReproducedOldCrossing);
    return true;
}
#endif
