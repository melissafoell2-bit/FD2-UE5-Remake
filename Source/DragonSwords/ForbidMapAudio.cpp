#include "DragonSfx.h"
#include "ForbidMapTimeline.h"
bool DragonForbidMapCues(const FDragonForbidMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    if(T.Recipients.IsEmpty()){Error=TEXT("封咒音效缺少完整原版回執");return false;}
    const TArray<FString> Labels={TEXT("Char_Bandit_02_10"),TEXT("Char_Bandit_01_11"),TEXT("Char_Bandit_02_08"),TEXT("Char_Bandit_03_09")};
    if(T.Spell==26)
    {
        int32 UnitCues=0;
        for(auto Cue:Source)
        {
            TArray<FString> Parts;Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
            if(Parts.Num()==3&&Labels.Contains(Parts[1])){++UnitCues;continue;}
            if(Cue.Tag==TEXT("施毒/施法"))Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;
            Out.Add(Cue);
        }
        if(UnitCues!=6||Out.Num()!=3){Error=TEXT("施毒原生聲音模板不完整");return false;}
        for(const auto& R:T.Recipients)
        {
            const int32 Index=2*((R.Ordinal/2)%2)+(R.bMiss?1:0);int32 Count=0;
            for(auto Cue:Source)
            {
                TArray<FString> Parts;Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
                if(Parts.Num()!=3||Parts[1]!=Labels[Index])continue;
                if(R.bMiss?Parts[2]!=TEXT("不中"):(Parts[2]!=TEXT("毒爆")&&Parts[2]!=TEXT("泡")))continue;
                Cue.MoveAnchor(Cue.Anchor+(R.Hit-(52+3*Index))/24.);Cue.Pan=R.Pan;
                Cue.Key=26000+R.Slot*4+(Parts[2]==TEXT("泡")?1:0);
                Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,*Parts[2]);Out.Add(Cue);++Count;
            }
            if(Count!=(R.bMiss?1:2)){Error=TEXT("施毒逐人命中或MISS聲音缺失");return false;}
        }
        return true;
    }
    const bool Para=T.Spell==27;
    const FString CastTag=Para?TEXT("麻痹/施法"):TEXT("封咒/施法");
    const FString FlyTag=Para?TEXT("金丝"):TEXT("魂升"),HitTag=Para?TEXT("僵住"):TEXT("封住");
    int32 UnitCues=0;
    for(auto Cue:Source)
    {
        TArray<FString> Parts;Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
        if(Parts.Num()==3&&Labels.Contains(Parts[1])){++UnitCues;continue;}
        if(Cue.Tag==CastTag)Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;Out.Add(Cue);
    }
    if(UnitCues!=8||Out.Num()!=2){Error=TEXT("封咒原生音效模板不完整");return false;}
    for(const auto& R:T.Recipients)
    {
        // Four source voices retain sample/pitch variation. Outcome templates
        // alternate within their accepted hit or MISS family, never by RNG.
        const int32 RiseIndex=R.Ordinal%4,ResultIndex=2*((R.Ordinal/2)%2)+(R.bMiss?1:0);
        int32 Count=0;
        for(auto Cue:Source)
        {
            TArray<FString> Parts;Cue.Tag.ParseIntoArray(Parts,TEXT("/"));if(Parts.Num()!=3)continue;
            const bool Rise=Parts[1]==Labels[RiseIndex]&&Parts[2]==FlyTag;
            const bool Result=Parts[1]==Labels[ResultIndex]&&Parts[2]==(R.bMiss?FString(TEXT("不中")):HitTag);
            if(!Rise&&!Result)continue;
            const double Offset=(R.Hit-((Para?60:62)+3*(Rise?RiseIndex:ResultIndex)))/24.;
            Cue.MoveAnchor(Cue.Anchor+Offset);Cue.Pan=R.Pan;Cue.Key=(Para?27000:24000)+R.Slot*4+(Rise?0:1);
            Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,*Parts[2]);Out.Add(Cue);++Count;
        }
        if(Count!=2){Error=TEXT("封咒逐人命中或MISS聲音缺失");return false;}
    }
    return true;
}
