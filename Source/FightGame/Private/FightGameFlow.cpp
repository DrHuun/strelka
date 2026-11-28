// Экраны игры (ТЗ, раздел 12): главное меню, настройки, выбор бойца, пауза с мувлистом, итоги матча,
// а также сборка данных для боевого HUD. Всё управляется с клавиатуры и геймпада, мышь не нужна.
#include "FightGameMode.h"
#include "FightPlayerController.h"
#include "FighterActor.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"

namespace
{
	const int32 kTimeChoices[] = { 30, 45, 60, 99, 0 }; // тот же список, что в настройках боя
	const TCHAR* kArenaTitles[3] = { TEXT("Гаражи (закрытая, жёлтая стена ломается)"), TEXT("Платформа (открытая)"), TEXT("Двор (Живой круг)") };
	const TCHAR* kAiTitles[4] = { TEXT("—"), TEXT("лёгкий"), TEXT("средний"), TEXT("сложный") };
	const TCHAR* kFilterTitles[5] = { TEXT("все приёмы"), TEXT("наказания (до i15)"), TEXT("лаунчеры"), TEXT("низ"), TEXT("броски") };
	const int32 kResultsDelayFrames = 90;
	const TCHAR* kVhsTitles[3] = { TEXT("выкл"), TEXT("лёгкий"), TEXT("полный") };

	// Строка меню: курсор слева, значение справа в «‹ ›», если его можно менять.
	FString MenuRow(bool bSelected, const FString& Label, const FString& Value = FString(), bool bAdjustable = false)
	{
		FString Row = bSelected ? TEXT("▶  ") : TEXT("     ");
		Row += Label;
		if (!Value.IsEmpty()) Row += bAdjustable ? FString::Printf(TEXT(":   ‹ %s ›"), *Value) : FString::Printf(TEXT(":   %s"), *Value);
		return Row + TEXT("\n");
	}

	FString Stars(int32 Difficulty)
	{
		FString Out;
		for (int32 I = 0; I < 3; ++I) Out += (I < Difficulty) ? TEXT("★") : TEXT("☆");
		return Out;
	}

	FString WinDots(int32 Wins, int32 Needed)
	{
		FString Out;
		for (int32 I = 0; I < Needed; ++I) Out += (I < Wins) ? TEXT("●") : TEXT("○");
		return Out;
	}

	const TCHAR* LevelTitle(int32 Level)
	{
		switch (Level)
		{
		case Fc::Lv_High:  return TEXT("верх");
		case Fc::Lv_Mid:   return TEXT("середина");
		case Fc::Lv_Low:   return TEXT("низ");
		default:           return TEXT("бросок");
		}
	}

	FString OnHitText(int32 Effect, int32 Advantage)
	{
		if (Effect == Fc::Fx_Launch) return TEXT("подброс");
		if (Effect == Fc::Fx_Knockdown) return TEXT("нокдаун");
		return FString::Printf(TEXT("%+d"), Advantage);
	}

	bool PassesFilter(const Fc::MoveDef& M, int32 Filter)
	{
		switch (Filter)
		{
		case 1:  return M.Level != Fc::Lv_Throw && M.Parent < 0 && M.Stance == Fc::Sn_Stand && M.Startup <= 15 && M.Special != Fc::Sp_Koronny && M.Special != Fc::Sp_Dovod;
		case 2:  return M.HitEffect == Fc::Fx_Launch;
		case 3:  return M.Level == Fc::Lv_Low;
		case 4:  return M.Level == Fc::Lv_Throw;
		default: return true;
		}
	}
}

bool AFightGameMode::MenuPressed(EMenuKey Key) const
{
	auto Any = [this](std::initializer_list<FKey> Keys)
	{
		for (const AFightPlayerController* PC : Controllers)
		{
			if (!PC) continue;
			for (const FKey& K : Keys)
			{
				if (PC->WasInputKeyJustPressed(K)) return true;
			}
		}
		return false;
	};
	switch (Key)
	{
	case M_Up:    return Any({ EKeys::W, EKeys::Up, EKeys::Gamepad_DPad_Up, EKeys::Gamepad_LeftStick_Up });
	case M_Down:  return Any({ EKeys::S, EKeys::Down, EKeys::Gamepad_DPad_Down, EKeys::Gamepad_LeftStick_Down });
	case M_Left:  return Any({ EKeys::A, EKeys::Left, EKeys::Gamepad_DPad_Left, EKeys::Gamepad_LeftStick_Left });
	case M_Right: return Any({ EKeys::D, EKeys::Right, EKeys::Gamepad_DPad_Right, EKeys::Gamepad_LeftStick_Right });
	case M_Ok:    return Any({ EKeys::Enter, EKeys::SpaceBar, EKeys::U, EKeys::Gamepad_FaceButton_Bottom });
	case M_Back:  return Any({ EKeys::Escape, EKeys::BackSpace, EKeys::Gamepad_FaceButton_Right });
	case M_Pause: return Any({ EKeys::Escape, EKeys::P, EKeys::Gamepad_Special_Right });
	default:      return false;
	}
}

void AFightGameMode::StartFight()
{
	bVersus = (PendingMode != 0);
	OpponentAI = (PendingMode == 2) ? AiLevelSetting : 0;
	bShowHitboxes = !bVersus; // хитбоксы — инструмент тренировки; в бою их включает клавиша 1
	ResetMatch(false);
	Screen = EScreen::Fight;
	Cursor = 0;
}

void AFightGameMode::TickScreens()
{
	const int32 NumFighters = Roster.Fighters.Num();
	auto MoveCursor = [this](int32 NumRows)
	{
		if (MenuPressed(M_Up)) Cursor = (Cursor + NumRows - 1) % NumRows;
		if (MenuPressed(M_Down)) Cursor = (Cursor + 1) % NumRows;
	};
	const int32 Step = MenuPressed(M_Right) ? 1 : (MenuPressed(M_Left) ? -1 : 0);
	auto Cycle = [Step](int32 Value, int32 Count) { return (Value + Step + Count) % Count; };

	switch (Screen)
	{
	case EScreen::MainMenu:
		MoveCursor(5);
		if (MenuPressed(M_Ok))
		{
			if (Cursor <= 2) { PendingMode = Cursor; Screen = EScreen::Select; Cursor = 7; } // курсор сразу на «Начать»
			else if (Cursor == 3) { Screen = EScreen::Settings; Cursor = 0; }
			else FPlatformMisc::RequestExit(false);
		}
		break;

	case EScreen::Settings:
		MoveCursor(6);
		if (Step != 0)
		{
			if (Cursor == 0) RoundsSetting = Cycle(RoundsSetting - 1, 5) + 1;
			if (Cursor == 1) TimeSetting = Cycle(TimeSetting, (int32)UE_ARRAY_COUNT(kTimeChoices));
			if (Cursor == 2) AiLevelSetting = Cycle(AiLevelSetting - 1, 3) + 1;
			if (Cursor == 3) HudScalePct = FMath::Clamp(HudScalePct + Step * 10, 80, 120);
			if (Cursor == 4) VhsSetting = Cycle(VhsSetting, 3);
		}
		if (MenuPressed(M_Back) || (MenuPressed(M_Ok) && Cursor == 5)) { Screen = EScreen::MainMenu; Cursor = 3; }
		break;

	case EScreen::Select:
		// строки: боец, костюм и цвет каждого игрока, затем арена и «Начать»
		MoveCursor(8);
		if (Step != 0 && NumFighters > 0)
		{
			const int32 P = Cursor / 3;
			if (Cursor < 6)
			{
				if (Cursor % 3 == 0) FighterChoice[P] = Cycle(FighterChoice[P], NumFighters);
				if (Cursor % 3 == 1) OutfitChoice[P] = Cycle(OutfitChoice[P], AFighterActor::kNumOutfits);
				if (Cursor % 3 == 2) ColorChoice[P] = Cycle(ColorChoice[P], AFighterActor::kNumColors);
			}
			if (Cursor == 6) ArenaKind = Cycle(ArenaKind, 3);
		}
		if (MenuPressed(M_Ok)) StartFight();
		else if (MenuPressed(M_Back)) { Screen = EScreen::MainMenu; Cursor = PendingMode; }
		break;

	case EScreen::Fight:
		if (bUdp) break; // сетевой матч на паузу не ставится
		if (MenuPressed(M_Pause)) { Screen = EScreen::Pause; Cursor = 0; break; }
		// Матч закончен — после короткой паузы показываем итоги (при игре человека, не в проверочных прогонах).
		if (!bBot && !bDemo && State.Phase == Fc::Ph_MatchOver && ++ResultFrames >= kResultsDelayFrames)
		{
			Screen = EScreen::Results;
			Cursor = 0; // «Реванш» — одно нажатие
		}
		break;

	case EScreen::Pause:
		MoveCursor(5);
		if (Step != 0)
		{
			if (Cursor == 1) MovePlayer = 1 - MovePlayer;
			if (Cursor == 2) MoveFilter = Cycle(MoveFilter, 5);
		}
		if (MenuPressed(M_Pause) || MenuPressed(M_Back) || (MenuPressed(M_Ok) && Cursor == 0)) { Screen = EScreen::Fight; break; }
		if (MenuPressed(M_Ok))
		{
			if (Cursor == 3) { ResetMatch(false); Screen = EScreen::Fight; }
			if (Cursor == 4) { Screen = EScreen::MainMenu; Cursor = 0; }
		}
		break;

	case EScreen::Results:
		MoveCursor(3);
		if (MenuPressed(M_Ok))
		{
			if (Cursor == 0) { ResetMatch(false); Screen = EScreen::Fight; }
			else if (Cursor == 1) { Screen = EScreen::Select; Cursor = 7; }
			else { Screen = EScreen::MainMenu; Cursor = 0; }
		}
		break;
	}
}

// Статистика матча для экрана итогов: собирается из событий симуляции, саму симуляцию не трогает.
void AFightGameMode::CollectStats()
{
	if (State.EventCount < StatsSeenEvents) StatsSeenEvents = State.EventCount;
	if (State.EventCount != StatsSeenEvents)
	{
		StatsSeenEvents = State.EventCount;
		const int32 A = State.EventAttacker;
		Stats.Damage[A] += State.EventDamage;
		switch (State.EventResult)
		{
		case Fc::Hr_Counter:     Stats.Counters[A]++; break;
		case Fc::Hr_Throw:       Stats.Throws[A]++; break;
		case Fc::Hr_ThrowBreak:  Stats.Breaks[1 - A]++; break;
		case Fc::Hr_WallSplat:
		case Fc::Hr_CrowdBounce:
		case Fc::Hr_ArenaBreak:  Stats.Walls[A]++; break;
		default: break;
		}
	}
	for (int32 P = 0; P < 2; ++P)
	{
		Stats.MaxCombo[P] = FMath::Max(Stats.MaxCombo[P], State.F[1 - P].ComboHits);
	}
}

void AFightGameMode::BuildMoveList()
{
	// Мувлист — те же данные, что у симуляции (один источник, раздел 13). Столбцы собираются построчно.
	static const TCHAR* Headers[8] = { TEXT("Ввод"), TEXT("Приём"), TEXT("Уровень"), TEXT("Урон"), TEXT("Стартап"), TEXT("На блоке"), TEXT("На попадании"), TEXT("Свойства") };
	FString Columns[8];
	for (int32 C = 0; C < 8; ++C) Columns[C] = FString(Headers[C]) + TEXT("\n");

	const FFightMoveLibrary& Moves = Lib(MovePlayer);
	for (int32 I = 0; I < Moves.Set.Num; ++I)
	{
		const Fc::MoveDef& M = Moves.Set.Moves[I];
		const FFightMoveRow& Row = Moves.Rows[I];
		if (!PassesFilter(M, MoveFilter)) continue;

		TArray<FString> Props;
		if (M.Homing) Props.Add(TEXT("самонаведение"));
		if (M.Armor) Props.Add(TEXT("Напролом"));
		if (M.WallSplat) Props.Add(TEXT("Вмазка"));
		if (M.Spin) Props.Add(TEXT("Подкрут"));
		if (M.HitsGround) Props.Add(TEXT("по лежачему"));
		if (M.GrabsCrouch) Props.Add(TEXT("ловит сидящего"));
		if (M.Special == Fc::Sp_KurazhStarter) Props.Add(TEXT("заводила Куража"));
		if (M.Special == Fc::Sp_Koronny) Props.Add(TEXT("в Кураже"));
		if (M.Special == Fc::Sp_Dovod) Props.Add(TEXT("на злости, раз за раунд"));
		if (M.Special == Fc::Sp_NeedsKurazh) Props.Add(TEXT("только в Кураже"));
		if (M.Level == Fc::Lv_Throw) Props.Add(FString::Printf(TEXT("вырыв %s"), Row.BreakButton == 12 ? TEXT("1+2") : *FString::FromInt(Row.BreakButton)));

		const bool bThrow = (M.Level == Fc::Lv_Throw);
		Columns[0] += Row.Input + TEXT("\n");
		Columns[1] += Row.Name + TEXT("\n");
		Columns[2] += FString(LevelTitle(M.Level)) + TEXT("\n");
		Columns[3] += FString::FromInt(Row.Damage) + TEXT("\n");
		Columns[4] += (M.Parent >= 0 && bThrow) ? FString(TEXT("—\n")) : FString::Printf(TEXT("i%d\n"), Row.Startup);
		Columns[5] += bThrow ? FString(TEXT("—\n")) : FString::Printf(TEXT("%+d\n"), Row.OnBlock);
		Columns[6] += OnHitText(M.HitEffect, Row.OnHit) + TEXT("\n");
		Columns[7] += FString::Join(Props, TEXT(", ")) + TEXT("\n");
	}

	HudModel.MoveColumns.Reset();
	for (int32 C = 0; C < 8; ++C) HudModel.MoveColumns.Add(FText::FromString(Columns[C]));
}

void AFightGameMode::BuildOverlay()
{
	FString Title, Body, Footer = TEXT("W / S — выбор      A / D — изменить      Enter или U — подтвердить      Esc — назад      (геймпад: крестовина, A, B)");
	HudModel.MoveColumns.Reset();
	const int32 NumFighters = Roster.Fighters.Num();

	switch (Screen)
	{
	case EScreen::MainMenu:
		Title = TEXT("СТРЕЛКА");
		Body += TEXT("Чугунск, 1995. Выбери кассету.\n\n");
		Body += MenuRow(Cursor == 0, TEXT("ТРЕНИРОВКА"));
		Body += MenuRow(Cursor == 1, TEXT("БОЙ: ДВА ИГРОКА"));
		Body += MenuRow(Cursor == 2, TEXT("БОЙ: ПРОТИВ ИИ"));
		Body += MenuRow(Cursor == 3, TEXT("НАСТРОЙКИ"));
		Body += MenuRow(Cursor == 4, TEXT("ВЫХОД"));
		break;

	case EScreen::Settings:
		Title = TEXT("НАСТРОЙКИ");
		Body += MenuRow(Cursor == 0, TEXT("Раундов в бою"), FString::Printf(TEXT("%d (до %d побед)"), RoundsSetting, RoundsSetting / 2 + 1), true);
		Body += MenuRow(Cursor == 1, TEXT("Время раунда"), kTimeChoices[TimeSetting] > 0 ? FString::Printf(TEXT("%d с"), kTimeChoices[TimeSetting]) : FString(TEXT("без таймера")), true);
		Body += MenuRow(Cursor == 2, TEXT("Сложность ИИ"), kAiTitles[AiLevelSetting], true);
		Body += MenuRow(Cursor == 3, TEXT("Масштаб HUD"), FString::Printf(TEXT("%d%%"), HudScalePct), true);
		Body += MenuRow(Cursor == 4, TEXT("VHS-фильтр в бою"), kVhsTitles[VhsSetting], true);
		Body += TEXT("\n");
		Body += MenuRow(Cursor == 5, TEXT("НАЗАД"));
		break;

	case EScreen::Select:
	{
		static const TCHAR* ModeTitles[3] = { TEXT("ТРЕНИРОВКА"), TEXT("БОЙ: ДВА ИГРОКА"), TEXT("БОЙ: ПРОТИВ ИИ") };
		Title = FString::Printf(TEXT("ДОСКА ПОЧЁТА — %s"), ModeTitles[PendingMode]);
		for (int32 P = 0; P < 2 && NumFighters > 0; ++P)
		{
			const FFightMoveLibrary& F = Lib(P);
			const FString Who = (P == 1 && PendingMode == 2) ? FString::Printf(TEXT("Соперник (ИИ, %s)"), kAiTitles[AiLevelSetting])
				: (P == 1 && PendingMode == 0 ? FString(TEXT("Манекен")) : FString::Printf(TEXT("Игрок %d"), P + 1));
			Body += MenuRow(Cursor == P * 3, Who, F.FighterName, true);
			Body += FString::Printf(TEXT("          %s · %s · сложность %s · приёмов: %d\n"), *F.Style, *F.Archetype, *Stars(F.Difficulty), F.Set.Num);
			Body += MenuRow(Cursor == P * 3 + 1, TEXT("     костюм"), AFighterActor::OutfitName(F.FighterId, OutfitChoice[P]), true);
			Body += MenuRow(Cursor == P * 3 + 2, TEXT("     цвет"), AFighterActor::ColorName(ColorChoice[P]), true);
			Body += TEXT("\n");
		}
		Body += MenuRow(Cursor == 6, TEXT("Арена"), kArenaTitles[ArenaKind], true);
		Body += TEXT("\n");
		Body += MenuRow(Cursor == 7, TEXT("НАЧАТЬ"));
		break;
	}

	case EScreen::Pause:
		Title = TEXT("ПАУЗА");
		Body += MenuRow(Cursor == 0, TEXT("ПРОДОЛЖИТЬ"));
		Body += MenuRow(Cursor == 1, TEXT("Мувлист бойца"), FString::Printf(TEXT("игрок %d — %s"), MovePlayer + 1, *Lib(MovePlayer).FighterName), true);
		Body += MenuRow(Cursor == 2, TEXT("Фильтр"), kFilterTitles[MoveFilter], true);
		Body += MenuRow(Cursor == 3, bVersus ? TEXT("НАЧАТЬ МАТЧ ЗАНОВО") : TEXT("СБРОСИТЬ ПОЗИЦИИ"));
		Body += MenuRow(Cursor == 4, TEXT("В ГЛАВНОЕ МЕНЮ"));
		BuildMoveList();
		break;

	case EScreen::Results:
	{
		Title = (State.MatchWinner < 0) ? FString(TEXT("НИЧЬЯ")) : FString::Printf(TEXT("ПОБЕДА: ИГРОК %d — %s"), State.MatchWinner + 1, *Lib(State.MatchWinner).FighterName.ToUpper());
		Body += FString::Printf(TEXT("                                    %s          %s\n"), *Lib(0).FighterName, *Lib(1).FighterName);
		auto StatRow = [&Body](const TCHAR* Label, int32 A, int32 B) { Body += FString::Printf(TEXT("%-28s %6d          %6d\n"), Label, A, B); };
		StatRow(TEXT("Выиграно раундов"), State.Wins[0], State.Wins[1]);
		StatRow(TEXT("Нанесено урона"), Stats.Damage[0], Stats.Damage[1]);
		StatRow(TEXT("Самое длинное комбо"), Stats.MaxCombo[0], Stats.MaxCombo[1]);
		StatRow(TEXT("Контрхитов"), Stats.Counters[0], Stats.Counters[1]);
		StatRow(TEXT("Бросков"), Stats.Throws[0], Stats.Throws[1]);
		StatRow(TEXT("Вырывов из броска"), Stats.Breaks[0], Stats.Breaks[1]);
		StatRow(TEXT("Вмазок и толпы"), Stats.Walls[0], Stats.Walls[1]);
		Body += TEXT("\n");
		Body += MenuRow(Cursor == 0, TEXT("РЕВАНШ"));
		Body += MenuRow(Cursor == 1, TEXT("ВЫБОР БОЙЦА"));
		Body += MenuRow(Cursor == 2, TEXT("В ГЛАВНОЕ МЕНЮ"));
		break;
	}

	default:
		break;
	}

	HudModel.bOverlay = (Screen != EScreen::Fight);
	HudModel.OverlayTitle = FText::FromString(Title);
	HudModel.OverlayBody = FText::FromString(Body);
	HudModel.OverlayFooter = FText::FromString(Footer);
}

void AFightGameMode::BuildHudModel()
{
	CollectStats();

	const bool bFight = (Screen == EScreen::Fight);
	for (int32 P = 0; P < 2; ++P)
	{
		const Fc::Fighter& F = State.F[P];
		HudModel.Health[P] = FMath::Clamp((float)F.Health / (float)Fc::kMaxHealth, 0.f, 1.f);
		HudModel.bKurazhActive[P] = F.KurazhFrames > 0;
		HudModel.Kurazh[P] = F.KurazhFrames > 0 ? (float)F.KurazhFrames / (float)Fc::kKurazhFrames : (F.KurazhUsed ? 0.f : 1.f);

		// имя и выигранные раунды: у игрока 1 точки справа от имени, у игрока 2 — слева (к центру экрана)
		const FString Name = Lib(P).FighterName.ToUpper();
		const FString Dots = (State.RoundsToWin > 0) ? WinDots(State.Wins[P], State.RoundsToWin) : FString();
		const bool bRage = F.Health > 0 && F.Health * 100 < Fc::kMaxHealth * Fc::kRageHealthPct;
		const FString Rage = bRage ? TEXT("  НА ЗЛОСТИ") : TEXT("");
		HudModel.Name[P] = FText::FromString(P == 0 ? FString::Printf(TEXT("%s%s   %s"), *Name, *Rage, *Dots) : FString::Printf(TEXT("%s   %s%s"), *Dots, *Name, *Rage));

		// счётчик комбо и урона по сопернику
		const Fc::Fighter& O = State.F[1 - P];
		HudModel.Combo[P] = (O.ComboHits >= 2) ? FText::FromString(FString::Printf(TEXT("КОМБО %d\nурон %d"), O.ComboHits, O.ComboDamage)) : FText::GetEmpty();

		HudModel.Detail[P] = PlayerText[P];
	}

	if (State.RoundFrames > 0) HudModel.Timer = FText::AsNumber((State.Timer + Fc::kTickRate - 1) / Fc::kTickRate);
	else HudModel.Timer = FText::FromString(TEXT("∞"));
	HudModel.RoundText = FText::FromString(bVersus ? FString::Printf(TEXT("РАУНД %d"), State.Round) : FString(TEXT("ТРЕНИРОВКА")));
	HudModel.Center = CenterText;

	// Ведущий (раздел 11 ТЗ): реплики по фазам раунда.
	FString Announce;
	if (bFight && State.Phase == Fc::Ph_Intro)
	{
		static const TCHAR* Ordinals[5] = { TEXT("ПЕРВЫЙ"), TEXT("ВТОРОЙ"), TEXT("ТРЕТИЙ"), TEXT("ЧЕТВЁРТЫЙ"), TEXT("ПЯТЫЙ") };
		const bool bGo = State.PhaseFrames >= State.IntroFrames - 35;
		Announce = bGo ? FString(TEXT("ПОНЕСЛАСЬ!")) : FString::Printf(TEXT("РАУНД %s"), Ordinals[FMath::Clamp(State.Round - 1, 0, 4)]);
	}
	else if (bFight && State.Phase == Fc::Ph_RoundEnd)
	{
		const bool bTimeUp = State.RoundFrames > 0 && State.Timer <= 0 && State.F[0].Health > 0 && State.F[1].Health > 0;
		const bool bPerfect = State.RoundWinner >= 0 && State.F[State.RoundWinner].Health >= Fc::kMaxHealth;
		Announce = (State.RoundWinner < 0) ? TEXT("НИЧЬЯ!") : (bTimeUp ? TEXT("ВРЕМЯ ВЫШЛО!") : (bPerfect ? TEXT("ЧИСТАЯ ПОБЕДА!") : TEXT("НОКАУТ!")));
	}
	HudModel.Announce = FText::FromString(Announce);
	HudModel.Help = HelpText;
	HudModel.bDetail = bFight && !bVersus;   // в бою подробности не перекрывают бойцов
	HudModel.bHelp = bFight && !bVersus;
	HudModel.Scale = HudScalePct / 100.f;
	HudModel.ScreenFlash = FLinearColor(ScreenFlashColor.R, ScreenFlashColor.G, ScreenFlashColor.B, ScreenFlashAlpha);
	HudModel.bVhsOverlay = VhsSetting != 0 && (VhsSetting == 2 || Screen != EScreen::Fight);

	BuildOverlay();
}
