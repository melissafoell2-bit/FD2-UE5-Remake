#pragma once
#include "CoreMinimal.h"
#include "NiagaraComponent.h"
#include "NiagaraSystem.h"
#include "NiagaraDataInterfaceSkeletalMesh.h"
#include "NiagaraFunctionLibrary.h"
#include "Components/SkeletalMeshComponent.h"
#include "UObject/UObjectHash.h"
// Bind exposed per-component interfaces and native attachment readers without
// changing a shared Niagara system or keeping a showcase mesh as a fallback.
inline bool DragonBindSkeletalSurface(UNiagaraComponent* FX,USkeletalMeshComponent* Mesh,FString& Error)
{
    if(!FX||!Mesh||!FX->GetAsset()){Error=FString::Printf(TEXT("原生貼身效果或實際網格缺失：FX=%s Mesh=%s Asset=%s"),*GetPathNameSafe(FX),*GetPathNameSafe(Mesh),*GetPathNameSafe(FX?FX->GetAsset():nullptr));return false;}
    TArray<FNiagaraVariable> Variables;FX->GetOverrideParameters().GetParameters(Variables);int32 Bound=0;
    for(const auto& Variable:Variables)
    {
        if(!Variable.GetType().IsDataInterface())continue;
        auto* DI=Cast<UNiagaraDataInterfaceSkeletalMesh>(FX->GetOverrideParameters().GetDataInterface(Variable));if(!DI)continue;
        if(!DI->IsIn(FX))
        {
            // A sequencer spawn template may retain its parameter object.
            // Only this tiny transient binding state is instanced; the system,
            // material, skeletal mesh and animation assets stay shared.
            DI=DuplicateObject<UNiagaraDataInterfaceSkeletalMesh>(DI,FX);
            if(!DI){Error=TEXT("角色取樣參數實例建立失敗");return false;}
            DI->SetFlags(RF_Transient);DI->ClearFlags(RF_Public|RF_Standalone);
            FX->GetOverrideParameters().SetDataInterface(DI,Variable);
        }
        if(!DI->IsIn(FX)){Error=TEXT("骨架取樣介面不是效果獨立實例");return false;}
        UNiagaraFunctionLibrary::OverrideSystemUserVariableSkeletalMeshComponent(FX,Variable.GetName().ToString(),Mesh);
        if(DI->GetSourceComponent()!=Mesh){Error=TEXT("骨架取樣未綁定實際角色");return false;}++Bound;
    }
    bool Invalid=false;
    ForEachObjectWithOuter(FX->GetAsset(),[&](UObject* Object)
    {
        auto* DI=Cast<UNiagaraDataInterfaceSkeletalMesh>(Object);if(!DI)return;
        if(DI->DefaultMesh){Invalid=true;return;}
        if(DI->MeshUserParameter.Parameter.IsValid()){FX->SetVariableObject(DI->MeshUserParameter.Parameter.GetName(),Mesh);++Bound;return;}
        if(DI->SourceMode==ENDISkeletalMesh_SourceMode::Default||DI->SourceMode==ENDISkeletalMesh_SourceMode::AttachParent)
        {
            bool Found=false;for(auto* C=FX->GetAttachParent();C;C=C->GetAttachParent())if(C==Mesh){Found=true;break;}
            if(!Found)Invalid=true;else ++Bound;
        }
    },EGetObjectsFlags::IncludeNestedObjects);
    if(Invalid||!Bound){Error=TEXT("強化術原生取樣介面未連到唯一共享角色");return false;}return true;
}
