#include "RewindMapTimeline.h"
#include "DragonSfx.h"

bool FDragonRewindMapTimeline::Build(TArray<FDragonRewindMoment> Input,FVector Center)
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
        if(A.bMiss!=B.bMiss)return !A.bMiss;
        return FVector::DistSquared(A.Position,Center)<FVector::DistSquared(B.Position,Center);
    });
    for(int32 I=0;I<Input.Num();++I)
    {
        auto& R=Input[I];R.Ordinal=I;R.Show=38+3*I;R.Hit=94+6*I;R.End=R.Hit+(R.bMiss?6:1);R.Hoops=0;
        for(double T=R.Show+6;T+12<=R.Hit;T+=13)++R.Hoops;
    }
    Recipients=MoveTemp(Input);return true;
}
const FDragonRewindMoment* FDragonRewindMapTimeline::Find(int32 Slot)const
{return Recipients.FindByPredicate([&](const auto& R){return R.Slot==Slot;});}
double FDragonRewindMapTimeline::StoneProgress(double Frame,double Hit)
{const double T=FMath::Clamp((Frame-Hit-1)/14.,0.,1.);return T*T*(3-2*T);}

bool DragonRewindMapCues(const FDragonRewindMapTimeline& Timeline,const TArray<FDragonSfxCue>& Source,float CasterPan,TArray<FDragonSfxCue>& Output,FString& Error)
{
    if(Timeline.Recipients.IsEmpty()){Error=TEXT("行動術音效缺少原版回執時序");return false;}
    const FString Labels[]={TEXT("Char_Yuni"),TEXT("Char_Gaia"),TEXT("Char_Saul"),TEXT("Char_Hano")};
    TMap<FString,TArray<FDragonSfxCue>> Templates;TArray<FDragonSfxCue> Miss;
    for(auto Cue:Source)
    {
        if(Cue.Tag.StartsWith(TEXT("Char_")))
        {
            FString Label,Role;Cue.Tag.Split(TEXT("/"),&Label,&Role);
            if(Label==TEXT("Char_Ares"))Miss.Add(Cue);else Templates.FindOrAdd(Label).Add(Cue);
        }
        else {if(Cue.Tag.StartsWith(TEXT("施法/")))Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;Output.Add(Cue);}
    }
    if(Miss.Num()!=1||Templates.Num()!=4){Error=TEXT("行動術成功或 MISS 音效模板不完整");return false;}
    for(const auto& L:Labels)if(Templates.FindRef(L).Num()!=3){Error=TEXT("行動術目標三層音效缺失");return false;}
    for(const auto& R:Timeline.Recipients)
    {
        const int32 I=FMath::Min(R.Ordinal,3);const auto& Group=R.bMiss?Miss:Templates[Labels[I]];
        const double NativeHit=R.bMiss?118:94+6*I;
        for(int32 J=0;J<Group.Num();++J)
        {
            auto Cue=Group[J];FString Label,Role;Cue.Tag.Split(TEXT("/"),&Label,&Role);
            Cue.MoveAnchor(Cue.Anchor+(R.Hit-NativeHit)/24.);Cue.Key=25000+R.Slot*4+J;
            Cue.Tag=FString::Printf(TEXT("slot%d/"),R.Slot)+Role;Cue.Pan=R.Pan;Output.Add(Cue);
        }
    }
    return true;
}
