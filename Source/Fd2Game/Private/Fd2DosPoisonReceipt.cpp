#include "Fd2DosPoisonReceipt.h"
#include "Dom/JsonObject.h"
#include <algorithm>
bool FFd2DosPoisonReceipt::Capture(const fd2::GameState& Before,const fd2::GameState& After,FString& Error)
{
    if(Active()){Error=TEXT("前次回合毒傷呈現尚未確認");return false;}
    if(Before.sourcePhaseStage!=fd2::SourcePhaseStage::TurnEvents||After.sourcePhaseStage!=fd2::SourcePhaseStage::Gate||
        Before.phase!=After.phase||Before.turn!=After.turn||Before.chapter!=After.chapter||After.events.size()<Before.events.size())
    {Error=TEXT("回合毒傷沒有原版提交邊界");return false;}
    TArray<FFd2PoisonTargetReceipt> Rows;TSet<int32> Slots;
    // Only the append made by this exact ApplySourcePhasePoison call belongs
    // to this receipt. Old events are neither replayed nor removed here.
    for(size_t I=Before.events.size();I<After.events.size();++I)
    {
        const auto& E=After.events[I];if(E.kind!=fd2::EventKind::PoisonTick)continue;
        const auto A=std::find_if(Before.units.begin(),Before.units.end(),[&](const auto& U){return U.slot==E.target;});
        const auto B=std::find_if(After.units.begin(),After.units.end(),[&](const auto& U){return U.slot==E.target;});
        if(A==Before.units.end()||B==After.units.end()||!A->Alive()||A->camp!=Before.phase||!A->status[3]||E.value<0||Slots.Contains(E.target.value))
        {Error=TEXT("回合毒傷事件缺少唯一原版受術快照");return false;}
        Slots.Add(E.target.value);Rows.Add({*A,B->hp,E.value,B->Alive()});
    }
    Targets=MoveTemp(Rows);bConsumed=Targets.IsEmpty();
    if(!Targets.IsEmpty())++Serial;
    Turn=After.turn;Camp=static_cast<int32>(After.phase);Chapter=After.chapter.value;RngBefore=Before.rng;RngAfter=After.rng;return true;
}
bool FFd2DosPoisonReceipt::Acknowledge(uint64 Id,FString& Error)
{
    if(!Id||Id!=Serial){Error=TEXT("回合毒傷確認序號不符");return false;}
    bConsumed=true;return true;
}
TSharedRef<FJsonObject> FFd2DosPoisonReceipt::Diagnostics()const
{
    auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("serial"),Serial);O->SetBoolField(TEXT("active"),Active());O->SetBoolField(TEXT("consumed"),bConsumed);
    O->SetNumberField(TEXT("turn"),Turn);O->SetNumberField(TEXT("camp"),Camp);O->SetNumberField(TEXT("chapter"),Chapter);
    O->SetNumberField(TEXT("rng_before"),RngBefore);O->SetNumberField(TEXT("rng_after"),RngAfter);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for(const auto& R:Targets)
    {
        const auto& U=R.Before;auto T=MakeShared<FJsonObject>(),Unit=MakeShared<FJsonObject>(),Cell=MakeShared<FJsonObject>();
        Cell->SetNumberField(TEXT("x"),U.cell.x);Cell->SetNumberField(TEXT("y"),U.cell.y);
        Unit->SetNumberField(TEXT("slot"),U.slot.value);Unit->SetNumberField(TEXT("form"),U.form.value);Unit->SetNumberField(TEXT("camp"),static_cast<int32>(U.camp));
        Unit->SetObjectField(TEXT("cell"),Cell);Unit->SetBoolField(TEXT("acted"),U.acted);Unit->SetBoolField(TEXT("alive"),U.Alive());Unit->SetNumberField(TEXT("facing"),U.facing);
        Unit->SetNumberField(TEXT("hp"),U.hp);Unit->SetNumberField(TEXT("max_hp"),U.maxHp);Unit->SetNumberField(TEXT("mp"),U.mp);
        TArray<TSharedPtr<FJsonValue>> Status;for(auto N:U.status)Status.Add(MakeShared<FJsonValueNumber>(N));Unit->SetArrayField(TEXT("status"),Status);
        T->SetNumberField(TEXT("slot"),U.slot.value);T->SetObjectField(TEXT("before_unit"),Unit);T->SetNumberField(TEXT("hp_before"),U.hp);T->SetNumberField(TEXT("hp_after"),R.HpAfter);
        T->SetStringField(TEXT("hp_before_exact"),FString::Printf(TEXT("%lld"),static_cast<long long>(U.hp)));
        T->SetStringField(TEXT("hp_after_exact"),FString::Printf(TEXT("%lld"),static_cast<long long>(R.HpAfter)));
        T->SetNumberField(TEXT("display_amount"),R.DisplayAmount);T->SetStringField(TEXT("display_amount_exact"),FString::Printf(TEXT("%lld"),static_cast<long long>(R.DisplayAmount)));
        T->SetBoolField(TEXT("alive_after"),R.AliveAfter);T->SetBoolField(TEXT("miss"),false);T->SetNumberField(TEXT("number_kind"),1);
        Rows.Add(MakeShared<FJsonValueObject>(T));
    }
    O->SetArrayField(TEXT("targets"),Rows);return O;
}
