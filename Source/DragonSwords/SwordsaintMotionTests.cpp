#if WITH_DEV_AUTOMATION_TESTS
#include "BattleMotionCurves.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSwordsaintSpacing,"DragonSwords.Presentation.SwordsaintSideConstraint",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSwordsaintSpacing::RunTest(const FString&)
{
    // One-flash crosses a 670cm demo gap and ends 160cm behind the opponent.
    // The game must retain timing and the sideways path in both narrow and wide
    // formations, including interpolation during the four-frame dash.
    const TArray<FVector4> Source={FVector4(0,0,0,0),FVector4(27./24,3,0,0),FVector4(28./24,7,26,0),FVector4(29./24,12,415,0),FVector4(30./24,16,830,0),FVector4(63./24,16,830,0)};
    for(double Gap:{200.,350.,670.,1000.})
    {
        auto Fitted=Source;TestTrue(TEXT("Fit valid formation"),FDragonBattleMotion::FitForward(Fitted,Gap,85));
        bool Side=true,Clock=true,Lateral=true;
        for(int32 I=0;I<Fitted.Num();++I){Clock&=Fitted[I].X==Source[I].X;Lateral&=Fitted[I].Y==Source[I].Y;}
        for(double T=0;T<63./24;T+=1./240)Side&=Gap-FDragonBattleMotion::Sample(Fitted,T).Y>=85.-.000001;
        TestTrue(TEXT("Never crosses the defender"),Side);TestTrue(TEXT("Dash timing unchanged"),Clock);TestTrue(TEXT("Lateral motion unchanged"),Lateral);
        TestEqual(TEXT("Final forward gap exactly 85cm"),Gap-double(Fitted.Last().Z),85.);
    }
    auto Invalid=Source;TestFalse(TEXT("Impossible formation rejected"),FDragonBattleMotion::FitForward(Invalid,50,85));
    TestEqual(TEXT("Rejected fit leaves source curve unchanged"),double(Invalid.Last().Z),830.);
    // The two observed pass-through cases cover a lance and a longer dash.
    for(int32 Form:{5,44})
    {
        FString Text;TSharedPtr<FJsonObject> Art;
        FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/FString::Printf(TEXT("Remake/Data/Forms/form-%d.json"),Form)));
        if(!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Art)||!Art) return false;
        TArray<FVector4> Curve;
        for(const auto& V:Art->GetArrayField(TEXT("attack_root_cm")))
        {const auto& P=V->AsArray();Curve.Emplace(P[0]->AsNumber(),P[1]->AsNumber(),P[2]->AsNumber(),P[3]->AsNumber());}
        const auto Original=Curve;
        const double Gap=Art->GetNumberField(TEXT("attack_gap_cm"));double Scale=1.;
        TestTrue(TEXT("Pass-through root fits its actual gap"),FDragonBattleMotion::FitForwardWithin(Curve,Gap,FMath::Min(85.,Gap*.5),-1.,0.,0.,&Scale));
        TestTrue(TEXT("Forward travel is reduced"),Scale>0.&&Scale<1.);
        bool Ordered=true,SameTiming=true,MatchingVfx=true;
        for(int32 I=0;I<Curve.Num();++I)
        {
            Ordered&=Curve[I].Z<Gap;
            SameTiming&=Curve[I].X==Original[I].X&&Curve[I].Y==Original[I].Y&&Curve[I].W==Original[I].W;
            MatchingVfx&=FMath::IsNearlyEqual(double(Curve[I].Z),double(Original[I].Z)*Scale,1.e-6);
        }
        TestTrue(TEXT("Actor stays before target"),Ordered);
        TestTrue(TEXT("Time, lateral and vertical keys are preserved"),SameTiming);
        TestTrue(TEXT("VFX uses the same root scale"),MatchingVfx);
    }
    return true;
}
#endif
