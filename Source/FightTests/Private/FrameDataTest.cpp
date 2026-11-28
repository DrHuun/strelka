// Автотест 2: фреймдата из данных совпадает с фактической в симуляции.
// Для каждого приёма из CSV: приём выполняется в упор по манекену, меряются стартап и преимущество
// на блоке и на попадании. Плюс правила блока из таблицы раздела 5, контрхит, джаггл и вырыв из броска.
#include "Misc/AutomationTest.h"
#include "FightMoveLoader.h"
#include "FcSim.h"

namespace
{
	enum class EDummy { GuardRight, NoGuard, StandGuard, CrouchGuard };

	struct FProbe
	{
		bool bStarted = false;
		bool bConnected = false;
		int32 Startup = 0;          // от первого кадра приёма до попадания
		int32 Result = Fc::Hr_None;
		int32 Advantage = 0;
		int32 DefenderStateAtHit = -1;
		int32 Damage = 0;
		int32 Hitstop = 0;
	};

	uint32 DirToRawP1(int32 Dir)
	{
		switch (Dir)
		{
		case Fc::Dir_F:  return Fc::In_Right;
		case Fc::Dir_B:  return Fc::In_Left;
		case Fc::Dir_D:  return Fc::In_Down;
		case Fc::Dir_U:  return Fc::In_Up;
		case Fc::Dir_DF: return Fc::In_Down | Fc::In_Right;
		case Fc::Dir_DB: return Fc::In_Down | Fc::In_Left;
		case Fc::Dir_UF: return Fc::In_Up | Fc::In_Right;
		case Fc::Dir_UB: return Fc::In_Up | Fc::In_Left;
		default:         return 0;
		}
	}

	// Ввод атакующего (игрок 1) на кадре Frame, чтобы выполнить приём MoveIdx.
	uint32 AttackerInput(const Fc::MoveSet& Moves, int32 MoveIdx, int32 Frame)
	{
		const Fc::MoveDef& M = Moves.Moves[MoveIdx];
		if (M.Parent < 0)
		{
			return (Frame <= 2) ? (DirToRawP1(M.Dir) | (uint32)M.Buttons) : 0;
		}
		const Fc::MoveDef& P = Moves.Moves[M.Parent];
		if (Frame <= 2) return DirToRawP1(P.Dir) | (uint32)P.Buttons;
		if (Frame >= 5 && Frame <= 6) return (uint32)M.Buttons;
		return 0;
	}

	// Игрок 2 стоит справа: его «назад» — вправо по экрану.
	const uint32 kP2CrouchGuard = Fc::In_Down | Fc::In_Right;

	FProbe Probe(const Fc::MoveSet& Moves, int32 MoveIdx, EDummy Dummy, uint32 DefenderExtra = 0, int32 ExtraFromFrame = 0)
	{
		const Fc::MoveDef& M = Moves.Moves[MoveIdx];
		Fc::MatchState S;
		Fc::InitMatch(S, 800);

		uint32 DefHold = 0;
		if (Dummy == EDummy::NoGuard) S.F[1].NoGuard = 1;
		if (Dummy == EDummy::CrouchGuard) DefHold = kP2CrouchGuard;
		if (Dummy == EDummy::GuardRight && M.Level == Fc::Lv_Low) DefHold = kP2CrouchGuard;

		FProbe Out;
		int32 StartFrame = 0, HitFrame = 0;
		for (int32 Frame = 1; Frame <= 400; ++Frame)
		{
			const int32 HealthBefore = S.F[1].Health;
			uint32 Def = DefHold;
			if (DefenderExtra != 0 && Frame >= ExtraFromFrame && Frame < ExtraFromFrame + 2) Def |= DefenderExtra;
			Fc::Step(S, Moves, AttackerInput(Moves, MoveIdx, Frame), Def);

			const Fc::Fighter& A = S.F[0];
			const Fc::Fighter& D = S.F[1];

			if (!Out.bStarted && A.LastMoveIdx == MoveIdx)
			{
				Out.bStarted = true;
				StartFrame = A.LastMoveStart;
			}
			if (Out.bStarted && !Out.bConnected && A.LastMoveIdx == MoveIdx)
			{
				// бросок «соединяется» в момент захвата, удар — в момент попадания
				const bool bGrab = (D.State == Fc::St_Thrown);
				if (bGrab || A.LastHitResult != Fc::Hr_None)
				{
					Out.bConnected = true;
					HitFrame = S.Frame;
					Out.Startup = HitFrame - StartFrame + 1;
					Out.DefenderStateAtHit = D.State;
					Out.Hitstop = S.Hitstop;
					Out.Result = bGrab ? (int32)Fc::Hr_Throw : A.LastHitResult;
				}
			}
			if (Out.bConnected)
			{
				Out.Damage += HealthBefore - D.Health;
				if (A.LastMoveIdx == MoveIdx && A.LastHitResult != Fc::Hr_None) Out.Result = A.LastHitResult; // итог броска
				if (Fc::IsActionable(A) && Fc::IsActionable(D) && A.ActionableSince > HitFrame && D.ActionableSince > HitFrame)
				{
					Out.Advantage = D.ActionableSince - A.ActionableSince;
					break;
				}
			}
			else if (Out.bStarted && Fc::IsActionable(A) && A.ActionableSince > StartFrame)
			{
				break; // промах
			}
		}
		return Out;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrelkaFrameDataTest, "Strelka.FightCore.FrameData",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FStrelkaFrameDataTest::RunTest(const FString& Parameters)
{
	FFightMoveLibrary Lib;
	TArray<FString> Errors;
	if (!Lib.LoadFighter(TEXT("Sanya"), Errors))
	{
		AddError(TEXT("Не загрузились приёмы Сани"));
		return false;
	}
	for (const FString& E : Errors) AddError(E);

	const Fc::MoveSet& Moves = Lib.Set;
	TestTrue(TEXT("у Сани около 10 приёмов"), Moves.Num >= 10);

	for (int32 I = 0; I < Moves.Num; ++I)
	{
		const Fc::MoveDef& M = Moves.Moves[I];
		const FFightMoveRow& Row = Lib.Rows[I];
		const FString& Id = Lib.Ids[I];

		if (M.Level == Fc::Lv_Throw)
		{
			// --- бросок: стартап, урон, вырыв верной и неверной кнопкой ---
			const FProbe Grab = Probe(Moves, I, EDummy::StandGuard);
			TestTrue(Id + TEXT(": бросок не блокируется"), Grab.bConnected && Grab.Result == Fc::Hr_Throw);
			TestEqual(Id + TEXT(": стартап"), Grab.Startup, Row.Startup);
			TestEqual(Id + TEXT(": урон"), Grab.Damage, Row.Damage);

			const uint32 RightBtn = (uint32)M.BreakButton;
			const uint32 WrongBtn = (M.BreakButton == Fc::In_1) ? (uint32)Fc::In_2 : (uint32)Fc::In_1;
			const FProbe Broken = Probe(Moves, I, EDummy::StandGuard, RightBtn, Row.Startup + 8);
			TestEqual(Id + TEXT(": вырыв верной кнопкой"), Broken.Result, (int32)Fc::Hr_ThrowBreak);
			TestEqual(Id + TEXT(": после вырыва урона нет"), Broken.Damage, 0);
			TestEqual(Id + TEXT(": после вырыва оба на нуле"), Broken.Advantage, 0);
			const FProbe Wrong = Probe(Moves, I, EDummy::StandGuard, WrongBtn, Row.Startup + 8);
			TestEqual(Id + TEXT(": неверная кнопка не вырывает"), Wrong.Damage, Row.Damage);
			const FProbe Late = Probe(Moves, I, EDummy::StandGuard, RightBtn, Row.Startup + Fc::kThrowBreakWindow + 2);
			TestEqual(Id + TEXT(": вырыв после окна не работает"), Late.Damage, Row.Damage);

			const FProbe Ducked = Probe(Moves, I, EDummy::CrouchGuard);
			TestFalse(Id + TEXT(": присед уходит от броска"), Ducked.bConnected);

			AddInfo(FString::Printf(TEXT("%s %s [%s]: стартап %d, урон %d, вырыв есть"), *Id, *Row.Name, *Row.Input, Grab.Startup, Grab.Damage));
			continue;
		}

		// --- на блоке ---
		const FProbe Blocked = Probe(Moves, I, EDummy::GuardRight);
		TestTrue(Id + TEXT(": приём выполнился и достал"), Blocked.bStarted && Blocked.bConnected);
		TestEqual(Id + TEXT(": правильный блок блокирует"), Blocked.Result, (int32)Fc::Hr_Block);
		TestEqual(Id + TEXT(": стартап"), Blocked.Startup, Row.Startup);
		TestEqual(Id + TEXT(": на блоке"), Blocked.Advantage, Row.OnBlock);
		TestEqual(Id + TEXT(": на блоке урона нет"), Blocked.Damage, 0);
		TestEqual(Id + TEXT(": хитстоп"), Blocked.Hitstop, Row.Hitstop);

		// --- на попадании ---
		const FProbe Hit = Probe(Moves, I, EDummy::NoGuard);
		TestEqual(Id + TEXT(": попадание"), Hit.Result, (int32)Fc::Hr_Hit);
		TestEqual(Id + TEXT(": стартап на попадании"), Hit.Startup, Row.Startup);
		FString HitText;
		if (M.HitEffect == Fc::Fx_Launch)
		{
			TestEqual(Id + TEXT(": подброс"), Hit.DefenderStateAtHit, (int32)Fc::St_Air);
			HitText = TEXT("подброс");
		}
		else if (M.HitEffect == Fc::Fx_Knockdown)
		{
			TestEqual(Id + TEXT(": нокдаун"), Hit.DefenderStateAtHit, (int32)Fc::St_Down);
			HitText = TEXT("нокдаун");
		}
		else
		{
			TestEqual(Id + TEXT(": на попадании"), Hit.Advantage, Row.OnHit);
			HitText = FString::Printf(TEXT("%+d"), Hit.Advantage);
		}
		TestEqual(Id + TEXT(": урон"), Hit.Damage, Row.Damage);

		// --- таблица блока из раздела 5 ---
		const FProbe VsStand = Probe(Moves, I, EDummy::StandGuard);
		const FProbe VsCrouch = Probe(Moves, I, EDummy::CrouchGuard);
		if (M.Level == Fc::Lv_High)
		{
			TestEqual(Id + TEXT(": верхний блокируется стоя"), VsStand.Result, (int32)Fc::Hr_Block);
			TestFalse(Id + TEXT(": верхний проходит над сидящим"), VsCrouch.bConnected);
		}
		else if (M.Level == Fc::Lv_Mid)
		{
			TestEqual(Id + TEXT(": средний блокируется стоя"), VsStand.Result, (int32)Fc::Hr_Block);
			TestEqual(Id + TEXT(": средний бьёт сидящего"), VsCrouch.Result, (int32)Fc::Hr_Hit);
		}
		else
		{
			TestEqual(Id + TEXT(": нижний бьёт стоящего"), VsStand.Result, (int32)Fc::Hr_Hit);
			TestEqual(Id + TEXT(": нижний блокируется сидя"), VsCrouch.Result, (int32)Fc::Hr_Block);
		}

		AddInfo(FString::Printf(TEXT("%s %s [%s]: стартап %d (данные %d), на блоке %+d (данные %+d), на попадании %s, урон %d"),
			*Id, *Row.Name, *Row.Input, Blocked.Startup, Row.Startup, Blocked.Advantage, Row.OnBlock, *HitText, Hit.Damage));
	}

	// --- правило раздела 5: самый быстрый удар — i10 ---
	int32 Fastest = 999;
	for (int32 I = 0; I < Moves.Num; ++I)
	{
		if (Moves.Moves[I].Parent < 0 && Moves.Moves[I].Level != Fc::Lv_Throw) Fastest = FMath::Min(Fastest, Moves.Moves[I].Startup);
	}
	TestEqual(TEXT("самый быстрый удар — i10"), Fastest, 10);

	const int32 Jab = Lib.FindIndex(TEXT("SAN_001"));
	const int32 Launcher = Lib.FindIndex(TEXT("SAN_014"));
	if (!TestTrue(TEXT("есть джеб и лаунчер"), Jab >= 0 && Launcher >= 0)) return false;

	// --- контрхит: джеб (i10) попадает в стартап лаунчера (i15): +20% урона, +4 кадра хитстопа ---
	{
		const Fc::MoveDef& L = Moves.Moves[Launcher];
		// игрок 2: d/f = вниз + влево по экрану
		const FProbe Ch = Probe(Moves, Jab, EDummy::StandGuard, (uint32)L.Buttons | Fc::In_Down | Fc::In_Left, 1);
		TestEqual(TEXT("контрхит засчитан"), Ch.Result, (int32)Fc::Hr_Counter);
		TestEqual(TEXT("контрхит: +20% урона"), Ch.Damage, Lib.Rows[Jab].Damage * 120 / 100);
		TestEqual(TEXT("контрхит: +4 кадра хитстопа"), Ch.Hitstop, Lib.Rows[Jab].Hitstop + Fc::kCounterHitStopBonus);
		TestEqual(TEXT("контрхит: преимущество"), Ch.Advantage, Lib.Rows[Jab].OnCH);
	}

	// --- джаггл: лаунчер, затем джебы по летящему; второй удар комбо — 70% урона ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S, 800);
		S.F[1].NoGuard = 1;
		const Fc::MoveDef& L = Moves.Moves[Launcher];
		TArray<int32> Drops;
		bool bWasAir = false;
		for (int32 Frame = 1; Frame <= 200 && Drops.Num() < 2; ++Frame)
		{
			uint32 In = 0;
			if (Frame <= 2) In = DirToRawP1(L.Dir) | (uint32)L.Buttons;
			else if (bWasAir && (Frame % 4) < 2) In = Fc::In_1; // долбим джеб
			const int32 Before = S.F[1].Health;
			Fc::Step(S, Moves, In, 0);
			if (S.F[1].Health < Before) Drops.Add(Before - S.F[1].Health);
			bWasAir |= (S.F[1].State == Fc::St_Air);
		}
		TestTrue(TEXT("лаунчер подбросил"), bWasAir);
		if (TestEqual(TEXT("джаггл: джеб достал летящего"), Drops.Num(), 2))
		{
			TestEqual(TEXT("джаггл: лаунчер — полный урон"), Drops[0], Lib.Rows[Launcher].Damage);
			TestEqual(TEXT("джаггл: второй удар — 70%"), Drops[1], FMath::Max(1, Lib.Rows[Jab].Damage * 70 / 100));
		}
	}

	// --- сайдстеп уходит от прямого удара, но не от самонаводящегося ---
	{
		for (int32 I = 0; I < Moves.Num; ++I)
		{
			const Fc::MoveDef& M = Moves.Moves[I];
			if (M.Parent >= 0 || M.Level == Fc::Lv_Throw || M.LowStance) continue;
			if (M.Startup < 12) continue; // шаг должен успеть увести с линии
			// манекен шагает в сторону одновременно с началом удара
			const FProbe Stepped = Probe(Moves, I, EDummy::NoGuard, Fc::In_Up, 1);
			if (M.Homing) TestTrue(Lib.Ids[I] + TEXT(": самонаводящийся ловит сайдстеп"), Stepped.bConnected);
			else TestFalse(Lib.Ids[I] + TEXT(": сайдстеп уводит от прямого удара"), Stepped.bConnected);
		}
	}

	// --- движение: рывок f,f и бэкдэш b,b ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S);
		const int32 X0 = S.F[0].X;
		const uint32 Tape[] = { Fc::In_Right, Fc::In_Right, 0, 0, Fc::In_Right, Fc::In_Right };
		bool bDashed = false;
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Fc::Step(S, Moves, Frame < (int32)UE_ARRAY_COUNT(Tape) ? Tape[Frame] : 0, 0);
			bDashed |= (S.F[0].State == Fc::St_Dash);
		}
		TestTrue(TEXT("f,f даёт рывок"), bDashed && S.F[0].X > X0 + 1000);

		Fc::InitMatch(S);
		const uint32 Tape2[] = { Fc::In_Left, Fc::In_Left, 0, 0, Fc::In_Left, Fc::In_Left };
		bool bBack = false;
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Fc::Step(S, Moves, Frame < (int32)UE_ARRAY_COUNT(Tape2) ? Tape2[Frame] : 0, 0);
			bBack |= (S.F[0].State == Fc::St_Backdash);
		}
		TestTrue(TEXT("b,b даёт бэкдэш"), bBack && S.F[0].X < X0 - 800);

		// слишком медленное двойное нажатие рывком не считается
		Fc::InitMatch(S);
		bool bSlowDash = false;
		for (int32 Frame = 0; Frame < 40; ++Frame)
		{
			const uint32 In = (Frame < 2 || (Frame >= 16 && Frame < 18)) ? (uint32)Fc::In_Right : 0u;
			Fc::Step(S, Moves, In, 0);
			bSlowDash |= (S.F[0].State == Fc::St_Dash);
		}
		TestFalse(TEXT("f ... f через 16 кадров — не рывок"), bSlowDash);
	}

	// --- push-box: бойцы не проходят друг сквозь друга ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S);
		int32 MinDist = 100000;
		for (int32 Frame = 0; Frame < 300; ++Frame)
		{
			Fc::Step(S, Moves, Fc::In_Right, Fc::In_Left); // оба идут навстречу
			MinDist = FMath::Min(MinDist, S.F[1].X - S.F[0].X);
		}
		TestTrue(TEXT("push-box держит дистанцию"), MinDist >= 2 * Fc::kPushRadius - 2);
	}

	return true;
}
