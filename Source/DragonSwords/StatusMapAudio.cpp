#include "DragonSfx.h"
#include "StatusMapTimeline.h"
bool DragonStatusMapCues(const FDragonStatusMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    if((T.Spell!=20&&T.Spell!=21)||T.Recipients.IsEmpty()){Error=TEXT("解除狀態音效缺少完整原版回執");return false;}
    const TArray<FString> Labels={TEXT("Char_Yuni"),TEXT("Char_Gaia"),TEXT("Char_Hano"),TEXT("Char_Ares"),TEXT("Char_Saul")};
    int32 PerUnit=0;
    for(auto Cue:Source)
    {
        FString Label,Role;Cue.Tag.Split(TEXT("/"),&Label,&Role);if(Labels.Contains(Label)){++PerUnit;continue;}
        if(Cue.Tag.StartsWith(TEXT("施法/")))Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;Out.Add(Cue);
    }
    if(PerUnit!=10){Error=TEXT("解除狀態原生逐人音效模板不完整");return false;}
    for(const auto& R:T.Recipients)if(!R.bMiss)
    {
        const int32 Index=R.Ordinal%Labels.Num();const double SourceArrival=46+Index*(T.Spell==20?1:2);int32 Count=0;
        for(auto Cue:Source)if(Cue.Tag.StartsWith(Labels[Index]+TEXT("/")))
        {
            FString Label,Role;Cue.Tag.Split(TEXT("/"),&Label,&Role);Cue.Key=22000+R.Slot*4+Count++;Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,*Role);Cue.Pan=R.Pan;
            Cue.MoveAnchor(Cue.Anchor+(R.Arrival-SourceArrival)/24.);Out.Add(Cue);
        }
        if(Count!=2){Error=TEXT("解除狀態逐人音效缺失");return false;}
    }
    return true;
}
