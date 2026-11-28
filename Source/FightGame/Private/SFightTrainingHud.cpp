#include "SFightTrainingHud.h"
#include "FightGameMode.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

void SFightTrainingHud::Construct(const FArguments& InArgs)
{
	GameMode = InArgs._GameMode;
	SetVisibility(EVisibility::HitTestInvisible);

	const FSlateFontInfo BigFont = FCoreStyle::GetDefaultFontStyle("Bold", 20);
	const FSlateFontInfo SmallFont = FCoreStyle::GetDefaultFontStyle("Regular", 11);
	TWeakObjectPtr<AFightGameMode> WeakMode = GameMode;

	ChildSlot
	[
		SNew(SOverlay)

		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(24.f, 18.f)
		[
			MakePlayerPanel(0)
		]

		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(24.f, 18.f)
		[
			MakePlayerPanel(1)
		]

		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0.f, 18.f)
		[
			SNew(STextBlock)
			.Font(BigFont)
			.Justification(ETextJustify::Center)
			.ColorAndOpacity(FLinearColor(1.f, 0.85f, 0.3f))
			.ShadowOffset(FVector2D(1.5f, 1.5f))
			.Text_Lambda([WeakMode]() { return WeakMode.IsValid() ? WeakMode->GetCenterText() : FText::GetEmpty(); })
		]

		+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0.f, 0.f, 0.f, 14.f)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.55f))
			.Padding(FMargin(12.f, 6.f))
			[
				SNew(STextBlock)
				.Font(SmallFont)
				.Justification(ETextJustify::Center)
				.ColorAndOpacity(FLinearColor(0.85f, 0.85f, 0.85f))
				.Text_Lambda([WeakMode]() { return WeakMode.IsValid() ? WeakMode->GetHelpText() : FText::GetEmpty(); })
			]
		]
	];
}

TSharedRef<SWidget> SFightTrainingHud::MakePlayerPanel(int32 Player)
{
	TWeakObjectPtr<AFightGameMode> WeakMode = GameMode;
	const FLinearColor BarColor = (Player == 0) ? FLinearColor(0.2f, 0.55f, 1.f) : FLinearColor(1.f, 0.3f, 0.25f);

	return SNew(SBox).WidthOverride(540.f)
	[
		SNew(SVerticalBox)

		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SBox).HeightOverride(22.f)
			[
				SNew(SProgressBar)
				.BarFillType(Player == 0 ? EProgressBarFillType::RightToLeft : EProgressBarFillType::LeftToRight)
				.FillColorAndOpacity(BarColor)
				.Percent_Lambda([WeakMode, Player]() { return TOptional<float>(WeakMode.IsValid() ? WeakMode->GetHealthPercent(Player) : 0.f); })
			]
		]

		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 6.f, 0.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.55f))
			.Padding(FMargin(10.f, 6.f))
			[
				SNew(STextBlock)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
				.ColorAndOpacity(FLinearColor::White)
				.AutoWrapText(true)
				.Text_Lambda([WeakMode, Player]() { return WeakMode.IsValid() ? WeakMode->GetPlayerText(Player) : FText::GetEmpty(); })
			]
		]
	];
}
