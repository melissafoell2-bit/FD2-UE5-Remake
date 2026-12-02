#include "DragonFireMapTimeline.h"
#include "DragonSfx.h"

bool FDragonFireMapTimeline::Build(TArray<FDragonFireMapMoment> Input,FVector Center,FVector Caster)
{
    if(Input.IsEmpty()||Input.Num()>5)return false;
    TSet<int32> Slots;TSet<FIntPoint> Tiles;
    for(const auto& R:Input)
    {
        if(R.Slot<0||Slots.Contains(R.Slot)||Tiles.Contains(R.Tile)||FMath::Abs(R.Tile.X)+FMath::Abs(R.Tile.Y)>1)return false;
        Slots.Add(R.Slot);Tiles.Add(R.Tile);
    }
    Input.StableSort([&](const auto& A,const auto& B)
    {
        const double DA=FVector::DistSquared(A.Position,Center),DB=FVector::DistSquared(B.Position,Center);
        if(!FMath::IsNearlyEqual(DA,DB,.01))return DA<DB;
        const double CA=FVector::DistSquared(A.Position,Caster),CB=FVector::DistSquared(B.Position,Caster);
        return !FMath::IsNearlyEqual(CA,CB,.01)&&CA<CB;
    });
    for(int32 I=0;I<Input.Num();++I){Input[I].Ordinal=I;Input[I].Hit=73+4*I;}
    Recipients=MoveTemp(Input);return true;
}
const FDragonFireMapMoment* FDragonFireMapTimeline::Find(int32 Slot)const
{return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
double FDragonFireMapTimeline::RecipientFrame(double Frame,double Hit)
{
    const double Start=Hit-1;
    if(Frame<Start)return FMath::Max(0.,Frame-Start+76);
    // All recipients extinguish together at native144. Adding a fixed delay
    // would incorrectly extend later clouds beyond the accepted map tail.
    if(Frame<=144)return FMath::Lerp(76.,144.,(Frame-Start)/(144-Start));
    return Frame;
}
int32 FDragonFireMapTimeline::MaximumFrameSpread()const
{
    int32 Maximum=0;bool Multiple=false;
    for(int32 I=0;I<=180*8;++I)
    {
        const double Frame=I/8.;int32 First=FMath::FloorToInt(FMath::Clamp(Frame-24.,17.,144.)),Last=First;
        for(const auto& R:Recipients)if(!R.bMiss&&R.Tile!=FIntPoint::ZeroValue)
        {
            Multiple=true;const double Native=RecipientFrame(Frame,R.Hit);
            const int32 V=FMath::FloorToInt(FMath::Lerp(17.,125.,FMath::Clamp((Native-76)/68.,0.,1.)));
            First=FMath::Min(First,V);Last=FMath::Max(Last,V);
        }
        Maximum=FMath::Max(Maximum,Last-First);
    }
    return Multiple?Maximum+1:0; // One native float rounding boundary of slack.
}
TArray<TArray<FIntPoint>> FDragonFireMapTimeline::CloudFrameReservations(int32 WindowFrames)const
{
    TArray<TArray<FIntPoint>> Result;
    for(int32 I=0;I<180*8;++I)
    {
        // Every component clock is monotonic and piecewise linear. Taking
        // both endpoints bounds every subframe in this eighth-frame cell.
        // Retain two old frames, a full lookahead and six upload-slack frames.
        const double A=I/8.,B=(I+1)/8.;TArray<FIntPoint> Ranges;
        auto Add=[&](double First,double Last)
        {Ranges.Add({FMath::Max(17,FMath::FloorToInt(First)-2),FMath::Min(144,FMath::FloorToInt(Last)+WindowFrames+5)});};
        Add(FMath::Clamp(A-24.,17.,144.),FMath::Clamp(B-24.,17.,144.));
        for(const auto& R:Recipients)if(!R.bMiss&&R.Tile!=FIntPoint::ZeroValue)
        {
            auto Cloud=[&](double F){return 17+108*FMath::Clamp((F-(R.Hit-1))/(145-R.Hit),0.,1.);};
            Add(Cloud(A),Cloud(B));
        }
        Result.Add(MoveTemp(Ranges));
    }
    return Result;
}
bool DragonFireMapCues(const FDragonFireMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error)
{
    TArray<FDragonSfxCue> Hits;
    for(auto C:Source)
    {
        if(C.Tag.StartsWith(TEXT("命中")))Hits.Add(C);
        else
        {
            if(C.Tag.StartsWith(TEXT("施法/"))||C.Tag.StartsWith(TEXT("出手/")))C.Pan=FMath::Abs(C.Pan)*CasterPan;
            Output.Add(C);
        }
    }
    Hits.Sort([](const auto& A,const auto& B){return A.Anchor<B.Anchor;});
    if(Hits.Num()!=4||Timeline.Recipients.IsEmpty()){Error=TEXT("炎龍地圖原生音效模板不完整");return false;}
    for(const auto& R:Timeline.Recipients)
    {
        if(R.bMiss)continue;
        // Retain both authored impact variants; repeat the final secondary
        // template for a fifth recipient, without resampling or extra assets.
        const int32 I=FMath::Min(R.Ordinal,3);auto C=Hits[I];
        C.MoveAnchor(C.Anchor+(R.Hit-(73+4*I))/24.);C.Pan=R.Pan;C.Key=22000+R.Slot;
        C.Tag=FString::Printf(TEXT("slot%d/火命中"),R.Slot);Output.Add(C);
    }
    return true;
}
