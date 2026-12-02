// 后期章节剧情特效与结局叠层演出：震屏（0x22295）、闪白、光束（0x21D60）、人物闪烁（0x19A22）、传送（0x1F99B）、黄金城叠层与全员后日谈。
// 全部资产路径统一从 Content/Remake/Data/sky-key.json（/Game/Shared/... 去重资产池）读取。
#include "StoryDirector.h"
#include "DragonGameInstance.h"
#include "DragonResidencySubsystem.h"
#include "Animation/SkeletalMeshActor.h"
#include "CineCameraActor.h"
#include "Components/PointLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "TextureResource.h"

namespace
{
	constexpr float BeamHeight = 3200.f;
}

FVector AStoryDirector::UnitFoot(int32 Slot)
{
	int32 Idx = Slot;
	if (bTactical)
	{
		const int32* Found = TacticalSlots.Find(Slot);
		Idx = Found ? *Found : -1;
	}
	if (Units.IsValidIndex(Idx) && Units[Idx].Actor.IsValid()) return Units[Idx].Actor->GetActorLocation();
	return CamTarget;
}

void AStoryDirector::StartBeam(const FVector& Foot, float R0, float R1, float Dur, float FlashFrom, float Gain, const FLinearColor& Color, int32 TeleportSlot)
{
	EndBeam();
	UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>();
	if (!GI) return;
	UStaticMesh* Cyl = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	UStaticMesh* Pln = DragonResolveOrLoad<UStaticMesh>(GI, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UMaterialInterface* MC = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(TEXT("story_beam_mat")));
	UMaterialInterface* MR = DragonResolveOrLoad<UMaterialInterface>(GI, GI->SkyKeyAssetPath(TEXT("story_glow_mat")));
	if (!Cyl || !Pln || !MC || !MR)
	{
		UE_LOG(LogTemp, Warning, TEXT("Story: 光束资产缺失"));
		return;
	}
	Keep.Add(Cyl); Keep.Add(Pln); Keep.Add(MC); Keep.Add(MR);

	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AStaticMeshActor* A = GetWorld()->SpawnActor<AStaticMeshActor>(Foot, FRotator::ZeroRotator, P);
	AStaticMeshActor* B = GetWorld()->SpawnActor<AStaticMeshActor>(Foot + FVector(0, 0, 6), FRotator::ZeroRotator, P);
	for (AStaticMeshActor* X : {A, B})
	{
		X->SetMobility(EComponentMobility::Movable);
		UStaticMeshComponent* C = X->GetStaticMeshComponent();
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(false);
		C->bAffectDynamicIndirectLighting = false;
		C->bAffectDistanceFieldLighting = false;
	}
	A->GetStaticMeshComponent()->SetStaticMesh(Cyl);
	B->GetStaticMeshComponent()->SetStaticMesh(Pln);
	Beam = FBeamFx();
	Beam.ColumnMid = UMaterialInstanceDynamic::Create(MC, this);
	Beam.RingMid = UMaterialInstanceDynamic::Create(MR, this);
	Keep.Add(Beam.ColumnMid);
	Keep.Add(Beam.RingMid);
	A->GetStaticMeshComponent()->SetMaterial(0, Beam.ColumnMid);
	B->GetStaticMeshComponent()->SetMaterial(0, Beam.RingMid);
	Beam.ColumnMid->SetVectorParameterValue(TEXT("Color"), Color);
	Beam.RingMid->SetVectorParameterValue(TEXT("Color"), Color);
	Beam.ColumnMid->SetScalarParameterValue(TEXT("FootZ"), Foot.Z);
	Beam.ColumnMid->SetScalarParameterValue(TEXT("Height"), BeamHeight);
	Beam.Column = A;
	Beam.Ring = B;
	if (APointLight* L = GetWorld()->SpawnActor<APointLight>(Foot + FVector(0, 0, 160), FRotator::ZeroRotator, P))
	{
		L->PointLightComponent->SetMobility(EComponentMobility::Movable);
		L->PointLightComponent->SetIntensityUnits(ELightUnits::Candelas);
		L->PointLightComponent->SetIntensity(0.f);
		L->PointLightComponent->SetAttenuationRadius(FMath::Max(420.f, R1 * 3.f));
		L->PointLightComponent->SetLightColor(Color);
		L->PointLightComponent->SetCastShadows(false);
		Beam.Light = L;
	}
	Beam.Foot = Foot;
	Beam.T = 0.f;
	Beam.Dur = Dur;
	Beam.R0 = R0;
	Beam.R1 = R1;
	Beam.Gain = Gain;
	Beam.Height = BeamHeight;
	Beam.FlashFrom = FlashFrom;
	Beam.TeleportSlot = TeleportSlot;
}

void AStoryDirector::EndBeam()
{
	if (Beam.TeleportSlot >= 0)
	{
		const int32 Idx = bTactical ? (TacticalSlots.Find(Beam.TeleportSlot) ? *TacticalSlots.Find(Beam.TeleportSlot) : -1) : Beam.TeleportSlot;
		if (Units.IsValidIndex(Idx) && Units[Idx].Actor.IsValid())
		{
			Units[Idx].Actor->SetActorScale3D(FVector(Units[Idx].BaseScale));
		}
	}
	if (Beam.Column.IsValid()) Beam.Column->Destroy();
	if (Beam.Ring.IsValid()) Beam.Ring->Destroy();
	if (Beam.Light.IsValid()) Beam.Light->Destroy();
	Beam = FBeamFx();
	View.BeamA = 0.f;
}

void AStoryDirector::BuildWideBeam()
{
	int32 VX = 1920, VY = 1080;
	FVector2D Foot(VX * 0.5, VY * 0.62), Side = Foot + FVector2D(144.0, 0.0);
	if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
	{
		PC->GetViewportSize(VX, VY);
		const FVector Right = Cam.IsValid() ? Cam->GetActorRightVector() : FVector(0, 1, 0);
		FVector2D A, B;
		if (PC->ProjectWorldLocationToScreen(Beam.Foot, A) && PC->ProjectWorldLocationToScreen(Beam.Foot + Right * 100.f, B))
		{
			Foot = A;
			Side = B;
		}
	}
	const float Ry = FMath::Max(8.f, Beam.WidePx / 24.f * float(FVector2D::Distance(Foot, Side)));
	const float Rx = 1.6f * Ry;
	const int32 W = 480, H = 270;
	UTexture2D* T = UTexture2D::CreateTransient(W, H, PF_B8G8R8A8);
	if (!T) return;
	T->SRGB = true;
	T->Filter = TF_Bilinear;
	T->AddressX = TA_Clamp;
	T->AddressY = TA_Clamp;
	T->LODGroup = TEXTUREGROUP_UI;
	T->NeverStream = true;
	FTexture2DMipMap& Mip = T->GetPlatformData()->Mips[0];
	uint8* D = static_cast<uint8*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
	const auto Soft = [](float X) { return 1.f - FMath::SmoothStep(0.7f, 1.f, X); };
	constexpr float Layer = 0.32f;
	for (int32 Y = 0; Y < H; ++Y)
	{
		const float Dy = ((Y + 0.5f) / H * FMath::Max(VY, 1) - float(Foot.Y)) / Ry;
		for (int32 X = 0; X < W; ++X, D += 4)
		{
			const float Dx = FMath::Abs((X + 0.5f) / W * FMath::Max(VX, 1) - float(Foot.X)) / Rx;
			const float E = Layer * Soft(FMath::Sqrt(Dx * Dx + Dy * Dy));
			const float Second = Dy < 0.f ? Layer * Soft(Dx) : E;
			const float Alpha = 1.f - (1.f - E) * (1.f - Second);
			D[0] = 242; D[1] = 252; D[2] = 245;
			D[3] = uint8(FMath::Clamp(Alpha * 255.f + 0.5f, 0.f, 255.f));
		}
	}
	Mip.BulkData.Unlock();
	T->UpdateResource();
	Keep.Add(T);
	View.BeamTex = T;
}

UTexture2D* AStoryDirector::LoadUi(const FString& Name)
{
	UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>();
	if (!GI) return nullptr;
	FString Key;
	if (Name == TEXT("T_EndSky")) Key = TEXT("end_sky_tex");
	else if (Name == TEXT("T_EndCity")) Key = TEXT("end_city_tex");
	else if (Name == TEXT("T_TheEnd")) Key = TEXT("the_end_tex");
	else Key = Name;

	const FString Path = GI->SkyKeyAssetPath(Key);
	UTexture2D* T = Path.IsEmpty() ? nullptr : DragonResolveOrLoad<UTexture2D>(GI, Path);
	if (T)
	{
		T->Filter = TF_Trilinear;
		T->AddressX = TA_Clamp;
		T->AddressY = TA_Clamp;
		Keep.Add(T);
		T->SetForceMipLevelsToBeResident(3600.f);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("Story: 结局贴图 %s (%s) 加载失败"), *Name, *Path);
	}
	return T;
}

void AStoryDirector::OvFadeTo(float& Value, float To, float Sec)
{
	for (int32 I = OvFades.Num() - 1; I >= 0; --I)
	{
		if (OvFades[I].Value == &Value) OvFades.RemoveAt(I);
	}
	if (Sec <= 0.f)
	{
		Value = To;
		return;
	}
	FOvFade F;
	F.Value = &Value;
	F.From = Value;
	F.To = To;
	F.Dur = Sec;
	OvFades.Add(F);
}

void AStoryDirector::StartEpilogue(const TSharedPtr<FJsonObject>& S)
{
	EpPages.Reset();
	for (const TSharedPtr<FJsonValue>& V : S->GetArrayField(TEXT("pages"))) EpPages.Add(V->AsString());
	EpPage = 0;
	EpT = 0.f;
	EpSec = S->GetNumberField(TEXT("sec"));
	EpFull = EpPages.Num() ? EpPages[0] : FString();
	const FString Name = S->GetStringField(TEXT("name"));
	const FString Job = S->GetStringField(TEXT("job"));
	const int32 PortraitForm = S->GetIntegerField(TEXT("portrait"));
	View.EpName = FText::FromString(Name);
	View.EpJob = FText::FromString(Job);
	View.EpBody = FText::GetEmpty();
	View.EpPortrait = PortraitTex(PortraitForm, false, 0);
	View.EpA = 0.f;
	if (UDragonGameInstance* GI = GetGameInstance<UDragonGameInstance>())
	{
		GI->EndingStage = TEXT("epilogue");
		int32 CharId = -1;
		S->TryGetNumberField(TEXT("character_id"), CharId);
		GI->EndingEpilogueCharacter = CharId;
		GI->EndingEpilogueForm = PortraitForm;
		GI->EndingEpilogueName = Name;
		GI->EndingEpilogueJob = Job;
	}
	Phase = EPhase::Epilogue;
}

void AStoryDirector::UpdateEpilogue(float Dt)
{
	EpT += Dt;
	const float FadeIo = 0.35f;
	View.EpA = FMath::Min(FMath::Min(1.f, EpT / FadeIo), FMath::Max(0.f, (EpSec - EpT) / FadeIo));
	const int32 Chars = FMath::Clamp(int32(EpT * 22.f), 0, EpFull.Len());
	View.EpBody = FText::FromString(EpFull.Left(Chars));
	if (EpT >= EpSec)
	{
		if (++EpPage < EpPages.Num())
		{
			EpFull = EpPages[EpPage];
			EpT = 0.f;
			return;
		}
		View.EpA = 0.f;
		View.EpPortrait = nullptr;
		Phase = EPhase::Run;
		++Step;
	}
}

void AStoryDirector::UpdateFx(float Dt)
{
	for (int32 I = OvFades.Num() - 1; I >= 0; --I)
	{
		FOvFade& F = OvFades[I];
		F.T += Dt;
		*F.Value = FMath::Lerp(F.From, F.To, FMath::Clamp(F.T / F.Dur, 0.f, 1.f));
		if (F.T >= F.Dur) OvFades.RemoveAt(I);
	}
	if (View.OvSkyA > 0.f)
	{
		SkyDrift += Dt;
		View.OvSkyScale = 1.f + 0.0016f * SkyDrift;
		View.OvCityScale = View.OvSkyScale;
	}
	if (View.OvEndA > 0.f)
	{
		View.OvEndScale = FMath::FInterpTo(View.OvEndScale, 1.f, Dt, 0.75f);
	}
	else
	{
		View.OvEndScale = 1.035f;
	}
	if (ShakeLeft > 0.f)
	{
		ShakeLeft -= Dt;
		ShakeClock += Dt;
	}
	if (WhiteDur > 0.f && WhiteT < WhiteDur)
	{
		WhiteT += Dt;
		View.White = FMath::Lerp(WhiteFrom, WhiteTo, FMath::Clamp(WhiteT / WhiteDur, 0.f, 1.f));
	}
	if (BlinkLeft > 0.f)
	{
		BlinkLeft -= Dt;
		BlinkClock += Dt;
		const int32 BlinkIdx = bTactical ? (TacticalSlots.Find(BlinkSlot) ? *TacticalSlots.Find(BlinkSlot) : -1) : BlinkSlot;
		if (Units.IsValidIndex(BlinkIdx) && Units[BlinkIdx].Actor.IsValid())
		{
			USkeletalMeshComponent* SK = Units[BlinkIdx].Actor->GetSkeletalMeshComponent();
			SK->SetVisibility(BlinkLeft <= 0.f || (FMath::FloorToInt(BlinkClock / 0.055f) & 1) == 0, true);
		}
	}
	if (Beam.T < 0.f) return;
	Beam.T += Dt;
	const float K = FMath::Clamp(Beam.T / FMath::Max(Beam.Dur, 0.01f), 0.f, 1.f);
	if (Beam.TeleportSlot >= 0)
	{
		const float Grow = FMath::SmoothStep(0.f, 0.45f, K);
		const float Col = FMath::SmoothStep(0.3f, 0.55f, K) * (1.f - FMath::SmoothStep(0.85f, 1.f, K));
		const float R = Beam.R1 * (0.35f + 0.65f * Col);
		if (Beam.Column.IsValid())
		{
			Beam.Column->SetActorScale3D(FVector(R / 50.f, R / 50.f, Beam.Height / 100.f));
			Beam.Column->SetActorLocation(Beam.Foot + FVector(0, 0, Beam.Height * 0.5f));
		}
		if (Beam.ColumnMid) Beam.ColumnMid->SetScalarParameterValue(TEXT("Gain"), 3.f * Col);
		if (Beam.Ring.IsValid()) Beam.Ring->SetActorScale3D(FVector(Beam.R1 * 3.2f * Grow / 100.f));
		if (Beam.RingMid) Beam.RingMid->SetScalarParameterValue(TEXT("Gain"), 1.6f * Grow * (1.f - FMath::SmoothStep(0.85f, 1.f, K)));
		if (Beam.Light.IsValid()) Beam.Light->PointLightComponent->SetIntensity(2.f * Col);

		const int32 TeleIdx = bTactical ? (TacticalSlots.Find(Beam.TeleportSlot) ? *TacticalSlots.Find(Beam.TeleportSlot) : -1) : Beam.TeleportSlot;
		if (Units.IsValidIndex(TeleIdx) && Units[TeleIdx].Actor.IsValid())
		{
			FStoryUnit& U = Units[TeleIdx];
			if (Beam.bTeleportIn)
			{
				const float S = FMath::SmoothStep(0.45f, 0.72f, K);
				if (K >= 0.45f) U.Actor->SetActorHiddenInGame(false);
				U.Actor->SetActorScale3D(FVector(U.BaseScale * FMath::Max(S, 0.02f), U.BaseScale * FMath::Max(S, 0.02f), U.BaseScale * (1.f + 1.6f * (1.f - S))));
			}
			else
			{
				const float S = 1.f - FMath::SmoothStep(0.45f, 0.72f, K);
				U.Actor->SetActorScale3D(FVector(U.BaseScale * FMath::Max(S, 0.02f), U.BaseScale * FMath::Max(S, 0.02f), U.BaseScale * (1.f + 1.6f * (1.f - S))));
				if (K >= 0.72f && !U.bRetired)
				{
					U.bRetired = true;
					U.Actor->SetActorHiddenInGame(true);
				}
			}
		}
	}
	else
	{
		const float G = FMath::Clamp(Beam.T / 0.045f, 0.f, 1.f);
		const float R = FMath::Lerp(Beam.R0, Beam.R1, G);
		const float Flick = Beam.WidePx > 0.f ? 1.f : 0.9f + 0.1f * FMath::Sin(Beam.T * 90.f);
		if (Beam.WidePx > 0.f)
		{
			if (!Beam.bWideReady)
			{
				Beam.bWideReady = true;
				BuildWideBeam();
			}
			View.BeamA = G;
		}
		if (Beam.Column.IsValid())
		{
			Beam.Column->SetActorScale3D(FVector(R / 50.f, R / 50.f, Beam.Height / 100.f));
			Beam.Column->SetActorLocation(Beam.Foot + FVector(0, 0, Beam.Height * 0.5f));
		}
		if (Beam.ColumnMid) Beam.ColumnMid->SetScalarParameterValue(TEXT("Gain"), 3.5f * Beam.Gain * Flick);
		if (Beam.Ring.IsValid()) Beam.Ring->SetActorScale3D(FVector(R * 3.6f / 100.f));
		if (Beam.RingMid) Beam.RingMid->SetScalarParameterValue(TEXT("Gain"), 0.6f * Beam.Gain * Flick);
		if (Beam.Light.IsValid()) Beam.Light->PointLightComponent->SetIntensity(2.f * Flick);
		if (Beam.FlashFrom >= 0.f && Beam.T >= Beam.FlashFrom)
		{
			View.White = FMath::Clamp((Beam.T - Beam.FlashFrom) / FMath::Max(Beam.Dur - Beam.FlashFrom, 0.01f), 0.f, 1.f);
		}
	}
	if (Beam.T >= Beam.Dur)
	{
		const bool bWhiteEnd = Beam.bWhiteEnd && !Beam.bKeepWhite;
		EndBeam();
		if (bWhiteEnd) View.White = 0.f;
	}
}

TSharedRef<FJsonObject> AStoryDirector::StoryFxDiagnostics() const
{
	auto O = MakeShared<FJsonObject>();
	O->SetBoolField(TEXT("ritual_active"), IsRitualActive());
	O->SetNumberField(TEXT("ritual_stage"), RitualStage);
	O->SetNumberField(TEXT("ritual_t"), RitualT);
	O->SetNumberField(TEXT("key_float_t"), KeyFloatT);
	O->SetBoolField(TEXT("key_spawned"), KeyGold.IsValid());
	bool bKeyMaskOk = false;
	if (KeyGold.IsValid())
	{
		if (const UStaticMeshComponent* KC = KeyGold->GetStaticMeshComponent())
		{
			bKeyMaskOk = KC->bRenderCustomDepth && KC->CustomDepthStencilValue == 0;
		}
		for (const FKeyGem& G : KeyGems)
		{
			if (G.OnKey.IsValid())
			{
				const UStaticMeshComponent* GC = G.OnKey->GetStaticMeshComponent();
				bKeyMaskOk = bKeyMaskOk && GC && GC->bRenderCustomDepth && GC->CustomDepthStencilValue == 0;
			}
			if (G.Loose.IsValid())
			{
				const UStaticMeshComponent* LC = G.Loose->GetStaticMeshComponent();
				bKeyMaskOk = bKeyMaskOk && LC && LC->bRenderCustomDepth && LC->CustomDepthStencilValue == 0;
			}
		}
		for (const TWeakObjectPtr<AStaticMeshActor>& S : KeySmall)
		{
			if (S.IsValid())
			{
				const UStaticMeshComponent* SC = S->GetStaticMeshComponent();
				bKeyMaskOk = bKeyMaskOk && SC && SC->bRenderCustomDepth && SC->CustomDepthStencilValue == 0;
			}
		}
	}
	O->SetBoolField(TEXT("key_custom_depth_masked"), bKeyMaskOk);
	if (KeyGold.IsValid())
	{
		if (APlayerController* PC = UGameplayStatics::GetPlayerController(this, 0))
		{
			FVector2D KeyScreen = FVector2D::ZeroVector;
			if (PC->ProjectWorldLocationToScreen(KeyGold->GetActorLocation(), KeyScreen))
			{
				O->SetNumberField(TEXT("key_screen_x"), KeyScreen.X);
				O->SetNumberField(TEXT("key_screen_y"), KeyScreen.Y);
			}
		}
	}
	O->SetBoolField(TEXT("beam_active"), Beam.T >= 0.f);
	O->SetNumberField(TEXT("beam_wide_px"), Beam.WidePx);
	O->SetNumberField(TEXT("shake_left"), ShakeLeft);
	O->SetNumberField(TEXT("background_scroll_speed"), StoryBackgroundScrollSpeed);
	O->SetNumberField(TEXT("map_clock_speed_scale"), MapClockSpeedScale);
	O->SetNumberField(TEXT("map_clock_frame"), MapClocks.Num() > 0 ? float(MapClocks[0].AccumulatedFrames) : 0.f);
	O->SetNumberField(TEXT("flight_turbulence_amp"), FlightTurbulenceAmp);
	O->SetNumberField(TEXT("white"), View.White);
	O->SetNumberField(TEXT("ov_sky_a"), View.OvSkyA);
	O->SetNumberField(TEXT("ov_city_a"), View.OvCityA);
	O->SetNumberField(TEXT("ov_end_a"), View.OvEndA);
	O->SetNumberField(TEXT("ep_a"), View.EpA);
	O->SetNumberField(TEXT("center_a"), View.CenterA);
	O->SetNumberField(TEXT("cam_drift"), CamDrift);
	O->SetBoolField(TEXT("cam_override"), bCamOverride);
	const int32 SilvaIdx = FindSilvaUnitIndex();
	O->SetBoolField(TEXT("silva_present"), Units.IsValidIndex(SilvaIdx));
	O->SetBoolField(TEXT("silva_staff_present"), Units.IsValidIndex(SilvaIdx) && Units[SilvaIdx].Prop.IsValid());
	return O;
}
