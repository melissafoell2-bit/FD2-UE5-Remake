#if WITH_DEV_AUTOMATION_TESTS
#include "CastPresentation.h"
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonCastPresentationTest,"DragonSwords.Presentation.AreaSpellReceipts",EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonCastPresentationTest::RunTest(const FString&)
{
    TArray<FDragonCastTarget> Targets={{4,70,300,300,false},{8,10,180,180,true},{2,99,999,999,false},{9,10,200,200,true}};
    TestEqual(TEXT("Boss outranks a higher-level ordinary target"),FDragonCastPresentation::SelectPrimary(Targets),8);
    Targets[3].Level=11;TestEqual(TEXT("Highest-level boss wins among bosses"),FDragonCastPresentation::SelectPrimary(Targets),9);
    Targets[1].bBoss=Targets[3].bBoss=false;TestEqual(TEXT("No boss selects highest level"),FDragonCastPresentation::SelectPrimary(Targets),2);
    Targets[0].Level=99;TestEqual(TEXT("Equal-level ordinary targets preserve original order"),FDragonCastPresentation::SelectPrimary(Targets),4);
    Targets[1].bBoss=true;FDragonCastPresentation Receipt;FString Error;
    TestTrue(TEXT("Snapshot the complete original target list once"),Receipt.Begin(42,3,Targets,true));
    TestTrue(TEXT("Area cast retains its required map stage"),Receipt.RequiresMap());
    TestFalse(TEXT("Map stage cannot run before source settlement"),Receipt.NeedsMapPlayback());
    TestFalse(TEXT("Duplicate command cannot reset the receipt"),Receipt.Begin(42,3,Targets));
    TestFalse(TEXT("A new action cannot discard unshown map results"),Receipt.Begin(43,4,Targets));
    TArray<TSharedPtr<FJsonValue>> Rows;
    for(int32 I=0;I<Targets.Num();++I)
    {
        auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("target"),Targets[I].Slot);R->SetNumberField(TEXT("target_ordinal"),I);
        R->SetNumberField(TEXT("hp_before"),Targets[I].HpBefore);R->SetNumberField(TEXT("hp_after"),I==3?0:Targets[I].HpBefore-60);
        R->SetBoolField(TEXT("complete"),true);R->SetBoolField(TEXT("miss"),false);R->SetArrayField(TEXT("hits"),{});
        Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    Rows[3]->AsObject()->SetBoolField(TEXT("complete"),false);
    TestFalse(TEXT("Reject a partial original receipt"),Receipt.CommitSource(Rows,Error));
    TestFalse(TEXT("A rejected list does not become committed"),Receipt.SourceFinished());
    TestEqual(TEXT("A rejected list cannot partially update earlier targets"),Receipt.Results()[0].HpAfter,int64(300));
    TestEqual(TEXT("Waiting for original commits exposes no map results"),Receipt.ConsumeMapResults().Num(),0);
    Rows[3]->AsObject()->SetBoolField(TEXT("complete"),true);
    Swap(Rows[0],Rows[1]);TestFalse(TEXT("Presentation cannot reorder original targets"),Receipt.CommitSource(Rows,Error));Swap(Rows[0],Rows[1]);
    TestTrue(TEXT("Accept all original target receipts atomically"),Receipt.CommitSource(Rows,Error));
    TestTrue(TEXT("Identical repeated receipt is a no-op"),Receipt.CommitSource(Rows,Error));
    auto Different=MakeShared<FJsonObject>(*Rows[0]->AsObject());Different->SetNumberField(TEXT("hp_after"),239);
    auto Repeated=Rows;Repeated[0]=MakeShared<FJsonValueObject>(Different);
    TestFalse(TEXT("A second differing commit is rejected"),Receipt.CommitSource(Repeated,Error));
    TestEqual(TEXT("Rejected duplicate leaves the original total"),Receipt.Results()[0].HpAfter,int64(240));
    TestTrue(TEXT("Show one primary closeup"),Receipt.MarkCloseupShown());
    TestFalse(TEXT("A repeated animation notification cannot show it again"),Receipt.MarkCloseupShown());
    TestTrue(TEXT("Map stage is required after original settlement"),Receipt.NeedsMapPlayback());
    const auto Map=Receipt.ConsumeMapResults();TestEqual(TEXT("Map shows all four original targets, including the primary"),Map.Num(),4);
    for(int32 I=0;I<Map.Num();++I)
    {
        TestEqual(TEXT("Both views preserve original target order"),Map[I].Slot,Targets[I].Slot);
        TestEqual(TEXT("Map carries the already committed HP, without another hit"),Map[I].HpAfter,int64(Rows[I]->AsObject()->GetNumberField(TEXT("hp_after"))));
        TestTrue(TEXT("Map shares the original receipt instead of generating a new result"),Map[I].SourceReceipt==Rows[I]->AsObject());
    }
    TestFalse(TEXT("Completed map stage cannot be scheduled again"),Receipt.NeedsMapPlayback());
    TestEqual(TEXT("Map callback is idempotent"),Receipt.ConsumeMapResults().Num(),0);
    TestEqual(TEXT("Presentation leaves input HP unchanged"),Targets[1].HpAfter,int64(180));
    TestTrue(TEXT("Next cast gets an independent receipt"),Receipt.Begin(43,4,Targets));
    TestTrue(TEXT("Receipt consumption without a prior closeup preserves original commits"),Receipt.CommitSource(Rows,Error));
    TestEqual(TEXT("Without a closeup the same complete list is available"),Receipt.ConsumeMapResults().Num(),4);
    TestTrue(TEXT("Area shape requires map playback"),FDragonCastPresentation::HasAreaPresentation(1,false));
    TestTrue(TEXT("Piercing line skill requires map playback even with area zero"),FDragonCastPresentation::HasAreaPresentation(0,true));
    TestFalse(TEXT("Single-target spell does not invent a group map version"),FDragonCastPresentation::HasAreaPresentation(0,false));
    TArray<FDragonCastTarget> One={Targets[3]};
    auto OneResult=MakeShared<FJsonObject>(*Rows[3]->AsObject());OneResult->SetNumberField(TEXT("target_ordinal"),0);
    TArray<TSharedPtr<FJsonValue>> OneRow={MakeShared<FJsonValueObject>(OneResult)};
    TestTrue(TEXT("Area cast may have only one valid recipient"),Receipt.Begin(44,3,One,true));
    TestTrue(TEXT("Commit the sole primary's death once"),Receipt.CommitSource(OneRow,Error));
    TestTrue(TEXT("Show the sole primary closeup"),Receipt.MarkCloseupShown());
    TestTrue(TEXT("One valid target still requires the area map stage"),Receipt.NeedsMapPlayback());
    const auto OneMap=Receipt.ConsumeMapResults();TestEqual(TEXT("Dead sole primary is retained for map presentation"),OneMap.Num(),1);
    if(!OneMap.IsEmpty())TestEqual(TEXT("Map does not damage the primary again"),OneMap[0].HpAfter,int64(0));
    TestEqual(TEXT("Repeated one-target map callback is a no-op"),Receipt.ConsumeMapResults().Num(),0);
    Receipt.Reset();TestFalse(TEXT("Loading another campaign clears prior cast"),Receipt.IsActive());
    // Multi-pass summon group receipts (e.g. Spell 35 Gargoyle: 26 -> 22 -> 27 with chained HP).
    TArray<FDragonCastTarget> SummonTargets={{11,5,200,200,false},{16,12,18,18,true}};
    TestTrue(TEXT("Begin multi-pass summon receipt"),Receipt.Begin(45,35,SummonTargets,true));
    auto MakeGroup=[&](int32 SubSpell,int64 B0,int64 A0,bool M0,int64 B1,int64 A1,bool M1)
    {
        auto G=MakeShared<FJsonObject>();G->SetNumberField(TEXT("spell"),SubSpell);
        auto MakeRow=[](int32 Slot,int32 Ord,int64 Before,int64 After,bool Miss)
        {
            auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("target"),Slot);R->SetNumberField(TEXT("target_ordinal"),Ord);
            R->SetNumberField(TEXT("hp_before"),Before);R->SetNumberField(TEXT("hp_after"),After);
            R->SetBoolField(TEXT("complete"),true);R->SetBoolField(TEXT("miss"),Miss);R->SetArrayField(TEXT("hits"),{});
            return MakeShared<FJsonValueObject>(R);
        };
        G->SetArrayField(TEXT("target_receipts"),{MakeRow(11,0,B0,A0,M0),MakeRow(16,1,B1,A1,M1)});
        return MakeShared<FJsonValueObject>(G);
    };
    TArray<TSharedPtr<FJsonValue>> BadChain={
        MakeGroup(26,200,190,false,18,8,false),
        MakeGroup(22,200,180,false,8,0,false) // unchained hp_before (200 instead of 190) must be rejected
    };
    TestFalse(TEXT("Reject unchained multi-pass HP before"),Receipt.CommitSourceGroups(BadChain,Error));
    TestFalse(TEXT("Rejected group commit leaves receipt uncommitted"),Receipt.SourceFinished());
    TArray<TSharedPtr<FJsonValue>> GoodGroups={
        MakeGroup(26,200,190,false,18,8,false),
        MakeGroup(22,190,190,true,8,0,false),
        MakeGroup(27,190,181,false,0,0,true)
    };
    TestTrue(TEXT("Accept chained 3-pass summon groups atomically"),Receipt.CommitSourceGroups(GoodGroups,Error));
    TestTrue(TEXT("Idempotent identical group commit succeeds"),Receipt.CommitSourceGroups(GoodGroups,Error));
    TestEqual(TEXT("All 3 passes retained in order"),Receipt.GroupResults().Num(),3);
    TestEqual(TEXT("Top-level HpAfter reflects final chained pass"),Receipt.Results()[0].HpAfter,int64(181));
    TestEqual(TEXT("Lethal target HpAfter reaches 0 across passes"),Receipt.Results()[1].HpAfter,int64(0));
    return true;
}
#endif
