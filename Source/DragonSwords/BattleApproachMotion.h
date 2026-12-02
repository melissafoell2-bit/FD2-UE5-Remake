#pragma once
#include "CoreMinimal.h"

struct FDragonApproachMotion
{
    double Duration=0,FixedDuration=0,Distance=0,Speed=1,PlayRate=1,Ramp=.25,BoostDuration=0,BoostFactor=1,BoostRamp=.125;
    // CC's cumulative support-foot distance per source animation cycle.
    // X is source seconds, Y is centimetres. One table drives body and feet SFX.
    TArray<FVector2D> StanceDistance;
    // Authored normalized [0..1] approach trajectory (e.g. Midi's 15-frame blink dash).
    TArray<FVector2D> ProgressCurve;
    double EndPhase=0,StanceOffset=0;
    double ArrivalSourceDuration=0,ArrivalSourceDistance=0,ArrivalStart=0;
    // Accepted S068 src_time runs the body on elapsed time while its world
    // travel eases in/out. Feet audio must sample this same animation clock.
    bool bElapsedBodyClock=false;
    // Read the accepted approach-ending pose by remaining travel, so changing
    // a chapter's starting gap preserves both foot phase and early axe raise.
    bool ArrivalTime(double T,double& Seconds)const
    {
        if(ArrivalSourceDuration<=0)return false;
        FDragonApproachMotion Source;Source.Duration=ArrivalSourceDuration;Source.Ramp=Ramp;
        const double Remaining=Distance*(1-Progress(T));
        if(Remaining>ArrivalSourceDistance*(1-Source.Progress(ArrivalStart)))return false;
        double Lo=ArrivalStart,Hi=ArrivalSourceDuration;
        for(int32 I=0;I<32;++I)
        {
            const double Mid=(Lo+Hi)*.5;
            if(ArrivalSourceDistance*(1-Source.Progress(Mid))>Remaining)Lo=Mid;else Hi=Mid;
        }
        Seconds=(Lo+Hi)*.5-ArrivalStart;return true;
    }
    bool PrepareStanceClock(double ClipDuration)
    {
        if(!ProgressCurve.IsEmpty())
        {
            if(ProgressCurve.Num()<2||!StanceDistance.IsEmpty()||BoostDuration>0||ArrivalSourceDuration>0||
               !FMath::IsFinite(ClipDuration)||ClipDuration<=0||!FMath::IsFinite(PlayRate)||PlayRate<=0||
               (FixedDuration>0&&!FMath::IsFinite(FixedDuration)))return false;
            if(!ProgressCurve[0].Equals(FVector2D::ZeroVector,1.e-6)||
               FMath::Abs(ProgressCurve.Last().X-ClipDuration)>1.e-5||
               FMath::Abs(ProgressCurve.Last().Y-1.)>1.e-5)return false;
            for(int32 I=0;I<ProgressCurve.Num();++I)
            {
                const auto P=ProgressCurve[I];
                if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||P.Y<0.||P.Y>1.||
                   (I>0&&(P.X<=ProgressCurve[I-1].X||P.Y<ProgressCurve[I-1].Y-1.e-8)))return false;
            }
            return true;
        }
        if(bElapsedBodyClock)return StanceDistance.IsEmpty()&&BoostDuration<=0&&ArrivalSourceDuration<=0&&
            FMath::IsFinite(ClipDuration)&&ClipDuration>0&&FMath::IsFinite(PlayRate)&&PlayRate>0;
        if(StanceDistance.IsEmpty())return true;
        if(StanceDistance.Num()<2||BoostDuration>0||!FMath::IsFinite(Distance)||Distance<0||
           !FMath::IsFinite(EndPhase)||EndPhase<0||!FMath::IsFinite(ClipDuration)||ClipDuration<=0)return false;
        if(!StanceDistance[0].Equals(FVector2D::ZeroVector,1.e-8)||
           FMath::Abs(StanceDistance.Last().X-ClipDuration)>1.e-5||EndPhase>=ClipDuration)return false;
        for(int32 I=0;I<StanceDistance.Num();++I)
        {
            const auto P=StanceDistance[I];
            if(!FMath::IsFinite(P.X)||!FMath::IsFinite(P.Y)||
               (I>0&&(P.X<=StanceDistance[I-1].X||P.Y<=StanceDistance[I-1].Y)))return false;
        }
        const double Cycle=StanceDistance.Last().Y;
        StanceOffset=FMath::Fmod(InterpolateStance(EndPhase,false)-Distance,Cycle);
        if(StanceOffset<0)StanceOffset+=Cycle;
        return true;
    }
    double InterpolateStance(double Value,bool Inverse)const
    {
        const auto Axis=[&](const FVector2D& P){return Inverse?P.Y:P.X;};
        const auto Result=[&](const FVector2D& P){return Inverse?P.X:P.Y;};
        for(int32 I=1;I<StanceDistance.Num();++I)if(Value<=Axis(StanceDistance[I]))
        {
            const auto A=StanceDistance[I-1],B=StanceDistance[I];
            return FMath::Lerp(Result(A),Result(B),(Value-Axis(A))/(Axis(B)-Axis(A)));
        }
        return Result(StanceDistance.Last());
    }
    double ChooseDuration()const
    {
        if(FixedDuration>0)return FixedDuration;
        const double Extra=BoostDuration>0?Ramp*.5-(BoostFactor-1)*(BoostDuration-BoostRamp*.5):Ramp;
        return FMath::Max(2*Ramp,FMath::CeilToDouble((Distance/Speed+Extra)*24-1.e-9)/24);
    }
    double Progress(double T)const
    {
        if(Duration<=0)return 1;T=FMath::Clamp(T,0.,Duration);
        if(!ProgressCurve.IsEmpty())
        {
            const double Query=T*(ProgressCurve.Last().X/Duration);
            if(Query<=ProgressCurve[0].X)return ProgressCurve[0].Y;
            for(int32 I=1;I<ProgressCurve.Num();++I)if(Query<=ProgressCurve[I].X)
            {
                const auto A=ProgressCurve[I-1],B=ProgressCurve[I];
                return FMath::Lerp(A.Y,B.Y,(Query-A.X)/FMath::Max(1.e-9,B.X-A.X));
            }
            return ProgressCurve.Last().Y;
        }
        const double R=FMath::Min(Ramp,Duration*.5);
        if(BoostDuration<=0)
        {
            const double D=T<R?T*T/(2*R):T<Duration-R?T-R*.5:Duration-R-FMath::Square(Duration-T)/(2*R);
            return D/(Duration-R);
        }
        const double B=FMath::Min(BoostDuration,Duration-R),BR=FMath::Min(BoostRamp,B),Start=Duration-B;
        double D=T<R?T*T/(2*R):T-R*.5;
        if(T>Start){const double J=T-Start;D+=(BoostFactor-1)*(J<BR?J*J/(2*BR):J-BR*.5);}
        return D/(Duration-R*.5+(BoostFactor-1)*(B-BR*.5));
    }
    double BodyTime(double T)const
    {
        // Stationary attacks have no run phase and may author a zero speed.
        // Keep their pose clock finite, including development diagnostics.
        if(Duration<=0)return 0;
        T=FMath::Clamp(T,0.,Duration);
        if(bElapsedBodyClock)return T*PlayRate;
        if(!StanceDistance.IsEmpty())
        {
            const auto Cycle=StanceDistance.Last();const double D=StanceOffset+Progress(T)*Distance;
            const double Lap=FMath::FloorToDouble(D/Cycle.Y);
            return Lap*Cycle.X+InterpolateStance(D-Lap*Cycle.Y,true);
        }
        if(BoostDuration<=0)return Progress(T)*Distance/Speed*PlayRate;
        const double B=FMath::Min(BoostDuration,Duration-FMath::Min(Ramp,Duration*.5)),BR=FMath::Min(BoostRamp,B);
        const double J=FMath::Max(0.,T-Duration+B);
        return (T+(BoostFactor-1)*(J<BR?J*J/(2*BR):J-BR*.5))*PlayRate;
    }
    double Tilt(double T)const
    {const double K=FMath::Clamp((T-Duration+BoostDuration)/FMath::Max(.000001,BoostRamp),0.,1.);return BoostDuration>0?8*K*K*(3-2*K):0;}
    // Keep the authored final boost length when the chapter's starting gap
    // changes. The earlier cruise is rescaled; VFX and SFX use inverse maps.
    double SourceTime(double T,double SourceDuration)const
    {
        if(Duration<=0||SourceDuration<=0)return 0;
        const double Tail=FMath::Min3(BoostDuration,Duration,SourceDuration),Start=Duration-Tail;
        return T>=Start?SourceDuration-Duration+T:T/FMath::Max(.000001,Start)*(SourceDuration-Tail);
    }
    double TimeFromSource(double T,double SourceDuration)const
    {
        if(Duration<=0||SourceDuration<=0)return 0;
        const double Tail=FMath::Min3(BoostDuration,Duration,SourceDuration),Start=SourceDuration-Tail;
        return T>=Start?Duration-SourceDuration+T:T/FMath::Max(.000001,Start)*(Duration-Tail);
    }
};
