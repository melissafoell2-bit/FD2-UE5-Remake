#include "OdinMapTimeline.h"
#include "DragonSfx.h"

bool FDragonOdinMapTimeline::Build(TArray<FDragonBuffMoment> Pass0Rows,TArray<FDragonBuffMoment> Pass1Rows,TArray<FDragonBuffMoment> Pass2Rows,
    FVector Center,FQuat Basis)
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
        if(FMath::Abs(A.Tile.X)+FMath::Abs(A.Tile.Y)>3)
            return false;
    }

    if(!Passes[0].Build(17,MoveTemp(Pass0Rows),Center,Basis))return false;
    if(!Passes[1].Build(18,MoveTemp(Pass1Rows),Center,Basis))return false;
    if(!Passes[2].Build(19,MoveTemp(Pass2Rows),Center,Basis))return false;

    PassStartLocal[0]=0.;
    PassEndLocal[0]=FMath::Max(180.,Passes[0].Frames);

    PassStartLocal[1]=TrimStart;
    PassEndLocal[1]=Passes[1].Frames+13.;

    PassStartLocal[2]=TrimStart;
    PassEndLocal[2]=FMath::Max(150.,Passes[2].Frames);

    PassStartGlobal[0]=0.;
    PassEndGlobal[0]=PassEndLocal[0]-PassStartLocal[0];

    PassStartGlobal[1]=PassEndGlobal[0];
    PassEndGlobal[1]=PassStartGlobal[1]+(PassEndLocal[1]-PassStartLocal[1]);

    PassStartGlobal[2]=PassEndGlobal[1];
    PassEndGlobal[2]=PassStartGlobal[2]+(PassEndLocal[2]-PassStartLocal[2]);

    TotalFrames=PassEndGlobal[2];
    return FMath::IsFinite(TotalFrames)&&TotalFrames>PassStartGlobal[2];
}

int32 FDragonOdinMapTimeline::ResolveActivePass(double GlobalFrame,double& OutLocalRuntimeFrame)const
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

void FDragonOdinMapTimeline::ComputePadWindow(int32 ManhattanDist,double& OutOnFrame,double& OutOffFrame)
{
    const int32 D=FMath::Max(0,ManhattanDist);
    OutOnFrame=double(RangeOn+FMath::RoundToInt(1.2*double(D)));
    OutOffFrame=double(PadOffBase+2*D);
}

bool DragonOdinMapCues(const FDragonOdinMapTimeline& T,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Out,FString& Error)
{
    if(T.Passes[0].Spell!=17||T.Passes[1].Spell!=18||T.Passes[2].Spell!=19||T.Passes[0].Recipients.IsEmpty())
    {
        Error=TEXT("破壞神地圖音效缺少完整三段原版增益回執時序");
        return false;
    }

    TArray<FDragonSfxCue> Templates[3];
    for(auto Cue:Source)
    {
        const int32 PassIdx=Cue.Tag.StartsWith(TEXT("攻击/"))?0:Cue.Tag.StartsWith(TEXT("防御/"))?1:Cue.Tag.StartsWith(TEXT("速度/"))?2:-1;
        if(PassIdx<0)
        {
            Error=FString::Printf(TEXT("破壞神地圖音效階段未識別：%s"),*Cue.Tag);
            return false;
        }
        if(Cue.Tag.Contains(TEXT("/Char_")))
        {
            Templates[PassIdx].Add(Cue);
            continue;
        }

        const double AuthoredFrame=Cue.Anchor*24.;
        double TargetGlobalFrame=AuthoredFrame;
        if(PassIdx==0)
        {
            if(Cue.Tag.EndsWith(TEXT("/施法")))
                Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;
            if(Cue.Tag.EndsWith(TEXT("/余韵")))
                TargetGlobalFrame=T.PassStartGlobal[0]+T.Passes[0].Swell;
            else
                TargetGlobalFrame=T.PassStartGlobal[0]+AuthoredFrame;
        }
        else if(PassIdx==1)
        {
            const double AuthoredLocal=T.PassStartLocal[1]+(AuthoredFrame-180.);
            TargetGlobalFrame=T.PassStartGlobal[1]+(T.Passes[1].RuntimeFrame(AuthoredLocal)-T.PassStartLocal[1]);
        }
        else
        {
            const double AuthoredLocal=T.PassStartLocal[2]+(AuthoredFrame-341.);
            TargetGlobalFrame=T.PassStartGlobal[2]+(T.Passes[2].RuntimeFrame(AuthoredLocal)-T.PassStartLocal[2]);
        }
        Cue.MoveAnchor(TargetGlobalFrame/24.);
        Out.Add(Cue);
    }

    for(int32 P=0;P<3;++P)
    {
        if(Templates[P].IsEmpty())
        {
            Error=FString::Printf(TEXT("破壞神第%d段逐人原生音效模板缺失"),P+1);
            return false;
        }
        Templates[P].StableSort([](const auto& A,const auto& B){return A.Anchor<B.Anchor;});
        TArray<FDragonBuffMoment> Ordered=T.Passes[P].Recipients;
        Ordered.StableSort([](const auto& A,const auto& B){return A.Hit<B.Hit;});
        const TCHAR* PassLabel=(P==0)?TEXT("攻击"):(P==1)?TEXT("防御"):TEXT("速度");
        for(int32 I=0;I<Ordered.Num();++I)
        {
            const auto& R=Ordered[I];
            if(R.bMiss)continue;
            auto Cue=Templates[P][I%Templates[P].Num()];
            Cue.Key=34000+P*100+R.Slot;
            Cue.Tag=FString::Printf(TEXT("slot%d/%s"),R.Slot,PassLabel);
            Cue.Pan=R.Pan;
            Cue.MoveAnchor((T.PassStartGlobal[P]+(R.Hit-T.PassStartLocal[P]))/24.);
            Out.Add(Cue);
        }
    }
    return true;
}
