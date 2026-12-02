#pragma once
#include "CoreMinimal.h"
#include "Dom/JsonValue.h"

struct FDragonAuthoredScalarCurve
{
    // Pairs retain the existing linear contract. Four values mean an
    // unweighted cubic: frame, value, arrive slope, leave slope per frame.
    static double Sample(const TArray<TSharedPtr<FJsonValue>>& Points,double T)
    {
        if(Points.IsEmpty())return 0;
        if(T<=Points[0]->AsArray()[0]->AsNumber())return Points[0]->AsArray()[1]->AsNumber();
        for(int32 I=1;I<Points.Num();++I)
        {
            const auto& B=Points[I]->AsArray();if(T>B[0]->AsNumber())continue;
            const auto& A=Points[I-1]->AsArray();const double Span=B[0]->AsNumber()-A[0]->AsNumber();
            if(Span<=0)return B[1]->AsNumber();
            const double U=(T-A[0]->AsNumber())/Span;
            if(A.Num()==4&&B.Num()==4)
            {
                const double U2=U*U,U3=U2*U;
                return (2*U3-3*U2+1)*A[1]->AsNumber()+(U3-2*U2+U)*Span*A[3]->AsNumber()
                    +(-2*U3+3*U2)*B[1]->AsNumber()+(U3-U2)*Span*B[2]->AsNumber();
            }
            return FMath::Lerp(A[1]->AsNumber(),B[1]->AsNumber(),U);
        }
        return Points.Last()->AsArray()[1]->AsNumber();
    }
};
