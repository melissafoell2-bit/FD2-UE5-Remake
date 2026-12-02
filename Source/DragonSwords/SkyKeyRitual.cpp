// 天空之钥合成演出（第 21 章结尾，原版 0x21A7E 的 3D 版）。
// 全部资产路径统一从 Content/Remake/Data/sky-key.json（/Game/Shared/... 去重资产池）读取。
#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "DragonResidencySubsystem.h"
#include "DragonSettings.h"
#include "Animation/AnimSequence.h"
#include "Animation/SkeletalMeshActor.h"
#include "Camera/PlayerCameraManager.h"
#include "CineCameraActor.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProfilingDebugging/CsvProfiler.h"
#include "Sound/SoundBase.h"

namespace
{
	constexpr float TGems = 1.0f, TGemStep = 0.28f;
	constexpr float TBadge = 2.8f, DBadge = 2.0f;
	constexpr float TFly = 5.0f, TFlyStep = 0.25f, DFly = 0.75f;
	constexpr float TWhite = 7.0f, TCut = 7.5f;
	constexpr float DClose = 3.4f;
	constexpr float TFlash = TCut + DClose;
	constexpr float TBack = TFlash + 0.1f;
	constexpr float DDesc = 3.2f;
	constexpr float TEnd = TBack + DDesc + 0.3f;
	constexpr float KeyScaleMap = 0.85f, KeyScaleFinal = 0.62f, GemScaleLoose = 2.0f, RingR = 95.f;
	const FVector HiSpot(0.f, 0.f, 60000.f);

	float Ease(float X) { X = FMath::Clamp(X, 0.f, 1.f); return X * X * (3.f - 2.f * X); }
	float EaseOut3(float X) { X = FMath::Clamp(X, 0.f, 1.f); return 1.f - FMath::Pow(1.f - X, 3.f); }

	FLinearColor GemColor(const FString& N)
	{
		if (N == TEXT("green")) return FLinearColor(0.35f, 0.85f, 0.10f);
		if (N == TEXT("red")) return FLinearColor(1.f, 0.08f, 0.10f);
		if (N == TEXT("lightblue")) return FLinearColor(0.45f, 0.65f, 1.f);
		if (N == TEXT("darkblue")) return FLinearColor(0.10f, 0.25f, 0.9f);
		return FLinearColor(0.85f, 0.92f, 1.f);
	}

	APointLight* MakeLight(UWorld* W, const FVector& P, float Radius, const FLinearColor& Col, float SrcRadius = 0.f)
	{
		FActorSpawnParameters SP;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		APointLight* L = W->SpawnActor<APointLight>(P, FRotator::ZeroRotator, SP);
		if (!L) return nullptr;
		UPointLightComponent* C = L->PointLightComponent;
		C->SetMobility(EComponentMobility::Movable);
		C->SetIntensityUnits(ELightUnits::Candelas);
		C->SetIntensity(0.f);
		C->SetAttenuationRadius(Radius);
		C->SetLightColor(Col);
		C->SetCastShadows(false);
		C->SetSourceRadius(SrcRadius);
		return L;
	}

	AStaticMeshActor* MakeMesh(UWorld* W, UStaticMesh* M, UMaterialInterface* Mat, bool bShadow, bool bMaskUnitSilhouette = true)
	{
		FActorSpawnParameters SP;
		SP.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AStaticMeshActor* A = W->SpawnActor<AStaticMeshActor>(FVector(0, 0, -100000), FRotator::ZeroRotator, SP);
		A->SetMobility(EComponentMobility::Movable);
		UStaticMeshComponent* C = A->GetStaticMeshComponent();
		C->SetStaticMesh(M);
		if (Mat) C->SetMaterial(0, Mat);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(bShadow);
		// 写入 CustomDepth 且 Stencil=0：让天空之钥与五颗宝石在深度测试中遮蔽身后人物的 CustomDepth，
		// 防止各章后处理材质 M??c_PP_UnitSilhouette 把希尔法（或身后角色）的阵营半透明剪影画到天空之钥表面。
		if (bMaskUnitSilhouette)
		{
			C->SetRenderCustomDepth(true);
			C->SetCustomDepthStencilValue(0);
		}
		A->SetActorHiddenInGame(true);
		return A;
	}
}

int32 AStoryDirector::FindSilvaUnitIndex() const
{
	for (int32 I = 0; I < Units.Num(); ++I)
	{
		const FStoryUnit& U = Units[I];
		if (U.Form == 24 && !U.bRetired && U.Actor.IsValid() && !U.Actor->IsHidden())
		{
			return I;
		}
	}
	for (int32 I = 0; I < Units.Num(); ++I)
	{
		if (Units[I].Form == 24 && Units[I].Actor.IsValid()) return I;
	}
	if (const int32* Found = TacticalSlots.Find(16))
	{
		if (Units.IsValidIndex(*Found) && Units[*Found].Actor.IsValid()) return *Found;
	}
	return Units.IsValidIndex(16) && Units[16].Actor.IsValid() ? 16 : -1;
}

void AStoryDirector::PrepareKey()
{
	if (KeyGold.IsValid()) return;
	UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>();
	UWorld* W = GetWorld();
	if (!GI || !GI->SkyKeyData || !W) return;
	const TSharedPtr<FJsonObject> Lay = GI->SkyKeyData;

	UStaticMesh* MGold = DragonResolveOrLoad<UStaticMesh>(GI, GI->SkyKeyAssetPath(TEXT("gold_mesh")));
	UStaticMesh* MMain = DragonResolveOrLoad<UStaticMesh>(GI, GI->SkyKeyAssetPath(TEXT("gem_main_mesh")));
	UStaticMesh* MSmall = DragonResolveOrLoad<UStaticMesh>(GI, GI->SkyKeyAssetPath(TEXT("gem_small_mesh")));
	UMaterialInterface* GoldMat = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(TEXT("gold_mat")));
	UMaterialInterface* SmallMat = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(TEXT("gem_small_mi")));
	UMaterialInterface* DishMat = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(TEXT("socket_mat")));
	if (!MGold || !MMain || !MSmall) return;
	Keep.Add(MGold); Keep.Add(MMain); Keep.Add(MSmall);
	if (GoldMat) Keep.Add(GoldMat);
	if (SmallMat) Keep.Add(SmallMat);
	if (DishMat) Keep.Add(DishMat);

	if (!EntrySound)
	{
		const FString EntryPath = GI->SkyKeyAssetPath(TEXT("sfx_entry95"));
		if (!EntryPath.IsEmpty())
		{
			EntrySound = DragonResolveOrLoad<USoundBase>(GI, EntryPath);
			if (EntrySound) Keep.Add(EntrySound);
		}
	}

	AStaticMeshActor* Gold = MakeMesh(W, MGold, GoldMat, false);
	KeyGold = Gold;
	KeyGems.Reset();
	KeySmall.Reset();
	KeyStudio.Reset();
	CircleLamps.Reset();

	const FAttachmentTransformRules Rel = FAttachmentTransformRules::KeepRelativeTransform;
	for (const TSharedPtr<FJsonValue>& V : Lay->GetArrayField(TEXT("main")))
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		const FString Nm = O->GetStringField(TEXT("name"));
		UMaterialInterface* Mat = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(FString::Printf(TEXT("gem_%s_mi"), *Nm)));
		if (Mat) Keep.Add(Mat);
		FKeyGem G;
		G.Local = FVector(O->GetNumberField(TEXT("x")), O->GetNumberField(TEXT("y")), O->GetNumberField(TEXT("z")));
		G.Angle = FMath::RadiansToDegrees(FMath::Atan2(G.Local.Z, G.Local.X));
		AStaticMeshActor* On = MakeMesh(W, MMain, Mat, false);
		On->AttachToActor(Gold, Rel);
		On->SetActorRelativeLocation(G.Local);
		On->SetActorRelativeRotation(FRotator::ZeroRotator);
		On->SetActorRelativeScale3D(FVector(1.f));
		G.OnKey = On;

		AStaticMeshActor* Dish = MakeMesh(W, MMain, DishMat, false);
		Dish->AttachToActor(Gold, Rel);
		Dish->SetActorRelativeLocation(FVector(G.Local.X, 2.2f, G.Local.Z));
		Dish->SetActorRelativeRotation(FRotator::ZeroRotator);
		Dish->SetActorRelativeScale3D(FVector(1.f, 0.3f, 1.f));
		KeySmall.Add(Dish);
		G.Loose = MakeMesh(W, MMain, Mat, false);
		G.Light = MakeLight(W, FVector(0, 0, -100000), 220.f, GemColor(Nm));
		KeyGems.Add(G);
	}
	for (const TSharedPtr<FJsonValue>& V : Lay->GetArrayField(TEXT("small")))
	{
		const TSharedPtr<FJsonObject> O = V->AsObject();
		AStaticMeshActor* S = MakeMesh(W, MSmall, SmallMat, false);
		S->AttachToActor(Gold, Rel);
		S->SetActorRelativeLocation(FVector(O->GetNumberField(TEXT("x")), O->GetNumberField(TEXT("y")), O->GetNumberField(TEXT("z"))));
		S->SetActorRelativeRotation(FRotator(O->GetNumberField(TEXT("angle")), 0.f, 0.f));
		S->SetActorRelativeScale3D(FVector(1.f));
		KeySmall.Add(S);
	}

	UStaticMesh* MSphere = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	UMaterialInterface* MBlack = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(TEXT("black_mat")));
	if (MSphere) Keep.Add(MSphere);
	if (MBlack) Keep.Add(MBlack);
	AStaticMeshActor* Black = MakeMesh(W, MSphere, MBlack, false, false);
	UStaticMeshComponent* BC = Black->GetStaticMeshComponent();
	BC->bAffectDistanceFieldLighting = false;
	BC->bAffectDynamicIndirectLighting = false;
	BC->bVisibleInRayTracing = false;
	Black->SetActorLocation(HiSpot);
	Black->SetActorScale3D(FVector(60.f));
	KeyBlack = Black;

	KeyStudio.Add(MakeLight(W, HiSpot + FVector(-130, 220, 160), 1000.f, FLinearColor::White, 60.f));
	KeyStudio.Add(MakeLight(W, HiSpot + FVector(170, 180, -50), 1000.f, FLinearColor::White, 80.f));
	KeyGlow = MakeLight(W, FVector(0, 0, -100000), 500.f, FLinearColor(1.f, 0.92f, 0.75f));

	for (const TCHAR* K : {TEXT("gold_base_tex"), TEXT("gold_orm_tex"), TEXT("facet_tex"), TEXT("env_tex")})
	{
		const FString TexPath = GI->SkyKeyAssetPath(K);
		if (!TexPath.IsEmpty())
		{
			if (UTexture2D* T = DragonResolveOrLoad<UTexture2D>(GI, TexPath))
			{
				Keep.Add(T);
				T->SetForceMipLevelsToBeResident(1800.f);
			}
		}
	}

	CircleMid = nullptr;
	for (TActorIterator<AStaticMeshActor> It(W); It; ++It)
	{
		UStaticMeshComponent* C = It->GetStaticMeshComponent();
		const UStaticMesh* M = C ? C->GetStaticMesh() : nullptr;
		if (M && M->GetName().Contains(TEXT("CircleDisc")))
		{
			CircleMid = C->CreateDynamicMaterialInstance(0);
			if (CircleMid) Keep.Add(CircleMid);
		}
	}
	const FVector Ctr = CellToWorld(20.f, 12.f);
	for (TActorIterator<APointLight> It(W); It; ++It)
	{
		if (FVector::Dist2D(It->GetActorLocation(), Ctr) < 200.f && FMath::Abs(It->GetActorLocation().Z - 210.f) < 40.f)
		{
			CircleLamps.Add(*It);
		}
	}
}

void AStoryDirector::SetKeyVisible(bool bVisible)
{
	if (KeyGold.IsValid()) KeyGold->SetActorHiddenInGame(!bVisible);
	for (TWeakObjectPtr<AStaticMeshActor>& S : KeySmall)
	{
		if (S.IsValid()) S->SetActorHiddenInGame(!bVisible);
	}
	for (FKeyGem& G : KeyGems)
	{
		if (G.OnKey.IsValid()) G.OnKey->SetActorHiddenInGame(!(bVisible && G.bLanded));
	}
}

void AStoryDirector::SetCircleGlow(float K)
{
	if (CircleMid) CircleMid->SetScalarParameterValue(TEXT("Rest"), FMath::Lerp(0.02f, 1.5f, K));
	for (TWeakObjectPtr<APointLight>& L : CircleLamps)
	{
		if (L.IsValid()) L->PointLightComponent->SetIntensity(0.3f * K);
	}
}

void AStoryDirector::PlayCast()
{
	const int32 Idx = FindSilvaUnitIndex();
	if (!Units.IsValidIndex(Idx)) return;
	FStoryUnit& U = Units[Idx];
	if (U.Cast && U.Actor.IsValid())
	{
		U.Actor->GetSkeletalMeshComponent()->PlayAnimation(U.Cast, false);
		CastEnd = RitualT + U.Cast->GetPlayLength();
	}
}

void AStoryDirector::StartRitual()
{
	PrepareKey();
	RitualT = 0.f;
	KeyFloatT = -1.f;
	KeyHideT = -1.f;
	RitualStage = 0;
	CastCount = 0;
	CastEnd = -1.f;
	for (FKeyGem& G : KeyGems)
	{
		G.bShown = false;
		G.bLanded = false;
	}
}

void AStoryDirector::PlaceKeyFacingCamera(const FVector& P, float Scale, float SwayDeg)
{
	if (!KeyGold.IsValid() || !Cam.IsValid()) return;
	const FVector ToCam = -Cam->GetActorForwardVector();
	const FQuat Base(FRotationMatrix::MakeFromYZ(ToCam, Cam->GetActorUpVector()).Rotator());
	KeyGold->SetActorLocationAndRotation(P, Base * FQuat(FVector::UpVector, FMath::DegreesToRadians(SwayDeg)));
	KeyGold->SetActorScale3D(FVector(Scale));
}

void AStoryDirector::UpdateRitual(float Dt)
{
	RitualT += Dt * (bFast ? 4.f : 1.f);
	const float T = RitualT;
	static float QuitAt = -2.f;
	if (QuitAt < -1.f)
	{
		QuitAt = -1.f;
		FParse::Value(FCommandLine::Get(), TEXT("StoryQuitAt="), QuitAt);
	}
	if (QuitAt > 0.f && T > QuitAt)
	{
		QuitAt = -1.f;
		if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0)) PC->ConsoleCommand(TEXT("quit"));
	}

	const int32 SilvaIdx = FindSilvaUnitIndex();
	if (!Units.IsValidIndex(SilvaIdx) || !Units[SilvaIdx].Actor.IsValid() || !Cam.IsValid() || !KeyGold.IsValid())
	{
		RitualT = -1.f;
		bCamOverride = false;
		if (!bTactical) { Phase = EPhase::Run; ++Step; }
		return;
	}

	const float SfxGain = GetGameInstance() ? GetGameInstance()->GetSubsystem<UDragonSettings>()->SfxGain() : 1.f;
	FStoryUnit& U = Units[SilvaIdx];
	const FVector Foot = U.Actor->GetActorLocation();
	const FVector C = Foot + FVector(0, 0, 80);

	if (CastCount == 0 && T > 0.15f) { PlayCast(); ++CastCount; }
	if (CastCount == 1 && T > TFly - 0.5f) { PlayCast(); ++CastCount; }
	if (CastEnd > 0.f && T > CastEnd)
	{
		CastEnd = -1.f;
		if (U.Idle) U.Actor->GetSkeletalMeshComponent()->PlayAnimation(U.Idle, true);
	}

	const float CircleK = T < TBack ? Ease(T / 2.5f) : 1.f - Ease((T - TBack) / 2.5f);
	SetCircleGlow(CircleK);

	if (T < TCut)
	{
		const FVector Right = Cam->GetActorRightVector(), Up = Cam->GetActorUpVector(), ToCam = -Cam->GetActorForwardVector();
		const FVector BadgePos = C + Up * 150.f + ToCam * 30.f;
		if (T >= TBadge)
		{
			if (RitualStage == 0)
			{
				RitualStage = 1;
				SetKeyVisible(true);
				if (EntrySound) UGameplayStatics::PlaySound2D(this, EntrySound, 0.6f * SfxGain);
				LogSound(TEXT("entry95"));
			}
			const float E = EaseOut3((T - TBadge) / DBadge);
			PlaceKeyFacingCamera(BadgePos + Up * (1.f - E) * 620.f, KeyScaleMap, 26.f * FMath::Sin(T * 1.3f) * (1.f - 0.6f * E));
		}
		const FQuat Face(FRotationMatrix::MakeFromYZ(ToCam, Up).Rotator());
		const float Orbit = 40.f * (1.f - Ease((T - TGems) / (TFly - TGems)));
		for (int32 I = 0; I < KeyGems.Num(); ++I)
		{
			FKeyGem& G = KeyGems[I];
			if (!G.Loose.IsValid() || G.bLanded) continue;
			const float T0 = TGems + TGemStep * I;
			if (T < T0) continue;
			if (!G.bShown)
			{
				G.bShown = true;
				G.Loose->SetActorHiddenInGame(false);
				if (EntrySound) UGameplayStatics::PlaySound2D(this, EntrySound, 0.35f * SfxGain);
				LogSound(TEXT("entry95"));
			}
			const float Pop = EaseOut3((T - T0) / 0.35f);
			const float A = FMath::DegreesToRadians(G.Angle + Orbit);
			FVector P = C + Right * (RingR * FMath::Cos(A)) + Up * (RingR * FMath::Sin(A) + 12.f * FMath::Sin(T * 2.1f + I * 1.3f));
			float S = GemScaleLoose * Pop;
			const float Tf = TFly + TFlyStep * I;
			if (T >= Tf)
			{
				const float E = Ease((T - Tf) / DFly);
				const FVector To = KeyGold->GetTransform().TransformPosition(G.Local);
				P = FMath::Lerp(P, To, E) + Up * 45.f * FMath::Sin(PI * E);
				S = FMath::Lerp(S, KeyScaleMap, E);
				if (E >= 1.f)
				{
					G.bLanded = true;
					G.Loose->SetActorHiddenInGame(true);
					if (G.OnKey.IsValid()) G.OnKey->SetActorHiddenInGame(false);
					if (G.Light.IsValid()) G.Light->PointLightComponent->SetIntensity(0.f);
					if (EntrySound) UGameplayStatics::PlaySound2D(this, EntrySound, 0.5f * SfxGain);
					LogSound(TEXT("entry95"));
					continue;
				}
			}
			const FQuat Wob = FQuat(FVector::ForwardVector, FMath::DegreesToRadians(13.f * FMath::Sin(T * 1.7f + I)))
				* FQuat(FVector::UpVector, FMath::DegreesToRadians(13.f * FMath::Sin(T * 1.1f + I * 2.f)))
				* FQuat(FVector::RightVector, FMath::DegreesToRadians(T * 40.f + I * 70.f));
			G.Loose->SetActorLocationAndRotation(P - ToCam * 6.f * S, Face * Wob);
			G.Loose->SetActorScale3D(FVector(FMath::Max(S, 0.01f)));
			if (G.Light.IsValid())
			{
				G.Light->SetActorLocation(P + ToCam * 20.f);
				G.Light->PointLightComponent->SetIntensity(0.25f * Pop);
			}
		}
		if (T >= TFly)
		{
			if (KeyGlow.IsValid())
			{
				KeyGlow->SetActorLocation(KeyGold->GetActorLocation() + ToCam * 60.f);
				KeyGlow->PointLightComponent->SetIntensity(5.f * Ease((T - TFly) / (TCut - TFly)));
			}
			View.White = Ease((T - TWhite) / (TCut - TWhite));
		}
		return;
	}

	if (T < TBack)
	{
		if (RitualStage == 1)
		{
			RitualStage = 2;
			if (bPerf) { CSV_EVENT_GLOBAL(TEXT("STEP_900")); }
			for (FKeyGem& G : KeyGems)
			{
				G.bLanded = true;
				if (G.OnKey.IsValid()) G.OnKey->SetActorHiddenInGame(false);
				if (G.Loose.IsValid()) G.Loose->SetActorHiddenInGame(true);
				if (G.Light.IsValid()) G.Light->PointLightComponent->SetIntensity(0.f);
			}
			if (KeyGlow.IsValid()) KeyGlow->PointLightComponent->SetIntensity(0.f);
			if (KeyBlack.IsValid()) KeyBlack->SetActorHiddenInGame(false);
			if (KeyStudio.Num() >= 2)
			{
				if (KeyStudio[0].IsValid()) KeyStudio[0]->PointLightComponent->SetIntensity(19.f);
				if (KeyStudio[1].IsValid()) KeyStudio[1]->PointLightComponent->SetIntensity(7.f);
			}
			KeyGold->SetActorScale3D(FVector(1.f));
			bCamOverride = true;
			if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
			{
				if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
			}
		}
		const float P = FMath::Clamp((T - TCut) / DClose, 0.f, 1.f);
		const float E = EaseOut3(P);
		const FQuat Q = FQuat(FVector::UpVector, FMath::DegreesToRadians(-22.f * (1.f - E)))
			* FQuat(FVector::ForwardVector, FMath::DegreesToRadians(-50.f * (1.f - E)))
			* FQuat(FVector::RightVector, FMath::DegreesToRadians(-42.f * (1.f - E)));
		KeyGold->SetActorLocationAndRotation(HiSpot, Q);
		const float Dist = FMath::Exp(FMath::Lerp(FMath::Loge(46.f), FMath::Loge(600.f), E));
		const FVector Aim(FMath::Lerp(-14.f, 0.f, E), 0.f, FMath::Lerp(-8.f, 0.f, E));
		CamOvLoc = HiSpot + Aim + FVector(0.f, Dist, 0.f);
		CamOvRot = FVector(0.f, -1.f, 0.f).Rotation();
		CamOvFov = CamFov;
		View.White = T < TCut + 0.2f ? 1.f - Ease((T - TCut) / 0.2f) : (T >= TFlash ? 1.f : 0.f);
		return;
	}

	if (RitualStage == 2)
	{
		RitualStage = 3;
		if (bPerf) { CSV_EVENT_GLOBAL(TEXT("STEP_901")); }
		if (KeyBlack.IsValid()) KeyBlack->SetActorHiddenInGame(true);
		if (KeyStudio.Num() >= 2)
		{
			if (KeyStudio[0].IsValid()) KeyStudio[0]->PointLightComponent->SetIntensity(0.f);
			if (KeyStudio[1].IsValid()) KeyStudio[1]->PointLightComponent->SetIntensity(0.f);
		}
		bCamOverride = false;
		bCamSnap = true;
		if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
		{
			if (PC->PlayerCameraManager) PC->PlayerCameraManager->SetGameCameraCutThisFrame();
		}
		if (EntrySound) UGameplayStatics::PlaySound2D(this, EntrySound, 0.7f * SfxGain);
		LogSound(TEXT("entry95"));
	}

	View.White = 1.f - Ease((T - TBack) / 0.5f);
	const FVector Up = Cam->GetActorUpVector(), ToCam = -Cam->GetActorForwardVector();
	const float E = EaseOut3((T - TBack) / DDesc);
	const FVector Pf = Foot + FVector(0, 0, 58) + ToCam * 75.f;
	PlaceKeyFacingCamera(Pf + Up * (1.f - E) * 640.f, FMath::Lerp(KeyScaleMap, KeyScaleFinal, E), 30.f * FMath::Sin(T * 1.1f) * (1.f - 0.5f * E));
	if (T >= TEnd)
	{
		View.White = 0.f;
		KeyFloatT = T;
		RitualT = -1.f;
		bCamOverride = false;
		if (!bTactical)
		{
			Phase = EPhase::Run;
			++Step;
		}
	}
}

void AStoryDirector::UpdateKeyFloat(float Dt)
{
	if (KeyFloatT < 0.f) return;
	KeyFloatT += Dt;
	if (bTactical && !bLastStoryActive && KeyHideT < 0.f)
	{
		KeyHideT = 0.f;
	}
	const int32 SilvaIdx = FindSilvaUnitIndex();
	if (!Units.IsValidIndex(SilvaIdx) || !Units[SilvaIdx].Actor.IsValid() || !Cam.IsValid()) return;
	const FVector ToCam = -Cam->GetActorForwardVector();
	float S = KeyScaleFinal;
	if (KeyHideT >= 0.f)
	{
		KeyHideT += Dt;
		S *= FMath::Max(0.f, 1.f - Ease(KeyHideT / 0.5f));
		if (KeyHideT >= 0.5f)
		{
			SetKeyVisible(false);
			SetCircleGlow(0.f);
			KeyFloatT = -1.f;
			KeyHideT = -1.f;
			return;
		}
	}
	const FVector Pf = Units[SilvaIdx].Actor->GetActorLocation() + FVector(0, 0, 58.f + 4.f * FMath::Sin(KeyFloatT * 1.4f)) + ToCam * 75.f;
	PlaceKeyFacingCamera(Pf, FMath::Max(S, 0.01f), 15.f * FMath::Sin(KeyFloatT * 1.1f));
}
