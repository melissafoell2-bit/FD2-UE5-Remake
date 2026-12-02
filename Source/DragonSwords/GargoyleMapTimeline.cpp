#include "GargoyleMapTimeline.h"
#include "DragonSfx.h"

bool FDragonGargoyleMapTimeline::Build(TArray<FDragonForbidMoment> Pass0Rows,TArray<FDragonForbidMoment> Pass1Rows,TArray<FDragonForbidMoment> Pass2Rows,
    FVector Center)
{
    if(Pass0Rows.IsEmpty()||Pass0Rows.Num()!=Pass1Rows.Num()||Pass0Rows.Num()!=Pass2Rows.Num())
        return false;

    for(int32 I=0;I<Pass0Rows.Num();++I)
    {
        const auto& A=Pass0Rows[I];
        const auto& B=Pass1Rows[I];
        const auto& C=Pass2Rows[I];
        if(A.Slot<0||A.Slot!=B.Slot||A.Slot!=C.Slot||A.Tile!=B.Tile||A.Tile!=C.Tile)
            return false;
        if(FMath::Abs(A.Tile.X)+FMath::Abs(A.Tile.Y)>2)
            return false;
    }

    if(!Passes[0].Build(MoveTemp(Pass0Rows),Center,26))return false;
    if(!Passes[1].Build(MoveTemp(Pass1Rows),Center,22))return false;
    if(!Passes[2].Build(MoveTemp(Pass2Rows),Center,27))return false;

    PassStartLocal[0]=0.;
    PassEndLocal[0]=FMath::Max(150.,Passes[0].Frames);

    PassStartLocal[1]=TrimPass1;
    PassEndLocal[1]=FMath::Max(156.,Passes[1].Frames);

    PassStartLocal[2]=TrimPass2;
    PassEndLocal[2]=FMath::Max(156.,Passes[2].Frames);

    PassStartGlobal[0]=0.;
    PassEndGlobal[0]=PassEndLocal[0]-PassStartLocal[0];

    PassStartGlobal[1]=PassEndGlobal[0];
    PassEndGlobal[1]=PassStartGlobal[1]+(PassEndLocal[1]-PassStartLocal[1]);

    PassStartGlobal[2]=PassEndGlobal[1];
    PassEndGlobal[2]=PassStartGlobal[2]+(PassEndLocal[2]-PassStartLocal[2]);

    TotalFrames=PassEndGlobal[2];
    return FMath::IsFinite(TotalFrames)&&TotalFrames>PassStartGlobal[2];
}

int32 FDragonGargoyleMapTimeline::ResolveActivePass(double GlobalFrame,double& OutLocalRuntimeFrame)const
{
    const double F=FMath::Clamp(GlobalFrame,0.,TotalFrames);
    if(F<PassEndGlobal[0])
    {
        OutLocalRuntimeFrame=PassStartLocal[0]+(F-PassStartGlobal[0]);
        return 0;
    }
    if(F<PassEndGlobal[1])
    {
        OutLocalRuntimeFrame=PassStartLocal[1]+(F-PassStartGlobal[1]);
        return 1;
    }
    OutLocalRuntimeFrame=PassStartLocal[2]+(F-PassStartGlobal[2]);
    return 2;
}

void FDragonGargoyleMapTimeline::ComputePadWindow(int32 ManhattanDist,double& OutOnFrame,double& OutOffFrame)
{
    const int32 D=FMath::Max(0,ManhattanDist);
    OutOnFrame=double(RangeOn+2*D);
    OutOffFrame=double(PadOffBase+2*D);
}

bool DragonGargoyleMapCues(const FDragonGargoyleMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    if(T.Passes[0].Spell!=26||T.Passes[1].Spell!=22||T.Passes[2].Spell!=27||T.Passes[0].Recipients.IsEmpty())
    {
        Error=TEXT("暗邪鬼地圖音效缺少完整三段原版異常回執時序");
        return false;
    }

    const TArray<FString> Labels={
        TEXT("Char_Bandit_02_10"),
        TEXT("Char_Bandit_01_11"),
        TEXT("Char_Bandit_02_08"),
        TEXT("Char_Bandit_03_09")
    };

    int32 CommonCount=0,UnitCueCount=0;
    for(auto Cue:Source)
    {
        TArray<FString> Parts;
        Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
        if(Parts.Num()==3&&Labels.Contains(Parts[1]))
        {
            ++UnitCueCount;
            continue;
        }

        const double AuthoredFrame=Cue.Anchor*24.;
        if(Cue.Tag.StartsWith(TEXT("施毒/")))
        {
            if(Cue.Tag==TEXT("施毒/施法"))
                Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;
            Cue.MoveAnchor((T.PassStartGlobal[0]+AuthoredFrame)/24.);
            Out.Add(Cue);
            ++CommonCount;
        }
        else if(Cue.Tag==TEXT("封咒/魂阵"))
        {
            const double AuthoredLocal=FDragonGargoyleMapTimeline::TrimPass1+(AuthoredFrame-150.);
            Cue.MoveAnchor((T.PassStartGlobal[1]+(AuthoredLocal-T.PassStartLocal[1]))/24.);
            Out.Add(Cue);
            ++CommonCount;
        }
        else if(Cue.Tag==TEXT("麻痹/汇合"))
        {
            const double AuthoredLocal=FDragonGargoyleMapTimeline::TrimPass2+(AuthoredFrame-284.);
            Cue.MoveAnchor((T.PassStartGlobal[2]+(AuthoredLocal-T.PassStartLocal[2]))/24.);
            Out.Add(Cue);
            ++CommonCount;
        }
        else
        {
            Error=FString::Printf(TEXT("暗邪鬼地圖公共音效階段未識別：%s"),*Cue.Tag);
            return false;
        }
    }

    if(CommonCount!=5||UnitCueCount!=23)
    {
        Error=TEXT("暗邪鬼35m原生聲音模板數量不符");
        return false;
    }

    // Pass 0 (Spell 26 施毒): Hit emits 毒爆 + 泡, Miss emits 不中.
    for(const auto& R:T.Passes[0].Recipients)
    {
        const int32 HitSlot=R.Ordinal%4;
        const int32 TemplateIdx=R.bMiss?2:((HitSlot==2)?0:HitSlot);
        const double BaseGlobalHit=52.+3.*double(TemplateIdx);
        const double DesiredGlobalHit=T.PassStartGlobal[0]+(R.Hit-T.PassStartLocal[0]);
        int32 Count=0;
        for(auto Cue:Source)
        {
            TArray<FString> Parts;
            Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
            if(Parts.Num()!=3||Parts[0]!=TEXT("施毒")||Parts[1]!=Labels[TemplateIdx])continue;
            if(R.bMiss?(Parts[2]!=TEXT("不中")):(Parts[2]!=TEXT("毒爆")&&Parts[2]!=TEXT("泡")))continue;
            Cue.MoveAnchor(Cue.Anchor+(DesiredGlobalHit-BaseGlobalHit)/24.);
            Cue.Pan=R.Pan;
            Cue.Key=35000+R.Slot*4+(Parts[2]==TEXT("泡")?1:0);
            Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,*Parts[2]);
            Out.Add(Cue);
            ++Count;
        }
        if(Count!=(R.bMiss?1:2))
        {
            Error=TEXT("暗邪鬼首段施毒逐人命中或MISS聲音缺失");
            return false;
        }
    }

    // Pass 1 (Spell 22 封咒): Every target emits 魂升 + (封住 or 不中).
    for(const auto& R:T.Passes[1].Recipients)
    {
        const int32 RiseIdx=R.Ordinal%4;
        const int32 ResultIdx=2*((R.Ordinal/2)%2)+(R.bMiss?1:0);
        int32 Count=0;
        for(auto Cue:Source)
        {
            TArray<FString> Parts;
            Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
            if(Parts.Num()!=3||Parts[0]!=TEXT("封咒"))continue;
            const bool bRise=(Parts[1]==Labels[RiseIdx]&&Parts[2]==TEXT("魂升"));
            const bool bResult=(Parts[1]==Labels[ResultIdx]&&Parts[2]==(R.bMiss?TEXT("不中"):TEXT("封住")));
            if(!bRise&&!bResult)continue;
            const double DesiredGlobal=bRise
                ?(T.PassStartGlobal[1]+(R.Rise-T.PassStartLocal[1]))
                :(T.PassStartGlobal[1]+(R.Hit-T.PassStartLocal[1]));
            const double BaseGlobal=bRise?(160.+3.*double(RiseIdx)):(190.+3.*double(ResultIdx));
            Cue.MoveAnchor(Cue.Anchor+(DesiredGlobal-BaseGlobal)/24.);
            Cue.Pan=R.Pan;
            Cue.Key=35200+R.Slot*4+(bRise?0:1);
            Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,*Parts[2]);
            Out.Add(Cue);
            ++Count;
        }
        if(Count!=2)
        {
            Error=TEXT("暗邪鬼次段封咒逐人命中或MISS聲音缺失");
            return false;
        }
    }

    // Pass 2 (Spell 27 麻痹): Every target emits 金丝 + (僵住 or 不中).
    for(const auto& R:T.Passes[2].Recipients)
    {
        const int32 RiseIdx=R.Ordinal%4;
        const int32 ResultIdx=R.bMiss?0:((R.Ordinal%4==0)?1:(R.Ordinal%4));
        int32 Count=0;
        for(auto Cue:Source)
        {
            TArray<FString> Parts;
            Cue.Tag.ParseIntoArray(Parts,TEXT("/"));
            if(Parts.Num()!=3||Parts[0]!=TEXT("麻痹"))continue;
            const bool bRise=(Parts[1]==Labels[RiseIdx]&&Parts[2]==TEXT("金丝"));
            const bool bResult=(Parts[1]==Labels[ResultIdx]&&Parts[2]==(R.bMiss?TEXT("不中"):TEXT("僵住")));
            if(!bRise&&!bResult)continue;
            const double DesiredGlobal=bRise
                ?(T.PassStartGlobal[2]+(R.Rise-T.PassStartLocal[2]))
                :(T.PassStartGlobal[2]+(R.Hit-T.PassStartLocal[2]));
            const double BaseGlobal=bRise?(295.+3.*double(RiseIdx)):(311.+3.*double(ResultIdx));
            Cue.MoveAnchor(Cue.Anchor+(DesiredGlobal-BaseGlobal)/24.);
            Cue.Pan=R.Pan;
            Cue.Key=35400+R.Slot*4+(bRise?0:1);
            Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,*Parts[2]);
            Out.Add(Cue);
            ++Count;
        }
        if(Count!=2)
        {
            Error=TEXT("暗邪鬼末段麻痹逐人命中或MISS聲音缺失");
            return false;
        }
    }

    return true;
}
