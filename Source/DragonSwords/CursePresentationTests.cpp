#include "SpellAttachmentGraph.h"
#include "HolyProjectileGeometry.h"
#include "Misc/AutomationTest.h"
#include "Engine/World.h"
#include "Components/SceneComponent.h"
#include "DragonNiagaraParameters.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonCurseHierarchyTest,"DragonSwords.Presentation.CurseAttachmentGraph",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonCurseHierarchyTest::RunTest(const FString&)
{
    FDragonSpellAttachmentGraph Graph;FString Error;
    TestTrue(TEXT("Blade may precede its weapon and reaper in serialized input"),Graph.Read({TEXT("Blade"),TEXT("Ground"),TEXT("Weapon"),TEXT("Reaper")},{TEXT("Weapon"),TEXT(""),TEXT("Reaper"),TEXT("")},Error));
    TestEqual(TEXT("All effects visited once"),Graph.Order.Num(),4);
    TestEqual(TEXT("Blade parent is exact weapon label"),Graph.Parents[0],2);
    TestTrue(TEXT("Reaper before weapon before blade"),Graph.Order.Find(3)<Graph.Order.Find(2)&&Graph.Order.Find(2)<Graph.Order.Find(0));
    TestFalse(TEXT("Unknown parent fails before any attachment"),Graph.Read({TEXT("Blade")},{TEXT("Missing")},Error));
    TestFalse(TEXT("Duplicate label rejected"),Graph.Read({TEXT("Blade"),TEXT("Blade")},{TEXT(""),TEXT("")},Error));
    TestFalse(TEXT("Empty label rejected"),Graph.Read({TEXT("")},{TEXT("")},Error));
    TestFalse(TEXT("Self attachment rejected"),Graph.Read({TEXT("Blade")},{TEXT("Blade")},Error));
    TestFalse(TEXT("Long cycle rejected"),Graph.Read({TEXT("A"),TEXT("B"),TEXT("C")},{TEXT("B"),TEXT("C"),TEXT("A")},Error));
    TestFalse(TEXT("Mismatched table rejected"),Graph.Read({TEXT("A")},{},Error));
    TestTrue(TEXT("Failure does not poison a later valid graph"),Graph.Read({TEXT("Native")},{TEXT("")},Error));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonCurseSocketPropagationTest,"DragonSwords.Presentation.CurseNativeAttachmentPropagation",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonCurseSocketPropagationTest::RunTest(const FString&)
{
    auto* World=UWorld::CreateWorld(EWorldType::Game,false);if(!World)return false;
    auto Make=[World](const TCHAR* Name)
    {
        auto* Actor=World->SpawnActor<AActor>();auto* Root=NewObject<USceneComponent>(Actor,FName(Name));
        Actor->AddInstanceComponent(Root);Actor->SetRootComponent(Root);Root->SetMobility(EComponentMobility::Movable);Root->RegisterComponent();return Root;
    };
    auto* Reaper=Make(TEXT("Reaper"));auto* Joint=NewObject<USceneComponent>(Reaper->GetOwner(),TEXT("WeaponJoint"));
    Reaper->GetOwner()->AddInstanceComponent(Joint);Joint->SetMobility(EComponentMobility::Movable);Joint->RegisterComponent();Joint->AttachToComponent(Reaper,FAttachmentTransformRules::SnapToTargetIncludingScale);
    auto* WeaponAnchor=Make(TEXT("WeaponAnchor"));auto* Weapon=Make(TEXT("Weapon"));
    auto* BladeAnchor=Make(TEXT("BladeAnchor"));auto* Blade=Make(TEXT("Blade"));
    WeaponAnchor->AttachToComponent(Joint,FAttachmentTransformRules::SnapToTargetIncludingScale);
    Weapon->AttachToComponent(WeaponAnchor,FAttachmentTransformRules::KeepRelativeTransform);
    BladeAnchor->AttachToComponent(Weapon,FAttachmentTransformRules::SnapToTargetIncludingScale);
    Blade->AttachToComponent(BladeAnchor,FAttachmentTransformRules::KeepRelativeTransform);
    const FTransform WeaponLocal(FQuat::Identity,FVector::ZeroVector,FVector::OneVector);
    const FTransform BladeLocal(FQuat::Identity,FVector(0,.3,90.3),FVector::OneVector);
    Weapon->SetRelativeTransform(WeaponLocal);Blade->SetRelativeTransform(BladeLocal);
    for(double Frame=45;Frame<104;Frame+=.25)
    {
        Reaper->SetWorldTransform(FTransform(FRotator(0,130,0),FVector(-251,71,Frame<58?(58-Frame)*30:0),FVector(1.15)));
        Joint->SetRelativeTransform(FTransform(FRotator(Frame-60,Frame*2,0),FVector(15,20,100),FVector::OneVector));
        const FTransform ExpectedWeapon=WeaponLocal*Joint->GetComponentTransform();
        const FTransform ExpectedBlade=BladeLocal*ExpectedWeapon;
        TestTrue(TEXT("Updated parent joint propagates without a second manual rebase"),Blade->GetComponentLocation().Equals(ExpectedBlade.GetLocation(),1e-8));
        TestTrue(TEXT("Exact native source scale inherited once"),Blade->GetComponentScale().Equals(FVector(1.15),1e-8));
        TestTrue(TEXT("Blade retains the current joint orientation"),DragonHoly::RotationDistanceDegrees(Blade->GetComponentQuat(),ExpectedBlade.GetRotation())<1e-8);
        TestTrue(TEXT("Adapter parent stays identity in native socket space"),BladeAnchor->GetRelativeTransform().Equals(FTransform::Identity,1e-8));
    }
    World->DestroyWorld(false);return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonCurseCurveTest,"DragonSwords.Presentation.CurseNativeCurveInterface",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonCurseCurveTest::RunTest(const FString&)
{
    auto* World=UWorld::CreateWorld(EWorldType::Game,false);if(!World)return false;
    auto* Actor=World->SpawnActor<AActor>();auto* FX=NewObject<UNiagaraComponent>(Actor);
    Actor->AddInstanceComponent(FX);Actor->AddOwnedComponent(FX);FX->SetAutoActivate(false);
    auto* System=NewObject<UNiagaraSystem>();
    const FNiagaraVariable Number(FNiagaraTypeDefinition::GetFloatDef(),TEXT("User.Width"));
    const FNiagaraVariable CurveVariable(FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()),TEXT("User.Trail_Width_Curve"));
    System->GetExposedParameters().AddParameter(Number);System->GetExposedParameters().AddParameter(CurveVariable);
    auto* Curve=NewObject<UNiagaraDataInterfaceCurve>(System);Curve->Curve.AddKey(0,0);Curve->Curve.AddKey(.078723f,.375f);Curve->Curve.AddKey(1,1.5f);
#if WITH_EDITORONLY_DATA
    Curve->UpdateLUT();
#endif
    System->GetExposedParameters().SetDataInterface(Curve,CurveVariable);FX->SetAsset(System);
    auto* Instance=DuplicateObject<UNiagaraDataInterfaceCurve>(Curve,FX);FX->GetOverrideParameters().SetDataInterface(Instance,CurveVariable);
    auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("niagara_shared_system"),System->GetPathName());
    auto N=MakeShared<FJsonObject>();N->SetStringField(TEXT("name"),TEXT("User.Width"));N->SetStringField(TEXT("type"),TEXT("float"));N->SetNumberField(TEXT("value"),38);
    D->SetArrayField(TEXT("niagara_user_parameters"),{MakeShared<FJsonValueObject>(N)});
    auto C=MakeShared<FJsonObject>();C->SetStringField(TEXT("name"),TEXT("User.Trail_Width_Curve"));C->SetStringField(TEXT("native_type"),TEXT("NiagaraDataInterfaceCurve"));C->SetBoolField(TEXT("matches_system_default"),true);
    D->SetArrayField(TEXT("niagara_native_data_interfaces"),{MakeShared<FJsonValueObject>(C)});
    FString Error;FDragonNativeNiagaraParameters Valid;
    const bool Bound=Valid.Bind(Actor,D,FQuat::Identity,Error);TestTrue(*FString::Printf(TEXT("Independent curve binds: %s"),*Error),Bound);TestTrue(TEXT("Independent native curve preserved before activation"),Valid.Inspect()->GetBoolField(TEXT("all_match")));
    Instance->Curve.UpdateOrAddKey(1,1.6f);
#if WITH_EDITORONLY_DATA
    Instance->UpdateLUT();
#endif
    TestFalse(TEXT("Changed curve shape detected during playback"),Valid.Inspect()->GetBoolField(TEXT("all_match")));
    TestEqual(TEXT("Shared source curve was never mutated"),Curve->Curve.Eval(1),1.5f);
    FDragonNativeNiagaraParameters Wrong;TestFalse(TEXT("Different native curve fails before activation"),Wrong.Bind(Actor,D,FQuat::Identity,Error));
    Instance->Curve.UpdateOrAddKey(1,1.5f);
#if WITH_EDITORONLY_DATA
    Instance->UpdateLUT();
#endif
    D->SetArrayField(TEXT("niagara_native_data_interfaces"),{});
    FDragonNativeNiagaraParameters Missing;TestFalse(TEXT("Omitted curve evidence is rejected"),Missing.Bind(Actor,D,FQuat::Identity,Error));
    World->DestroyWorld(false);return true;
}
#endif
