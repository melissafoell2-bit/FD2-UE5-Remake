#include "SPrologueDialog.h"
#include "DragonFonts.h"
#include "StoryDirector.h"
#include "Engine/Texture2D.h"
#include "Fonts/CompositeFont.h"
#include "Misc/Paths.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBackgroundBlur.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	// 原版（UE 版 Fd2DosStory.cpp）：对话框 310 × 86 贴在离顶 / 底 2 像素、头像 80 在框内、正文每行 13 字（4:3 画面）
	// 用户 10-30：「原作是 4:3,现在 16:9，所以你到 ui 和字体行式应该是从 4：3规划到 16:9」→ 框照原版贴边、占满 16:9 宽（离顶 / 底 22、左右 60）；
	//   正文按页重排一行 23 字（导演 OpenPage 断行）、一页最多 2 行 → 框高 600；头像 560 在框内、离边 20
	constexpr float PanelW = 3720.f, PanelH = 600.f, PortraitW = 560.f, Edge = 22.f, PortraitInset = 20.f, Glow = 79.f;	// Glow：面板贴图四周的发光留边（scripts/make_ui.py M）
	constexpr float TextLeft = PortraitInset + PortraitW + 80.f, TextW = 2930.f;
	const FLinearColor TextColor = FLinearColor::FromSRGBColor(FColor(238, 243, 251));		// 商店 UI 的 TEXT
	const FLinearColor LabelColor = FLinearColor::FromSRGBColor(FColor(127, 182, 238));	// 商店 UI 的 LABEL


	void SetTexture(FSlateBrush& B, UTexture2D* T, FVector2D Size)
	{
		B.DrawAs = ESlateBrushDrawType::Image;
		B.SetResourceObject(T);
		B.ImageSize = Size;
	}
}

const FDialogView* SPrologueDialog::View() const
{
	return Director.IsValid() ? &Director->GetView() : nullptr;
}

void SPrologueDialog::Construct(const FArguments& InArgs)
{
	Director = InArgs._Director;
	if (Director.IsValid())
	{
		SetTexture(PanelL, Director->UiTex(0), FVector2D(PanelW + 2 * Glow, PanelH + 2 * Glow));
		SetTexture(PanelR, Director->UiTex(1), FVector2D(PanelW + 2 * Glow, PanelH + 2 * Glow));
		SetTexture(Arrow, Director->UiTex(2), FVector2D(64, 64));
		SetTexture(TitleBand, Director->UiTex(3), FVector2D(2200.f + 2 * Glow, 360.f + 2 * Glow));
	}
	SetTexture(Portrait, nullptr, FVector2D(PortraitW, PortraitW));
	TextFont = FSlateFontInfo(DragonFonts::Composite(0), 86);		// 86 pt × 4/3 ≈ 115 像素（4K）= 商店 1200 高 64 像素字按 2160 高放大；一行 13 字约 1640 像素
	TextFont.LetterSpacing = 90;					// 商店：64 像素字 + 6 像素间距
	NameFont = FSlateFontInfo(DragonFonts::Composite(2), 64);
	TitleFont = FSlateFontInfo(DragonFonts::Composite(2), 110);

	CenterFont = FSlateFontInfo(DragonFonts::Composite(0), 76);
	CenterFont.LetterSpacing = 90;
	EpNameFont = FSlateFontInfo(DragonFonts::Composite(2), 104);
	EpBodyFont = FSlateFontInfo(DragonFonts::Composite(0), 70);
	EpBodyFont.LetterSpacing = 70;
	EpSmallFont = FSlateFontInfo(DragonFonts::Composite(0), 40);
	EpSmallFont.LetterSpacing = 200;
	SetTexture(OvSkyB, nullptr, FVector2D(3840, 2160));
	SetTexture(OvCityB, nullptr, FVector2D(3840, 2160));
	SetTexture(OvEndB, nullptr, FVector2D(3840, 2160));
	SetTexture(EpPortB, nullptr, FVector2D(1500, 1500));
	SetTexture(BeamB, nullptr, FVector2D(3840, 2160));
	const auto Kept = [this](float FDialogView::*A) { return TAttribute<EVisibility>::CreateLambda([this, A] { const FDialogView* V = View(); return V && V->*A > 0.f ? EVisibility::HitTestInvisible : EVisibility::Collapsed; }); };

	ChildSlot
	[
		SNew(SOverlay)
		// 结局：天空、黄金城（盖住 3D）
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(&OvSkyB)
			.Visibility(Kept(&FDialogView::OvSkyA))
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V ? V->OvSkyA : 0.f); })
			.RenderTransformPivot(FVector2D(0.5f, 0.5f))
			.RenderTransform_Lambda([this] { const FDialogView* V = View(); return TOptional<FSlateRenderTransform>(FSlateRenderTransform(FScale2D(V ? V->OvSkyScale : 1.f))); })
		]
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(&OvCityB)
			.Visibility(Kept(&FDialogView::OvCityA))
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V ? V->OvCityA : 0.f); })
			.RenderTransformPivot(FVector2D(0.5f, 0.5f))
			.RenderTransform_Lambda([this] { const FDialogView* V = View(); return TOptional<FSlateRenderTransform>(FSlateRenderTransform(FScale2D(V ? V->OvCityScale : 1.f), FVector2D(0.f, V ? V->OvCityY : 0.f))); })
		]
		// 人物后日谈：天空压暗（整段不变，单独一层），左边半身像，右边姓名、职业、后日谈（每人淡入淡出）
		+ SOverlay::Slot()
		[
			SNew(SImage).Image(&Solid).Visibility(Kept(&FDialogView::EpDimA))
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0.f, 0.015f, 0.05f, 0.58f * (V ? V->EpDimA : 0.f)); })
		]
		+ SOverlay::Slot()
		[
			SNew(SOverlay)
			.Visibility(Kept(&FDialogView::EpA))
			+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(TAttribute<FMargin>::CreateLambda([this] { const FDialogView* V = View(); return V && V->bEpFlush ? FMargin(0.f) : FMargin(120, 0, 0, 120); }))
			[
				SNew(SBox).WidthOverride(1500.f).HeightOverride(1500.f)
				[
					SNew(SImage).Image(&EpPortB).ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V ? V->EpA : 0.f); })
				]
			]
			+ SOverlay::Slot().HAlign(HAlign_Fill).VAlign(VAlign_Top).Padding(FMargin(1780, 430, 180, 0))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 30)
				[
					SNew(STextBlock).Font(EpNameFont)
					.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->EpName : FText::GetEmpty(); })
					.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(TextColor.R, TextColor.G, TextColor.B, V ? V->EpA : 0.f); })
					.ShadowOffset(FVector2D(4, 4))
					.ShadowColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0.f, 0.02f, 0.08f, 0.8f * (V ? V->EpA : 0.f)); })
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 90)
				[
					SNew(STextBlock).Font(NameFont)
					.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->EpJob : FText::GetEmpty(); })
					.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(LabelColor.R, LabelColor.G, LabelColor.B, V ? V->EpA : 0.f); })
				]
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(STextBlock).Font(EpBodyFont).AutoWrapText(true).LineHeightPercentage(1.18f)
					.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->EpBody : FText::GetEmpty(); })
					.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(TextColor.R, TextColor.G, TextColor.B, V ? V->EpA : 0.f); })
					.ShadowOffset(FVector2D(4, 4))
					.ShadowColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0.f, 0.02f, 0.08f, 0.8f * (V ? V->EpA : 0.f)); })
				]
			]
			+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(FMargin(90, 0, 0, 56))
			[
				SNew(STextBlock).Font(EpSmallFont).Text(FText::FromString(TEXT("FLAME DRAGON KNIGHTS 2")))
				.Visibility_Lambda([this] { const FDialogView* V = View(); return V && V->bEpFlush ? EVisibility::Collapsed : EVisibility::HitTestInvisible; })
				.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0.9f, 0.82f, 0.55f, 0.8f * (V ? V->EpA : 0.f)); })
			]
			+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(FMargin(0, 0, 90, 56))
			[
				SNew(STextBlock).Font(EpSmallFont).Text(FText::FromString(TEXT("FLAME DRAGON KNIGHTS 2")))
				.Visibility_Lambda([this] { const FDialogView* V = View(); return V && V->bEpFlush ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
				.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0.9f, 0.82f, 0.55f, 0.8f * (V ? V->EpA : 0.f)); })
			]
		]
		// 大光束（第 28、30 章）：原版也是画在屏幕上的
		+ SOverlay::Slot()
		[
			SNew(SImage).Image(&BeamB).Visibility(Kept(&FDialogView::BeamA))
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V ? V->BeamA : 0.f); })
		]
		+ SOverlay::Slot()[MakeBox(false)]
		+ SOverlay::Slot()[MakeBox(true)]
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(&Solid)
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0, 0, 0, V ? V->Fade : 1.f); })
		]
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(&Solid)
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V ? V->White : 0.f); })
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(FSlateFontInfo(DragonFonts::Composite(2), 44))
			.ColorAndOpacity(TextColor)
			.LineHeightPercentage(1.35f)
			.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->Menu : FText::GetEmpty(); })
		]
		// 结局：黑场上的居中字幕、THE END
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(2500.f)
			[
				SNew(STextBlock).Font(CenterFont).AutoWrapText(true).LineHeightPercentage(1.5f)
				.Visibility(Kept(&FDialogView::CenterA))
				.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->CenterText : FText::GetEmpty(); })
				.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(TextColor.R, TextColor.G, TextColor.B, V ? V->CenterA : 0.f); })
			]
		]
		+ SOverlay::Slot()
		[
			SNew(SImage)
			.Image(&OvEndB)
			.Visibility(Kept(&FDialogView::OvEndA))
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V ? V->OvEndA : 0.f); })
			.RenderTransformPivot(FVector2D(0.5f, 0.5f))
			.RenderTransform_Lambda([this] { const FDialogView* V = View(); return TOptional<FSlateRenderTransform>(FSlateRenderTransform(FScale2D(V ? V->OvEndScale : 1.f))); })
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(2200.f + 2 * Glow).HeightOverride(360.f + 2 * Glow)
			[
				SNew(SImage)
				.Image(&TitleBand)
				.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(1, 1, 1, V && !V->Title.IsEmpty() ? V->TitleAlpha : 0.f); })
			]
		]
		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
			.Font(TitleFont)
			.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->Title : FText::GetEmpty(); })
			.ColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(TextColor.R, TextColor.G, TextColor.B, V ? V->TitleAlpha : 0.f); })
			.ShadowOffset(FVector2D(4, 4))
			.ShadowColorAndOpacity_Lambda([this] { const FDialogView* V = View(); return FLinearColor(0.f, 0.02f, 0.08f, 0.8f * (V ? V->TitleAlpha : 0.f)); })
		]
	];
	SetVisibility(EVisibility::HitTestInvisible);
}

TSharedRef<SWidget> SPrologueDialog::MakeBox(bool bTop)
{
	// 锚点：下框 = 屏幕底边中点、上框 = 顶边中点（框水平居中，原版 x 5–315 / 320 也居中）
	const FAnchors Anchor(0.5f, bTop ? 0.f : 1.f);
	const FVector2D Align(0.5f, bTop ? 0.f : 1.f);
	const float PanelY = bTop ? Edge : -Edge;
	// 头像在框内：下框左边、上框右边，离框边 32
	const float PortraitX = bTop ? (PanelW * 0.5f - PortraitInset - PortraitW) : (-PanelW * 0.5f + PortraitInset);
	const float PortraitY = bTop ? Edge + PortraitInset : -(Edge + PanelH - PortraitInset - PortraitW);
	// 正文区：下框从头像右边起、上框从左边 130 起，宽 2930（86 pt 字 + 字距 ≈ 127 像素一字 × 23）
	const FMargin TextPad = bTop ? FMargin(130, 58, PanelW - 130 - TextW, 40) : FMargin(TextLeft, 58, PanelW - TextLeft - TextW, 40);

	return SNew(SConstraintCanvas)
		.Visibility_Lambda([this, bTop] { const FDialogView* V = View(); return V && V->bOpen && V->bTop == bTop ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		+ SConstraintCanvas::Slot()
		.Anchors(Anchor)
		.Alignment(Align)
		.Offset(FMargin(0, PanelY, PanelW, PanelH))
		[
			// 照商店：面板下先模糊、再压暗 (0, 4, 16, 120 / 255)；Batch 205 将 4K 3720x600 模糊核从 24(25-tap) 降至 10(15-tap) 降 55%+ 采样开销
			SNew(SOverlay)
			+ SOverlay::Slot()[SNew(SBackgroundBlur).BlurStrength(10.f)]
			+ SOverlay::Slot()[SNew(SImage).Image(&Solid).ColorAndOpacity(FLinearColor::FromSRGBColor(FColor(0, 4, 16, 120)))]
		]
		+ SConstraintCanvas::Slot()
		.Anchors(Anchor)
		.Alignment(Align)
		.Offset(FMargin(0, bTop ? PanelY - Glow : PanelY + Glow, PanelW + 2 * Glow, PanelH + 2 * Glow))
		[
			SNew(SImage).Image(bTop ? &PanelR : &PanelL)
		]
		+ SConstraintCanvas::Slot()
		.Anchors(Anchor)
		.Alignment(FVector2D(0.f, bTop ? 0.f : 1.f))
		.Offset(FMargin(PortraitX, PortraitY, PortraitW, PortraitW))
		[
			SNew(SImage).Image(&Portrait)
		]
		+ SConstraintCanvas::Slot()
		.Anchors(Anchor)
		.Alignment(Align)
		.Offset(FMargin(0, PanelY, PanelW, PanelH))
		[
			SNew(SOverlay)
			+ SOverlay::Slot().Padding(TextPad)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
				[
					SNew(STextBlock)
					.Font(NameFont)
					.ColorAndOpacity(LabelColor)
					.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->Name : FText::GetEmpty(); })
				]
				+ SVerticalBox::Slot().FillHeight(1.f)
				[
					SNew(STextBlock)
					.Font(TextFont)
					.ColorAndOpacity(TextColor)
					.LineHeightPercentage(1.05f)			// 一页最多 2 行，行距放宽到 ≈ 1.37 字高
					.ShadowOffset(FVector2D(4, 4))
					.ShadowColorAndOpacity(FLinearColor(0.f, 0.02f, 0.08f, 0.65f))
					.Text_Lambda([this] { const FDialogView* V = View(); return V ? V->Text : FText::GetEmpty(); })
				]
			]
			+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(FMargin(0, 0, TextPad.Right + 10.f, 54))	// 正文区右下角
			[
				SNew(SImage)
				.Image(&Arrow)
				.ColorAndOpacity_Lambda([this] { return FLinearColor(1, 1, 1, 0.55f + 0.45f * FMath::Sin(Time * 6.0)); })
				.Visibility_Lambda([this] { const FDialogView* V = View(); return V && V->bArrow ? EVisibility::HitTestInvisible : EVisibility::Hidden; })
			]
		];
}

void SPrologueDialog::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	Time = InCurrentTime;
	const FDialogView* V = View();
	UTexture2D* T = V ? V->Portrait : nullptr;
	if (Portrait.GetResourceObject() != T) Portrait.SetResourceObject(T);
	Portrait.TintColor = FSlateColor(FLinearColor(1, 1, 1, T ? 1.f : 0.f));
	if (V)
	{
		if (OvSkyB.GetResourceObject() != V->OvSky) OvSkyB.SetResourceObject(V->OvSky);
		if (OvCityB.GetResourceObject() != V->OvCity) OvCityB.SetResourceObject(V->OvCity);
		if (OvEndB.GetResourceObject() != V->OvEnd) OvEndB.SetResourceObject(V->OvEnd);
		if (EpPortB.GetResourceObject() != V->EpPortrait) EpPortB.SetResourceObject(V->EpPortrait);
		if (BeamB.GetResourceObject() != V->BeamTex) BeamB.SetResourceObject(V->BeamTex);
		EpPortB.TintColor = FSlateColor(FLinearColor(1, 1, 1, V->EpPortrait ? 1.f : 0.f));
	}
}
