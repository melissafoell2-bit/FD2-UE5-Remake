#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class ATitleGameMode;
class SBox;
class SImage;
class UTexture2D;

// 开始菜单：START / LOAD / CONTINUE / SETTINGS。字是预渲染的贴图（tools/title_menu_art.py），按 4K 像素排（UI 缩放曲线同游戏工程）
class STitleMenu : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(STitleMenu) {}
		SLATE_ARGUMENT(ATitleGameMode*, Owner)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
    virtual void Tick(const FGeometry& G,double Time,float Delta)override;
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;
    virtual FReply OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E) override;
    virtual FReply OnMouseMove(const FGeometry& G,const FPointerEvent& E) override;

	void Move(int32 Dir);
	void Confirm();
	void SetClock(float T) { Clock = T; }

private:
	float ItemAlpha(int32 I, bool bSelected) const;
	TWeakObjectPtr<ATitleGameMode> Owner;
	TArray<TSharedPtr<FSlateBrush>> Normal, Hi;
	TSharedPtr<FSlateBrush> Mark;
	TArray<TStrongObjectPtr<UTexture2D>> Keep;
	int32 Sel = 0;
    bool bInitialFocus=false;
	float Clock = 0.f, SelT = -9.f, ConfirmT = -9.f;
};
