#include "SFightTrainingHud.h"
#include "FightGameMode.h"
#include "Brushes/SlateColorBrush.h"
#include "Styling/CoreStyle.h"
#include "Styling/SlateTypes.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SDPIScaler.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
	const FLinearColor kPanel(0.f, 0.f, 0.f, 0.55f);
	const FLinearColor kGold(1.f, 0.85f, 0.3f);
	const FLinearColor kPlayerColor[2] = { FLinearColor(0.2f, 0.55f, 1.f), FLinearColor(1.f, 0.3f, 0.25f) };

	// Свой стиль полос: белая заливка, которую красит цвет игрока, и тёмная подложка.
	// У стандартного стиля заливка синяя — красный цвет на ней превращался в почти чёрный.
	const FProgressBarStyle& BarStyle()
	{
		static const FProgressBarStyle Style = FProgressBarStyle()
			.SetBackgroundImage(FSlateColorBrush(FLinearColor(0.03f, 0.03f, 0.04f, 0.85f)))
			.SetFillImage(FSlateColorBrush(FLinearColor::White))
			.SetMarqueeImage(FSlateColorBrush(FLinearColor::White));
		return Style;
	}

	// Читает поле модели HUD; пока режима игры нет — значение по умолчанию.
	template <typename T, typename FnType>
	T Read(const TWeakObjectPtr<AFightGameMode>& Mode, const T& Fallback, FnType&& Fn)
	{
		return Mode.IsValid() ? Fn(Mode->GetHud()) : Fallback;
	}
}

void SFightTrainingHud::Construct(const FArguments& InArgs)
{
	GameMode = InArgs._GameMode;
	SetVisibility(EVisibility::HitTestInvisible); // мышь интерфейсу не нужна
	TWeakObjectPtr<AFightGameMode> Mode = GameMode;

	const FSlateFontInfo TimerFont = FCoreStyle::GetDefaultFontStyle("Bold", 34);
	const FSlateFontInfo RoundFont = FCoreStyle::GetDefaultFontStyle("Bold", 12);
	const FSlateFontInfo CenterFont = FCoreStyle::GetDefaultFontStyle("Bold", 20);
	const FSlateFontInfo ComboFont = FCoreStyle::GetDefaultFontStyle("Bold", 22);
	const FSlateFontInfo SmallFont = FCoreStyle::GetDefaultFontStyle("Regular", 11);

	ChildSlot
	[
		SNew(SOverlay)

		// ---------------- боевой HUD (масштаб 80–120%) ----------------
		+ SOverlay::Slot()
		[
			SNew(SDPIScaler)
			.DPIScale_Lambda([Mode]() { return Read<float>(Mode, 1.f, [](const AFightGameMode::FHudModel& H) { return H.Scale; }); })
			[
				SNew(SOverlay)

				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(24.f, 16.f)
				[
					MakePlayerPanel(0)
				]

				+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(24.f, 16.f)
				[
					MakePlayerPanel(1)
				]

				// таймер и раунд
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Top).Padding(0.f, 8.f)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[
						SNew(STextBlock).Font(TimerFont).ColorAndOpacity(FLinearColor::White).ShadowOffset(FVector2D(2.f, 2.f))
						.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.Timer; }); })
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
					[
						SNew(STextBlock).Font(RoundFont).ColorAndOpacity(kGold).ShadowOffset(FVector2D(1.f, 1.f))
						.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.RoundText; }); })
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 10.f, 0.f, 0.f)
					[
						SNew(STextBlock).Font(CenterFont).Justification(ETextJustify::Center).ColorAndOpacity(kGold).ShadowOffset(FVector2D(1.5f, 1.5f))
						.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.Center; }); })
					]
				]

				// реплика ведущего — крупно по центру
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center).Padding(0.f, 0.f, 0.f, 160.f)
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 54)).ColorAndOpacity(kGold).ShadowOffset(FVector2D(3.f, 3.f))
					.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.Announce; }); })
				]

				// счётчики комбо по бокам
				+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Center).Padding(40.f, 0.f)
				[
					SNew(STextBlock).Font(ComboFont).ColorAndOpacity(kPlayerColor[0]).ShadowOffset(FVector2D(2.f, 2.f))
					.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.Combo[0]; }); })
				]
				+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(40.f, 0.f)
				[
					SNew(STextBlock).Font(ComboFont).Justification(ETextJustify::Right).ColorAndOpacity(kPlayerColor[1]).ShadowOffset(FVector2D(2.f, 2.f))
					.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.Combo[1]; }); })
				]

				// подсказка по клавишам (только в тренировке)
				+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Bottom).Padding(0.f, 0.f, 0.f, 12.f)
				[
					SNew(SBorder)
					.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
					.BorderBackgroundColor(kPanel)
					.Padding(FMargin(12.f, 6.f))
					.Visibility_Lambda([Mode]() { return Read<bool>(Mode, false, [](const AFightGameMode::FHudModel& H) { return H.bHelp; }) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
					[
						SNew(STextBlock).Font(SmallFont).Justification(ETextJustify::Center).ColorAndOpacity(FLinearColor(0.85f, 0.85f, 0.85f))
						.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.Help; }); })
					]
				]
			]
		]

		// ---------------- вспышка экрана: контрхит, вмазка, пролом ----------------
		+ SOverlay::Slot()
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor_Lambda([Mode]() { return FSlateColor(Read<FLinearColor>(Mode, FLinearColor::Transparent, [](const AFightGameMode::FHudModel& H) { return H.ScreenFlash; })); })
		]

		// ---------------- экраны поверх боя ----------------
		+ SOverlay::Slot()
		[
			MakeOverlay()
		]

		// ---------------- полный VHS-фильтр: плашка PLAY и дата в углу ----------------
		+ SOverlay::Slot().HAlign(HAlign_Left).VAlign(VAlign_Bottom).Padding(40.f, 0.f, 0.f, 46.f)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 20)).ColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, 0.85f)).ShadowOffset(FVector2D(2.f, 2.f))
			.Text(FText::FromString(TEXT("PLAY ▶")))
			.Visibility_Lambda([Mode]() { return Read<bool>(Mode, false, [](const AFightGameMode::FHudModel& H) { return H.bVhsOverlay; }) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		]
		+ SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Bottom).Padding(0.f, 0.f, 40.f, 46.f)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 20)).ColorAndOpacity(FLinearColor(1.f, 1.f, 1.f, 0.85f)).ShadowOffset(FVector2D(2.f, 2.f))
			.Text(FText::FromString(TEXT("12.11.1995")))
			.Visibility_Lambda([Mode]() { return Read<bool>(Mode, false, [](const AFightGameMode::FHudModel& H) { return H.bVhsOverlay; }) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		]
	];
}

TSharedRef<SWidget> SFightTrainingHud::MakePlayerPanel(int32 Player)
{
	TWeakObjectPtr<AFightGameMode> Mode = GameMode;
	// полосы убывают от краёв к центру экрана: у игрока 1 заполнение прижато вправо, у игрока 2 — влево
	const EProgressBarFillType::Type Fill = (Player == 0) ? EProgressBarFillType::RightToLeft : EProgressBarFillType::LeftToRight;

	return SNew(SBox).WidthOverride(540.f)
	[
		SNew(SVerticalBox)

		// имя и выигранные раунды
		+ SVerticalBox::Slot().AutoHeight().HAlign(Player == 0 ? HAlign_Left : HAlign_Right)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 17)).ColorAndOpacity(FLinearColor::White).ShadowOffset(FVector2D(1.5f, 1.5f))
			.Text_Lambda([Mode, Player]() { return Read<FText>(Mode, FText::GetEmpty(), [Player](const AFightGameMode::FHudModel& H) { return H.Name[Player]; }); })
		]

		// здоровье
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)
		[
			SNew(SBox).HeightOverride(24.f)
			[
				SNew(SProgressBar).Style(&BarStyle()).BarFillType(Fill).FillColorAndOpacity(kPlayerColor[Player])
				.Percent_Lambda([Mode, Player]() { return TOptional<float>(Read<float>(Mode, 0.f, [Player](const AFightGameMode::FHudModel& H) { return H.Health[Player]; })); })
			]
		]

		// Кураж — под здоровьем: золотой — готов, яркий — идёт, пустой — потрачен
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 3.f, 0.f, 0.f)
		[
			SNew(SBox).HeightOverride(9.f).WidthOverride(300.f).HAlign(Player == 0 ? HAlign_Left : HAlign_Right)
			[
				SNew(SBox).WidthOverride(300.f)
				[
					SNew(SProgressBar).Style(&BarStyle()).BarFillType(Fill)
					.FillColorAndOpacity_Lambda([Mode, Player]()
					{
						const bool bActive = Read<bool>(Mode, false, [Player](const AFightGameMode::FHudModel& H) { return H.bKurazhActive[Player]; });
						return FSlateColor(bActive ? FLinearColor(1.f, 0.55f, 0.05f) : FLinearColor(0.75f, 0.6f, 0.15f));
					})
					.Percent_Lambda([Mode, Player]() { return TOptional<float>(Read<float>(Mode, 0.f, [Player](const AFightGameMode::FHudModel& H) { return H.Kurazh[Player]; })); })
				]
			]
		]

		// подробности тренировки: кадр приёма, фреймдата
		+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 8.f, 0.f, 0.f)
		[
			SNew(SBorder)
			.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(kPanel)
			.Padding(FMargin(10.f, 6.f))
			.Visibility_Lambda([Mode]() { return Read<bool>(Mode, false, [](const AFightGameMode::FHudModel& H) { return H.bDetail; }) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
			[
				SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 12)).ColorAndOpacity(FLinearColor::White).AutoWrapText(true)
				.Text_Lambda([Mode, Player]() { return Read<FText>(Mode, FText::GetEmpty(), [Player](const AFightGameMode::FHudModel& H) { return H.Detail[Player]; }); })
			]
		]
	];
}

TSharedRef<SWidget> SFightTrainingHud::MakeOverlay()
{
	TWeakObjectPtr<AFightGameMode> Mode = GameMode;
	const FSlateFontInfo TitleFont = FCoreStyle::GetDefaultFontStyle("Bold", 34);
	const FSlateFontInfo BodyFont = FCoreStyle::GetDefaultFontStyle("Regular", 18);
	const FSlateFontInfo TableFont = FCoreStyle::GetDefaultFontStyle("Regular", 12);
	const FSlateFontInfo FootFont = FCoreStyle::GetDefaultFontStyle("Regular", 11);

	// мувлист: восемь столбцов, каждый — свой текстовый блок, строки совпадают по высоте
	TSharedRef<SHorizontalBox> Table = SNew(SHorizontalBox);
	for (int32 Column = 0; Column < 8; ++Column)
	{
		Table->AddSlot().AutoWidth().Padding(0.f, 0.f, 22.f, 0.f)
		[
			SNew(STextBlock).Font(TableFont).ColorAndOpacity(Column == 0 ? kGold : FLinearColor(0.9f, 0.9f, 0.9f))
			.Text_Lambda([Mode, Column]()
			{
				return Read<FText>(Mode, FText::GetEmpty(), [Column](const AFightGameMode::FHudModel& H)
				{
					return H.MoveColumns.IsValidIndex(Column) ? H.MoveColumns[Column] : FText::GetEmpty();
				});
			})
		];
	}

	return SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
		.BorderBackgroundColor(FLinearColor(0.02f, 0.02f, 0.05f, 0.82f))
		.Padding(FMargin(90.f, 70.f, 90.f, 30.f))
		.Visibility_Lambda([Mode]() { return Read<bool>(Mode, false, [](const AFightGameMode::FHudModel& H) { return H.bOverlay; }) ? EVisibility::HitTestInvisible : EVisibility::Collapsed; })
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(TitleFont).ColorAndOpacity(kGold).ShadowOffset(FVector2D(2.f, 2.f))
				.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.OverlayTitle; }); })
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 22.f, 0.f, 0.f)
			[
				SNew(STextBlock).Font(BodyFont).ColorAndOpacity(FLinearColor::White)
				.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.OverlayBody; }); })
			]

			+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 14.f, 0.f, 0.f)
			[
				Table
			]

			+ SVerticalBox::Slot().FillHeight(1.f).VAlign(VAlign_Bottom)
			[
				SNew(STextBlock).Font(FootFont).ColorAndOpacity(FLinearColor(0.7f, 0.7f, 0.7f))
				.Text_Lambda([Mode]() { return Read<FText>(Mode, FText::GetEmpty(), [](const AFightGameMode::FHudModel& H) { return H.OverlayFooter; }); })
			]
		];
}
