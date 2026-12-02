#include "QuakePresentation.h"
#include "CCVisualRandom.h"

namespace DragonQuake
{
TArray<DragonRock::FSample> Pebble(double Diameter,double Extent,FVector Position,
    TArray<FImpulse> Events,uint32 Seed,int32 Start,int32 End,double InitialHeight,
    DragonRock::FGround Ground,double ExplicitScale,bool bCoalesceSettled)
{
    check(Diameter>0&&Extent>0&&Start<=End&&ExplicitScale>=0);
    FDragonCCVisualRandom Random(Seed);
    // Keep draw order explicit: constructor argument evaluation order is not
    // a portable way to reproduce three consecutive Python random draws.
    const double Roll=Random.Uniform(0,360),Pitch=Random.Uniform(0,360),Yaw=Random.Uniform(0,360);
    FVector Rotation(Roll,Pitch,Yaw),Spin=FVector::ZeroVector,Velocity=FVector::ZeroVector;
    double RelativeZ=InitialHeight;
    constexpr double Dt=1./24.;
    const double Scale=ExplicitScale>0.?ExplicitScale:Diameter/(2.*Extent);
    Events.StableSort([](const FImpulse& A,const FImpulse& B)
    {return A.Frame==B.Frame?A.Vertical<B.Vertical:A.Frame<B.Frame;});
    int32 Event=0;TArray<DragonRock::FSample> Keys;
    auto Key=[&](int32 Frame,FVector P,double S)
    {
        // Keep Python double precision until GS12 has compared settled keys.
        // Converting before comparison could merge distinct authored values.
        Keys.Add({double(Frame),P,Rotation,FVector(S)});
    };
    Key(Start-1,FVector(Position.X,Position.Y,Ground(Position)+Diameter*.25+InitialHeight),.001);
    for(int32 Frame=Start;Frame<=End;++Frame)
    {
        while(Event<Events.Num()&&Events[Event].Frame<=Frame)
        {
            const auto& E=Events[Event++];
            Velocity.Z=FMath::Max(Velocity.Z,E.Vertical);
            Velocity.X+=E.Horizontal.X;Velocity.Y+=E.Horizontal.Y;
            const double X=Random.Uniform(-520,520),Y=Random.Uniform(-520,520),Z=Random.Uniform(-520,520);
            Spin=FVector(X,Y,Z);
        }
        const double Floor=Ground(Position)+Diameter*.25;
        const double Shrink=Frame<End-16?1.:FMath::Max(.001,1.-(Frame-(End-16))/10.);
        Key(Frame,FVector(Position.X,Position.Y,Floor+RelativeZ-(1.-Shrink)*Diameter*.6),Scale*Shrink);
        if(RelativeZ>0||Velocity.Z>0)
        {
            Velocity.Z-=980.*Dt;RelativeZ+=Velocity.Z*Dt;
            Position.X+=Velocity.X*Dt;Position.Y+=Velocity.Y*Dt;Rotation+=Spin*Dt;
            RelativeZ+=Floor-(Ground(Position)+Diameter*.25);
            if(RelativeZ<=0)
            {
                RelativeZ=0;
                if(Velocity.Z< -120.)
                {Velocity.Z=-Velocity.Z*.28;Velocity.X*=.5;Velocity.Y*=.5;Spin*=.4;}
                else {Velocity=FVector::ZeroVector;Spin=FVector::ZeroVector;}
            }
        }
    }
    if(bCoalesceSettled&&Keys.Num()>2)
    {
        TArray<DragonRock::FSample> Kept;Kept.Add(Keys[0]);
        auto Same=[](const DragonRock::FSample& A,const DragonRock::FSample& B)
        {return A.Position==B.Position&&A.Euler==B.Euler&&A.Scale==B.Scale;};
        for(int32 I=1;I<Keys.Num()-1;++I)
            if(!(Same(Keys[I-1],Keys[I])&&Same(Keys[I],Keys[I+1])))Kept.Add(Keys[I]);
        Kept.Add(Keys.Last());Keys=MoveTemp(Kept);
    }
    // Native MovieScene position channels are double, rotation/scale float.
    for(auto& K:Keys)
    {K.Euler=FVector(float(K.Euler.X),float(K.Euler.Y),float(K.Euler.Z));K.Scale=FVector(float(K.Scale.X),float(K.Scale.Y),float(K.Scale.Z));}
    return Keys;
}
TArray<DragonRock::FSample> Spike(FVector Position,double Scale,double Lean,double Roll,
    double Yaw,int32 Index,int32 Hit,int32 End,DragonRock::FGround Ground)
{
    const int32 Start=Hit+Index%2;const double Top=100.*Scale,Base=Ground(Position)-3.;
    TArray<DragonRock::FSample> Keys;
    auto Add=[&](int32 Frame,double Z,double Pitch)
    {Keys.Add({double(Frame),FVector(Position.X,Position.Y,Z),FVector(float(Roll),float(-Pitch),float(Yaw)),FVector(float(Scale))});};
    Add(Start-1,Base-Top-30.,Lean);Add(Start,Base-Top*.45,Lean*.6);
    Add(Start+1,Base+Top*.08,Lean);Add(Start+3,Base,Lean);
    Add(Hit+16,Base-1.,Lean+1.5);Add(Hit+18,Base-Top*.12,Lean+4.);
    Add(FMath::Min(End,Hit+34),Base-Top-30.,Lean+10.);return Keys;
}
TArray<DragonRock::FSample> Body(uint32 Seed,FVector Home,FVector Caster,FVector Burst,
    bool Miss,int32 Hit,int32 End,double RingStartRadius,double RingSpeed,int32 FirstBeat)
{
    TArray<DragonRock::FSample> Keys;
    auto Add=[&](int32 Frame,FVector P){Keys.Add({double(Frame),P,FVector::ZeroVector,FVector::OneVector});};
    Add(0,FVector::ZeroVector);
    if(Miss)
    {
        const FVector Away=(Home-Burst).GetSafeNormal2D();
        Add(Hit-1,FVector::ZeroVector);Add(Hit+2,Away*14.);Add(Hit+8,FVector::ZeroVector);
    }
    else
    {
        FDragonCCVisualRandom Random(Seed);const FVector FromCaster=Home-Caster;
        check(RingSpeed>0&&RingStartRadius>=0);
        const int32 Arrival=int32(27.+FMath::Max(0.,FromCaster.Size2D()-RingStartRadius)/RingSpeed);
        for(int32 Frame=Arrival;Frame<Hit;Frame+=2)
        {
            double Boost=1.;
            for(int32 J=0;J<8;++J)if(Frame>=FirstBeat+8*J&&Frame<=FirstBeat+1+8*J)Boost=2.4;
            const double X=Random.Uniform(-1,1)*Boost,Y=Random.Uniform(-1,1)*Boost,Z=Random.Uniform(0,.8)*Boost;
            Add(Frame,FVector(X,Y,Z));
        }
        // Home and Burst are in source-centered local coordinates. The
        // original field cast center is the caster; retain its fallback.
        const FVector Away=(Home.Size2D()>1.?Home:FromCaster).GetSafeNormal2D();
        Add(Hit,FVector::ZeroVector);Add(Hit+1,Away*14.+FVector(0,0,6));
        Add(Hit+3,Away*-4.2);Add(Hit+6,FVector::ZeroVector);
    }
    Add(End,FVector::ZeroVector);return Keys;
}
}
