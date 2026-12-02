#include "DragonSpellVfx.h"
#include "DragonActionVfx.h"
#include "LevelSequenceActor.h"
#include "Animation/SkeletalMeshActor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/SpotLightComponent.h"
#include "Components/RectLightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Dom/JsonObject.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace {
void SetLight(ULightComponentBase* Component,float Intensity,float Scattering)
{
    if(auto* Light=Cast<ULightComponent>(Component))
    {Light->SetIntensity(Intensity);Light->SetVolumetricScatteringIntensity(Scattering);}
    else if(auto* Sky=Cast<USkyLightComponent>(Component))
    {Sky->SetIntensity(Intensity);Sky->SetVolumetricScatteringIntensity(Scattering);}
}
float EffectiveScattering(const FDragonSpellEnvironmentLight& Saved)
{
    if(Saved.bFallbackLocal||Saved.OriginalScattering<=0.f)
        return Saved.OriginalScattering*FMath::Clamp(Saved.SourceScattering,0.f,1.f);
    return Saved.SourceScattering;
}
double ExpectedDimmedIntensity(const FDragonSpellEnvironmentLight& Saved,double EvalFrame)
{
    const double Ratio=Saved.SourceIntensity>0.f?Saved.Curve.AtFrame(EvalFrame)/double(Saved.SourceIntensity):1.0;
    return FMath::Max(0.0,double(Saved.LiveBaseIntensity)*Ratio);
}
}

bool UDragonSpellVfx::PrepareEnvironment(FString& Error)
{
    if(EnvironmentPostTickHandle.IsValid())
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(EnvironmentPostTickHandle);
        EnvironmentPostTickHandle.Reset();
    }
    EnvironmentLights.Empty();EnvironmentFogs.Empty();BodyDecals.Empty();bEnvironmentPrepared=false;
    if(!Data)return true;
    const TArray<TSharedPtr<FJsonValue>>* Rows=nullptr;
    if(!Data->TryGetArrayField(TEXT("environment_lights"),Rows))return true;
    if(Rows->Num()!=2){Error=TEXT("法術場景光曲線不完整");return false;}
    UWorld* World=GetWorld();
    if(!World){Error=TEXT("法術場景世界無效");return false;}

    struct FParsedLightRow
    {
        FString Kind;
        FDragonTeleportNativeCurve Curve;
        float SourceIntensity=1.f;
        float SourceScattering=0.f;
    };
    TArray<FParsedLightRow,TInlineAllocator<2>> ParsedRows;
    int32 DirectionalRowIndex=INDEX_NONE,SkyRowIndex=INDEX_NONE;
    for(int32 RowIdx=0;RowIdx<Rows->Num();++RowIdx)
    {
        const auto Row=(*Rows)[RowIdx]->AsObject();
        if(!Row){Error=TEXT("法術場景光曲線不完整");return false;}
        FParsedLightRow Parsed;
        Parsed.Kind=Row->GetStringField(TEXT("kind"));
        const TSharedPtr<FJsonObject>* CurveObj=nullptr;
        if(!Row->TryGetObjectField(TEXT("native_intensity_curve"),CurveObj)||!CurveObj||!Parsed.Curve.Read(*CurveObj,Error))
            return false;
        const double Source=Row->GetNumberField(TEXT("source_intensity")),Scattering=Row->GetNumberField(TEXT("volumetric_scattering_intensity"));
        if(!FMath::IsFinite(Source)||Source<=0||!FMath::IsFinite(Scattering)||Scattering<0)
        {Error=TEXT("法術原生環境光配置無效");return false;}
        Parsed.SourceIntensity=float(Source);
        Parsed.SourceScattering=float(Scattering);
        if(Parsed.Kind==TEXT("DirectionalLightComponent"))
        {
            if(DirectionalRowIndex!=INDEX_NONE){Error=TEXT("法術環境光被重複綁定");return false;}
            DirectionalRowIndex=RowIdx;
        }
        else if(Parsed.Kind==TEXT("SkyLightComponent"))
        {
            if(SkyRowIndex!=INDEX_NONE){Error=TEXT("法術環境光被重複綁定");return false;}
            SkyRowIndex=RowIdx;
        }
        else
        {
            Error=TEXT("法術未知環境光類別");return false;
        }
        ParsedRows.Add(MoveTemp(Parsed));
    }

    TSet<const AActor*> ExcludedRoots;
    auto AddExcludedHierarchy=[&](const AActor* Root)
    {
        if(!Root)return;
        ExcludedRoots.Add(Root);
        TArray<AActor*> Attached;
        const_cast<AActor*>(Root)->GetAttachedActors(Attached,true,true);
        for(const AActor* Child:Attached)if(Child)ExcludedRoots.Add(Child);
    };
    AddExcludedHierarchy(GetOwner());
    AddExcludedHierarchy(Caster.Get());
    AddExcludedHierarchy(Target.Get());
    AddExcludedHierarchy(SequenceActor.Get());
    for(const auto& E:Effects)AddExcludedHierarchy(E.Actor.Get());
    if(MissVariant)
    {
        AddExcludedHierarchy(MissVariant->SequenceActor.Get());
        for(const auto& E:MissVariant->Effects)AddExcludedHierarchy(E.Actor.Get());
    }

    auto IsExcludedActor=[&](const AActor* Actor)->bool
    {
        if(!IsValid(Actor)||Actor->IsHidden())return true;
        if(Actor->IsA<ASkeletalMeshActor>()||Actor->IsA<ALevelSequenceActor>())return true;
        if(Actor->FindComponentByClass<UDragonSpellVfx>()||Actor->FindComponentByClass<UDragonActionVfx>())return true;
        for(const AActor* Cur=Actor;Cur;Cur=Cur->GetAttachParentActor())
            if(ExcludedRoots.Contains(Cur))return true;
        for(const AActor* Cur=Actor;Cur;Cur=Cur->GetOwner())
            if(ExcludedRoots.Contains(Cur))return true;
        return false;
    };

    auto BindComponent=[&](ULightComponentBase* Component,const FParsedLightRow& Row,bool bFallback)->bool
    {
        if(!Component||!Component->IsVisible()||!Component->bAffectsWorld)return true;
        if(EnvironmentLights.ContainsByPredicate([&](const auto& L){return L.Component==Component;}))
        {Error=TEXT("法術環境光被重複綁定");return false;}
        FDragonSpellEnvironmentLight Saved;
        Saved.Component=Component;
        Saved.Curve=Row.Curve;
        Saved.OriginalIntensity=Component->Intensity;
        Saved.OriginalScattering=Component->VolumetricScatteringIntensity;
        Saved.LiveBaseIntensity=Component->Intensity;
        Saved.LastAppliedIntensity=Component->Intensity;
        Saved.SourceIntensity=Row.SourceIntensity;
        Saved.SourceScattering=Row.SourceScattering;
        Saved.bFallbackLocal=bFallback;
        Saved.bHasApplied=false;
        EnvironmentLights.Add(MoveTemp(Saved));
        return true;
    };

    int32 BoundDirectionalCount=0;
    for(int32 RowIdx=0;RowIdx<ParsedRows.Num();++RowIdx)
    {
        const auto& Row=ParsedRows[RowIdx];
        for(TActorIterator<AActor> It(World);It;++It)
        {
            AActor* Actor=*It;
            if(IsExcludedActor(Actor))continue;
            if(Row.Kind==TEXT("DirectionalLightComponent"))
            {
                TInlineComponentArray<UDirectionalLightComponent*> Components(Actor);
                for(auto* Comp:Components)
                {
                    const int32 PrevNum=EnvironmentLights.Num();
                    if(!BindComponent(Comp,Row,false))
                    {EnvironmentLights.Empty();return false;}
                    if(EnvironmentLights.Num()>PrevNum)++BoundDirectionalCount;
                }
            }
            else if(Row.Kind==TEXT("SkyLightComponent"))
            {
                TInlineComponentArray<USkyLightComponent*> Components(Actor);
                for(auto* Comp:Components)
                    if(!BindComponent(Comp,Row,false))
                    {EnvironmentLights.Empty();return false;}
            }
        }
    }

    // Cave / indoor / corridor chapters (e.g. Ch10, Ch25, Ch26, Ch27) have no outdoor
    // DirectionalLightComponent and rely on scene PointLight / SpotLight / RectLight
    // actors for key, fill, rim, torch, and lava illumination. Dim those chapter lights
    // smoothly along the main DirectionalLight curve and skip empty light classes cleanly.
    if(BoundDirectionalCount==0&&DirectionalRowIndex!=INDEX_NONE)
    {
        const auto& FallbackRow=ParsedRows[DirectionalRowIndex];
        for(TActorIterator<AActor> It(World);It;++It)
        {
            AActor* Actor=*It;
            if(IsExcludedActor(Actor))continue;
            TInlineComponentArray<ULightComponent*> LocalLights(Actor);
            for(auto* Comp:LocalLights)
            {
                if(!Comp||Comp->IsA<UDirectionalLightComponent>())continue;
                if(Comp->IsA<UPointLightComponent>()||Comp->IsA<USpotLightComponent>()||Comp->IsA<URectLightComponent>())
                    if(!BindComponent(Comp,FallbackRow,true))
                    {EnvironmentLights.Empty();return false;}
            }
        }
    }

    // GS05/06/07 replace chapter fog with their authored volumetric actor.
    // GS10/11/12 only change light intensity and retain the chapter atmosphere.
    bool ReplaceFog=true;Data->TryGetBoolField(TEXT("environment_replace_fog"),ReplaceFog);
    int32 OwnedFog=0;
    TArray<UExponentialHeightFogComponent*> ChapterFogComponents;
    for(TActorIterator<AActor> It(World);It;++It)
    {
        AActor* Actor=*It;
        if(!IsValid(Actor))continue;
        TInlineComponentArray<UExponentialHeightFogComponent*> Fogs(Actor);
        for(auto* Fog:Fogs)
        {
            if(!Fog)continue;
            if(Effects.ContainsByPredicate([&](const auto& E){return E.Actor.Get()==Actor;}))
            {++OwnedFog;continue;}
            if(MissVariant&&MissVariant->Effects.ContainsByPredicate([&](const auto& E){return E.Actor.Get()==Actor;}))
                continue;
            if(ReplaceFog&&!Actor->IsHidden()&&Fog->IsVisible())ChapterFogComponents.Add(Fog);
        }
    }
    if(OwnedFog!=(ReplaceFog?1:0))
    {
        EnvironmentLights.Empty();
        Error=TEXT("法術原生體積霧演員缺失或重複");
        return false;
    }
    for(auto* Fog:ChapterFogComponents)
    {
        EnvironmentFogs.Add({Fog,Fog->IsVisible()});
        Fog->SetVisibility(false);
    }

    TArray<AActor*> Bodies;
    for(auto* Body:{Caster.Get(),Target.Get()})if(Body)
    {
        Bodies.AddUnique(Body);TArray<AActor*> Attached;Body->GetAttachedActors(Attached,true,true);
        for(auto* Actor:Attached)if(Actor)Bodies.AddUnique(Actor);
    }
    for(auto* Body:Bodies)
    {
        TInlineComponentArray<UPrimitiveComponent*> Components(Body);
        for(auto* Primitive:Components)if(Primitive)
        {BodyDecals.Add({Primitive,bool(Primitive->bReceivesDecals)});Primitive->SetReceivesDecals(false);}
    }

    bEnvironmentPrepared=true;
    EnvironmentPostTickHandle=FWorldDelegates::OnWorldPostActorTick.AddWeakLambda(
        this,[this](UWorld* TickWorld,ELevelTick,float)
        {
            if(bEnvironmentPrepared&&!bStopped&&TickWorld&&TickWorld==GetWorld())
                UpdateEnvironment();
        });
    return true;
}

void UDragonSpellVfx::UpdateEnvironment()
{
    const double EvalFrame=Frame+NativeStartFrame;
    for(auto& Saved:EnvironmentLights)if(auto* Component=Saved.Component.Get())
    {
        if(Saved.bHasApplied&&Component->Intensity!=Saved.LastAppliedIntensity)
            Saved.LiveBaseIntensity=Component->Intensity;
        const float DesiredIntensity=float(ExpectedDimmedIntensity(Saved,EvalFrame));
        SetLight(Component,DesiredIntensity,EffectiveScattering(Saved));
        Saved.LastAppliedIntensity=Component->Intensity;
        Saved.bHasApplied=true;
    }
}

void UDragonSpellVfx::RestoreEnvironment()
{
    if(EnvironmentPostTickHandle.IsValid())
    {
        FWorldDelegates::OnWorldPostActorTick.Remove(EnvironmentPostTickHandle);
        EnvironmentPostTickHandle.Reset();
    }
    for(const auto& Saved:EnvironmentLights)if(auto* Component=Saved.Component.Get())
        SetLight(Component,Saved.OriginalIntensity,Saved.OriginalScattering);
    for(const auto& Saved:EnvironmentFogs)if(auto* Component=Saved.Component.Get())
        Component->SetVisibility(Saved.bVisible);
    for(const auto& Saved:BodyDecals)if(auto* Component=Saved.Component.Get())
        Component->SetReceivesDecals(Saved.bReceivesDecals);
#if !UE_BUILD_SHIPPING
    if((bEnvironmentPrepared||!EnvironmentLights.IsEmpty())&&Data&&FParse::Param(FCommandLine::Get(),TEXT("DragonComponentAudit")))
    {
        auto Check=MakeShared<FJsonObject>();bool Restored=true;int32 Lights=0,Fogs=0,Decals=0;
        for(const auto& S:EnvironmentLights)if(auto* C=S.Component.Get())
        {++Lights;Restored&=C->Intensity==S.OriginalIntensity&&C->VolumetricScatteringIntensity==S.OriginalScattering;}
        for(const auto& S:EnvironmentFogs)if(auto* C=S.Component.Get()){++Fogs;Restored&=C->IsVisible()==S.bVisible;}
        for(const auto& S:BodyDecals)if(auto* C=S.Component.Get()){++Decals;Restored&=bool(C->bReceivesDecals)==S.bReceivesDecals;}
        Restored&=Lights==EnvironmentLights.Num()&&Fogs==EnvironmentFogs.Num()&&Decals==BodyDecals.Num();
        Check->SetBoolField(TEXT("restored"),Restored);Check->SetNumberField(TEXT("lights"),Lights);Check->SetNumberField(TEXT("fogs"),Fogs);Check->SetNumberField(TEXT("decals"),Decals);
        FString Text;FJsonSerializer::Serialize(Check,TJsonWriterFactory<TCHAR,TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
        int32 SpellId=-1;Data->TryGetNumberField(TEXT("spell"),SpellId);
        UE_LOG(LogTemp,Display,TEXT("GS%02d_ENVIRONMENT_RESTORE %s"),SpellId,*Text);
    }
#endif
    EnvironmentLights.Empty();EnvironmentFogs.Empty();BodyDecals.Empty();bEnvironmentPrepared=false;
}

bool UDragonSpellVfx::PrepareEnvironmentForAudit(
    const TSharedPtr<FJsonObject>& Definition,
    ASkeletalMeshActor* InCaster,
    ASkeletalMeshActor* InTarget,
    const TArray<AActor*>& SpellOwnedEffectActors,
    FString& Error)
{
    Data=Definition;
    Caster=InCaster;
    Target=InTarget;
    Frame=0.0;
    NativeStartFrame=0.0;
    bStopped=false;
    Effects.Empty();
    for(AActor* EffectActor:SpellOwnedEffectActors)
    {
        if(!EffectActor)continue;
        FDragonSpellActor Entry;
        Entry.Actor=EffectActor;
        auto Def=MakeShared<FJsonObject>();
        Def->SetStringField(TEXT("label"),EffectActor->GetName());
        Entry.Definition=Def;
        Effects.Add(MoveTemp(Entry));
    }
    if(!PrepareEnvironment(Error))return false;
    UpdateEnvironment();
    return true;
}

void UDragonSpellVfx::StepEnvironmentForAudit(double InFrame,double InNativeStartFrame)
{
    Frame=InFrame;
    NativeStartFrame=InNativeStartFrame;
    UpdateEnvironment();
}

TSharedRef<FJsonObject> UDragonSpellVfx::EnvironmentDiagnostics()const
{
    auto Out=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Lights,Fogs,Decals,SpellFogs,SpellLights;
    const double EvalFrame=Frame+NativeStartFrame;
    for(const auto& Saved:EnvironmentLights)if(auto* Component=Saved.Component.Get())
    {
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("component"),Component->GetPathName());
        Row->SetStringField(TEXT("kind"),Component->GetClass()->GetName());
        Row->SetBoolField(TEXT("fallback_local"),Saved.bFallbackLocal);
        Row->SetNumberField(TEXT("intensity"),Component->Intensity);Row->SetNumberField(TEXT("original_intensity"),Saved.OriginalIntensity);
        Row->SetNumberField(TEXT("live_base_intensity"),Saved.LiveBaseIntensity);
        Row->SetNumberField(TEXT("expected_intensity"),ExpectedDimmedIntensity(Saved,EvalFrame));
        Row->SetNumberField(TEXT("volumetric_scattering"),Component->VolumetricScatteringIntensity);
        Lights.Add(MakeShared<FJsonValueObject>(Row));
    }
    for(const auto& Saved:EnvironmentFogs)if(auto* Component=Saved.Component.Get())
    {
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("component"),Component->GetPathName());
        Row->SetBoolField(TEXT("visible"),Component->IsVisible());Row->SetBoolField(TEXT("original_visible"),Saved.bVisible);Fogs.Add(MakeShared<FJsonValueObject>(Row));
    }
    for(const auto& Saved:BodyDecals)if(auto* Component=Saved.Component.Get())
    {
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("component"),Component->GetPathName());
        Row->SetBoolField(TEXT("receives_decals"),Component->bReceivesDecals);Row->SetBoolField(TEXT("original_receives_decals"),Saved.bReceivesDecals);Decals.Add(MakeShared<FJsonValueObject>(Row));
    }
    for(const auto& E:Effects)if(auto* Actor=E.Actor.Get())
    {
        if(auto* Fog=Actor->FindComponentByClass<UExponentialHeightFogComponent>())
        {
            auto Row=MakeShared<FJsonObject>();Row->SetBoolField(TEXT("visible"),Fog->IsVisible()&&!Actor->IsHidden());
            Row->SetBoolField(TEXT("volumetric"),Fog->bEnableVolumetricFog);Row->SetNumberField(TEXT("density"),Fog->FogDensity);
            Row->SetNumberField(TEXT("height_falloff"),Fog->FogHeightFalloff);Row->SetNumberField(TEXT("distance"),Fog->VolumetricFogDistance);
            SpellFogs.Add(MakeShared<FJsonValueObject>(Row));
        }
        if(auto* Light=Actor->FindComponentByClass<UPointLightComponent>())
        {
            auto Row=MakeShared<FJsonObject>();
            Row->SetStringField(TEXT("label"),E.Definition?E.Definition->GetStringField(TEXT("label")):Actor->GetName());
            Row->SetNumberField(TEXT("intensity"),Light->Intensity);Row->SetNumberField(TEXT("volumetric_scattering"),Light->VolumetricScatteringIntensity);
            SpellLights.Add(MakeShared<FJsonValueObject>(Row));
        }
    }
    Out->SetArrayField(TEXT("lights"),Lights);Out->SetArrayField(TEXT("chapter_fogs"),Fogs);Out->SetArrayField(TEXT("bodies"),Decals);
    Out->SetArrayField(TEXT("spell_fogs"),SpellFogs);Out->SetArrayField(TEXT("spell_lights"),SpellLights);return Out;
}
