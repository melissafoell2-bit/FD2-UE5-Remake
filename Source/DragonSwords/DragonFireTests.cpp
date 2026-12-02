#if WITH_DEV_AUTOMATION_TESTS
#include "DragonFireMapTimeline.h"
#include "DragonDataRegistry.h"
#include "TeleportNativeCurve.h"
#include "SpellReactionClock.h"
#include "DragonSfx.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

namespace {
TSharedPtr<FJsonObject> ReadDragonTestJson(const TCHAR* Path)
{
    FString Text;TSharedPtr<FJsonObject> Data;
    if(FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/Path)))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data);
    return Data;
}
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonFireNativeTest,"DragonSwords.Presentation.DragonFireNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonFireNativeTest::RunTest(const FString&)
{
    auto Data=ReadDragonTestJson(TEXT("Tests/Presentation/dragon117-native-curves.json"));FString Error;
    if(!Data){AddError(TEXT("Missing accepted GS02 native samples"));return false;}
    // Native Frame track keys from accepted battle603/map180 sequences.
    // Verify the admission clock against independent source key segments.
    const double VolumeKeys[][4]={{143,0,287,144},{166,0,299,133},{41,17,168,144},{47,0,179,132}};
    for(int32 K=0;K<4;++K)for(int32 I=0;I<=603*8;++I)
    {
        const double F=I/8.;const auto& A=VolumeKeys[K];
        const double Expected=FMath::Lerp(A[1],A[3],FMath::Clamp((F-A[0])/(A[2]-A[0]),0.,1.));
        const double Actual=K<2?FDragonFireMapTimeline::BattleVolumeFrame(K==1,F):FDragonFireMapTimeline::MapVolumeFrame(K==3,F);
        if(!FMath::IsNearlyEqual(Expected,Actual,.000001)){AddError(TEXT("SVT admission differs from accepted Frame channel"));return false;}
    }
    int32 Samples=0;double MaxError=0;
    for(const auto& Pair:Data->Values)
    {
        const auto R=Pair.Value->AsObject();FDragonTeleportNativeCurve Curve;
        if(!Curve.Read(R,Error)){AddError(Error);return false;}
        const double Rate=R->GetNumberField(TEXT("sample_fps"));const auto& Reference=R->GetArrayField(TEXT("native_samples"));
        for(int32 I=0;I<Reference.Num();++I)
        {
            const double Expected=Reference[I]->AsNumber(),Actual=Curve.AtFrame(I*24./Rate),Difference=FMath::Abs(Expected-Actual);
            MaxError=FMath::Max(MaxError,Difference);++Samples;
            if(Difference>FMath::Max(.0001,FMath::Abs(Expected)*.000002))
            {AddError(FString::Printf(TEXT("GS02 native %s sample%d expected%.9f actual%.9f"),*Pair.Key,I,Expected,Actual));return false;}
        }
    }
    TestEqual(TEXT("Every native linear/cubic curve at192Hz"),Samples,105624);
    const auto Spell=FDragonDataRegistry::LoadSpellFromDisk(2);
    if(!Spell){AddError(TEXT("Missing live GS02 definition"));return false;}
    const auto& Keys=Spell->GetArrayField(TEXT("reaction_clock"));
    const double Hit=62.2/24.;TestEqual(TEXT("No reaction before original visible hit"),DragonSpellReactionSeconds(Keys,Hit-.01),0.);
    TestTrue(TEXT("Recipient returns to own ordinary clock after42-frame hold"),FMath::IsNearlyEqual(DragonSpellReactionSeconds(Keys,12.),12.-Hit-42/24.,.00001));
    TestTrue(TEXT("A long recovery tail must never freeze at sample end"),FMath::IsNearlyEqual(DragonSpellReactionSeconds(Keys,20.)-DragonSpellReactionSeconds(Keys,12.),8.,.00001));
    double Previous=0;
    for(double T=Hit;T<12;T+=1./192.)
    {const double Next=DragonSpellReactionSeconds(Keys,T);if(Next<Previous||Next-Previous>1./192.+.00001){AddError(TEXT("GS02 reaction jumps or reverses"));return false;}Previous=Next;}
    AddInfo(FString::Printf(TEXT("GS02 accepted105624 curve evaluations; max delta%.9f"),MaxError));return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonFireRosterTest,"DragonSwords.Presentation.DragonFireRecipients",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonFireRosterTest::RunTest(const FString&)
{
    TArray<FDragonFireMapMoment> Input;
    const FIntPoint Tiles[]={{0,0},{1,0},{0,1},{0,-1},{-1,0}};
    for(int32 I=0;I<5;++I){FDragonFireMapMoment R;R.Slot=10+I;R.Tile=Tiles[I];R.Position=FVector(-R.Tile.X*100,-R.Tile.Y*100,0);R.Pan=(I-2)*.2;Input.Add(R);}
    // Center first, nearer caster next, equal-distance entries retain the
    // original receipt order; the fifth target is not silently discarded.
    Input.Swap(0,4);FDragonFireMapTimeline Timeline;
    TestTrue(TEXT("Five-cell diamond accepted"),Timeline.Build(Input,FVector::ZeroVector,FVector(-400,0,0)));
    const int32 Expected[]={10,11,12,13,14};
    for(int32 I=0;I<5;++I)
    {TestEqual(TEXT("Stable center/caster choreography"),Timeline.Recipients[I].Slot,Expected[I]);TestEqual(TEXT("Every actual target receives a distinct hit"),Timeline.Recipients[I].Hit,73.+4*I);}
    for(const auto& R:Timeline.Recipients)
    {
        TestEqual(TEXT("Recipient turns on one frame before its hit"),Timeline.RecipientFrame(R.Hit-1,R.Hit),76.);
        TestEqual(TEXT("All clouds share the original144 tail"),Timeline.RecipientFrame(144,R.Hit),144.);
        TestEqual(TEXT("All recipients turn off together"),Timeline.RecipientFrame(145,R.Hit),145.);
    }
    auto Sole=Input;Sole.SetNum(1);
    TestTrue(TEXT("Only one off-center target still gets map performance"),Timeline.Build(Sole,FVector::ZeroVector,FVector(-400,0,0)));
    TestEqual(TEXT("No absent center consumes a hit slot"),Timeline.Recipients[0].Hit,73.);
    auto Bad=Input;Bad[1].Tile=Bad[0].Tile;TestFalse(TEXT("Duplicate map cell rejected"),Timeline.Build(Bad,FVector::ZeroVector,FVector::ZeroVector));
    Bad=Input;Bad[1].Slot=Bad[0].Slot;TestFalse(TEXT("Duplicate original receipt rejected"),Timeline.Build(Bad,FVector::ZeroVector,FVector::ZeroVector));
    Bad=Input;Bad[1].Tile={2,0};TestFalse(TEXT("Outside original diamond rejected"),Timeline.Build(Bad,FVector::ZeroVector,FVector::ZeroVector));
    Input[2].bMiss=true;Timeline.Build(Input,FVector::ZeroVector,FVector(-400,0,0));
    auto Audio=ReadDragonTestJson(TEXT("Content/Remake/Data/combat-audio.json"));if(!Audio){AddError(TEXT("Missing accepted audio"));return false;}
    TArray<FDragonSfxCue> Source,Output;FString Error;
    for(const auto& V:Audio->GetObjectField(TEXT("spells"))->GetObjectField(TEXT("02m"))->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
    TestTrue(TEXT("Actual-roster audio expansion"),DragonFireMapCues(Timeline,Source,-1,Output,Error));
    TestEqual(TEXT("Eight common cues plus four successful recipients"),Output.Num(),12);
    TSet<int32> Unique;
    for(const auto& C:Output)
    {
        TestFalse(TEXT("No duplicate audio event"),Unique.Contains(C.Key));Unique.Add(C.Key);
        if(C.Key<22000)continue;
        const auto* R=Timeline.Find(C.Key-22000);TestTrue(TEXT("Audio belongs to actual successful receipt"),R&&!R->bMiss);
        if(!R)continue;
        const auto* Template=Source.FindByPredicate([&](const auto& V){return V.Tag.StartsWith(TEXT("命中"))&&V.Asset==C.Asset&&V.Duration==C.Duration&&V.Gain==C.Gain&&V.Pitch==C.Pitch;});
        TestTrue(TEXT("Original sample/gain/pitch/duration retained"),Template!=nullptr);
        TestTrue(TEXT("Impact acoustic anchor follows each actual hit"),FMath::IsNearlyEqual(C.Anchor,R->Hit/24.,.00001));
        TestEqual(TEXT("Impact is panned to its actual unit"),C.Pan,R->Pan);
    }
    TestFalse(TEXT("MISS target has no false fire impact sound"),Unique.Contains(22000+Input[2].Slot));
    TestTrue(TEXT("Fifth recipient has its impact"),Unique.Contains(22014));return true;
}
#endif
