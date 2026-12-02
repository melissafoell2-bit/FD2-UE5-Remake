#include "RockMapTimeline.h"
#include "DragonSfx.h"

bool DragonRockMapCues(const FDragonRockMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    const bool Fissure=T.SpellId==12,Quake=T.SpellId==11||Fissure;
    const int32 Count=Fissure?9:Quake?8:(T.Recipients.Num()<=3?3:10);
    const int32 Common=Quake?18:2,First=Fissure?126:Quake?122:40,Tail=Fissure?1:0;
    if(T.Recipients.IsEmpty()||Source.Num()!=Common+2*Count+Tail||Source[0].Tag!=TEXT("施法/大地")||Source[1].Tag!=TEXT("地鸣")||!Source[1].bHasCut)
    {Error=TEXT("地系法術原生音效銀行缺失");return false;}
    // Gains already include CC's final accepted mix normalization. Preserve
    // sample, pitch, onset lead, gate and fade; never normalize a second time.
    for(int32 I=0;I<Common;++I)
    {
        auto C=Source[I];
        if(I==0)C.Pan=FMath::Abs(C.Pan)*CasterPan;
        if(I==1)C.Cut+=(T.Last-(First+3*(Count-1)))/24.;
        Out.Add(C);
    }
    for(const auto& R:T.Recipients)
    {
        const int32 I=R.Ordinal%Count;
        for(int32 Part=0;Part<2;++Part)
        {
            auto C=Source[Common+2*I+Part];
            const FString Tag=Quake?(Part?FString::Printf(TEXT("尖岩%d/碎"),I+1):FString::Printf(TEXT("尖岩%d"),I+1)):(Part?FString::Printf(TEXT("爆点%d/碎石"),I+1):FString::Printf(TEXT("爆点%d"),I+1));
            if(C.Tag!=Tag){Error=TEXT("地系法術原生爆點音效次序不符");return false;}
            C.Key=40000+R.Slot*2+Part;C.Tag=(Part?FString::Printf(TEXT("slot%d/碎石"),R.Slot):FString::Printf(TEXT("slot%d/爆点"),R.Slot));
            C.MoveAnchor(C.Anchor+(R.Hit-(First+3*I))/24.);C.Pan=R.Pan;Out.Add(C);
        }
    }
    if(Fissure)
    {
        // CC has one shared pit-collapse cue at126, after the nine pairs
        // in the authored bank. It remains one cue for any receipt count.
        if(Source.Last().Tag!=TEXT("塌坑/爆")){Error=TEXT("裂地術原生塌坑音效缺失");return false;}
        Out.Add(Source.Last());
    }
    return true;
}
