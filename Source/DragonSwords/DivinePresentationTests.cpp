#if WITH_DEV_AUTOMATION_TESTS
#include "DragonNiagaraParameters.h"
#include "LightningMapPresentation.h"
#include "SpellPresentationHolds.h"
#include "TeleportNativeCurve.h"
#include "StormSpellGeometry.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonReader.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonDivineSourceTest,"DragonSwords.Presentation.DivineNativeCurves",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonDivineSourceTest::RunTest(const FString&)
{
    FString Text,Error;TSharedPtr<FJsonObject> Data;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectDir()/TEXT("Tests/Presentation/divine121-native-curves.json")))||!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Data))
    {AddError(TEXT("Missing native GS07 reference"));return false;}
    auto All=Data->GetObjectField(TEXT("material_curves"));for(const auto& P:Data->GetObjectField(TEXT("environment_curves"))->Values)All->SetField(P.Key,P.Value);
    int32 Count=0;
    for(const auto& P:All->Values)
    {
        FDragonTeleportNativeCurve C;const auto R=P.Value->AsObject();if(!C.Read(R,Error)){AddError(Error);return false;}
        const auto& Samples=R->GetArrayField(TEXT("native_samples"));const double Rate=R->GetNumberField(TEXT("sample_fps"));
        for(int32 I=0;I<Samples.Num();++I)
        {
            const double E=Samples[I]->AsNumber();++Count;
            if(FMath::Abs(C.AtFrame(I*24/Rate)-E)>FMath::Max(.0001,FMath::Abs(E)*.000002))
            {AddError(FString(TEXT("GS07 native curve mismatch: "))+FString(*P.Key));return false;}
        }
    }
    TestTrue(TEXT("Battle/map/environment clocks compared to native samples"),Count>15000);
    TestEqual(TEXT("Full original area-two diamond"),Data->GetObjectField(TEXT("map_bodies"))->Values.Num(),13);
    auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("fps"),24);D->SetArrayField(TEXT("pose_holds"),Data->GetArrayField(TEXT("holds")));
    TestTrue(TEXT("Both accepted pose holds validate"),DragonValidateSpellHolds(D));
    TestTrue(TEXT("First hold pauses the still-active casting pose"),FMath::Abs(DragonSpellPoseSeconds(D,65/24.)-(63+.002)/24)<1e-8);
    TestTrue(TEXT("Second hold accounts for first four held frames"),FMath::Abs(DragonSpellPoseSeconds(D,143/24.)-(137+.002)/24)<1e-8);
    TestEqual(TEXT("GS07 map MISS is42cm"),DragonLightningMap::StrikeOffset(true,0,42),42.);
    TestEqual(TEXT("GS07 original demo MISS becomes HIT"),DragonLightningMap::StrikeOffset(false,42,42),-42.);
    TestEqual(TEXT("Previous spells retain45cm"),DragonLightningMap::StrikeOffset(true,0),45.);
    auto* Parent=NewObject<USceneComponent>();auto* Child=NewObject<USceneComponent>();Child->SetupAttachment(Parent);
    const FTransform Field(FRotator(0,180,0),FVector(-1900,-300,8));Parent->SetWorldTransform(Field);
    for(double Pitch:{89.95,-89.95,89.99,-89.99,90.,-90.})
    {
        const FTransform Native(FRotator(Pitch,41,73),FVector(700,200,55),FVector(.167,1,.113));
        Child->SetRelativeTransform(Native);const auto Sample=Child->GetRelativeTransform();const auto Desired=Sample*Field;
        DragonStorm::ApplyParent(Parent,Sample,Desired);
        TestTrue(TEXT("Native map arc propagates its exact sampled world endpoint"),FVector::Distance(DragonStorm::End(Child->GetComponentTransform()),DragonStorm::End(Desired))<1e-7);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonNativeNiagaraTest,"DragonSwords.Presentation.NativeNiagaraParameters",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonNativeNiagaraTest::RunTest(const FString&)
{
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false);
    if(!World){AddError(TEXT("Isolated parameter test world missing"));return false;}
    auto* Actor=World->SpawnActor<AActor>();auto* FX=NewObject<UNiagaraComponent>(Actor);Actor->AddInstanceComponent(FX);Actor->AddOwnedComponent(FX);FX->SetAutoActivate(false);
    auto* System=NewObject<UNiagaraSystem>();
    for(const FNiagaraVariable& V:{FNiagaraVariable(FNiagaraTypeDefinition::GetFloatDef(),TEXT("User.Brightness")),
        FNiagaraVariable(FNiagaraTypeDefinition::GetIntDef(),TEXT("User.Count")),FNiagaraVariable(FNiagaraTypeDefinition::GetBoolDef(),TEXT("User.Debris")),
        FNiagaraVariable(FNiagaraTypeDefinition::GetVec3Def(),TEXT("User.TARGET")),FNiagaraVariable(FNiagaraTypeDefinition::GetColorDef(),TEXT("User.Color"))})
        System->GetExposedParameters().AddParameter(V);
    FX->SetAsset(System);const auto OriginalDefaults=System->GetExposedParameters().GetParameterDataArray();
    TSharedPtr<FJsonObject> D;FString Error;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(TEXT("{\"niagara_user_parameters\":[{\"name\":\"User.Brightness\",\"type\":\"float\",\"value\":0.65},{\"name\":\"User.Count\",\"type\":\"int\",\"value\":3},{\"name\":\"User.Debris\",\"type\":\"bool\",\"value\":false},{\"name\":\"User.TARGET\",\"type\":\"vec3\",\"value\":[60,-40,425]},{\"name\":\"User.Color\",\"type\":\"color\",\"value\":[1,0.7,0.1,1]}],\"niagara_world_vector_parameters\":[\"User.TARGET\"]}")),D);
    D->SetStringField(TEXT("niagara_shared_system"),System->GetPathName());FDragonNativeNiagaraParameters P;
    const bool Bound=P.Bind(Actor,D,FRotator(0,180,0).Quaternion(),Error);TestTrue(*Error,Bound);
    if(Bound)
    {
        TestTrue(TEXT("All five typed values read back exactly"),P.Inspect()->GetBoolField(TEXT("all_match")));
        bool Valid=false;TestFalse(TEXT("False is retained as a valid bool"),FX->GetVariableBool(TEXT("User.Debris"),Valid));TestTrue(TEXT("False parameter exists"),Valid);
        const FVector V=FX->GetVariableVec3(TEXT("User.TARGET"),Valid);TestTrue(TEXT("World endpoint rotates once for reversed side"),Valid&&V.Equals(FVector(-60,40,425),.00001));
        FX->SetVariableFloat(TEXT("User.Brightness"),.9);TestFalse(TEXT("Unexpected instance reset is detectable"),P.Inspect()->GetBoolField(TEXT("all_match")));
        TestTrue(TEXT("Shared system defaults remain untouched"),System->GetExposedParameters().GetParameterDataArray()==OriginalDefaults);
    }
    auto Bad=MakeShared<FJsonObject>(*D);Bad->SetStringField(TEXT("niagara_shared_system"),TEXT("/Game/WrongSystem"));FDragonNativeNiagaraParameters Rejected;
    TestFalse(TEXT("Mismatched canonical system is rejected"),Rejected.Bind(Actor,Bad,FQuat::Identity,Error));
    World->DestroyWorld(false);return true;
}
#endif
