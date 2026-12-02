#include "HolyProjectileGeometry.h"
#include "StormSpellGeometry.h"
#include "DragonNiagaraParameters.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonHolyCurveTest,"DragonSwords.Presentation.HolyNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonHolyCurveTest::RunTest(const FString&)
{
    const FQuat Q=FRotator(24,75,-32).Quaternion();
    TestTrue(TEXT("Quaternion length residual cannot fake a rotation"),DragonHoly::RotationDistanceDegrees(Q,Q*0.9999999999)<1e-10);
    TestTrue(TEXT("Opposite quaternion signs encode one orientation"),DragonHoly::RotationDistanceDegrees(Q,Q*-1.)<1e-10);
    for(double Degrees:{.00002,.002,24.,179.})
    {
        const FQuat Changed=FQuat(FVector::UpVector,FMath::DegreesToRadians(Degrees))*Q;
        TestTrue(TEXT("True small and large rotations remain detectable"),FMath::Abs(DragonHoly::RotationDistanceDegrees(Q,Changed)-Degrees)<1e-8);
    }
    FString Text;TSharedPtr<FJsonObject> Fixture;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Presentation/holy122-native-curves.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Fixture))
    {AddError(TEXT("Native GS08 fixture missing"));return false;}
    const auto& Rows=Fixture->GetArrayField(TEXT("projectiles"));TestEqual(TEXT("Twelve native projectiles"),Rows.Num(),12);
    for(const auto& V:Rows)
    {
        const auto D=V->AsObject();DragonHoly::FArc Arc;
        Arc.First=D->GetNumberField(TEXT("launch"));Arc.Last=D->GetNumberField(TEXT("hit"));
        Arc.SourceStart=DragonStorm::V(D,TEXT("source_start"));Arc.SourceControl=DragonStorm::V(D,TEXT("source_control"));Arc.SourceEnd=DragonStorm::V(D,TEXT("source_end"));
        for(const auto& K:D->GetArrayField(TEXT("native_keys")))
        {const auto& A=K->AsArray();Arc.NativePoints.Add(FVector(A[1]->AsNumber(),A[2]->AsNumber(),A[3]->AsNumber()));}
        for(double Yaw:{0.,180.,32.})
        {
            const FQuat Basis=FRotator(0,Yaw,0).Quaternion();const FVector Shift(150,-80,25);
            const FVector Start=Basis.RotateVector(Arc.SourceStart)+Shift,End=Basis.RotateVector(Arc.SourceEnd)+Shift;FVector Control;
            TestTrue(TEXT("Valid left/right arc plane"),Arc.Control(Start,End,Control));
            TestTrue(TEXT("Native control survives facing adaptation"),Control.Equals(Basis.RotateVector(Arc.SourceControl)+Shift,.001));
            for(double Frame=Arc.First;Frame<=Arc.Last;Frame+=.125)
                TestTrue(TEXT("All native fractional linear samples preserved"),Arc.At(Frame,Basis,Start,Control,End).Equals(Basis.RotateVector(Arc.NativeAt(Frame))+Shift,.001));
            const FVector High=End+FVector(40,0,240);TestTrue(TEXT("Large recipient arc plane"),Arc.Control(Start,High,Control));
            TestTrue(TEXT("Captured hand remains exact"),Arc.At(Arc.First,Basis,Start,Control,High).Equals(Start,.001));
            TestTrue(TEXT("Large recipient endpoint remains exact"),Arc.At(Arc.Last,Basis,Start,Control,High).Equals(High,.001));
            const FQuat Last=Arc.Rotation(Arc.Last,Basis,FQuat::Identity,Start,Control,High),Tail=Arc.Rotation(Arc.Last+20,Basis,FQuat::Identity,Start,Control,High);
            TestTrue(TEXT("Stop-spawning tail keeps impact orientation"),Last.Equals(Tail,1e-8));
        }
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonHolyParameterTest,"DragonSwords.Presentation.HolyNiagaraParameters",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonHolyParameterTest::RunTest(const FString&)
{
    auto* World=UWorld::CreateWorld(EWorldType::Game,false);if(!World)return false;
    auto* Actor=World->SpawnActor<AActor>();auto* FX=NewObject<UNiagaraComponent>(Actor);Actor->AddInstanceComponent(FX);Actor->AddOwnedComponent(FX);FX->SetAutoActivate(false);
    auto* Empty=NewObject<UNiagaraSystem>();FX->SetAsset(Empty);auto D=MakeShared<FJsonObject>();D->SetStringField(TEXT("niagara_shared_system"),Empty->GetPathName());D->SetArrayField(TEXT("niagara_user_parameters"),{});
    FString Error;FDragonNativeNiagaraParameters First;TestTrue(TEXT("Exactly empty native store is valid"),First.Bind(Actor,D,FQuat::Identity,Error));
    TestTrue(TEXT("Empty graph still records preactivation check"),First.Inspect()->GetBoolField(TEXT("applied_before_activation")));
    auto* Typed=NewObject<UNiagaraSystem>();Typed->GetExposedParameters().AddParameter(FNiagaraVariable(FNiagaraTypeDefinition::GetVec2Def(),TEXT("User.Size_Flare")));
    FX->SetAsset(Typed);D->SetStringField(TEXT("niagara_shared_system"),Typed->GetPathName());FDragonNativeNiagaraParameters Rejected;
    TestFalse(TEXT("Nonempty native graph rejects empty parameter evidence"),Rejected.Bind(Actor,D,FQuat::Identity,Error));
    auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),TEXT("User.Size_Flare"));Row->SetStringField(TEXT("type"),TEXT("vec2"));Row->SetArrayField(TEXT("value"),{MakeShared<FJsonValueNumber>(4.),MakeShared<FJsonValueNumber>(255.)});D->SetArrayField(TEXT("niagara_user_parameters"),{MakeShared<FJsonValueObject>(Row)});
    const auto Defaults=Typed->GetExposedParameters().GetParameterDataArray();FDragonNativeNiagaraParameters P;
    TestTrue(*Error,P.Bind(Actor,D,FQuat::Identity,Error));TestTrue(TEXT("Vec2 exact typed readback"),P.Inspect()->GetBoolField(TEXT("all_match")));
    bool Valid=false;TestTrue(TEXT("Accepted non-square flare size retained"),FX->GetVariableVec2(TEXT("User.Size_Flare"),Valid)==FVector2D(4,255)&&Valid);
    TestTrue(TEXT("Shared native defaults remain unchanged"),Defaults==Typed->GetExposedParameters().GetParameterDataArray());
    FX->SetVariableVec2(TEXT("User.Size_Flare"),FVector2D(4,4));TestFalse(TEXT("Reset instance values detected"),P.Inspect()->GetBoolField(TEXT("all_match")));
    World->DestroyWorld(false);return true;
}
#endif
