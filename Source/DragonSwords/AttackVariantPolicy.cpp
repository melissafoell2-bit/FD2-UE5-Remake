#include "AttackVariantPolicy.h"
#include "Dom/JsonObject.h"

bool FDragonAttackVariantPolicy::Validate(const TSharedPtr<FJsonObject>& Art,FString& Error)
{
    if(!Art){Error=TEXT("普攻動作配置缺失");return false;}
    const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
    if(!Art->TryGetArrayField(TEXT("attack_variants"),Variants))return true;
    if(Variants->Num()!=2){Error=TEXT("雙普攻必須完整配置 A、B 兩套");return false;}
    TSet<FString> Ids,Clips;
    for(const auto& Value:*Variants)
    {
        auto V=Value->AsObject();FString Id,Clip,Audio,Vfx;double Probability=0;
        const TSharedPtr<FJsonObject>* Profile=nullptr;
        if(!V||!V->TryGetStringField(TEXT("id"),Id)||!V->TryGetStringField(TEXT("clip"),Clip)||
            !V->TryGetStringField(TEXT("audio_key"),Audio)||Audio.IsEmpty()||
            !V->TryGetStringField(TEXT("vfx_key"),Vfx)||Vfx.IsEmpty()||
            !V->TryGetNumberField(TEXT("probability"),Probability)||!FMath::IsNearlyEqual(Probability,.5,1.e-9)||
            !V->TryGetObjectField(TEXT("profile"),Profile)||!Art->GetObjectField(TEXT("clips"))->HasField(Clip)||
            Ids.Contains(Id)||Clips.Contains(Clip))
        {Error=TEXT("雙普攻必須各 50%，且動作、時鐘、特效與聲音綁定完整");return false;}
        Ids.Add(Id);Clips.Add(Clip);
        const TSharedPtr<FJsonObject>* Effect=nullptr,*Effects=nullptr;
        if(Vfx==TEXT("default"))
        {if(!Art->TryGetObjectField(TEXT("vfx"),Effect)){Error=TEXT("雙普攻 A 特效未綁定");return false;}}
        else if(!Art->TryGetObjectField(TEXT("variant_vfx"),Effects)||!(*Effects)->TryGetObjectField(Vfx,Effect))
        {Error=TEXT("雙普攻 B 特效未綁定");return false;}
        const TArray<TSharedPtr<FJsonValue>>* BodyClock=nullptr;
        if((*Profile)->TryGetArrayField(TEXT("attack_body_clock"),BodyClock))
        {
            double Previous=-1;
            for(const auto& Point:*BodyClock)
            {
                const auto& P=Point->AsArray();if(P.Num()!=2||P[0]->AsNumber()<=Previous||!FMath::IsFinite(P[1]->AsNumber()))
                {Error=TEXT("普攻身體時鐘鍵必須有限且嚴格遞增");return false;}Previous=P[0]->AsNumber();
            }
        }
    }
    return true;
}
bool FDragonAttackVariantPolicy::Select(int32 Form,const TSharedPtr<FJsonObject>& Art,FDragonAttackChoice& Choice,FString& Error)
{
    if(!Validate(Art,Error))return false;
    bool ReactionOnly=false;Art->TryGetBoolField(TEXT("reaction_only"),ReactionOnly);
    if(ReactionOnly){Error=TEXT("非戰鬥村民僅有待機與受擊動作，不能呈現主動攻擊");return false;}
    Choice=FDragonAttackChoice();Choice.AudioKey=FString::Printf(TEXT("%03d"),Form);Choice.Profile=Art;
    const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
    if(!Art->TryGetArrayField(TEXT("attack_variants"),Variants))return true;
    // Independent Bernoulli draws: consecutive A or consecutive B are valid.
    // Single-attack characters above do not consume this stream.
    const int32 Index=Random.GetFraction()<.5f?0:1;++Draws;
    const auto V=(*Variants)[Index]->AsObject();Choice.Id=V->GetStringField(TEXT("id"));
    Choice.Clip=V->GetStringField(TEXT("clip"));Choice.VfxKey=V->GetStringField(TEXT("vfx_key"));Choice.AudioKey=V->GetStringField(TEXT("audio_key"));
    Choice.Profile=MakeShared<FJsonObject>();Choice.Profile->Values=Art->Values;
    for(const auto& Pair:V->GetObjectField(TEXT("profile"))->Values)Choice.Profile->SetField(Pair.Key,Pair.Value);
    if(Choice.VfxKey!=TEXT("default"))Choice.Profile->SetObjectField(TEXT("vfx"),Art->GetObjectField(TEXT("variant_vfx"))->GetObjectField(Choice.VfxKey));
    return true;
}
