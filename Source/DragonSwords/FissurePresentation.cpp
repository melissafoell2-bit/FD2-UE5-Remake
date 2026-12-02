#include "FissurePresentation.h"

namespace DragonFissure
{
TArray<DragonRock::FSample> Spike(FVector Position,double Scale,double Lean,
    double Roll,double Yaw,int32 Start,int32 Hit,int32 HoldOffset,int32 SinkOffset,
    int32 End,DragonRock::FGround Ground)
{
    const double Top=100.*Scale,Base=Ground(Position)-3.*FMath::Max(1.,Scale);
    TArray<DragonRock::FSample> Keys;
    auto Add=[&](int32 Frame,double Z,double Pitch)
    {Keys.Add({double(Frame),FVector(Position.X,Position.Y,Z),FVector(float(Roll),float(-Pitch),float(Yaw)),FVector(float(Scale))});};
    Add(Start-1,Base-Top-30.,Lean);Add(Start,Base-Top*.45,Lean*.6);
    Add(Start+1,Base+Top*.08,Lean);Add(Start+3,Base,Lean);
    Add(Hit+HoldOffset,Base-1.,Lean+1.5);
    Add(Hit+HoldOffset+2,Base-Top*.12,Lean+4.);
    Add(FMath::Min(End,Hit+SinkOffset),Base-Top-30.,Lean+9.);
    return Keys;
}
}
