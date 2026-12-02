#include "DragonSfx.h"
#include "BuffMapTimeline.h"
bool DragonBuffMapCues(const FDragonBuffMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    if(T.Spell<17||T.Spell>19||T.Recipients.IsEmpty()){Error=TEXT("強化術音效缺少完整原版回執時序");return false;}
    TArray<FDragonSfxCue> Templates;
    for(auto Cue:Source)
    {
        if(Cue.Tag.Contains(TEXT("/Char_"))){Templates.Add(Cue);continue;}
        if(Cue.Tag.EndsWith(TEXT("/施法")))Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;
        const double Gate=Cue.Gate,Cut=Cue.Cut;Cue.MoveAnchor(T.RuntimeFrame(Cue.Anchor*24)/24);
        if(Cue.bHasCut)Cue.Cut=T.RuntimeFrame(Cut*24)/24;if(Cue.bHasGate)Cue.Gate=T.RuntimeFrame(Gate*24)/24;Out.Add(Cue);
    }
    if(Templates.IsEmpty()){Error=TEXT("強化術逐人原生音效缺失");return false;}
    Templates.StableSort([](const auto& A,const auto& B){return A.Anchor<B.Anchor;});
    TArray<FDragonBuffMoment> Ordered=T.Recipients;Ordered.StableSort([](const auto& A,const auto& B){return A.Hit<B.Hit;});
    for(int32 I=0;I<Ordered.Num();++I)
    {
        const auto& R=Ordered[I];if(R.bMiss)continue;
        auto Cue=Templates[I%Templates.Num()];Cue.Key=21000+R.Slot;Cue.Tag=FString::Printf(TEXT("slot%d/增益"),R.Slot);Cue.Pan=R.Pan;
        Cue.MoveAnchor(R.Hit/24.);Out.Add(Cue);
    }
    return true;
}
