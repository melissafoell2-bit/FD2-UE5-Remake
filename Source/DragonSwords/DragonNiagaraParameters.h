#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"
#include "GameFramework/Actor.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraDataInterfaceCurve.h"

// Accepted per-instance values over a shared native Niagara graph. This owns
// no gameplay state or random stream and never mutates system defaults.
struct FDragonNativeNiagaraParameters
{
    enum class EKind:uint8 { Float,Int,Bool,Vector2,Vector,Color };
    struct FValue
    {
        FName Name;
        EKind Kind=EKind::Float;
        float Scalar=0;
        int32 Integer=0;
        bool Boolean=false,bWorldVector=false;
        FVector Vector=FVector::ZeroVector,SourceVector=FVector::ZeroVector;
        FLinearColor Color=FLinearColor::White;
        FVector2D Vector2=FVector2D::ZeroVector;
    };
    TWeakObjectPtr<UNiagaraComponent> Component;
    TArray<FValue> Values;
    TArray<FName> NativeCurves;
    bool bAppliedBeforeActivation=false;

    static TArray<TSharedPtr<FJsonValue>> Array(const FVector& V)
    {return {MakeShared<FJsonValueNumber>(V.X),MakeShared<FJsonValueNumber>(V.Y),MakeShared<FJsonValueNumber>(V.Z)};}
    static TArray<TSharedPtr<FJsonValue>> Array(const FVector2D& V)
    {return {MakeShared<FJsonValueNumber>(V.X),MakeShared<FJsonValueNumber>(V.Y)};}
    static TArray<TSharedPtr<FJsonValue>> Array(const FLinearColor& V)
    {return {MakeShared<FJsonValueNumber>(V.R),MakeShared<FJsonValueNumber>(V.G),MakeShared<FJsonValueNumber>(V.B),MakeShared<FJsonValueNumber>(V.A)};}

    bool Bind(AActor* Actor,const TSharedPtr<FJsonObject>& Definition,const FQuat& Basis,FString& Error)
    {
        const TArray<TSharedPtr<FJsonValue>>* Parameters=nullptr;
        if(!Definition->TryGetArrayField(TEXT("niagara_user_parameters"),Parameters))return true;
        auto* FX=Actor?Actor->FindComponentByClass<UNiagaraComponent>():nullptr;
        if(!FX||!FX->GetAsset()||FX->IsActive()||Component.IsValid()||!Values.IsEmpty())
        {Error=TEXT("原生雷電參數必須在獨立組件啟動前綁定");return false;}
        FString ExpectedSystem;
        if(!Definition->TryGetStringField(TEXT("niagara_shared_system"),ExpectedSystem)||FX->GetAsset()->GetPathName()!=ExpectedSystem)
        {Error=TEXT("原生雷電共享資源與已驗證映射不符");return false;}
        if(Parameters->IsEmpty()&&FX->GetAsset()->GetExposedParameters().Num()!=0)
        {Error=TEXT("空實例參數表與原生共享系統不符");return false;}
        TSet<FName> WorldVectors,Seen;
        const TArray<TSharedPtr<FJsonValue>>* Vectors=nullptr;
        if(Definition->TryGetArrayField(TEXT("niagara_world_vector_parameters"),Vectors))
            for(const auto& V:*Vectors)WorldVectors.Add(FName(*V->AsString()));
        for(const auto& Item:*Parameters)
        {
            const auto Row=Item->AsObject();FString Name,Type;
            if(!Row||!Row->TryGetStringField(TEXT("name"),Name)||!Name.StartsWith(TEXT("User."))||
               !Row->TryGetStringField(TEXT("type"),Type)||!Row->HasField(TEXT("value")))
            {Error=TEXT("原生雷電參數資料不完整");return false;}
            FValue Value;Value.Name=FName(*Name);Value.bWorldVector=WorldVectors.Contains(Value.Name);
            if(Seen.Contains(Value.Name)){Error=TEXT("原生雷電參數重複");return false;}
            Seen.Add(Value.Name);FNiagaraTypeDefinition NativeType;
            if(Type==TEXT("float")||Type==TEXT("int"))
            {
                double Number=0;
                if(!Row->TryGetNumberField(TEXT("value"),Number)||!FMath::IsFinite(Number))
                {Error=TEXT("原生雷電數值無效");return false;}
                if(Type==TEXT("float"))
                {
                    Value.Kind=EKind::Float;Value.Scalar=float(Number);NativeType=FNiagaraTypeDefinition::GetFloatDef();
                    if(!FMath::IsFinite(Value.Scalar)){Error=TEXT("原生雷電浮點數溢出");return false;}
                }
                else
                {
                    if(Number<MIN_int32||Number>MAX_int32||Number!=FMath::TruncToDouble(Number))
                    {Error=TEXT("原生雷電整數無效");return false;}
                    Value.Kind=EKind::Int;Value.Integer=int32(Number);NativeType=FNiagaraTypeDefinition::GetIntDef();
                }
            }
            else if(Type==TEXT("bool"))
            {
                if(!Row->TryGetBoolField(TEXT("value"),Value.Boolean)){Error=TEXT("原生雷電布林值無效");return false;}
                Value.Kind=EKind::Bool;NativeType=FNiagaraTypeDefinition::GetBoolDef();
            }
            else if(Type==TEXT("vec2")||Type==TEXT("vec3")||Type==TEXT("color"))
            {
                const TArray<TSharedPtr<FJsonValue>>* Numbers=nullptr;const int32 Count=Type==TEXT("vec2")?2:Type==TEXT("vec3")?3:4;
                if(!Row->TryGetArrayField(TEXT("value"),Numbers)||Numbers->Num()!=Count)
                {Error=TEXT("原生雷電向量維度不符");return false;}
                double N[4]={0,0,0,0};
                for(int32 I=0;I<Count;++I)if(!(*Numbers)[I]->TryGetNumber(N[I])||!FMath::IsFinite(N[I])||!FMath::IsFinite(float(N[I])))
                {Error=TEXT("原生雷電向量數值無效");return false;}
                if(Count==2)
                {Value.Kind=EKind::Vector2;Value.Vector2=FVector2D(float(N[0]),float(N[1]));NativeType=FNiagaraTypeDefinition::GetVec2Def();}
                else if(Count==3)
                {
                    Value.Kind=EKind::Vector;Value.SourceVector=FVector(N[0],N[1],N[2]);
                    const FVector World=Value.bWorldVector?Basis.RotateVector(Value.SourceVector):Value.SourceVector;
                    // Niagara vec3 is float32; compare exact stored values on readback.
                    Value.Vector=FVector(float(World.X),float(World.Y),float(World.Z));NativeType=FNiagaraTypeDefinition::GetVec3Def();
                }
                else
                {Value.Kind=EKind::Color;Value.Color=FLinearColor(float(N[0]),float(N[1]),float(N[2]),float(N[3]));NativeType=FNiagaraTypeDefinition::GetColorDef();}
            }
            else {Error=TEXT("未核實的原生雷電參數類型：")+Type;return false;}
            if(Value.bWorldVector&&Value.Kind!=EKind::Vector)
            {Error=TEXT("只有已聲明的世界位移向量可以跟隨場景旋轉");return false;}
            if(!FX->GetAsset()->GetExposedParameters().FindParameterOffset(FNiagaraVariableBase(NativeType,Value.Name)))
            {Error=TEXT("共享雷電原生參數類型或名稱不符：")+Name;return false;}
            Values.Add(Value);
        }
        for(const FName Name:WorldVectors)if(!Seen.Contains(Name))
        {Error=TEXT("世界位移參數不在原生參數表中");return false;}
        const TArray<TSharedPtr<FJsonValue>>* Interfaces=nullptr;
        if(Definition->TryGetArrayField(TEXT("niagara_native_data_interfaces"),Interfaces))
        {
            for(const auto& Item:*Interfaces)
            {
                const auto Row=Item->AsObject();FString Name,Type;bool SameDefault=false;
                if(!Row||!Row->TryGetStringField(TEXT("name"),Name)||!Name.StartsWith(TEXT("User."))||
                   !Row->TryGetStringField(TEXT("native_type"),Type)||Type!=TEXT("NiagaraDataInterfaceCurve")||
                   !Row->TryGetBoolField(TEXT("matches_system_default"),SameDefault)||!SameDefault||Seen.Contains(FName(*Name)))
                {Error=TEXT("原生曲線介面尚未通過來源一致性核實");return false;}
                const FNiagaraVariable Variable{FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()),FName(*Name)};
                const auto* Source=Cast<UNiagaraDataInterfaceCurve>(FX->GetAsset()->GetExposedParameters().GetDataInterface(Variable));
                const auto* Actual=Cast<UNiagaraDataInterfaceCurve>(FX->GetOverrideParameters().GetDataInterface(Variable));
                if(!Source||!Actual||!Actual->Equals(Source))
                {Error=TEXT("原生曲線鍵值或查找表未完整保留：")+Name;return false;}
                Seen.Add(FName(*Name));NativeCurves.Add(FName(*Name));
            }
            if(Seen.Num()!=FX->GetAsset()->GetExposedParameters().Num())
            {Error=TEXT("原生特效參數表存在未核實的遺漏");return false;}
        }
        Component=FX;bAppliedBeforeActivation=true;
        for(const auto& V:Values)
            switch(V.Kind)
            {
                case EKind::Float:FX->SetVariableFloat(V.Name,V.Scalar);break;
                case EKind::Int:FX->SetVariableInt(V.Name,V.Integer);break;
                case EKind::Bool:FX->SetVariableBool(V.Name,V.Boolean);break;
                case EKind::Vector2:FX->SetVariableVec2(V.Name,V.Vector2);break;
                case EKind::Vector:FX->SetVariableVec3(V.Name,V.Vector);break;
                case EKind::Color:FX->SetVariableLinearColor(V.Name,V.Color);break;
            }
        if(!Inspect()->GetBoolField(TEXT("all_match")))
        {Error=TEXT("原生雷電實例參數寫入後讀回不符");return false;}
        return true;
    }

    TSharedRef<FJsonObject> Inspect()const
    {
        auto Result=MakeShared<FJsonObject>();auto* FX=Component.Get();bool Matches=(Values.IsEmpty()&&NativeCurves.IsEmpty())||FX!=nullptr;
        TArray<TSharedPtr<FJsonValue>> Rows;
        for(const auto& V:Values)
        {
            auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),V.Name.ToString());
            bool Valid=false,Equal=false;
            if(FX)switch(V.Kind)
            {
                case EKind::Float:{const float Actual=FX->GetVariableFloat(V.Name,Valid);Equal=Actual==V.Scalar;Row->SetNumberField(TEXT("actual"),Actual);Row->SetNumberField(TEXT("expected"),V.Scalar);break;}
                case EKind::Int:{const int32 Actual=FX->GetVariableInt(V.Name,Valid);Equal=Actual==V.Integer;Row->SetNumberField(TEXT("actual"),Actual);Row->SetNumberField(TEXT("expected"),V.Integer);break;}
                case EKind::Bool:{const bool Actual=FX->GetVariableBool(V.Name,Valid);Equal=Actual==V.Boolean;Row->SetBoolField(TEXT("actual"),Actual);Row->SetBoolField(TEXT("expected"),V.Boolean);break;}
                case EKind::Vector2:{const FVector2D Actual=FX->GetVariableVec2(V.Name,Valid);Equal=Actual==V.Vector2;Row->SetArrayField(TEXT("actual"),Array(Actual));Row->SetArrayField(TEXT("expected"),Array(V.Vector2));break;}
                case EKind::Vector:{const FVector Actual=FX->GetVariableVec3(V.Name,Valid);Equal=Actual==V.Vector;Row->SetArrayField(TEXT("actual"),Array(Actual));Row->SetArrayField(TEXT("expected"),Array(V.Vector));Row->SetArrayField(TEXT("source"),Array(V.SourceVector));Row->SetBoolField(TEXT("world_vector"),V.bWorldVector);break;}
                case EKind::Color:{const FLinearColor Actual=FX->GetVariableColor(V.Name,Valid);Equal=Actual==V.Color;Row->SetArrayField(TEXT("actual"),Array(Actual));Row->SetArrayField(TEXT("expected"),Array(V.Color));break;}
            }
            Row->SetBoolField(TEXT("valid"),Valid);Row->SetBoolField(TEXT("matches"),Valid&&Equal);Matches&=Valid&&Equal;Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        TArray<TSharedPtr<FJsonValue>> Interfaces;
        for(const FName Name:NativeCurves)
        {
            const FNiagaraVariable Variable{FNiagaraTypeDefinition(UNiagaraDataInterfaceCurve::StaticClass()),Name};
            const auto* Source=FX&&FX->GetAsset()?Cast<UNiagaraDataInterfaceCurve>(FX->GetAsset()->GetExposedParameters().GetDataInterface(Variable)):nullptr;
            const auto* Actual=FX?Cast<UNiagaraDataInterfaceCurve>(FX->GetOverrideParameters().GetDataInterface(Variable)):nullptr;
            const bool Equal=Source&&Actual&&Actual->Equals(Source);Matches&=Equal;
            auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),Name.ToString());
            Row->SetBoolField(TEXT("matches_native_default"),Equal);Row->SetStringField(TEXT("class"),Actual?Actual->GetClass()->GetName():FString());
            Interfaces.Add(MakeShared<FJsonValueObject>(Row));
        }
        Result->SetArrayField(TEXT("native_data_interfaces"),Interfaces);
        Result->SetBoolField(TEXT("all_match"),Matches);Result->SetBoolField(TEXT("applied_before_activation"),bAppliedBeforeActivation);
        Result->SetArrayField(TEXT("parameters"),Rows);return Result;
    }
};
