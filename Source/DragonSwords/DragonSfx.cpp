#include "DragonSfx.h"
#include "DragonSfxSource.h"
#include "RockMapTimeline.h"
#include "DragonSettings.h"
#include "DragonGameInstance.h"
#include "Components/AudioComponent.h"
#include "Kismet/GameplayStatics.h"
#include "AudioMixerBlueprintLibrary.h"
#include "SubmixEffects/AudioMixerSubmixEffectDynamicsProcessor.h"
#include "Sound/SoundBase.h"
#include "Sound/SoundClass.h"
#include "Sound/SoundSubmix.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"

namespace {
double Number(const TSharedPtr<FJsonObject>& O,const TCHAR* K,double Fallback=0)
{double V=Fallback;O->TryGetNumberField(K,V);return V;}
FVector2D Segment(const TSharedPtr<FJsonObject>& D,const FString& Name)
{
    for(const auto& V:D->GetArrayField(TEXT("segments")))
    {
        const auto S=V->AsObject();if(S->GetStringField(TEXT("name"))!=Name)continue;
        const double Fps=D->GetNumberField(TEXT("fps"));
        // CC's body contact extractor explicitly uses sequence start minus one.
        const double Origin=Number(S,TEXT("frame_origin"),1);
        return FVector2D((S->GetNumberField(TEXT("start_frame"))-Origin)/Fps,(S->GetNumberField(TEXT("end_frame"))-Origin)/Fps);
    }
    return FVector2D::ZeroVector;
}
double MapClock(double T,const TArray<FVector2D>& K)
{
    if(K.IsEmpty())return T;
    if(T<=K[0].X)return K[0].Y+T-K[0].X;
    for(int32 I=1;I<K.Num();++I)if(T<=K[I].X)
        return FMath::Lerp(K[I-1].Y,K[I].Y,(T-K[I-1].X)/FMath::Max(.000001,K[I].X-K[I-1].X));
    return K.Last().Y+T-K.Last().X;
}
void AddAssets(const TSharedPtr<FJsonObject>& D,TArray<FSoftObjectPath>& Out)
{for(const auto& V:D->GetArrayField(TEXT("dependencies")))Out.AddUnique(FSoftObjectPath(V->AsString()));}
}

double FDragonSfxCue::End()const
{const double Natural=Start+Duration/FMath::Max(.001f,Pitch);return bHasCut?FMath::Min(Natural,Cut+CutSeconds):Natural;}
FDragonSfxCue FDragonSfxCue::Read(const TSharedPtr<FJsonObject>& D)
{
    FDragonSfxCue C;C.Key=D->GetIntegerField(TEXT("key"));C.Tag=D->GetStringField(TEXT("tag"));C.Asset=D->GetStringField(TEXT("asset"));
    C.Start=Number(D,TEXT("start"));C.Anchor=Number(D,TEXT("anchor"));C.Gate=Number(D,TEXT("gate"),-1);C.Cut=Number(D,TEXT("cut"),-1);
    C.bHasGate=D->TryGetNumberField(TEXT("gate"),C.Gate);C.bHasCut=D->TryGetNumberField(TEXT("cut"),C.Cut);
    C.GateSeconds=Number(D,TEXT("gate_seconds"));C.CutSeconds=Number(D,TEXT("cut_seconds"));C.Duration=Number(D,TEXT("duration"));
    C.Pitch=Number(D,TEXT("pitch"),1);C.Pan=Number(D,TEXT("pan"));C.Gain=FMath::Pow(10.,Number(D,TEXT("gain_db"))/20.);
    D->TryGetBoolField(TEXT("hit_only"),C.bHitOnly);return C;
}
void FDragonSfxCue::MoveAnchor(double Target)
{const double Delta=Target-Anchor;Start+=Delta;if(bHasCut)Cut+=Delta;if(bHasGate)Gate+=Delta;Anchor=Target;}

void UDragonSfx::Initialize(FSubsystemCollectionBase& Collection)
{
    Super::Initialize(Collection);Collection.InitializeDependency<UDragonSettings>();
    FString Text;const FString Dir=FPaths::ProjectContentDir()/TEXT("Remake/Data");
    if(FFileHelper::LoadFileToString(Text,*(Dir/TEXT("combat-audio.json"))))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Registry);
    if(FFileHelper::LoadFileToString(Text,*(Dir/TEXT("ui-audio.json"))))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),UiRegistry);
    bNoSound=FParse::Param(FCommandLine::Get(),TEXT("NoSound"));
    // These short common cues belong to the boot tier. Keep canonical aliases
    // as one UObject and avoid synchronous disk reads on the first UI action.
    UiClass=LoadObject<USoundClass>(nullptr,TEXT("/Game/Shared/Audio/SC_UI.SC_UI"));
    Submix=LoadObject<USoundSubmix>(nullptr,TEXT("/Game/Shared/Audio/SM_CombatSFX.SM_CombatSFX"));
    if(UiRegistry)for(const auto& P:UiRegistry->GetObjectField(TEXT("cues"))->Values)
    {
        const FString Path=P.Value->AsString();if(UiSounds.Contains(Path))continue;
        auto* Sound=LoadObject<USoundBase>(nullptr,*Path);
        if(Sound&&UiClass){Sound->SoundClassObject=UiClass;UiSounds.Add(Path,Sound);}else ++UiMissing;
    }
    TickHandle=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this,&UDragonSfx::Tick));
}
void UDragonSfx::Deinitialize()
{
    FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
    for(auto& V:Voices)if(IsValid(V.Component))V.Component->Stop();Voices.Empty();Channels.Empty();
    if(bMixReady&&GetWorld())UAudioMixerBlueprintLibrary::RemoveSubmixEffect(this,Submix,Limiter);
    Super::Deinitialize();
}
TSharedPtr<FJsonObject> UDragonSfx::FormData(int32 Form)const
{return ActionData(Form,FString::Printf(TEXT("%03d"),Form));}
TSharedPtr<FJsonObject> UDragonSfx::ActionData(int32 Form,const FString& Key)const
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(Registry&&Registry->GetObjectField(TEXT("forms"))->TryGetObjectField(Key,D)&&(*D)->GetBoolField(TEXT("runtime_bound"))&&(*D)->GetIntegerField(TEXT("form"))==Form)return *D;
    return nullptr;
}
bool UDragonSfx::AppendActionAssets(int32 Form,const FString& Key,TArray<FSoftObjectPath>& Out,FString& Error)const
{
    const auto D=ActionData(Form,Key);if(!D){Error=TEXT("普攻變體聲音綁定缺失：")+Key;return false;}
    AddAssets(D,Out);return true;
}
bool UDragonSfx::AppendFormAssets(int32 Form,TArray<FSoftObjectPath>& Out,FString& Error)const
{
    auto D=FormData(Form);if(!D){Error=FString::Printf(TEXT("形態 %d 的已驗收音效尚未綁定"),Form);return false;}
    AddAssets(D,Out);for(const auto& V:Registry->GetArrayField(TEXT("roots")))Out.AddUnique(FSoftObjectPath(V->AsString()));return true;
}
bool UDragonSfx::AppendSpellAssets(int32 Spell,TArray<FSoftObjectPath>& Out,FString& Error)const
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(FString::Printf(TEXT("%02d"),Spell),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("此法術的已驗收音效尚未綁定");return false;}
    AddAssets(*D,Out);
    const TSharedPtr<FJsonObject>* Miss=nullptr;
    if(Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(FString::Printf(TEXT("%02dmiss"),Spell),Miss)&&(*Miss)->GetBoolField(TEXT("runtime_bound")))AddAssets(*Miss,Out);
    return true;
}
bool UDragonSfx::AppendMapSpellAssets(int32 Spell,TArray<FSoftObjectPath>& Out,FString& Error)const
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(FString::Printf(TEXT("%02dm"),Spell),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("地圖法術音效尚未綁定");return false;}
    AddAssets(*D,Out);
    if(Spell==10)
    {
        const TSharedPtr<FJsonObject>* Small=nullptr;
        if(!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(TEXT("10b"),Small)||!(*Small)->GetBoolField(TEXT("runtime_bound")))
        {Error=TEXT("碎岩術三人版原生音效尚未綁定");return false;}
        AddAssets(*Small,Out);
    }
    for(const auto& V:Registry->GetArrayField(TEXT("roots")))Out.AddUnique(FSoftObjectPath(V->AsString()));return true;
}
bool UDragonSfx::AppendMapUnitDeathAssets(TArray<FSoftObjectPath>& Out,FString& Error)const
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(TEXT("32m"),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("地圖退場音效庫尚未綁定");return false;}
    int32 Count=0;
    for(const auto& V:(*D)->GetArrayField(TEXT("cues")))
    {
        const auto O=V->AsObject();
        if(O&&O->GetStringField(TEXT("tag")).EndsWith(TEXT("/退场")))
        {Out.AddUnique(FSoftObjectPath(O->GetStringField(TEXT("asset"))));++Count;}
    }
    if(Count<=0){Error=TEXT("地圖退場音效模板缺失");return false;}
    for(const auto& V:Registry->GetArrayField(TEXT("roots")))Out.AddUnique(FSoftObjectPath(V->AsString()));
    return true;
}
void UDragonSfx::PlayMapUnitDeath(int32 Slot,float ScreenPan)
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(TEXT("32m"),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))return;
    TArray<FDragonSfxCue> Templates;
    for(const auto& V:(*D)->GetArrayField(TEXT("cues")))
    {
        auto Cue=FDragonSfxCue::Read(V->AsObject());
        if(Cue.Tag.EndsWith(TEXT("/退场")))Templates.Add(MoveTemp(Cue));
    }
    if(Templates.IsEmpty())return;
    auto Cue=Templates[FMath::Abs(Slot)%Templates.Num()];
    Cue.Key=28000+Slot;
    Cue.Tag=FString::Printf(TEXT("slot%d/退场"),Slot);
    Cue.Pan=FMath::Clamp(ScreenPan,-0.65f,0.65f);
    Cue.Gain*=1.4125f;
    // Align acoustic anchor with frame 16/24 of the 22-frame unit spin, right as glow/star/embers burst.
    Cue.MoveAnchor(16.0/24.0);
    const FString Channel=FString::Printf(TEXT("map/death_%d"),Slot);
    Begin(Channel,{Cue},false,true);
    Update(Channel,0.0,true);
}
void UDragonSfx::StopMapUnitDeaths()
{
    TArray<FString> Keys;Channels.GetKeys(Keys);
    for(const auto& K:Keys)if(K.StartsWith(TEXT("map/death_")))Stop(K);
}
bool UDragonSfx::BeginMapSpell(int32 Spell,FString& Error,const TArray<FVector2D>& Deaths,const TMap<FString,int32>& HealingRecipients,float CasterPan,const FDragonHealingMapTimeline* Healing,const FDragonRewindMapTimeline* Rewind,const FDragonBuffMapTimeline* Buff,const FDragonStatusMapTimeline* Status,const FDragonForbidMapTimeline* Forbid,const FDragonFireMapTimeline* DragonFire,const FDragonRockMapTimeline* Rock,const FDragonBlazeMapTimeline* Blaze,const FDragonSonicMapTimeline* Sonic,const FDragonSeraphMapTimeline* Seraph,const FDragonFairyMapTimeline* Fairy,const FDragonOdinMapTimeline* Odin,const FDragonGargoyleMapTimeline* Gargoyle)
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(FString::Printf(TEXT("%02dm"),Spell),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("地圖法術音效尚未綁定");return false;}
    TArray<FDragonSfxCue> Cues,DeathTemplates;
    if(Rock)
    {
        if((Spell!=10&&Spell!=11&&Spell!=12)||Rock->SpellId!=Spell){Error=TEXT("地系法術音效與回執不符");return false;}
        if(Spell==10&&Rock->Recipients.Num()<=3)
        {
            if(!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(TEXT("10b"),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
            {Error=TEXT("碎岩術三人版原生音效未預載");return false;}
        }
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(!DragonRockMapCues(*Rock,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Blaze)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=29||!DragonBlazeMapCues(*Blaze,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Sonic)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=30||!DragonSonicMapCues(*Sonic,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Seraph)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=32||!DragonSeraphMapCues(*Seraph,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Fairy)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=33||!DragonFairyMapCues(*Fairy,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Odin)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=34||!DragonOdinMapCues(*Odin,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Gargoyle)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=35||!DragonGargoyleMapCues(*Gargoyle,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(DragonFire)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=2||!DragonFireMapCues(*DragonFire,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Forbid)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(!DragonForbidMapCues(*Forbid,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Status)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(!DragonStatusMapCues(*Status,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Buff)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(!DragonBuffMapCues(*Buff,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Rewind)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(Spell!=25||!DragonRewindMapCues(*Rewind,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    if(Healing)
    {
        TArray<FDragonSfxCue> Source;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Source.Add(FDragonSfxCue::Read(V->AsObject()));
        if(!DragonHealingMapCues(*Healing,Source,CasterPan,Cues,Error))return false;
        Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
    }
    for(const auto& V:(*D)->GetArrayField(TEXT("cues")))
    {
        auto Cue=FDragonSfxCue::Read(V->AsObject());
        if(Spell==14&&Cue.Tag.EndsWith(TEXT("/回血")))
        {
            FString Label,Role;Cue.Tag.Split(TEXT("/"),&Label,&Role);
            const int32* Slot=HealingRecipients.Find(Label);if(!Slot)continue;
            Cue.Key=19000+*Slot;Cue.Tag=FString::Printf(TEXT("slot%d/回血"),*Slot);
        }
        if(Spell==14&&Cue.Tag.StartsWith(TEXT("施法/")))Cue.Pan=FMath::Abs(Cue.Pan)*CasterPan;
        if(Spell==24&&Cue.Tag.EndsWith(TEXT("/退场")))DeathTemplates.Add(Cue);else Cues.Add(Cue);
    }
    if(Spell==24)
    {
        if(DeathTemplates.Num()!=4){Error=TEXT("破龍擊地圖退場音效模板不完整");return false;}
        // Actual committed recipients determine which disappearance sounds
        // play. The primary participates too; survivors have no death cue.
        for(int32 I=0;I<Deaths.Num();++I)
        {
            const int32 Template=I%DeathTemplates.Num();auto Cue=DeathTemplates[Template];
            Cue.Key=18000+FMath::RoundToInt(Deaths[I].X);Cue.Tag=FString::Printf(TEXT("slot%d/退场"),FMath::RoundToInt(Deaths[I].X));
            Cue.MoveAnchor(Cue.Anchor+(Deaths[I].Y-(90+2*Template))/24.);Cues.Add(Cue);
        }
    }
    Begin(TEXT("map/spell"),MoveTemp(Cues),false,true);return true;
}
bool UDragonSfx::BeginTeleport(FString& Error)
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(TEXT("23m"),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("傳送地圖音效尚未綁定");return false;}
    TArray<FDragonSfxCue> A,B;
    for(const auto& V:(*D)->GetArrayField(TEXT("cues")))
    {auto C=FDragonSfxCue::Read(V->AsObject());if(C.Tag.StartsWith(TEXT("到达/")))B.Add(C);else if(C.Tag.StartsWith(TEXT("出发/"))||C.Tag==TEXT("施法/轻"))A.Add(C);else{Error=TEXT("傳送音效階段未識別");return false;}}
    if(A.Num()!=5||B.Num()!=4){Error=TEXT("傳送接受音效應為出發5條/到達4條");return false;}
    Begin(TEXT("map/teleportA"),MoveTemp(A),false,true);Begin(TEXT("map/teleportB"),MoveTemp(B),false,true);return true;
}
void UDragonSfx::BeginMapLaserBeam(float FireTime,float FirstImpactTime,float BeamOffTime,float CasterPan,float TargetPan)
{
    if(bNoSound)return;
    const auto D=FormData(113);
    if(!D)return;
    TArray<FDragonSfxCue> Cues;
    for(const auto& V:D->GetArrayField(TEXT("cues")))
    {
        const auto Obj=V->AsObject();
        if(!Obj||Obj->GetStringField(TEXT("phase"))!=TEXT("attack"))continue;
        auto Cue=FDragonSfxCue::Read(Obj);
        USoundBase* Loaded=Cast<USoundBase>(FSoftObjectPath(Cue.Asset).ResolveObject());
        if(!Loaded)Loaded=LoadObject<USoundBase>(nullptr,*Cue.Asset);
        if(Loaded)
        {
            MapLaserSounds.AddUnique(Loaded);
        }
        else continue;

        if(Cue.Tag.Contains(TEXT("蓄能")))
        {
            // Charge ramp plays from t=0.04s and cuts cleanly right at ignition.
            Cue.Start=0.04;
            Cue.Anchor=double(FireTime);
            Cue.bHasGate=true;Cue.Gate=0.04;Cue.GateSeconds=0.08;
            Cue.bHasCut=true;Cue.Cut=double(FireTime)+0.03;Cue.CutSeconds=0.04;
            Cue.Pan=CasterPan;
            Cue.Gain*=1.35f;
        }
        else if(Cue.Tag.Contains(TEXT("开火")))
        {
            Cue.MoveAnchor(double(FireTime));
            Cue.Start=FMath::Max(0.0,double(FireTime)-0.02);
            Cue.Pan=CasterPan;
        }
        else if(Cue.Tag.Contains(TEXT("持续")))
        {
            Cue.Start=double(FireTime)+0.02;
            Cue.Anchor=double(FireTime)+0.10;
            Cue.bHasCut=true;Cue.Cut=double(BeamOffTime)+0.08;Cue.CutSeconds=0.14;
            Cue.Pan=0.5f*(CasterPan+TargetPan);
        }
        else if(Cue.Tag.Contains(TEXT("光束中")))
        {
            Cue.Start=double(FirstImpactTime);
            Cue.Anchor=double(FirstImpactTime)+0.02;
            Cue.Pan=TargetPan;
        }
        else if(Cue.Tag.Contains(TEXT("爆")))
        {
            Cue.Start=double(FirstImpactTime)+0.02;
            Cue.Anchor=double(FirstImpactTime)+0.06;
            Cue.Pan=TargetPan;
        }
        else
        {
            continue;
        }
        Cues.Add(MoveTemp(Cue));
    }
    if(!Cues.IsEmpty())
    {
        Begin(TEXT("map/item_laser"),MoveTemp(Cues),false,true);
        Update(TEXT("map/item_laser"),0.0,true);
    }
}
void UDragonSfx::PrepareMix()
{
    if(bMixReady||bNoSound||!GetWorld())return;
    if(!Submix)Submix=Cast<USoundSubmix>(FSoftObjectPath(TEXT("/Game/Shared/Audio/SM_CombatSFX.SM_CombatSFX")).ResolveObject());
    if(!Submix)Submix=LoadObject<USoundSubmix>(nullptr,TEXT("/Game/Shared/Audio/SM_CombatSFX.SM_CombatSFX"));
    if(!Submix)return;
    Limiter=NewObject<USubmixEffectDynamicsProcessorPreset>(this);
    FSubmixEffectDynamicsProcessorSettings S;S.DynamicsProcessorType=ESubmixEffectDynamicsProcessorType::Limiter;
    S.PeakMode=ESubmixEffectDynamicsPeakMode::Peak;S.LinkMode=ESubmixEffectDynamicsChannelLinkMode::Peak;
    S.ThresholdDb=-1;S.KneeBandwidthDb=0;S.LookAheadMsec=3;S.AttackTimeMsec=1;S.ReleaseTimeMsec=100;S.bAnalogMode=false;
    Limiter->SetSettings(S);UAudioMixerBlueprintLibrary::AddSubmixEffect(this,Submix,Limiter);bMixReady=true;
}
void UDragonSfx::Begin(const FString& Channel,TArray<FDragonSfxCue> Cues,bool bMirror,bool bHit)
{
    Stop(Channel);PrepareMix();auto& C=Channels.Add(Channel);C.Cues=MoveTemp(Cues);C.bMirror=bMirror;C.bHit=bHit;
}
bool UDragonSfx::BeginAction(int32 Form,const FDragonSfxAction& A,bool bEnemy,bool bHit,FString& Error)
{
    auto D=A.AudioKey.IsEmpty()?FormData(Form):ActionData(Form,A.AudioKey);if(!D){Error=TEXT("人物音效動作適配缺失");return false;}
    FString ClockMode;D->TryGetStringField(TEXT("clock_mode"),ClockMode);const bool Authored=ClockMode==TEXT("authored_action");
    const bool Arrow=ClockMode==TEXT("authored_arrow");
    const auto& Hits=D->GetArrayField(TEXT("hit_anchors"));if(!Authored&&Hits.Num()!=A.Contacts.Num()){Error=TEXT("音效與動作接觸點數量不一致");return false;}
    const auto AttackSegment=Segment(D,TEXT("attack"));TArray<FVector2D> Knots;Knots.Add({AttackSegment.X,0});
    if(Authored&&FMath::Abs(AttackSegment.Y-AttackSegment.X-A.Attack)>.0001)
    {Error=TEXT("原譜音效時鐘與動作長度不一致");return false;}
    if(!Authored)for(int32 I=0;I<Hits.Num();++I)Knots.Add({Hits[I]->AsNumber(),A.Contacts[I]});
    Knots.Add({AttackSegment.Y,A.Attack});
    TArray<FDragonSfxCue> Cues;TMap<double,TArray<FDragonSfxCue>> Steps;
    for(const auto& V:D->GetArrayField(TEXT("cues")))
    {
        auto O=V->AsObject();const FString Phase=O->GetStringField(TEXT("phase"));auto C=FDragonSfxCue::Read(O);
        if(Phase==TEXT("run_contact")){Steps.FindOrAdd(C.Anchor).Add(C);continue;}
        if(Phase==TEXT("attack")&&Arrow)
        {
            bool Impact=false;O->TryGetBoolField(TEXT("arrow_impact_clock"),Impact);
            C.MoveAnchor(A.Approach+C.Anchor-AttackSegment.X+(Impact?A.Contacts[0]-(Hits[0]->AsNumber()-AttackSegment.X):0.));
        }
        else if(Phase==TEXT("attack"))C.MoveAnchor(A.Approach+MapClock(C.Anchor,Knots));
        else if(Phase==TEXT("approach")&&A.Approach>0)
        {const auto S=Segment(D,Phase);C.MoveAnchor(A.ApproachMotion.BoostDuration>0?A.ApproachMotion.TimeFromSource(C.Anchor-S.X,S.Y-S.X):FMath::Clamp((C.Anchor-S.X)/FMath::Max(.001,S.Y-S.X),0.,1.)*A.Approach);}
        else if(Phase==TEXT("retreat")&&A.Retreat>0)
        {const auto S=Segment(D,Phase);C.MoveAnchor(A.Approach+A.Attack+A.Hold+C.Anchor-S.X);}
        else continue;
        Cues.Add(C);
    }
    const TSharedPtr<FJsonObject>* Body=nullptr,*Run=nullptr,*Loop=nullptr;
    if(A.Approach>0&&!Steps.IsEmpty()&&D->TryGetObjectField(TEXT("body"),Body)&&(*Body)->TryGetObjectField(TEXT("run"),Run)&&(*Run)->TryGetObjectField(TEXT("loop"),Loop))
    {
        TArray<double> Templates;Steps.GetKeys(Templates);Templates.Sort();
        const double Fps=(*Loop)->GetNumberField(TEXT("clip_fps")),Cycle=(*Loop)->GetNumberField(TEXT("cycle_frames"))/Fps;
        TArray<double> Contacts;for(const auto& Foot:(*Loop)->GetObjectField(TEXT("contacts"))->Values)for(const auto& T:Foot.Value->AsArray())Contacts.Add(T->AsNumber()/Fps);Contacts.Sort();
        const double Ramp=FMath::Min(A.RunRamp,A.Approach*.5);
        auto BodyTime=[&](double T)
        {
            if(A.ApproachMotion.bElapsedBodyClock||A.ApproachMotion.BoostDuration>0||!A.ApproachMotion.StanceDistance.IsEmpty())return A.ApproachMotion.BodyTime(T);
            const double D=T<Ramp?T*T/(2*Ramp):T<A.Approach-Ramp?T-Ramp*.5:A.Approach-Ramp-FMath::Square(A.Approach-T)/(2*Ramp);
            return D/(A.Approach-Ramp)*A.RunDistance/A.RunSpeed*A.RunPlayRate;
        };
        const double Begin=BodyTime(0),End=BodyTime(A.Approach);int32 Count=0;
        if(Cycle>0)for(int32 Lap=0;Lap*Cycle<End;++Lap)for(double Contact:Contacts)
        {
            const double Target=Lap*Cycle+Contact;if(Target<Begin||Target>End)continue;
            double Lo=0,Hi=A.Approach;for(int32 I=0;I<24;++I){const double Mid=(Lo+Hi)*.5;if(BodyTime(Mid)<Target)Lo=Mid;else Hi=Mid;}
            const double At=(Lo+Hi)*.5;
            for(auto C:Steps[Templates[Count%Templates.Num()]])
            {C.Key=100000+(Count*1000)+C.Key;C.MoveAnchor(At);C.Pan=-.3*(1-At/A.Approach);Cues.Add(C);}
            ++Count;
        }
    }
    Begin(TEXT("battle/action"),MoveTemp(Cues),bEnemy,bHit);return true;
}
bool UDragonSfx::BeginSpell(int32 Spell,bool bEnemy,FString& Error,bool bSameCamp)
{
    const TSharedPtr<FJsonObject>* D=nullptr;
    if(!Registry||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(FString::Printf(TEXT("%02d"),Spell),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("法術音效動作適配缺失");return false;}
    TArray<FDragonSfxCue> Cues;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))
    {
        auto C=FDragonSfxCue::Read(V->AsObject());
        // Duets use the source demo's opposite-side pan, mirrored once for
        // a right-hand caster. Only self-casts fold every cue onto one actor.
        if(bSameCamp)C.Pan=-FMath::Abs(C.Pan);
        if((Spell==20||Spell==21)&&!C.Tag.StartsWith(TEXT("施法/")))C.bHitOnly=true;
        Cues.Add(C);
    }
    Begin(TEXT("battle/spell"),MoveTemp(Cues),bEnemy,true);return true;
}
bool UDragonSfx::SelectSpellOutcome(int32 Spell,bool bHit,FString& Error)
{
    if(bHit)return true;
    const TSharedPtr<FJsonObject>* D=nullptr;
    auto* Channel=Channels.Find(TEXT("battle/spell"));
    if(!Channel||!Registry->GetObjectField(TEXT("spells"))->TryGetObjectField(FString::Printf(TEXT("%02dmiss"),Spell),D)||!(*D)->GetBoolField(TEXT("runtime_bound")))
    {Error=TEXT("封咒MISS聲音分支未完成預載");return false;}
    TArray<FDragonSfxCue> Cues;for(const auto& V:(*D)->GetArrayField(TEXT("cues")))Cues.Add(FDragonSfxCue::Read(V->AsObject()));
    for(int32 Key:Channel->Fired)
    {
        const auto* Old=Channel->Cues.FindByPredicate([&](const auto& C){return C.Key==Key;});
        const auto* Next=Cues.FindByPredicate([&](const auto& C){return C.Key==Key;});
        if(!Old||!Next||Old->Asset!=Next->Asset||Old->Start!=Next->Start||Old->Pitch!=Next->Pitch||Old->Pan!=Next->Pan||Old->Gain!=Next->Gain)
        {Error=TEXT("原版回執晚於不同聲音分支");return false;}
    }
    // Common sounds already heard retain their fired ids; they cannot repeat.
    Channel->Cues=MoveTemp(Cues);Channel->bHit=false;return true;
}
void UDragonSfx::FinishReactionInterval(int32 Side,double EndSeconds)
{
    // The previous render tick may have stopped just before a cue's start.
    // Deliver that cue while the old interval still owns it, then let the
    // explicit restart fade its tail. A cue at the new contact belongs to
    // the next reaction and must not be emitted from the old one.
    if(EndSeconds>0)Update(FString::Printf(TEXT("battle/reaction%d"),Side),EndSeconds-UE_DOUBLE_SMALL_NUMBER);
}
void UDragonSfx::Reaction(int32 Side,int32 Form,const FString& Clip,double Seconds,bool AllowEvade,bool ForceRestart)
{
    const FString Channel=FString::Printf(TEXT("battle/reaction%d"),Side);
    const bool Restart=ForceRestart||ReactionClips.FindRef(Side)!=Clip||Seconds+UE_SMALL_NUMBER<ReactionTimes.FindRef(Side);
    ReactionClips.Add(Side,Clip);ReactionTimes.Add(Side,Seconds);
    if(Restart)
    {
        Stop(Channel);auto D=FormData(Form);if(!D)return;
        TArray<FDragonSfxCue> Cues;const auto S=Segment(D,Clip);
        if((AllowEvade&&Clip==TEXT("evade"))||Clip==TEXT("defeat"))for(const auto& V:D->GetArrayField(TEXT("cues")))
        {
            auto O=V->AsObject();if(O->GetStringField(TEXT("phase"))!=Clip)continue;
            auto C=FDragonSfxCue::Read(O);C.MoveAnchor(C.Anchor-S.X);Cues.Add(C);
        }
        Begin(Channel,MoveTemp(Cues),Side==1,true);
    }
    Update(Channel,FMath::Max(0.,Seconds));
}
void UDragonSfx::Play(const FString& Channel,const FDragonSfxCue& C,double Time,bool bMirror)
{
    if(bNoSound)return;
    auto* Sound=Cast<USoundBase>(FSoftObjectPath(C.Asset).ResolveObject());
    if(!Sound){++Missing;UE_LOG(LogTemp,Error,TEXT("SFX not preloaded: %s (%s)"),*C.Tag,*C.Asset);return;}
    const float Gain=C.Gain*GetGameInstance()->GetSubsystem<UDragonSettings>()->SfxGain();
    auto* Voice=UGameplayStatics::CreateSound2D(this,Sound,Gain,C.Pitch,0,nullptr,false,true);if(!Voice){++Missing;return;}
    Voice->bIsUISound=false;
    auto* Chain=NewObject<USoundEffectSourcePresetChain>(Voice);auto* Effect=NewObject<UDragonSfxSourcePreset>(Chain);
    FDragonSfxSourceSettings S;S.Pan=bMirror?-C.Pan:C.Pan;S.StartOffset=FMath::Max(0.,Time-C.Start);
    S.Gate=C.Gate-C.Start;S.GateSeconds=C.GateSeconds;S.Cut=C.Cut-C.Start;S.CutSeconds=C.CutSeconds;
    S.bHasGate=C.bHasGate;S.bHasCut=C.bHasCut;
    Effect->SetSettings(S);FSourceEffectChainEntry E;E.Preset=Effect;Chain->Chain.Add(E);Chain->bPlayEffectChainTails=false;
    Voice->SetSourceEffectChain(Chain);const double EnqueuedAt=FPlatformTime::Seconds();Voice->Play(S.StartOffset*C.Pitch);
    FDragonSfxVoice Active;Active.Component=Voice;Active.Channel=Channel;Active.Key=C.Key;Active.Gain=C.Gain;Active.End=C.End();Voices.Add(Active);++Started;
    auto H=MakeShared<FJsonObject>();H->SetStringField(TEXT("channel"),Channel);H->SetNumberField(TEXT("key"),C.Key);H->SetStringField(TEXT("tag"),C.Tag);
    H->SetNumberField(TEXT("start"),C.Start);H->SetNumberField(TEXT("anchor"),C.Anchor);H->SetNumberField(TEXT("played_at"),Time);
    // Presentation time is capped per frame. A screenshot/readback stall can
    // therefore alter real output spacing without altering the authored clock.
    H->SetNumberField(TEXT("enqueued_wall_seconds"),EnqueuedAt);
    H->SetNumberField(TEXT("source_seek_seconds"),S.StartOffset*C.Pitch);H->SetNumberField(TEXT("pan"),S.Pan);
    H->SetNumberField(TEXT("gain"),C.Gain);H->SetNumberField(TEXT("pitch"),C.Pitch);H->SetStringField(TEXT("asset"),C.Asset);
    History.Add(MakeShared<FJsonValueObject>(H));if(History.Num()>256)History.RemoveAt(0);
}
void UDragonSfx::Idle(int32 Side,int32 Form,bool bIdle,double BodySeconds)
{
    const FString Channel=FString::Printf(TEXT("battle/idle%d"),Side);
    const auto D=FormData(Form);const TSharedPtr<FJsonObject>* Loop=nullptr;
    if(!bIdle||!D||!D->TryGetObjectField(TEXT("idle_loop"),Loop))
    {if(IdleLaps.Remove(Side)){Stop(Channel);IdleTimes.Remove(Side);}return;}
    const double Period=(*Loop)->GetNumberField(TEXT("duration_seconds"));
    if(!FMath::IsFinite(Period)||Period<=0)return;
    const double T=FMath::Max(0.,BodySeconds);const int64 Lap=FMath::FloorToInt64(T/Period);
    const bool Restart=!IdleLaps.Contains(Side)||IdleLaps[Side]!=Lap||T<IdleTimes.FindRef(Side);
    if(Restart)
    {
        TArray<FDragonSfxCue> Cues;
        const TArray<TSharedPtr<FJsonValue>>* Variants=nullptr;
        if((*Loop)->TryGetArrayField(TEXT("variants"),Variants)&&!Variants->IsEmpty())
        {
            const int32 Iteration=IdleIterations.FindRef(Side);IdleIterations.Add(Side,Iteration+1);
            for(const auto& V:(*Variants)[Iteration%Variants->Num()]->AsArray())Cues.Add(FDragonSfxCue::Read(V->AsObject()));
        }
        else for(const auto& V:(*Loop)->GetArrayField(TEXT("cues")))Cues.Add(FDragonSfxCue::Read(V->AsObject()));
        Begin(Channel,MoveTemp(Cues),Side==1,true);IdleLaps.Add(Side,Lap);
    }
    IdleTimes.Add(Side,T);Update(Channel,FMath::Fmod(T,Period));
}
void UDragonSfx::Update(const FString& Channel,double Seconds,bool bHit)
{
    auto* C=Channels.Find(Channel);if(!C)return;C->Time=Seconds;C->bHit=bHit;
    for(const auto& Cue:C->Cues)
    {
        const double Due=FMath::Max(0.,Cue.bHasGate?FMath::Max(Cue.Start,Cue.Gate):Cue.Start);
        if(C->Fired.Contains(Cue.Key)||Seconds<Due)continue;C->Fired.Add(Cue.Key);
        if(Cue.bHitOnly&&!bHit){++SkippedMiss;continue;}
        if(Seconds<Cue.End())Play(Channel,Cue,Seconds,C->bMirror);
    }
    for(auto& V:Voices)if(V.Channel==Channel&&Seconds>=V.End&&IsValid(V.Component))V.Component->Stop();
}
void UDragonSfx::SetPresentationPaused(const FString& Prefix,bool Paused)
{
    if(Paused==PausedPresentationPrefixes.Contains(Prefix))return;
    if(Paused)PausedPresentationPrefixes.Add(Prefix);else PausedPresentationPrefixes.Remove(Prefix);
    Tick(0); // Apply the clock hold immediately, preserving settings pauses.
}
void UDragonSfx::Stop(const FString& Channel)
{
    Channels.Remove(Channel);PausedPresentationPrefixes.Remove(Channel);
    for(auto& V:Voices)if(V.Channel==Channel&&IsValid(V.Component)){V.Component->FadeOut(.04,0);V.Channel.Empty();}
}
void UDragonSfx::StopBattle()
{
    PausedPresentationPrefixes.Remove(TEXT("battle/"));
    TArray<FString> Keys;Channels.GetKeys(Keys);for(const auto& K:Keys)if(K.StartsWith(TEXT("battle/")))Stop(K);
    ReactionClips.Empty();ReactionTimes.Empty();
    IdleLaps.Empty();IdleTimes.Empty();
    IdleIterations.Empty();
}
bool UDragonSfx::Tick(float Delta)
{
    const auto* Settings=GetGameInstance()->GetSubsystem<UDragonSettings>();
    const float Gain=Settings->SfxGain();
    const auto* GI=Cast<UDragonGameInstance>(GetGameInstance());const bool RulesPaused=GI&&GI->AreRulesPaused();
    const bool CanPlayMapDeath=(!GI||(!GI->IsTacticalPreparing()&&GI->FlowError.IsEmpty()))&&!Settings->IsOpen();
    if(Delta>0.f&&CanPlayMapDeath)
    {
        const double StepDt=FMath::Clamp(double(Delta),0.0,0.1);
        TArray<FString> DeathKeys;Channels.GetKeys(DeathKeys);
        for(const auto& K:DeathKeys)
        {
            if(!K.StartsWith(TEXT("map/death_")))continue;
            auto* Ch=Channels.Find(K);if(!Ch)continue;
            const double NextT=Ch->Time+StepDt;
            Update(K,NextT,true);
            double MaxEnd=0.0;for(const auto& C:Ch->Cues)MaxEnd=FMath::Max(MaxEnd,C.End());
            bool AnyPlaying=false;for(const auto& V:Voices)if(V.Channel==K&&IsValid(V.Component)&&V.Component->IsPlaying()){AnyPlaying=true;break;}
            if(NextT>MaxEnd+0.25&&!AnyPlaying)Channels.Remove(K);
        }
    }
    // Map result playback holds the original death/event sweep, while its
    // presentation clock keeps advancing. That hold is not an audio pause.
    // Settings, load preparation and flow errors still suspend the sound.
    const bool MapPresentation=GI&&GI->MapEffectsBusy()&&!GI->IsTacticalPreparing()&&GI->FlowError.IsEmpty()&&!Settings->IsOpen();
    for(int32 I=Voices.Num()-1;I>=0;--I)
    {
        auto& V=Voices[I];if(!IsValid(V.Component)||!V.Component->IsPlaying()){Voices.RemoveAtSwap(I);continue;}
        bool PresentationPaused=false;
        for(const auto& Prefix:PausedPresentationPrefixes)if(V.Channel.StartsWith(Prefix)){PresentationPaused=true;break;}
        const bool MapDeathVoice=CanPlayMapDeath&&V.Channel.StartsWith(TEXT("map/death_"));
        const bool Paused=PresentationPaused||(RulesPaused&&!(MapPresentation&&V.Channel==TEXT("map/spell"))&&!MapDeathVoice);
        V.Component->SetVolumeMultiplier(V.Gain*Gain);V.Component->SetPaused(Paused);
    }
    return true;
}
void UDragonSfx::PlayUI(const FString& Name,float PreviewGain)
{
    if(bNoSound||!UiRegistry)return;
    // FName spelling is not case-preserving in packaged targets. Registry IDs
    // and diagnostic receipts use one canonical lowercase spelling.
    const FString Key=Name.ToLower();
    FString Path;if(!UiRegistry->GetObjectField(TEXT("cues"))->TryGetStringField(Key,Path))
    {++UiMissing;UE_LOG(LogTemp,Error,TEXT("Unknown CC UI cue: %s"),*Name);return;}
    auto* Sound=UiSounds.FindRef(Path).Get();
    if(!Sound){++UiMissing;return;}
    const float Gain=PreviewGain<0?GetGameInstance()->GetSubsystem<UDragonSettings>()->SfxGain():PreviewGain;
    // Load/new-game sounds must retain their short tails across level travel.
    auto* Voice=UGameplayStatics::SpawnSound2D(this,Sound,Gain,1,0,nullptr,true,true);
    if(!Voice){++UiMissing;return;}++UiStarted;
    auto H=MakeShared<FJsonObject>();H->SetStringField(TEXT("cue"),Key);H->SetStringField(TEXT("asset"),Path);
    H->SetNumberField(TEXT("gain"),Gain);H->SetNumberField(TEXT("frame"),double(GFrameCounter));
    UiHistory.Add(MakeShared<FJsonValueObject>(H));if(UiHistory.Num()>256)UiHistory.RemoveAt(0);
}
bool UDragonSfx::Capture(bool Start,const FString& Directory)
{
#if !UE_BUILD_SHIPPING
    if(bNoSound)return false;PrepareMix();if(!Submix)return false;
    if(Start&&!bRecording){UAudioMixerBlueprintLibrary::StartRecordingOutput(this,120,Submix);bRecording=true;return true;}
    if(!Start&&bRecording){UAudioMixerBlueprintLibrary::StopRecordingOutput(this,EAudioRecordingExportType::WavFile,TEXT("combat-sfx"),Directory,Submix);bRecording=false;return true;}
#endif
    return false;
}
TSharedRef<FJsonObject> UDragonSfx::Diagnostics()const
{
    auto D=MakeShared<FJsonObject>();D->SetNumberField(TEXT("started"),Started);D->SetNumberField(TEXT("skipped_miss"),SkippedMiss);D->SetNumberField(TEXT("missing"),Missing);
    D->SetNumberField(TEXT("active_voices"),Voices.Num());D->SetBoolField(TEXT("audio_disabled"),bNoSound);D->SetBoolField(TEXT("mix_ready"),bMixReady);
    D->SetBoolField(TEXT("recording"),bRecording);D->SetArrayField(TEXT("events"),History);
    D->SetNumberField(TEXT("ui_started"),UiStarted);D->SetNumberField(TEXT("ui_missing"),UiMissing);D->SetArrayField(TEXT("ui_events"),UiHistory);
    return D;
}
