#include "DragonSfx.h"
#include "HealingMapTimeline.h"

bool DragonHealingMapCues(const FDragonHealingMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error)
{
    if(Timeline.Recipients.IsEmpty()||(Timeline.Spell!=15&&Timeline.Spell!=16))
    {Error=TEXT("地圖治療音效缺少有效時序");return false;}
    TArray<FDragonSfxCue> Templates;
    for(auto Cue:Source)
    {
        if(Cue.Tag.EndsWith(TEXT("/回血"))){Templates.Add(Cue);continue;}
        if(Cue.Tag.StartsWith(TEXT("施法/")))Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;
        const double Cut=Cue.Cut,Gate=Cue.Gate;
        Cue.MoveAnchor(Timeline.RuntimeFrame(Cue.Anchor*24)/24);
        // The long bell fades with the common column, not a demonstration's
        // fixed end frame. Envelope lengths and source playback rate stay intact.
        if(Cue.bHasCut)Cue.Cut=Timeline.RuntimeFrame(Cut*24)/24;
        if(Cue.bHasGate)Cue.Gate=Timeline.RuntimeFrame(Gate*24)/24;
        Output.Add(Cue);
    }
    if(Templates.IsEmpty()){Error=TEXT("地圖治療音效模板缺失");return false;}
    Templates.StableSort([](const auto& A,const auto& B){return A.Anchor<B.Anchor;});
    for(int32 I=0;I<Timeline.Recipients.Num();++I)
    {
        const auto& R=Timeline.Recipients[I];auto Cue=Templates[I%Templates.Num()];
        Cue.Key=19000+R.Slot;Cue.Tag=FString::Printf(TEXT("slot%d/回血"),R.Slot);Cue.MoveAnchor(R.Heal/24.);Output.Add(Cue);
    }
    return true;
}
