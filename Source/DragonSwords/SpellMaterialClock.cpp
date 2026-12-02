#include "SpellMaterialClock.h"
#include "Components/MeshComponent.h"
#include "Components/DecalComponent.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Dom/JsonObject.h"

bool FDragonNativeSpellClock::Read(const TSharedPtr<FJsonObject>& D,FString& Error)
{
    const TSharedPtr<FJsonObject>* Channels=nullptr;
    if(!D->TryGetObjectField(TEXT("native_material_curves"),Channels))return true;
    for(const auto& Pair:(*Channels)->Values)
    {FDragonTeleportNativeCurve C;if(!C.Read(Pair.Value->AsObject(),Error))return false;Curves.Add(FString(*Pair.Key),MoveTemp(C));}
    return true;
}
bool FDragonNativeSpellClock::BindMaterial(UMaterialInstanceDynamic* Material,const TSharedPtr<FJsonObject>& Controls,FDragonNativeSpellMaterial& Output,FString& Error)const
{
    if(!Material||!Controls||Controls->Values.IsEmpty()){Error=TEXT("原生法術材質控制缺失");return false;}
    TArray<FMaterialParameterInfo> Parameters;TArray<FGuid> IDs;Material->GetAllScalarParameterInfo(Parameters,IDs);
    for(const auto& Pair:Controls->Values)
        if(!Curves.Contains(Pair.Value->AsString())||!Parameters.ContainsByPredicate([&](const auto& P){return P.Name==FName(*Pair.Key);}))
        {Error=TEXT("原生法術材質參數或曲線未匹配：")+FString(*Pair.Key);return false;}
    Output.Material=Material;Output.Controls=Controls;return true;
}
bool FDragonNativeSpellClock::Bind(AActor* Actor,const TSharedPtr<FJsonObject>& D,TArray<FDragonNativeSpellMaterial>& Output,FString& Error)const
{
    const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;if(!D->TryGetArrayField(TEXT("material_controls"),Rows))return true;
    auto* Mesh=Actor?Actor->FindComponentByClass<UMeshComponent>():nullptr;
    auto* Decal=Actor?Actor->FindComponentByClass<UDecalComponent>():nullptr;
    if(!Mesh&&!Decal){Error=TEXT("原生法術材質沒有實際網格或貼花");return false;}
    for(const auto& V:*Rows)
    {
        const auto R=V->AsObject();const int32 Slot=R->GetIntegerField(TEXT("slot"));
        if(Slot<0||(Mesh?Slot>=Mesh->GetNumMaterials():Slot!=0)){Error=TEXT("原生法術材質槽無效");return false;}
        FDragonNativeSpellMaterial B;
        // Time/curve and coordinate controls must target the same MID.
        auto* MID=Cast<UMaterialInstanceDynamic>(Mesh?Mesh->GetMaterial(Slot):Decal->GetDecalMaterial());
        if(!MID)MID=Mesh?Mesh->CreateDynamicMaterialInstance(Slot):Decal->CreateDynamicMaterialInstance();
        if(!BindMaterial(MID,R->GetObjectField(TEXT("controls")),B,Error))return false;
        Output.Add(B);
    }
    if(Mesh)Mesh->PrecachePSOs();if(Decal)Decal->PrecachePSOs();return true;
}
void FDragonNativeSpellClock::Apply(const FDragonNativeSpellMaterial& Binding,double NativeFrame)const
{
    if(auto* M=Binding.Material.Get())for(const auto& Pair:Binding.Controls->Values)
        M->SetScalarParameterValue(FName(*Pair.Key),Curves[Pair.Value->AsString()].AtFrame(NativeFrame));
}
TSharedRef<FJsonObject> FDragonNativeSpellClock::Inspect(const TArray<FDragonNativeSpellMaterial>& Bindings,double NativeFrame)const
{
    auto D=MakeShared<FJsonObject>();double Maximum=0;int32 Count=0;
    TArray<TSharedPtr<FJsonValue>> Rows;
    for(const auto& B:Bindings)if(auto* M=B.Material.Get())
    {
        auto R=MakeShared<FJsonObject>();R->SetStringField(TEXT("instance"),M->GetPathName());
        for(const auto& P:B.Controls->Values)
        {
            const float Value=M->K2_GetScalarParameterValue(FName(*P.Key));R->SetNumberField(P.Key,Value);++Count;
            Maximum=FMath::Max(Maximum,double(FMath::Abs(Value-Curves[P.Value->AsString()].AtFrame(NativeFrame))));
        }
        Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    D->SetArrayField(TEXT("instances"),Rows);D->SetNumberField(TEXT("scalar_count"),Count);D->SetNumberField(TEXT("max_native_curve_error"),Maximum);return D;
}
