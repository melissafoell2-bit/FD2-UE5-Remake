#include "DragonResidencySubsystem.h"
#include "Engine/AssetManager.h"
#include "Engine/StreamableManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"

bool UDragonResidencySubsystem::RequestManifest(FName Scope,const FString& File,EDragonResidencyTier Tier)
{
    FString Text;TSharedPtr<FJsonObject> Json;
    if(!FFileHelper::LoadFileToString(Text,*(FPaths::ProjectContentDir()/TEXT("Remake/Data")/File)) ||
       !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Json) || !Json.IsValid())
    {Release(Scope);Leases.Add(Scope).Failure=TEXT("无法读取资源清单：")+File;return false;}
    const TArray<TSharedPtr<FJsonValue>>* Values=nullptr;
    if(!Json->TryGetArrayField(TEXT("assets"),Values))
    {Release(Scope);Leases.Add(Scope).Failure=TEXT("资源清单缺少 assets：")+File;return false;}
    TArray<FSoftObjectPath> Paths;
    for(const auto& V:*Values){FSoftObjectPath P(V->AsString());if(P.IsValid())Paths.AddUnique(P);}
    return Request(Scope,Paths,Tier);
}

void UDragonResidencySubsystem::PopulateCacheForPaths(const TArray<FSoftObjectPath>& Paths)const
{
    for(const FSoftObjectPath& P:Paths)
    {
        if(!P.IsValid())continue;
        if(const TWeakObjectPtr<UObject>* Found=ResolvedCache.Find(P);Found && Found->IsValid())continue;
        if(UObject* Obj=P.ResolveObject())ResolvedCache.Add(P,Obj);
    }
}

void UDragonResidencySubsystem::PruneStaleCacheEntries()const
{
    for(auto It=ResolvedCache.CreateIterator();It;++It)
        if(!It.Value().IsValid())It.RemoveCurrent();
}

UObject* UDragonResidencySubsystem::ResolveCached(const FSoftObjectPath& Path)const
{
    if(!Path.IsValid())return nullptr;
    if(const TWeakObjectPtr<UObject>* Found=ResolvedCache.Find(Path))
    {
        if(UObject* Cached=Found->Get())return Cached;
    }
    if(UObject* Obj=Path.ResolveObject())
    {
        ResolvedCache.Add(Path,Obj);
        return Obj;
    }
    return nullptr;
}

int32 UDragonResidencySubsystem::CachedObjectCount()const
{
    PruneStaleCacheEntries();
    return ResolvedCache.Num();
}

bool UDragonResidencySubsystem::Request(FName Scope,const TArray<FSoftObjectPath>& Assets,EDragonResidencyTier Tier,int32 Priority)
{
    // Identical requests reuse their lease; switching previews cancels old work.
    if(const auto* L=Leases.Find(Scope);L && L->Paths==Assets && L->Failure.IsEmpty())return true;
    Release(Scope);
    auto& L=Leases.Add(Scope);L.Tier=Tier;L.Paths=Assets;L.Started=FPlatformTime::Seconds();
    if(Assets.IsEmpty())return true;
    bool bAllResolved=true;
    for(const auto& P:Assets)
    {
        if(UObject* Existing=ResolveCached(P)){(void)Existing;}
        else{bAllResolved=false;break;}
    }
    if(bAllResolved)
    {
        L.Handle=UAssetManager::GetStreamableManager().RequestSyncLoad(Assets,false,Scope.ToString());
        PopulateCacheForPaths(Assets);
    }
    else
    {
        TWeakObjectPtr<UDragonResidencySubsystem> Weak(this);
        TArray<FSoftObjectPath> Captured=Assets;
        L.Handle=UAssetManager::GetStreamableManager().RequestAsyncLoad(
            Assets,
            FStreamableDelegate::CreateLambda([Weak,Captured=MoveTemp(Captured)]()
            {
                if(const UDragonResidencySubsystem* Self=Weak.Get())
                    Self->PopulateCacheForPaths(Captured);
            }),
            Priority,false,false,Scope.ToString());
    }
    if(!L.Handle){L.Failure=TEXT("无法创建资源加载请求：")+Scope.ToString();return false;}
    return true;
}
FString UDragonResidencySubsystem::Error(FName Scope)const
{
    const auto* L=Leases.Find(Scope);if(!L)return TEXT("资源范围未申请：")+Scope.ToString();
    if(!L->Failure.IsEmpty())return L->Failure;
    if(L->Handle && L->Handle->WasCanceled())return TEXT("资源加载已取消：")+Scope.ToString();
    if(L->Handle && L->Handle->HasLoadCompleted())
    {
        for(const auto& P:L->Paths)if(!ResolveCached(P))return TEXT("资源缺失：")+P.ToString();
    }
    return {};
}
bool UDragonResidencySubsystem::IsReady(FName Scope)const
{
    const auto* L=Leases.Find(Scope);
    return L && Error(Scope).IsEmpty() && (L->Paths.IsEmpty() || (L->Handle && L->Handle->HasLoadCompleted()));
}
float UDragonResidencySubsystem::Progress(FName Scope)const
{
    const auto* L=Leases.Find(Scope);return !L?0.f:(L->Paths.IsEmpty()?1.f:(L->Handle?L->Handle->GetProgress():0.f));
}
void UDragonResidencySubsystem::Release(FName Scope)
{
    if(auto* L=Leases.Find(Scope);L && L->Handle)
    {if(!L->Handle->HasLoadCompleted())L->Handle->CancelHandle();else L->Handle->ReleaseHandle();}
    Leases.Remove(Scope);
    PruneStaleCacheEntries();
}
void UDragonResidencySubsystem::ReleaseTier(EDragonResidencyTier Tier)
{
    TArray<FName> Names;for(const auto& P:Leases)if(P.Value.Tier==Tier)Names.Add(P.Key);
    for(FName N:Names)Release(N);
}
void UDragonResidencySubsystem::Deinitialize()
{
    TArray<FName> Names;Leases.GetKeys(Names);
    for(FName N:Names)Release(N);
    ResolvedCache.Empty();
    Super::Deinitialize();
}
FString UDragonResidencySubsystem::Diagnostics()const
{
    auto Root=MakeShared<FJsonObject>();
    for(const auto& P:Leases){auto O=MakeShared<FJsonObject>();O->SetNumberField(TEXT("tier"),int32(P.Value.Tier));O->SetNumberField(TEXT("assets"),P.Value.Paths.Num());O->SetNumberField(TEXT("progress"),Progress(P.Key));O->SetBoolField(TEXT("ready"),IsReady(P.Key));O->SetStringField(TEXT("error"),Error(P.Key));Root->SetObjectField(P.Key.ToString(),O);}
    FString Text;FJsonSerializer::Serialize(Root,TJsonWriterFactory<>::Create(&Text));return Text;
}

UObject* DragonResolveOrLoadRaw(const UGameInstance* GI,const FString& ObjectPathStr)
{
    if(ObjectPathStr.IsEmpty())return nullptr;
    FString Normalized=ObjectPathStr;
    if(!Normalized.Contains(TEXT(".")))Normalized+=TEXT(".")+FPaths::GetBaseFilename(Normalized);
    const FSoftObjectPath SoftPath(Normalized);
    if(!SoftPath.IsValid())return nullptr;
    if(GI)
    {
        if(const UDragonResidencySubsystem* Residency=GI->GetSubsystem<UDragonResidencySubsystem>())
        {
            if(UObject* Hit=Residency->ResolveCached(SoftPath))return Hit;
        }
    }
    if(UObject* Existing=SoftPath.ResolveObject())return Existing;
    return SoftPath.TryLoad();
}
