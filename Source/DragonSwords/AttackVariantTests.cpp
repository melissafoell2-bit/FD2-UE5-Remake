#if WITH_DEV_AUTOMATION_TESTS
#include "AttackVariantPolicy.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonAttackVariants,"DragonSwords.Presentation.AttackVariants",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonAttackVariants::RunTest(const FString&)
{
    auto Art=MakeShared<FJsonObject>();auto Clips=MakeShared<FJsonObject>();
    Clips->SetObjectField(TEXT("attack"),MakeShared<FJsonObject>());Clips->SetObjectField(TEXT("attack_b"),MakeShared<FJsonObject>());Art->SetObjectField(TEXT("clips"),Clips);
    Art->SetObjectField(TEXT("vfx"),MakeShared<FJsonObject>());auto Effects=MakeShared<FJsonObject>();
    Effects->SetObjectField(TEXT("attack_b"),MakeShared<FJsonObject>());Art->SetObjectField(TEXT("variant_vfx"),Effects);
    TArray<TSharedPtr<FJsonValue>> Variants;
    for(int32 I=0;I<2;++I)
    {
        auto V=MakeShared<FJsonObject>();V->SetStringField(TEXT("id"),I?TEXT("B"):TEXT("A"));V->SetStringField(TEXT("clip"),I?TEXT("attack_b"):TEXT("attack"));
        V->SetStringField(TEXT("vfx_key"),I?TEXT("attack_b"):TEXT("default"));V->SetStringField(TEXT("audio_key"),I?TEXT("030-B"):TEXT("030"));V->SetNumberField(TEXT("probability"),.5);
        auto Profile=MakeShared<FJsonObject>();Profile->SetNumberField(TEXT("sentinel"),I);V->SetObjectField(TEXT("profile"),Profile);Variants.Add(MakeShared<FJsonValueObject>(V));
    }
    Art->SetArrayField(TEXT("attack_variants"),Variants);
    FDragonAttackVariantPolicy P,Control;P.SetSeed(20261108);Control.SetSeed(20261108);FDragonAttackChoice Choice,Expected;FString Error;
    int32 Counts[2]={0,0};bool Paired=true,Repeated=false;FString Last;
    for(int32 I=0;I<20000;++I)
    {
        if(!P.Select(30,Art,Choice,Error))return AddError(Error),false;
        const bool B=Choice.Id==TEXT("B");++Counts[B];
        Paired&=Choice.Clip==(B?TEXT("attack_b"):TEXT("attack"))&&Choice.AudioKey==(B?TEXT("030-B"):TEXT("030"))&&
            Choice.VfxKey==(B?TEXT("attack_b"):TEXT("default"))&&Choice.Profile->GetIntegerField(TEXT("sentinel"))==int32(B);
        Repeated|=Last==Choice.Id;Last=Choice.Id;
    }
    TestTrue(TEXT("A/B each 50 percent over fixed-seed draws"),FMath::Abs(Counts[0]/20000.-.5)<.025);
    TestTrue(TEXT("Pose, timeline, VFX and SFX share one choice"),Paired);
    TestTrue(TEXT("Independent choices allow consecutive same variants"),Repeated);
    TestEqual(TEXT("Exactly one draw per dual attack"),P.DrawCount(),uint64(20000));
    TestFalse(TEXT("Selecting a profile leaves source art unchanged"),Art->HasField(TEXT("sentinel")));
    auto Single=MakeShared<FJsonObject>();Single->SetObjectField(TEXT("clips"),Clips);P.SetSeed(20261108);
    for(int32 I=0;I<30;++I)P.Select(0,Single,Choice,Error);
    TestEqual(TEXT("Single-attack characters do not consume variant randomness"),P.DrawCount(),uint64(0));
    P.Select(30,Art,Choice,Error);Control.Select(30,Art,Expected,Error);TestEqual(TEXT("Unrelated single attacks do not change next dual choice"),Choice.Id,Expected.Id);
    Variants[1]->AsObject()->SetNumberField(TEXT("probability"),.8);
    const auto Before=P.DrawCount();TestFalse(TEXT("Reject incomplete or unequal variant policy"),P.Select(30,Art,Choice,Error));
    TestEqual(TEXT("Invalid configuration consumes no draw"),P.DrawCount(),Before);
    auto Civilian=MakeShared<FJsonObject>();Civilian->SetBoolField(TEXT("reaction_only"),true);
    TestTrue(TEXT("Reaction-only civilian may participate as a defender"),P.Validate(Civilian,Error));
    TestFalse(TEXT("Reaction-only civilian cannot acquire an invented attack"),P.Select(133,Civilian,Choice,Error));
    TestEqual(TEXT("Rejecting a civilian attack preserves the visual RNG stream"),P.DrawCount(),Before);
    return true;
}
#endif
