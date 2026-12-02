#if WITH_DEV_AUTOMATION_TESTS
#include "AuthoredProjectileMotion.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonAuthoredProjectileTest,"DragonSwords.Presentation.AuthoredProjectileEndpoints",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonAuthoredProjectileTest::RunTest(const FString&)
{
    const FVector SourceHome(-164.67955112457275,-6.226791813969612,0),SourceTarget(385,-25,0);
    // Frozen accepted W1R06b coordinates in UE centimeters and zero-based frames.
    const FVector Starts[]={FVector(-46.06,2.79,162.38),FVector(-45.63,1.96,162.23),FVector(-45.10,.52,162.17),
        FVector(-44.65,-.89,162.26),FVector(-44.30,-2.23,162.51),FVector(-43.89,-2.83,162.33)};
    const FVector Ends[]={FVector(212.44,-51.57,0),FVector(304.85,86.88,0),FVector(470.18,78.53,0),
        FVector(578.53,-13.48,0),FVector(444.46,-200.8,0),FVector(314.82,-169.94,0)};
    const double Launch[]={63.166,70.366,77.566,84.766,91.966,99.166};
    const double Land[]={68.2,76.696,86.176,94.863,100.652,105.969};
    for(double Yaw:{0.,180.})for(double Gap:{410.,550.,800.})
    {
        const FQuat R=FRotator(0,Yaw,0).Quaternion();const FVector Home(0,17,10);
        const FVector TargetHome=Home+R.RotateVector(FVector(Gap,25,0));
        const FVector Shift=TargetHome-Home-R.RotateVector(SourceTarget-SourceHome);
        for(int32 I=0;I<6;++I)
        {
            const FVector Start=Home+R.RotateVector(Starts[I]-SourceHome);
            TestTrue(TEXT("Launch remains on the accepted hand point"),FDragonAuthoredProjectileMotion::Offset(Launch[I],Launch[I],Land[I],Shift).IsNearlyZero(1.e-8));
            const FVector End=Home+R.RotateVector(Ends[I]-SourceHome)+FDragonAuthoredProjectileMotion::Offset(Land[I],Launch[I],Land[I],Shift);
            TestTrue(TEXT("Each authored ground offset remains around the actual target home"),End.Equals(TargetHome+R.RotateVector(Ends[I]-SourceTarget),1.e-7));
            const FVector SourceFlight=R.RotateVector(Ends[I]-Starts[I]);
            const FQuat Authored=FRotationMatrix::MakeFromY(SourceFlight.GetSafeNormal()).ToQuat();
            const FQuat Adapted=FDragonAuthoredProjectileMotion::Reorient(Authored,SourceFlight,Shift);
            TestTrue(TEXT("Arrow local +Y follows its own new flight without scaling"),
                Adapted.RotateVector(FVector::RightVector).Equals((End-Start).GetSafeNormal(),1.e-7));
            TestTrue(TEXT("No movement before launch"),FDragonAuthoredProjectileMotion::Offset(Launch[I]-1,Launch[I],Land[I],Shift).IsNearlyZero());
            TestTrue(TEXT("No extra drift after landing"),FDragonAuthoredProjectileMotion::Offset(Land[I]+1,Launch[I],Land[I],Shift).Equals(Shift,1.e-7));
        }
        TestTrue(TEXT("Arrow two has not launched while arrow one is halfway"),
            FDragonAuthoredProjectileMotion::Offset((Launch[0]+Land[0])*.5,Launch[1],Land[1],Shift).IsNearlyZero());
    }
    const FQuat Rotation=FRotator(17,31,9).Quaternion();
    TestTrue(TEXT("Identical stage preserves original orientation"),FDragonAuthoredProjectileMotion::Reorient(Rotation,FVector(3,4,-2),FVector::ZeroVector).Equals(Rotation,1.e-8));
    return true;
}
#endif
