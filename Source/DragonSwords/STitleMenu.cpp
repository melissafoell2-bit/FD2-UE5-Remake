#include "STitleMenu.h"
#include "TitleGameMode.h"
#include "Brushes/SlateImageBrush.h"
#include "Engine/Texture2D.h"
#include "Styling/SlateBrush.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SOverlay.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
	const TCHAR* GItems[] = { TEXT("start"), TEXT("load"), TEXT("continue"), TEXT("settings") };
	constexpr float MenuX = 238.f, MenuY = 760.f, RowH = 112.f;   // 4K 像素（UI 缩放到实际分辨率）
	// ⚠️尺寸写常量：-game 里贴图还没编完时 GetSizeX() 是占位图的 32
	const FVector2D ItemSize(620.f, 96.f), MarkSize(60.f, 60.f);
}

void STitleMenu::Construct(const FArguments& Args)
{
	Owner = Args._Owner;
	auto Load = [this](const FString& N) -> TSharedPtr<FSlateBrush>
	{
		UTexture2D* T = LoadObject<UTexture2D>(nullptr, *FString::Printf(TEXT("/Game/Title/UI/%s.%s"), *N, *N));
		TSharedPtr<FSlateBrush> B = MakeShared<FSlateBrush>();
		if (T)
		{
			T->Filter = TF_Trilinear;
			T->AddressX = TA_Clamp;
			T->AddressY = TA_Clamp;
			Keep.Emplace(T);
			B->SetResourceObject(T);
		}
		return B;
	};
	TSharedRef<SConstraintCanvas> Canvas = SNew(SConstraintCanvas);
	for (int32 I = 0; I < 4; ++I)
	{
		Normal.Add(Load(FString::Printf(TEXT("T_Menu_%s"), GItems[I])));
		Hi.Add(Load(FString::Printf(TEXT("T_Menu_%s_hi"), GItems[I])));
		Normal[I]->ImageSize = ItemSize;
		Hi[I]->ImageSize = ItemSize;
		const FVector2D Sz = ItemSize;
		const FVector2D Pos(MenuX, MenuY + I * RowH);
		auto AddImg = [&](TSharedPtr<FSlateBrush> B, bool bSel)
		{
			Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f)).Alignment(FVector2D(0.f, 0.f)).Offset(FMargin(Pos.X, Pos.Y, Sz.X, Sz.Y)).AutoSize(false)
			[
				SNew(SImage).Image(B.Get()).ColorAndOpacity_Lambda([this, I, bSel]() { return FLinearColor(1, 1, 1, ItemAlpha(I, bSel)); })
			];
		};
		AddImg(Normal[I], false);
		AddImg(Hi[I], true);
	}
	Mark = Load(TEXT("T_Menu_mark"));
	Mark->ImageSize = MarkSize;
	Canvas->AddSlot().Anchors(FAnchors(0.f, 0.f)).Alignment(FVector2D(0.f, 0.f)).AutoSize(false)
		.Offset(TAttribute<FMargin>::CreateLambda([this]()
		{
			const float K = FMath::Clamp((Clock - SelT) / 0.12f, 0.f, 1.f);
			const float E = 1.f - (1.f - K) * (1.f - K);
			return FMargin(MenuX - 78.f - 18.f * (1.f - E), MenuY + Sel * RowH + 0.5f * (ItemSize.Y - MarkSize.Y), MarkSize.X, MarkSize.Y);
		}))
	[
		SNew(SImage).Image(Mark.Get()).ColorAndOpacity_Lambda([this]()
		{
			const float Pulse = 0.72f + 0.28f * FMath::Sin(Clock * 2.2f);
			return FLinearColor(1, 1, 1, Pulse);
		})
	];
	ChildSlot[Canvas];
}

float STitleMenu::ItemAlpha(int32 I, bool bSelected) const
{
	const float K = FMath::Clamp((Clock - SelT) / 0.14f, 0.f, 1.f);
	float A = (I == Sel) ? (bSelected ? K : 1.f - K) : (bSelected ? 0.f : 1.f);
	if (I == Sel && Clock - ConfirmT < 0.48f)
	{
		const bool bOn = FMath::FloorToInt((Clock - ConfirmT) / 0.08f) % 2 == 0;      // 确认闪 3 下
		A = bSelected ? (bOn ? 1.f : 0.f) : (bOn ? 0.f : 1.f);
	}
	return A;
}

void STitleMenu::Tick(const FGeometry& G,double Time,float Delta)
{
    SCompoundWidget::Tick(G,Time,Delta);
    // StartPlay precedes viewport attachment; request focus once it has a widget path.
    if(!bInitialFocus){bInitialFocus=true;FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));}
}

void STitleMenu::Move(int32 Dir)
{
	Sel = (Sel + Dir + 4) % 4;
	SelT = Clock;
	if (Owner.IsValid()) Owner->PlayCue(TEXT("title_cursor"));
}

void STitleMenu::Confirm()
{
	ConfirmT = Clock;
	if (Owner.IsValid()) Owner->PlayCue(TEXT("title_confirm"));
    if (Owner.IsValid()) Owner->ActivateSelection(Sel);
}

FReply STitleMenu::OnKeyDown(const FGeometry& G, const FKeyEvent& E)
{
	if (E.GetKey() == EKeys::Up) { Move(-1); return FReply::Handled(); }
	if (E.GetKey() == EKeys::Down) { Move(1); return FReply::Handled(); }
	if (E.GetKey() == EKeys::Enter || E.GetKey() == EKeys::SpaceBar) { Confirm(); return FReply::Handled(); }
	return FReply::Unhandled();
}

FReply STitleMenu::OnMouseMove(const FGeometry& G,const FPointerEvent& E)
{
    const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition());
    const int32 Row=FMath::FloorToInt((P.Y-MenuY)/RowH);
    if(P.X>=MenuX-80 && P.X<=MenuX+ItemSize.X && Row>=0 && Row<4 && Row!=Sel)
    {Move(Row-Sel);return FReply::Handled();}
    return FReply::Unhandled();
}
FReply STitleMenu::OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)
{
    const auto P=G.AbsoluteToLocal(E.GetScreenSpacePosition());
    const int32 Row=FMath::FloorToInt((P.Y-MenuY)/RowH);
    if(E.GetEffectingButton()==EKeys::LeftMouseButton && P.X>=MenuX-80 && P.X<=MenuX+ItemSize.X && Row>=0 && Row<4)
    {if(Row!=Sel)Move(Row-Sel);Confirm();return FReply::Handled();}
    return FReply::Unhandled();
}
