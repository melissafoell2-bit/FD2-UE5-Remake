#pragma once

#include "CoreMinimal.h"
#include "Brushes/SlateColorBrush.h"
#include "Fonts/SlateFontInfo.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SCompoundWidget.h"

class AStoryDirector;
struct FDialogView;

/**
 * 序章对话框：照城镇（商店）对话框（ff7r_ui.panel 的画法、去掉网格；毛玻璃 + 压暗 + 发光细线 + 菱形节点）。
 * 布局按 4K 像素写（界面缩放曲线 2160 高 = 1.0，1440 / 1080 等比缩小）。用户 10-30：「对话框略小…原作是不是贴住顶部和底部」「原作是 4:3,现在 16:9…从 4：3规划到 16:9」：
 *   框照原版贴边（离顶 / 底 22、左右 60）占满 16:9 宽 3720；正文按页重排一行 23 字、最多 2 行 → 框高 600；头像 560 在框内；
 *   下框头像在左（朝右），上框头像在右（朝左）；名字一行。
 * 不吃点击（点击由玩家控制器转给导演）。
 */
class SPrologueDialog : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SPrologueDialog) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AStoryDirector>, Director)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

private:
	TWeakObjectPtr<AStoryDirector> Director;
	FSlateBrush PanelL, PanelR, Arrow, Portrait, TitleBand;
	FSlateBrush OvSkyB, OvCityB, OvEndB, EpPortB, BeamB;
	FSlateFontInfo CenterFont, EpNameFont, EpBodyFont, EpSmallFont;
	FSlateColorBrush Solid = FSlateColorBrush(FLinearColor::White);
	FSlateFontInfo TextFont, NameFont, TitleFont;
	double Time = 0.0;

	const FDialogView* View() const;
	TSharedRef<SWidget> MakeBox(bool bTop);
};
