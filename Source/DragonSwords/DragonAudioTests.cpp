#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "DragonSfx.h"
#include "AttackVariantPolicy.h"
#include "Engine/GameInstance.h"
#include "DragonSfxSource.h"
#include "Sound/SoundWave.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonAudioEnvelopeTest,"DragonSwords.Audio.CueEnvelope",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonAudioEnvelopeTest::RunTest(const FString&)
{
    auto Envelope=[](double T){return FDragonSfxSourceSettings::Envelope(T,.2,.1,.8,.2,true,true);};
    TestEqual(TEXT("Muted before gate"),Envelope(.1),0.);
    TestTrue(TEXT("Linear gate at midpoint"),FMath::IsNearlyEqual(Envelope(.25),.5));
    TestEqual(TEXT("Unchanged accepted level between gate/cut"),Envelope(.5),1.);
    TestTrue(TEXT("Linear cut at midpoint"),FMath::IsNearlyEqual(Envelope(.9),.5));
    TestEqual(TEXT("Silent after cut tail"),Envelope(1.1),0.);
    // A cue moved before action time zero still has a real cut. Its negative
    // timestamp must not be mistaken for the old 'no cut' sentinel.
    FDragonSfxCue Cue;Cue.Start=.1;Cue.Anchor=1;Cue.Duration=10;Cue.Cut=.7;Cue.CutSeconds=.1;Cue.bHasCut=true;
    Cue.MoveAnchor(0);
    TestTrue(TEXT("Expired moved cue remains expired"),Cue.End()<0);
    TestTrue(TEXT("Negative gate retains partial fade"),FMath::IsNearlyEqual(FDragonSfxSourceSettings::Envelope(0,-.1,.2,0,0,true,false),.5));
    Cue={};Cue.Start=.5;Cue.Duration=2;Cue.Pitch=2;
    TestEqual(TEXT("Authored pitch affects natural duration once"),Cue.End(),1.5);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonReactionInterruptionTest,"DragonSwords.Audio.ReactionInterruption",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonReactionInterruptionTest::RunTest(const FString&)
{
    auto* Owner=NewObject<UGameInstance>();auto* Sfx=NewObject<UDragonSfx>(Owner);Sfx->bNoSound=true;
    // The real scheduler, with the accepted Earth reaction start times.
    const FString Json=TEXT(R"JSON({"forms":{"122":{"form":122,"runtime_bound":true,"fps":1,
        "segments":[{"name":"evade","start_frame":0,"end_frame":3,"frame_origin":0}],
        "cues":[
        {"key":33,"tag":"wind","asset":"","start":0.2646041666666683,"anchor":0.41,"duration":0.8013151884,"phase":"evade"},
        {"key":34,"tag":"cloth","asset":"","start":0.128375,"anchor":0.273333,"duration":0.75,"phase":"evade"},
        {"key":35,"tag":"land","asset":"","start":0.9399583333333368,"anchor":0.956667,"duration":2.05,"phase":"evade"}
        ]}}})JSON");
    TestTrue(TEXT("Fixture registry parsed"),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Json),Sfx->Registry));
    const FString Channel=TEXT("battle/reaction1");
    Sfx->Reaction(1,122,TEXT("evade"),.26456320660312915,true,true);
    TestFalse(TEXT("Wind is not due 41 microseconds early"),Sfx->Channels[Channel].Fired.Contains(33));
    Sfx->FinishReactionInterval(1,.2844166666666663);
    TestTrue(TEXT("Crossed wind start is preserved at interruption"),Sfx->Channels[Channel].Fired.Contains(33));
    // A boundary-equal cue must not leak from the interrupted reaction.
    FDragonSfxCue Boundary;Boundary.Key=99;Boundary.Start=.3;Boundary.Duration=1;
    Sfx->Channels[Channel].Cues.Add(Boundary);Sfx->FinishReactionInterval(1,.3);
    TestFalse(TEXT("Half-open interval excludes exact boundary"),Sfx->Channels[Channel].Fired.Contains(99));
    Sfx->Reaction(1,122,TEXT("evade"),.03,true,true);
    Sfx->Reaction(1,122,TEXT("evade"),.08,true,true);
    TestEqual(TEXT("Explicit restart clears keys even when new elapsed time is greater"),Sfx->Channels[Channel].Fired.Num(),0);
    const TArray<double> Contacts={.40625,.8734583333333331,1.2255000000000003,1.5099166666666666,2.085416666666667,2.139583333333333};
    TMap<int32,int32> Totals;
    for(int32 I=0;I<Contacts.Num();++I)
    {
        const double End=I+1<Contacts.Num()?Contacts[I+1]-Contacts[I]:2.7333333492279053;
        Sfx->Reaction(1,122,TEXT("evade"),0.,true,true);
        // Low render cadence deliberately straddles the cue/contact boundary.
        for(double T=.1;T<End;T+=.1)Sfx->Reaction(1,122,TEXT("evade"),T);
        Sfx->FinishReactionInterval(1,End);
        for(int32 Key:Sfx->Channels[Channel].Fired)++Totals.FindOrAdd(Key);
    }
    TestEqual(TEXT("All five interrupted/full wind cues"),Totals.FindRef(33),5);
    TestEqual(TEXT("All five cloth cues"),Totals.FindRef(34),5);
    TestEqual(TEXT("Only the final full evade lands"),Totals.FindRef(35),1);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDragonWiebeckMinigunAudioTest,"DragonSwords.Audio.WiebeckMinigun",
    EAutomationTestFlags::EditorContext|EAutomationTestFlags::EngineFilter)
bool FDragonWiebeckMinigunAudioTest::RunTest(const FString&)
{
    auto* Owner=NewObject<UGameInstance>();
    auto* Sfx=NewObject<UDragonSfx>(Owner);
    Sfx->bNoSound=true;

    FString CombatAudioText;
    const FString DataDir=FPaths::ProjectContentDir()/TEXT("Remake/Data");
    if(!TestTrue(TEXT("Load combat-audio.json"),FFileHelper::LoadFileToString(CombatAudioText,*(DataDir/TEXT("combat-audio.json")))))
    {
        return false;
    }
    if(!TestTrue(TEXT("Parse combat-audio.json"),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(CombatAudioText),Sfx->Registry)&&Sfx->Registry.IsValid()))
    {
        return false;
    }

    const FString ServoAsset=TEXT("/Game/Shared/SFX/S_cfb0326e89882350dd3e.S_cfb0326e89882350dd3e");
    const FString PrimaryBurstAsset=TEXT("/Game/Shared/SFX/S_cdcf2cf8ff81b9ebeabb.S_cdcf2cf8ff81b9ebeabb");
    const FString RotaryDenseAsset=TEXT("/Game/Shared/SFX/S_f578defa3183b44da116.S_f578defa3183b44da116");
    const FString BrassDropAsset=TEXT("/Game/Shared/SFX/S_6feed22587971e4db7de.S_6feed22587971e4db7de");
    const FString EmptySpinAsset=TEXT("/Game/Shared/SFX/S_29b1988ed035601b7ded.S_29b1988ed035601b7ded");
    const FString BrokenStaccatoAsset=TEXT("/Game/Shared/SFX/S_e1576239f8071b9ee6df.S_e1576239f8071b9ee6df");
    const FString BrokenSingleAsset=TEXT("/Game/Shared/SFX/S_4bae0afec3a4da734ff0.S_4bae0afec3a4da734ff0");

    for(const int32 FormId:{45,63})
    {
        const FString Label=FString::Printf(TEXT("Form %03d"),FormId);
        FString FormText;
        TSharedPtr<FJsonObject> FormArt;
        if(!TestTrue(*(Label+TEXT(" shard exists")),FFileHelper::LoadFileToString(FormText,*(DataDir/FString::Printf(TEXT("Forms/form-%d.json"),FormId))))||
           !TestTrue(*(Label+TEXT(" shard parses")),FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FormText),FormArt)&&FormArt.IsValid()))
        {
            return false;
        }

        // Verify both normal attacks and enhanced/crit attacks route through the single a17 heavy minigun profile.
        FDragonAttackVariantPolicy Policy;
        FDragonAttackChoice Choice;
        FString Error;
        if(!TestTrue(*(Label+TEXT(" AttackVariantPolicy::Select")),Policy.Select(FormId,FormArt,Choice,Error)))
        {
            AddError(Error);
            return false;
        }
        TestEqual(*(Label+TEXT(" AudioKey")),Choice.AudioKey,FString::Printf(TEXT("%03d"),FormId));
        TestEqual(*(Label+TEXT(" Clip")),Choice.Clip,FString(TEXT("attack")));

        const TSharedPtr<FJsonObject> FormAudio=Sfx->FormData(FormId);
        if(!TestTrue(*(Label+TEXT(" FormData bound")),FormAudio.IsValid()))
        {
            return false;
        }
        TestEqual(*(Label+TEXT(" version matches marksman r01")),FormAudio->GetStringField(TEXT("version")),FString(TEXT("rigged-3d-marksman-r01")));

        TArray<FSoftObjectPath> FormAssets,ActionAssets;
        TestTrue(*(Label+TEXT(" AppendFormAssets")),Sfx->AppendFormAssets(FormId,FormAssets,Error));
        TestTrue(*(Label+TEXT(" AppendActionAssets")),Sfx->AppendActionAssets(FormId,Choice.AudioKey,ActionAssets,Error));

        TestTrue(*(Label+TEXT(" binds barrel servo")),ActionAssets.Contains(FSoftObjectPath(ServoAsset)));
        TestTrue(*(Label+TEXT(" binds continuous primary burst")),ActionAssets.Contains(FSoftObjectPath(PrimaryBurstAsset)));
        TestTrue(*(Label+TEXT(" binds rotary dense layer")),ActionAssets.Contains(FSoftObjectPath(RotaryDenseAsset)));
        TestTrue(*(Label+TEXT(" binds brass shell cascade")),ActionAssets.Contains(FSoftObjectPath(BrassDropAsset)));
        TestTrue(*(Label+TEXT(" binds post-fire empty spin")),ActionAssets.Contains(FSoftObjectPath(EmptySpinAsset)));
        TestFalse(*(Label+TEXT(" rejects broken staccato burst")),ActionAssets.Contains(FSoftObjectPath(BrokenStaccatoAsset)));
        TestFalse(*(Label+TEXT(" rejects broken single shot")),ActionAssets.Contains(FSoftObjectPath(BrokenSingleAsset)));

        for(const auto& CueVal:FormAudio->GetArrayField(TEXT("cues")))
        {
            const FString Tag=CueVal->AsObject()->GetStringField(TEXT("tag"));
            TestFalse(*(Label+TEXT(" never falls back to bow cues: ")+Tag),
                Tag.Contains(TEXT("放箭"))||Tag.Contains(TEXT("箭飞"))||Tag.Contains(TEXT("箭中"))||Tag.Contains(TEXT("拉弓")));
        }

        // Verify every SoundWave asset loads cleanly in Editor with stereo channels and continuous duration.
        for(const FSoftObjectPath& AssetPath:ActionAssets)
        {
            auto* Wave=LoadObject<USoundWave>(nullptr,*AssetPath.ToString());
            if(!TestNotNull(*(Label+TEXT(" SoundWave loads: ")+AssetPath.ToString()),Wave))
            {
                return false;
            }
            TestEqual(*(Label+TEXT(" stereo channels: ")+AssetPath.GetAssetName()),Wave->NumChannels,2);
            TestTrue(*(Label+TEXT(" positive duration: ")+AssetPath.GetAssetName()),Wave->Duration>0.05f);
            if(AssetPath.ToString()==PrimaryBurstAsset)
            {
                TestTrue(*(Label+TEXT(" primary burst duration > 2.05s")),Wave->Duration>2.05f);
            }
            else if(AssetPath.ToString()==RotaryDenseAsset)
            {
                TestTrue(*(Label+TEXT(" rotary dense burst duration > 3.30s")),Wave->Duration>3.30f);
            }
        }

        FDragonSfxAction Action;
        Action.AudioKey=Choice.AudioKey;
        Action.Approach=0.0;
        Action.Attack=Choice.Profile->GetNumberField(TEXT("attack_duration_seconds"));
        for(const auto& HitVal:Choice.Profile->GetArrayField(TEXT("hit_seconds")))
        {
            Action.Contacts.Add(HitVal->AsNumber());
        }
        TestEqual(*(Label+TEXT(" 23 hit contacts")),Action.Contacts.Num(),23);

        // HIT / CRIT presentation verification
        Sfx->SkippedMiss=0;
        if(!TestTrue(*(Label+TEXT(" BeginAction(bHit=true)")),Sfx->BeginAction(FormId,Action,false,true,Error)))
        {
            AddError(Error);
            return false;
        }
        const auto* HitChannel=Sfx->Channels.Find(TEXT("battle/action"));
        if(!TestNotNull(*(Label+TEXT(" battle/action channel created")),HitChannel))
        {
            return false;
        }
        TestEqual(*(Label+TEXT(" 24 attack cues scheduled")),HitChannel->Cues.Num(),24);

        const FDragonSfxCue* ServoCue=HitChannel->Cues.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("枪管/旋转电机");});
        const FDragonSfxCue* PrimaryCue=HitChannel->Cues.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("扫射/主连发");});
        const FDragonSfxCue* DenseCue=HitChannel->Cues.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("扫射/转管密集层");});
        const FDragonSfxCue* ShellCue=HitChannel->Cues.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("扫射/抛壳落音");});
        const FDragonSfxCue* EmptyCue=HitChannel->Cues.FindByPredicate([](const FDragonSfxCue& C){return C.Tag==TEXT("扫射/停火空转");});
        if(!TestNotNull(*(Label+TEXT(" ServoCue present")),ServoCue)||
           !TestNotNull(*(Label+TEXT(" PrimaryCue present")),PrimaryCue)||
           !TestNotNull(*(Label+TEXT(" DenseCue present")),DenseCue)||
           !TestNotNull(*(Label+TEXT(" ShellCue present")),ShellCue)||
           !TestNotNull(*(Label+TEXT(" EmptyCue present")),EmptyCue))
        {
            return false;
        }

        // Animation frame alignment: brace=[0.000..0.333s], fire=[0.333..2.083s] (f9..f50), spin_down=[2.083..2.542s]
        TestTrue(*(Label+TEXT(" barrel servo starts at brace f1 (0.0s)")),FMath::IsNearlyEqual(ServoCue->Start,0.0,1.e-4));
        TestTrue(*(Label+TEXT(" barrel servo covers spin-down past f50")),ServoCue->End()>=2.20);
        TestTrue(*(Label+TEXT(" primary burst starts at muzzle onset f9 (8/24s)")),FMath::IsNearlyEqual(PrimaryCue->Start,8.0/24.0,1.e-4));
        TestFalse(*(Label+TEXT(" primary burst has no premature gate")),PrimaryCue->bHasGate);
        TestFalse(*(Label+TEXT(" primary burst has no premature cut")),PrimaryCue->bHasCut);
        TestTrue(*(Label+TEXT(" primary burst covers full [0.333s..2.083s] fire window")),PrimaryCue->End()>=50.0/24.0);
        TestTrue(*(Label+TEXT(" rotary dense layer pitched up for 6-barrel cadence")),DenseCue->Pitch>1.25f);
        TestTrue(*(Label+TEXT(" rotary dense layer cuts cleanly around f50")),DenseCue->bHasCut&&DenseCue->End()>=50.0/24.0&&DenseCue->End()<=2.13);
        TestTrue(*(Label+TEXT(" shell cascade active inside fire window")),ShellCue->Start>=0.65&&ShellCue->End()<=2.05);
        TestTrue(*(Label+TEXT(" empty barrel spin fires right after f50")),EmptyCue->Start>=2.08&&EmptyCue->Start<=2.15);

        int32 NonHitOnlyCount=0,HitOnlyCount=0;
        for(const FDragonSfxCue& C:HitChannel->Cues)
        {
            if(C.bHitOnly)++HitOnlyCount;else ++NonHitOnlyCount;
        }
        TestEqual(*(Label+TEXT(" 7 weapon/launch cues always audible")),NonHitOnlyCount,7);
        TestEqual(*(Label+TEXT(" 17 bullet/missile impact cues gated by bHitOnly")),HitOnlyCount,17);

        for(double T=0.0;T<=Action.Attack+0.05;T+=0.02)
        {
            Sfx->Update(TEXT("battle/action"),T,true);
        }
        TestEqual(*(Label+TEXT(" all 24 cues fire on HIT")),Sfx->Channels[TEXT("battle/action")].Fired.Num(),24);
        TestEqual(*(Label+TEXT(" zero cues skipped on HIT")),Sfx->SkippedMiss,0);

        // MISS presentation verification: weapon gunfire & missile launches play, all 17 target impacts/explosions suppressed.
        Sfx->SkippedMiss=0;
        TestTrue(*(Label+TEXT(" BeginAction(bHit=false)")),Sfx->BeginAction(FormId,Action,false,false,Error));
        for(double T=0.0;T<=Action.Attack+0.05;T+=0.02)
        {
            Sfx->Update(TEXT("battle/action"),T,false);
        }
        TestEqual(*(Label+TEXT(" all 17 target impact/explosion cues suppressed on MISS")),Sfx->SkippedMiss,17);

        // Evade & Defeat reaction phases intact
        Sfx->Reaction(0,FormId,TEXT("evade"),0.0,true,true);
        Sfx->Reaction(0,FormId,TEXT("evade"),1.05,true,false);
        TestEqual(*(Label+TEXT(" 3 evade cues fire")),Sfx->Channels[TEXT("battle/reaction0")].Fired.Num(),3);

        Sfx->Reaction(0,FormId,TEXT("defeat"),0.0,true,true);
        Sfx->Reaction(0,FormId,TEXT("defeat"),2.80,true,false);
        TestEqual(*(Label+TEXT(" 2 defeat cues fire")),Sfx->Channels[TEXT("battle/reaction0")].Fired.Num(),2);
    }

    // Direct 16-bit stereo PCM envelope continuity check on the staged primary burst WAV when present in workspace.
    const FString StagedWav=FPaths::ProjectDir()/TEXT("work/fixes151/sfx_stage/S_cdcf2cf8ff81b9ebeabb.wav");
    if(IFileManager::Get().FileExists(*StagedWav))
    {
        TArray<uint8> Bytes;
        if(TestTrue(TEXT("Read staged primary burst WAV"),FFileHelper::LoadFileToArray(Bytes,*StagedWav))&&Bytes.Num()>64)
        {
            int32 SampleRate=0,Channels=0,BitsPerSample=0,DataOffset=-1,DataBytes=0;
            int32 Cursor=12;
            while(Cursor+8<=Bytes.Num())
            {
                const ANSICHAR* Id=reinterpret_cast<const ANSICHAR*>(Bytes.GetData()+Cursor);
                uint32 ChunkSize=0;
                FMemory::Memcpy(&ChunkSize,Bytes.GetData()+Cursor+4,sizeof(uint32));
                if(FMemory::Memcmp(Id,"fmt ",4)==0&&ChunkSize>=16&&Cursor+8+16<=Bytes.Num())
                {
                    uint16 Ch=0,Bits=0;uint32 Sr=0;
                    FMemory::Memcpy(&Ch,Bytes.GetData()+Cursor+10,sizeof(uint16));
                    FMemory::Memcpy(&Sr,Bytes.GetData()+Cursor+12,sizeof(uint32));
                    FMemory::Memcpy(&Bits,Bytes.GetData()+Cursor+22,sizeof(uint16));
                    Channels=Ch;SampleRate=int32(Sr);BitsPerSample=Bits;
                }
                else if(FMemory::Memcmp(Id,"data",4)==0)
                {
                    DataOffset=Cursor+8;
                    DataBytes=FMath::Min<int32>(int32(ChunkSize),Bytes.Num()-DataOffset);
                    break;
                }
                Cursor+=8+int32(ChunkSize)+(ChunkSize&1u);
            }
            TestEqual(TEXT("Staged WAV stereo 2ch"),Channels,2);
            TestEqual(TEXT("Staged WAV 16-bit PCM"),BitsPerSample,16);
            TestEqual(TEXT("Staged WAV 44100 Hz"),SampleRate,44100);
            if(DataOffset>0&&SampleRate>0&&Channels==2)
            {
                const int32 TotalFrames=DataBytes/(Channels*sizeof(int16));
                const int32 WindowFrames=SampleRate/20; // 50 ms
                double MinBinDb=0.0,MaxBinDb=-120.0;
                for(int32 Bin=0;Bin<34;++Bin) // [0.00s .. 1.70s] continuous firing body
                {
                    const int32 F0=Bin*WindowFrames;
                    const int32 F1=FMath::Min(TotalFrames,F0+WindowFrames);
                    double SumSq=0.0;
                    const int32 SampleCount=(F1-F0)*Channels;
                    for(int32 S=F0*Channels;S<F1*Channels;++S)
                    {
                        int16 Val=0;
                        FMemory::Memcpy(&Val,Bytes.GetData()+DataOffset+S*sizeof(int16),sizeof(int16));
                        const double Norm=double(Val)/32768.0;
                        SumSq+=Norm*Norm;
                    }
                    const double Rms=FMath::Sqrt(SumSq/FMath::Max(1,SampleCount));
                    const double Db=20.0*FMath::LogX(10.0,FMath::Max(Rms,1.e-9));
                    MinBinDb=(Bin==0)?Db:FMath::Min(MinBinDb,Db);
                    MaxBinDb=FMath::Max(MaxBinDb,Db);
                }
                TestTrue(TEXT("Zero staccato silence gaps across 34x50ms [0..1.70s] (min > -16 dBFS)"),MinBinDb>-16.0);
                TestTrue(TEXT("Tight continuous heavy minigun envelope ripple (< 6 dB)"),(MaxBinDb-MinBinDb)<6.0);
            }
        }
    }
    return true;
}

#endif
