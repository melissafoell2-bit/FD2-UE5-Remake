#pragma once
#include "CoreMinimal.h"

// Topology only: no world, asset mutation, game state, or rule RNG. Native
// source labels identify effect parents; names are not inferred from order.
struct FDragonSpellAttachmentGraph
{
    TArray<int32> Parents,Order;
    bool Read(const TArray<FString>& Labels,const TArray<FString>& ParentLabels,FString& Error)
    {
        Parents.Empty();Order.Empty();
        if(Labels.Num()!=ParentLabels.Num()){Error=TEXT("法術掛接表長度不符");return false;}
        TMap<FString,int32> Index;
        for(int32 I=0;I<Labels.Num();++I)
        {
            if(Labels[I].IsEmpty()||Index.Contains(Labels[I])){Error=TEXT("法術效果名稱缺失或重複：")+Labels[I];return false;}
            Index.Add(Labels[I],I);
        }
        for(int32 I=0;I<Labels.Num();++I)
        {
            int32 Parent=INDEX_NONE;
            if(!ParentLabels[I].IsEmpty())
            {
                const auto* Found=Index.Find(ParentLabels[I]);
                if(!Found){Error=TEXT("法術父效果不存在：")+ParentLabels[I];return false;}
                Parent=*Found;
            }
            Parents.Add(Parent);
        }
        // Stable topological traversal accepts children before parents in the
        // input. A self edge and any longer cycle fail before attachment.
        TSet<int32> Visited;
        while(Order.Num()<Labels.Num())
        {
            const int32 Before=Order.Num();
            for(int32 I=0;I<Labels.Num();++I)
                if(!Visited.Contains(I)&&(Parents[I]==INDEX_NONE||Visited.Contains(Parents[I])))
                {Visited.Add(I);Order.Add(I);}
            if(Before==Order.Num()){Parents.Empty();Order.Empty();Error=TEXT("法術效果掛接形成循環");return false;}
        }
        return true;
    }
};
