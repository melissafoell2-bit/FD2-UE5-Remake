#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonObject.h"

// Samples the accepted presentation warp. The tail resumes real time; it
// must not clamp a long recipient's own recovery before that clip finishes.
inline double DragonSpellReactionSeconds(const TArray<TSharedPtr<FJsonValue>>& Keys,double Seconds)
{
    if(Keys.IsEmpty()||Seconds<=Keys[0]->AsArray()[0]->AsNumber())return 0;
    for(int32 I=1;I<Keys.Num();++I)
    {
        const auto& A=Keys[I-1]->AsArray();const auto& B=Keys[I]->AsArray();
        if(Seconds<=B[0]->AsNumber())return FMath::Lerp(A[1]->AsNumber(),B[1]->AsNumber(),
            (Seconds-A[0]->AsNumber())/(B[0]->AsNumber()-A[0]->AsNumber()));
    }
    const auto& Last=Keys.Last()->AsArray();return Last[1]->AsNumber()+Seconds-Last[0]->AsNumber();
}
