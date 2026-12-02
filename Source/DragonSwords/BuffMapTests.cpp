#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "BuffMapTimeline.h"
#include "DragonSfx.h"
#include "DragonPoseEcho.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonBuffMapTest,"DragonSwords.Presentation.BuffRecipients",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonBuffMapTest::RunTest(const FString&)
{
    // Independent oracle: CC final r02 five-recipient film, actual terrain Z.
    const FVector Positions[]={{0,0,1.4},{-100,0,1.4},{0,100,-.2},{100,-100,1.6},{100,100,.2}};
    const FIntPoint Tiles[]={{0,0},{1,0},{0,-1},{-1,1},{-1,-1}};
    const double Oracle[3][5]={{92,89,88,93,86},{132,133,134,135,136},{58,59,60,61,62}};
    for(int32 Spell=17;Spell<=19;++Spell)
    {
        TArray<FDragonBuffMoment> Rows;
        for(int32 I=0;I<5;++I){FDragonBuffMoment R;R.Slot=I;R.Tile=Tiles[I];R.Position=Positions[I];Rows.Add(R);}
        FDragonBuffMapTimeline Native;TestTrue(TEXT("Accepted roster builds"),Native.Build(Spell,Rows,FVector(0,0,3),FQuat::Identity));
        for(int32 I=0;I<5;++I){TestEqual(TEXT("Accepted native recipient hit frame"),Native.Find(I)->Hit,Oracle[Spell-17][I]);}
        TestEqual(TEXT("Accepted duration"),Native.Frames,Spell==19?150.:180.);
        for(int32 Radius:{2,3})
        {
            Rows.Reset();
            for(int32 X=-Radius;X<=Radius;++X)for(int32 Y=-Radius;Y<=Radius;++Y)if(FMath::Abs(X)+FMath::Abs(Y)<=Radius)
            {FDragonBuffMoment R;R.Slot=Rows.Num();R.Tile={X,Y};R.Position=FVector(-X*100,-Y*100,0);R.bMiss=R.Slot%3==0;Rows.Add(R);}
            FDragonBuffMapTimeline T;TestTrue(TEXT("Complete supplied area builds"),T.Build(Spell,Rows,FVector::ZeroVector,FQuat::Identity));
            TestEqual(TEXT("No five-person demonstration cap"),T.Recipients.Num(),Radius==2?13:25);
            TSet<int32> Seen;
            for(const auto& R:T.Recipients)
            {
                Seen.Add(R.Slot);TestTrue(TEXT("Number has enough tail"),R.Hit+41<T.Frames);
                TestTrue(TEXT("Own hit aligns with native prototype"),FMath::IsNearlyEqual(T.RecipientFrame(R.Hit,R,Oracle[Spell-17][2]),Oracle[Spell-17][2]));
            }
            TestEqual(TEXT("Each committed slot once"),Seen.Num(),Rows.Num());
            if(Spell==17)
            {
                Seen.Reset();for(const auto& W:T.Weapons)Seen.Add(W.Slot);
                TestEqual(TEXT("Every target receives a weapon including 13th/25th"),Seen.Num(),Rows.Num());
                TestEqual(TEXT("Extra instances reuse twelve source types"),T.Weapons.Num(),Rows.Num());
            }
            FDragonSfxCue Cast;Cast.Key=1;Cast.Tag=TEXT("攻击/施法");Cast.Anchor=8./24;Cast.Start=Cast.Anchor-.1;Cast.Pan=-.3;
            FDragonSfxCue Hit;Hit.Key=2;Hit.Tag=TEXT("攻击/Char_Hano");Hit.Anchor=Oracle[Spell-17][2]/24;Hit.Start=Hit.Anchor-.15;Hit.Pitch=.92;Hit.Gain=.4;Hit.bHasCut=true;Hit.Cut=Hit.Anchor+1;
            TArray<FDragonSfxCue> Cues;FString Error;TestTrue(TEXT("Accepted cues follow actual roster"),DragonBuffMapCues(T,{Cast,Hit},1,Cues,Error));
            int32 Success=0;for(const auto& R:Rows)Success+=!R.bMiss;TestEqual(TEXT("No success cue for MISS; no duplicate cue"),Cues.Num(),Success+1);
            Seen.Reset();for(int32 I=1;I<Cues.Num();++I)
            {const auto& C=Cues[I];Seen.Add(C.Key);TestEqual(TEXT("Sample pitch unchanged"),C.Pitch,Hit.Pitch);TestTrue(TEXT("Acoustic pre-roll unchanged"),FMath::IsNearlyEqual(C.Anchor-C.Start,.15));TestTrue(TEXT("Cut follows own hit"),FMath::IsNearlyEqual(C.Cut-C.Anchor,1.));}
            TestEqual(TEXT("Unique event IDs"),Seen.Num(),Success);
            for(auto& R:Rows)R.bMiss=true;
            FDragonBuffMapTimeline Miss;Miss.Build(Spell,Rows,FVector::ZeroVector,FQuat::Identity);Cues.Reset();DragonBuffMapCues(Miss,{Cast,Hit},1,Cues,Error);
            TestEqual(TEXT("All MISS still has common visual/sound opening"),Cues.Num(),1);
            FDragonBuffMapTimeline Sole;TestTrue(TEXT("One recipient still gets map sequence"),Sole.Build(Spell,{Rows[0]},FVector::ZeroVector,FQuat::Identity));TestEqual(TEXT("One retained receipt"),Sole.Recipients.Num(),1);
        }
    }
    FDragonPoseHistory P;
    P.Samples.Add({0,{FTransform(FQuat::Identity,FVector(0,0,0))}});P.Samples.Add({10,{FTransform(FQuat(FVector::UpVector,PI/2),FVector(10,0,0))}});
    const auto Delayed=P.At(5);TestEqual(TEXT("Actual pose history interpolation"),Delayed[0].GetLocation().X,5.);
    TestTrue(TEXT("Pose history rotation interpolates the evaluated bones"),Delayed[0].GetRotation().AngularDistance(FQuat(FVector::UpVector,PI/4))<.0001);
    return true;
}
#endif
