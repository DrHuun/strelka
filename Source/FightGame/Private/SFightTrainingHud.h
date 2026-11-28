// Экран игры на Slate (ТЗ, раздел 12): боевой HUD и экраны поверх него — меню, настройки,
// выбор бойца, пауза с мувлистом, итоги. Виджет только читает модель, собранную режимом игры.
// Slate, а не Canvas: шрифт по умолчанию умеет кириллицу, и не нужен ни один .uasset.
#pragma once

#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"

class AFightGameMode;

class SFightTrainingHud : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SFightTrainingHud) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AFightGameMode>, GameMode)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);

private:
	TSharedRef<SWidget> MakePlayerPanel(int32 Player);
	TSharedRef<SWidget> MakeOverlay();

	TWeakObjectPtr<AFightGameMode> GameMode;
};
