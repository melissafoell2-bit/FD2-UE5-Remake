#if WITH_DEV_AUTOMATION_TESTS
#include "SpellViewTop.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonSpellViewTopTest,"DragonSwords.Presentation.SpellViewTop",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonSpellViewTopTest::RunTest(const FString&)
{
    // Independently project the intersection: its vertical coordinate must be
    // exactly the top plane, even at lateral offsets and on opposite camps.
    for(double Yaw:{-90.,-35.,90.})for(double Pitch:{-5.,-18.})
    for(double Fov:{25.,36.16,50.})for(double Side:{-335.,0.,335.})
    {
        const FQuat Rotation=FRotator(Pitch,Yaw,0).Quaternion();
        const FVector Camera(60,960,195),Forward=Rotation.GetAxisX(),Right=Rotation.GetAxisY(),Up=Rotation.GetAxisZ();
        const FVector Point=Camera+FVector(Forward.X,Forward.Y,0)*1000+Right*Side;
        double Z=0;
        if(!TestTrue(TEXT("Visible landing line intersects camera upper plane"),DragonSpellViewTop(Camera,Rotation,Fov,Point,15,Z)))return false;
        const FVector Edge=FVector(Point.X,Point.Y,Z+15)-Camera;
        const double Projected=FVector::DotProduct(Edge,Up)/FVector::DotProduct(Edge,Forward)/FMath::Tan(FMath::DegreesToRadians(Fov*.5));
        TestTrue(TEXT("Upper edge projects to1 independently of side/lens/pitch"),FMath::Abs(Projected-1)<1.e-9);
        const FVector Inside=FVector(Point.X,Point.Y,Z)-Camera;
        TestTrue(TEXT("Authored15cm margin places the seed inside the picture"),FVector::DotProduct(Inside,Up)/FVector::DotProduct(Inside,Forward)/FMath::Tan(FMath::DegreesToRadians(Fov*.5))<1);
    }
    double Z=0;
    TestFalse(TEXT("Invalid lens is rejected"),DragonSpellViewTop(FVector::ZeroVector,FQuat::Identity,0,FVector(100,0,0),15,Z));
    TestFalse(TEXT("Point behind camera is rejected"),DragonSpellViewTop(FVector::ZeroVector,FQuat::Identity,40,FVector(-100,0,0),15,Z));
    return true;
}
#endif
