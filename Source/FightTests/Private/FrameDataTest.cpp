// Автотест 2: фреймдата из данных совпадает с фактической в симуляции — для всех приёмов всех бойцов.
// Приём выполняется в упор по манекену, меряются стартап и преимущество на блоке и на попадании.
// Плюс правила раздела 5: таблица блока, контрхит, джаггл, «Подкрут», «Вмазка», добивание лежачего, броски.
#include "Misc/AutomationTest.h"
#include "FightTestUtil.h"

using namespace FightTest;

namespace
{
	int32 FindFirst(const FFightMoveLibrary& Lib, TFunctionRef<bool(const Fc::MoveDef&)> Pred)
	{
		for (int32 I = 0; I < Lib.Set.Num; ++I)
		{
			if (Pred(Lib.Set.Moves[I])) return I;
		}
		return -1;
	}

	// Обычный удар стоя, которому не нужны особые условия (Кураж, злость).
	bool IsPlainRoot(const Fc::MoveDef& M)
	{
		return M.Parent < 0 && M.Stance == Fc::Sn_Stand && M.Level != Fc::Lv_Throw
			&& (M.Special == Fc::Sp_None || M.Special == Fc::Sp_KurazhStarter);
	}

	// Долбит кнопки приёма (с его направлением), пока тот не начнётся.
	uint32 MashMove(const Fc::MoveDef& M, int32 Frame)
	{
		return ((Frame % 4) < 2) ? (DirToRawP1(M.Dir) | (uint32)M.Buttons) : DirToRawP1(M.Dir);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FStrelkaFrameDataTest, "Strelka.FightCore.FrameData",
	EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::EngineFilter)

bool FStrelkaFrameDataTest::RunTest(const FString& Parameters)
{
	FWorld World;
	TArray<FString> Errors;
	if (!World.Load(Errors))
	{
		AddError(TEXT("Не загрузился ростер"));
		return false;
	}
	for (const FString& E : Errors) AddError(E);
	TestTrue(TEXT("в ростере минимум два бойца"), World.Roster.Fighters.Num() >= 2);

	// Манекен всегда Саня (боец 0): его лаунчер нужен для проверки контрхита.
	const FFightMoveLibrary& DummyLib = World.Roster.Fighters[0];
	const int32 DummyLauncher = FindFirst(DummyLib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.HitEffect == Fc::Fx_Launch; });

	for (int32 FighterIdx = 0; FighterIdx < World.Roster.Fighters.Num(); ++FighterIdx)
	{
		const FFightMoveLibrary& Lib = World.Roster.Fighters[FighterIdx];
		const Fc::MoveSet& Moves = Lib.Set;
		const Fc::MatchData Data = World.Data(FighterIdx, 0);
		const FString Who = Lib.FighterName + TEXT(" ");
		TestTrue(Who + TEXT("— около 10 приёмов"), Moves.Num >= 10);

		// ================= каждый приём из CSV =================
		for (int32 I = 0; I < Moves.Num; ++I)
		{
			const Fc::MoveDef& M = Moves.Moves[I];
			const FFightMoveRow& Row = Lib.Rows[I];
			const FString& Id = Lib.Ids[I];

			if (M.Level == Fc::Lv_Throw)
			{
				// --- бросок: стартап, урон, вырыв верной и неверной кнопкой ---
				// Проба считает урон с кадра, когда началось это звено: в него попадает и урон предыдущего звена.
				const bool bChain = M.Parent >= 0;
				const int32 Mult = NeedsKurazh(Moves, I) ? (100 + Fc::kKurazhDamagePct) : 100; // звено «только в Кураже» бьёт с бонусом
				const int32 Own = Row.Damage * Mult / 100;
				const int32 Total = Own + (bChain ? Lib.Rows[M.Parent].Damage * Mult / 100 : 0);
				const int32 Connect = ExpectedConnectFrame(Moves, I);

				const FProbe Grab = Probe(Data, I, EDummy::StandGuard);
				TestTrue(Id + TEXT(": бросок не блокируется"), Grab.bConnected && Grab.Result == Fc::Hr_Throw);
				TestEqual(Id + TEXT(": стартап"), Grab.Startup, Row.Startup);
				TestEqual(Id + TEXT(": кадр захвата"), Grab.ConnectFrame, Connect);
				TestEqual(Id + TEXT(": урон"), Grab.Damage, Total);

				const uint32 Both = Fc::In_1 | Fc::In_2;
				const uint32 RightBtn = (uint32)M.BreakButton;
				// для вырыва «1+2» неверный ввод — одна кнопка из двух; для одиночного — другая кнопка
				const uint32 WrongBtn = (RightBtn == Both) ? (uint32)Fc::In_1 : (Both & ~RightBtn);

				const FProbe Broken = Probe(Data, I, EDummy::StandGuard, RightBtn, Connect + 8);
				TestEqual(Id + TEXT(": вырыв верной кнопкой"), Broken.Result, (int32)Fc::Hr_ThrowBreak);
				TestEqual(Id + TEXT(": после вырыва звено урона не наносит"), Broken.Damage, Total - Own);
				TestEqual(Id + TEXT(": после вырыва оба на нуле"), Broken.Advantage, 0);
				const FProbe Wrong = Probe(Data, I, EDummy::StandGuard, WrongBtn, Connect + 8);
				TestEqual(Id + TEXT(": неверная кнопка не вырывает"), Wrong.Damage, Total);
				const FProbe Late = Probe(Data, I, EDummy::StandGuard, RightBtn, Connect + Fc::kThrowBreakWindow + 2);
				TestEqual(Id + TEXT(": вырыв после окна не работает"), Late.Damage, Total);

				if (!bChain)
				{
					const FProbe Ducked = Probe(Data, I, EDummy::CrouchGuard);
					if (M.GrabsCrouch) TestTrue(Id + TEXT(": бросок в ноги ловит сидящего"), Ducked.bConnected && Ducked.Damage == Total);
					else TestFalse(Id + TEXT(": присед уходит от броска"), Ducked.bConnected);
				}

				AddInfo(FString::Printf(TEXT("%s %s [%s]: стартап %d, урон %d%s, вырыв проверен"), *Id, *Row.Name, *Row.Input,
					Grab.Startup, Grab.Damage, bChain ? TEXT(" (с первым звеном)") : TEXT("")));
				continue;
			}

			// --- на блоке ---
			const FProbe Blocked = Probe(Data, I, EDummy::GuardRight);
			TestTrue(Id + TEXT(": приём выполнился и достал"), Blocked.bStarted && Blocked.bConnected);
			TestEqual(Id + TEXT(": правильный блок блокирует"), Blocked.Result, (int32)Fc::Hr_Block);
			TestEqual(Id + TEXT(": стартап"), Blocked.Startup, Row.Startup);
			TestEqual(Id + TEXT(": на блоке"), Blocked.Advantage, Row.OnBlock);
			TestEqual(Id + TEXT(": на блоке урона нет"), Blocked.Damage, 0);
			TestEqual(Id + TEXT(": хитстоп"), Blocked.Hitstop, Row.Hitstop);

			// --- на попадании ---
			const FProbe Hit = Probe(Data, I, EDummy::NoGuard);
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
			TestEqual(Id + TEXT(": урон"), Hit.Damage, ExpectedDamage(Lib, I));

			// --- таблица блока из раздела 5 ---
			const FProbe VsStand = Probe(Data, I, EDummy::StandGuard);
			const FProbe VsCrouch = Probe(Data, I, EDummy::CrouchGuard);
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

		// ================= правила раздела 5 =================
		int32 Fastest = 999;
		bool bHasLauncher15 = false;
		for (int32 I = 0; I < Moves.Num; ++I)
		{
			const Fc::MoveDef& M = Moves.Moves[I];
			if (!IsPlainRoot(M)) continue;
			Fastest = FMath::Min(Fastest, M.Startup);
			bHasLauncher15 |= (M.HitEffect == Fc::Fx_Launch && M.Startup == 15);
		}
		TestEqual(Who + TEXT("— самый быстрый удар стоя i10"), Fastest, 10);
		TestTrue(Who + TEXT("— есть лаунчер i15"), bHasLauncher15);

		const int32 Jab = FindFirst(Lib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.Startup == 10 && M.Dir == Fc::Dir_N; });
		const int32 Launcher = FindFirst(Lib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.HitEffect == Fc::Fx_Launch; });
		if (!TestTrue(Who + TEXT("— есть джеб и лаунчер"), Jab >= 0 && Launcher >= 0 && DummyLauncher >= 0)) continue;
		const Fc::MoveDef& JabDef = Moves.Moves[Jab];
		const Fc::MoveDef& LauncherDef = Moves.Moves[Launcher];
		const int32 JabDamage = Lib.Rows[Jab].Damage;

		// --- контрхит: джеб (i10) попадает в стартап лаунчера манекена (i15) ---
		{
			const Fc::MoveDef& L = DummyLib.Set.Moves[DummyLauncher];
			// игрок 2 стоит справа: его «вперёд» — влево по экрану
			uint32 DefIn = (uint32)L.Buttons;
			if (L.Dir == Fc::Dir_DF) DefIn |= Fc::In_Down | Fc::In_Left;
			const FProbe Ch = Probe(Data, Jab, EDummy::StandGuard, DefIn, 1);
			TestEqual(Who + TEXT("— контрхит засчитан"), Ch.Result, (int32)Fc::Hr_Counter);
			TestEqual(Who + TEXT("— контрхит: +20% урона"), Ch.Damage, JabDamage * 120 / 100);
			TestEqual(Who + TEXT("— контрхит: +4 кадра хитстопа"), Ch.Hitstop, Lib.Rows[Jab].Hitstop + Fc::kCounterHitStopBonus);
			TestEqual(Who + TEXT("— контрхит: преимущество"), Ch.Advantage, Lib.Rows[Jab].OnCH);
		}

		// --- джаггл: лаунчер, затем джебы по летящему; второй удар комбо — 70% урона ---
		{
			Fc::MatchState S;
			Fc::InitMatch(S, 800);
			S.F[1].NoGuard = 1;
			TArray<int32> Drops;
			bool bWasAir = false;
			for (int32 Frame = 1; Frame <= 200 && Drops.Num() < 2; ++Frame)
			{
				uint32 In = 0;
				if (Frame <= 2) In = DirToRawP1(LauncherDef.Dir) | (uint32)LauncherDef.Buttons;
				else if (bWasAir) In = MashMove(JabDef, Frame);
				const int32 Before = S.F[1].Health;
				Fc::Step(S, Data, In, 0);
				if (S.F[1].Health < Before) Drops.Add(Before - S.F[1].Health);
				bWasAir |= (S.F[1].State == Fc::St_Air);
			}
			TestTrue(Who + TEXT("— лаунчер подбросил"), bWasAir);
			if (TestEqual(Who + TEXT("— джаггл: джеб достал летящего"), Drops.Num(), 2))
			{
				TestEqual(Who + TEXT("— джаггл: лаунчер — полный урон"), Drops[0], Lib.Rows[Launcher].Damage);
				TestEqual(Who + TEXT("— джаггл: второй удар — 70%"), Drops[1], FMath::Max(1, JabDamage * 70 / 100));
			}
		}

		// --- «Подкрут»: один раз за комбо закручивает летящего, после него комбо продолжается ---
		{
			const int32 SpinIdx = FindFirst(Lib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.Spin; });
			if (TestTrue(Who + TEXT("— есть приём с Подкрутом"), SpinIdx >= 0))
			{
				const Fc::MoveDef& Sp = Moves.Moves[SpinIdx];
				Fc::MatchState S;
				Fc::InitMatch(S, 800);
				S.F[1].NoGuard = 1;
				bool bWasAir = false, bSpun = false, bRelaunched = false;
				int32 Spins = 0, PrevState = Fc::St_Idle;
				for (int32 Frame = 1; Frame <= 300; ++Frame)
				{
					uint32 In = 0;
					if (Frame <= 2) In = DirToRawP1(LauncherDef.Dir) | (uint32)LauncherDef.Buttons;
					else if (bWasAir) In = MashMove(Sp, Frame); // и до, и после подкрута бьём тем же приёмом
					Fc::Step(S, Data, In, 0);
					const int32 State = S.F[1].State;
					bWasAir |= (State == Fc::St_Air);
					if (State == Fc::St_Spin && PrevState != Fc::St_Spin) { bSpun = true; ++Spins; }
					if (bSpun && State == Fc::St_Air && PrevState == Fc::St_Spin) bRelaunched = true;
					PrevState = State;
					if (Fc::IsActionable(S.F[1]) && bWasAir) break;
				}
				TestTrue(Who + TEXT("— Подкрут закрутил летящего"), bSpun);
				TestTrue(Who + TEXT("— после Подкрута комбо продолжается"), bRelaunched);
				TestEqual(Who + TEXT("— Подкрут один раз за комбо"), Spins, 1);
			}
		}

		// --- «Вмазка»: у стены удар с меткой прибивает к стене, в центре арены — нет ---
		{
			const int32 WallIdx = FindFirst(Lib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.WallSplat && M.HitEffect == Fc::Fx_Stun; });
			if (TestTrue(Who + TEXT("— есть приём с Вмазкой"), WallIdx >= 0))
			{
				const Fc::MoveDef& W = Moves.Moves[WallIdx];
				for (int32 Pass = 0; Pass < 2; ++Pass)
				{
					const bool bAtWall = (Pass == 0);
					const Fc::MatchData WallData = World.Data(FighterIdx, 0, true); // стены на ±4000
					Fc::MatchState S;
					// манекен в 100 мм от правой стены: 4000 - радиус 300 - 100 = 3600 = сдвиг + 400
					Fc::InitMatch(S, 800, 0, 0, bAtWall ? 3200 : 0);
					S.F[1].NoGuard = 1;
					bool bSplat = false, bEvent = false;
					TArray<int32> Drops;
					for (int32 Frame = 1; Frame <= 160; ++Frame)
					{
						uint32 In = 0;
						if (Frame <= 2) In = DirToRawP1(W.Dir) | (uint32)W.Buttons;
						else if (bSplat) In = MashMove(JabDef, Frame); // короткое комбо у стены
						const int32 Before = S.F[1].Health;
						const int32 EventsBefore = S.EventCount;
						Fc::Step(S, WallData, In, 0);
						if (S.F[1].Health < Before) Drops.Add(Before - S.F[1].Health);
						if (S.EventCount != EventsBefore && S.EventResult == Fc::Hr_WallSplat) bEvent = true;
						bSplat |= (S.F[1].State == Fc::St_WallSplat);
						if (bSplat && S.F[1].State == Fc::St_Down) break;
					}
					if (bAtWall)
					{
						TestTrue(Who + TEXT("— Вмазка: у стены соперник прибит"), bSplat && bEvent);
						if (TestTrue(Who + TEXT("— Вмазка: комбо у стены достаёт"), Drops.Num() >= 2))
						{
							TestEqual(Who + TEXT("— Вмазка: второй удар — 70%"), Drops[1], FMath::Max(1, JabDamage * 70 / 100));
						}
					}
					else
					{
						TestFalse(Who + TEXT("— Вмазка: в центре арены её нет"), bSplat);
					}
				}
			}
		}

		// --- лежачий: достаётся только приёмами с меткой, урон вдвое меньше ---
		{
			const int32 DownerIdx = FindFirst(Lib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.HitEffect == Fc::Fx_Knockdown; });
			const int32 GroundIdx = FindFirst(Lib, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.HitsGround; });
			if (TestTrue(Who + TEXT("— есть нокдаун и добивание"), DownerIdx >= 0 && GroundIdx >= 0))
			{
				const Fc::MoveDef& Downer = Moves.Moves[DownerIdx];
				for (int32 Pass = 0; Pass < 2; ++Pass)
				{
					// проход 0 — добиваем приёмом с меткой, проход 1 — джебом (не должен достать)
					const Fc::MoveDef& Follow = (Pass == 0) ? Moves.Moves[GroundIdx] : JabDef;
					Fc::MatchState S;
					Fc::InitMatch(S, 800);
					S.F[1].NoGuard = 1;
					TArray<int32> Drops;
					bool bWasDown = false, bHitWhileDown = false;
					for (int32 Frame = 1; Frame <= 200; ++Frame)
					{
						uint32 In = 0;
						if (Frame <= 2) In = DirToRawP1(Downer.Dir) | (uint32)Downer.Buttons;
						else if (bWasDown) In = MashMove(Follow, Frame);
						const int32 Before = S.F[1].Health;
						const bool bDownBefore = (S.F[1].State == Fc::St_Down);
						Fc::Step(S, Data, In, 0);
						if (S.F[1].Health < Before)
						{
							Drops.Add(Before - S.F[1].Health);
							if (bDownBefore) bHitWhileDown = true;
						}
						bWasDown |= (S.F[1].State == Fc::St_Down);
						if (bWasDown && S.F[1].State != Fc::St_Down) break; // манекен начал вставать
					}
					TestTrue(Who + TEXT("— нокдаун уложил"), bWasDown);
					if (Pass == 0)
					{
						TestTrue(Who + TEXT("— добивание достаёт лежачего"), bHitWhileDown);
						if (Drops.Num() >= 2)
						{
							TestEqual(Who + TEXT("— добивание: половина урона"), Drops[1], FMath::Max(1, Lib.Rows[GroundIdx].Damage * Fc::kGroundDamagePct / 100));
						}
					}
					else
					{
						TestFalse(Who + TEXT("— обычный удар лежачего не достаёт"), bHitWhileDown);
					}
				}
			}
		}

		// --- сайдстеп уходит от прямого удара, но не от самонаводящегося ---
		for (int32 I = 0; I < Moves.Num; ++I)
		{
			const Fc::MoveDef& M = Moves.Moves[I];
			if (!IsPlainRoot(M) || M.LowStance) continue;
			if (M.Startup < 12) continue; // шаг должен успеть увести с линии
			// манекен шагает в сторону одновременно с началом удара
			const FProbe Stepped = Probe(Data, I, EDummy::NoGuard, Fc::In_Up, 1);
			if (M.Homing) TestTrue(Lib.Ids[I] + TEXT(": самонаводящийся ловит сайдстеп"), Stepped.bConnected);
			else TestFalse(Lib.Ids[I] + TEXT(": сайдстеп уводит от прямого удара"), Stepped.bConnected);
		}

		// --- скорость шага берётся из данных бойца ---
		{
			Fc::MatchState S;
			Fc::InitMatch(S, 6000);
			const int32 X0 = S.F[0].X;
			for (int32 Frame = 0; Frame < 30; ++Frame) Fc::Step(S, Data, Fc::In_Right, 0);
			TestEqual(Who + TEXT("— шаг вперёд по данным"), S.F[0].X - X0, 30 * Moves.WalkFwd);
		}
	}

	// =====================================================================================
	// Общие правила (на Сане против Сани)
	// =====================================================================================
	const Fc::MatchData Data = World.Data(0, 0);
	const FFightMoveLibrary& San = World.Roster.Fighters[0];
	const int32 Jab = San.FindIndex(TEXT("SAN_001"));
	const int32 Launcher = San.FindIndex(TEXT("SAN_014"));
	const int32 Sweep = San.FindIndex(TEXT("SAN_020"));
	const int32 GroundKick = San.FindIndex(TEXT("SAN_023"));
	if (!TestTrue(TEXT("у Сани есть джеб, лаунчер, подсечка и удар с пола"), Jab >= 0 && Launcher >= 0 && Sweep >= 0 && GroundKick >= 0)) return false;
	const Fc::MoveDef& JabDef = San.Set.Moves[Jab];
	const Fc::MoveDef& LauncherDef = San.Set.Moves[Launcher];
	const Fc::MoveDef& SweepDef = San.Set.Moves[Sweep];

	// --- с пола: перекат, удар с пола, просто встать; технический подъём после подброса ---
	{
		// что делает сбитый манекен (игрок 2): 0 — ничего, 1 — держит «вверх», 2 — жмёт удар с пола
		for (int32 Mode = 0; Mode < 3; ++Mode)
		{
			Fc::MatchState S;
			Fc::InitMatch(S, 800);
			S.F[1].NoGuard = 1;
			bool bDown = false, bRoll = false, bGetUp = false, bGroundAttack = false;
			int32 DownFrames = 0;
			for (int32 Frame = 1; Frame <= 260; ++Frame)
			{
				const uint32 In0 = (Frame <= 2) ? (DirToRawP1(SweepDef.Dir) | (uint32)SweepDef.Buttons) : 0u;
				uint32 In1 = 0;
				if (bDown && Mode == 1) In1 = Fc::In_Up;
				if (bDown && Mode == 2 && (Frame % 4) < 2) In1 = (uint32)San.Set.Moves[GroundKick].Buttons;
				Fc::Step(S, Data, In0, In1);
				const Fc::Fighter& D = S.F[1];
				if (D.State == Fc::St_Down) { bDown = true; ++DownFrames; }
				bRoll |= (D.State == Fc::St_Roll);
				bGetUp |= (D.State == Fc::St_GetUp);
				bGroundAttack |= (D.State == Fc::St_Attack && D.MoveIdx == GroundKick);
				if (bDown && Fc::IsActionable(D)) break;
			}
			TestTrue(TEXT("подсечка сбила с ног"), bDown);
			if (Mode == 0)
			{
				TestTrue(TEXT("без ввода боец встаёт сам"), bGetUp && !bRoll && !bGroundAttack);
				TestTrue(TEXT("лежать можно не дольше предела"), DownFrames >= Fc::kDownMaxFrames && DownFrames <= Fc::kDownMaxFrames + 12);
			}
			if (Mode == 1) TestTrue(TEXT("«вверх» лёжа — перекат в сторону"), bRoll);
			if (Mode == 2) TestTrue(TEXT("кнопка лёжа — удар с пола"), bGroundAttack);
		}

		for (int32 Mode = 0; Mode < 2; ++Mode)
		{
			// технический подъём: манекен жмёт кнопку перед приземлением (Mode 1) или не жмёт (Mode 0)
			Fc::MatchState S;
			Fc::InitMatch(S, 800);
			S.F[1].NoGuard = 1;
			bool bAir = false, bLay = false, bTech = false;
			for (int32 Frame = 1; Frame <= 260; ++Frame)
			{
				const uint32 In0 = (Frame <= 2) ? (DirToRawP1(LauncherDef.Dir) | (uint32)LauncherDef.Buttons) : 0u;
				const uint32 In1 = (Mode == 1 && bAir && (Frame % 4) < 2) ? (uint32)Fc::In_1 : 0u;
				Fc::Step(S, Data, In0, In1);
				const Fc::Fighter& D = S.F[1];
				bAir |= (D.State == Fc::St_Air);
				bLay |= (D.State == Fc::St_Down);
				bTech |= (D.State == Fc::St_GetUp && !bLay);
				if (bAir && Fc::IsActionable(D)) break;
			}
			if (Mode == 1) TestTrue(TEXT("технический подъём: встаёт, не полежав"), bTech && !bLay);
			else TestTrue(TEXT("без кнопки после подброса лежит"), bLay && !bTech);
		}
	}

	// --- удары при вставании и из приседа не выходят из стойки ---
	{
		const int32 Ws = FindFirst(San, [](const Fc::MoveDef& M) { return M.Stance == Fc::Sn_WhileStanding; });
		const int32 Fc_ = FindFirst(San, [](const Fc::MoveDef& M) { return M.Stance == Fc::Sn_FullCrouch; });
		if (TestTrue(TEXT("у Сани есть WS и FC приёмы"), Ws >= 0 && Fc_ >= 0))
		{
			Fc::MatchState S;
			Fc::InitMatch(S);
			const uint32 Btn = (uint32)San.Set.Moves[Ws].Buttons;
			for (int32 Frame = 1; Frame <= 10; ++Frame) Fc::Step(S, Data, (Frame >= 3 && Frame <= 4) ? Btn : 0u, 0);
			TestTrue(TEXT("та же кнопка стоя даёт обычный приём, а не WS"), S.F[0].LastMoveIdx >= 0 && S.F[0].LastMoveIdx != Ws);
		}
	}

	// --- раунды: нокаут -> пауза -> новый раунд; матч до 2 побед ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S, 800, 60, 2);
		TestEqual(TEXT("раунд 1"), S.Round, 1);
		TestEqual(TEXT("таймер 60 с"), S.Timer, 60 * Fc::kTickRate);
		int32 LastRound = 0, RoundEnds = 0, PrevPhase = Fc::Ph_Fight;
		for (int32 Frame = 1; Frame <= 1200 && S.Phase != Fc::Ph_MatchOver; ++Frame)
		{
			if (S.Round != LastRound)
			{
				// в начале каждого раунда у соперника остаётся 3 здоровья (белый ящик: правим состояние прямо в тесте)
				LastRound = S.Round;
				TestEqual(TEXT("новый раунд: здоровье восстановлено"), S.F[1].Health, Fc::kMaxHealth);
				TestEqual(TEXT("новый раунд: таймер сброшен"), S.Timer, 60 * Fc::kTickRate);
				S.F[1].Health = 3;
				S.F[1].NoGuard = 1;
			}
			Fc::Step(S, Data, MashMove(JabDef, Frame), 0);
			if (S.Phase == Fc::Ph_RoundEnd && PrevPhase == Fc::Ph_Fight) ++RoundEnds;
			PrevPhase = S.Phase;
		}
		TestEqual(TEXT("матч закончен"), S.Phase, (int32)Fc::Ph_MatchOver);
		TestEqual(TEXT("сыграно два раунда"), RoundEnds, 2);
		TestEqual(TEXT("победы игрока 1"), S.Wins[0], 2);
		TestEqual(TEXT("победы игрока 2"), S.Wins[1], 0);
		TestEqual(TEXT("победитель матча"), S.MatchWinner, 0);

		const uint64 HashOver = Fc::HashState(S);
		const int32 FrameOver = S.Frame;
		for (int32 K = 0; K < 30; ++K) Fc::Step(S, Data, Fc::In_1, Fc::In_1);
		TestTrue(TEXT("после конца матча бой стоит"), S.Frame == FrameOver + 30 && S.F[1].Health == 0 && S.Phase == Fc::Ph_MatchOver && HashOver != 0);
	}

	// --- вступление раунда: бойцы стоят, ввод не принимается, таймер не идёт ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S, 800, 60, 2, 0, 80);
		TestEqual(TEXT("вступление: раунд начинается с него"), S.Phase, (int32)Fc::Ph_Intro);
		const int32 X0 = S.F[0].X;
		for (int32 Frame = 1; Frame <= 79; ++Frame) Fc::Step(S, Data, Fc::In_Right | Fc::In_1, 0);
		TestTrue(TEXT("вступление: боец не двигается и не бьёт"), S.F[0].X == X0 && S.F[0].LastMoveIdx < 0 && S.Phase == Fc::Ph_Intro);
		TestEqual(TEXT("вступление: таймер стоит"), S.Timer, 60 * Fc::kTickRate);
		for (int32 Frame = 0; Frame < 5; ++Frame) Fc::Step(S, Data, Fc::In_Right, 0);
		TestTrue(TEXT("после вступления бой идёт"), S.Phase == Fc::Ph_Fight && S.F[0].X > X0 && S.Timer < 60 * Fc::kTickRate);
	}

	// --- время вышло: побеждает тот, у кого больше здоровья; при равенстве — ничья, очко обоим ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S, 2000, 1, 2);
		S.F[1].Health = 100;
		for (int32 Frame = 0; Frame < 61 && S.Phase == Fc::Ph_Fight; ++Frame) Fc::Step(S, Data, 0, 0);
		TestEqual(TEXT("время вышло: раунд окончен"), S.Phase, (int32)Fc::Ph_RoundEnd);
		TestEqual(TEXT("время вышло: победил тот, у кого больше здоровья"), S.RoundWinner, 0);
		TestTrue(TEXT("время вышло: очко победителю"), S.Wins[0] == 1 && S.Wins[1] == 0);

		Fc::InitMatch(S, 2000, 1, 2);
		for (int32 Frame = 0; Frame < 61 && S.Phase == Fc::Ph_Fight; ++Frame) Fc::Step(S, Data, 0, 0);
		TestEqual(TEXT("равное здоровье: ничья"), S.RoundWinner, -1);
		TestTrue(TEXT("ничья: очко обоим"), S.Wins[0] == 1 && S.Wins[1] == 1);
	}

	// --- «Живой круг» и «Уважение толпы» (раздел 6) ---
	{
		const int32 Cross = San.FindIndex(TEXT("SAN_003"));
		if (TestTrue(TEXT("у Сани есть кросс"), Cross >= 0))
		{
			const Fc::MoveDef& CrossDef = San.Set.Moves[Cross];
			const Fc::MatchData CrowdData = World.DataIn(0, 0, World.Crowd); // толпа на радиусе 4000
			int32 BounceFrames[2] = { 0, 0 };
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				// проход 1: толпа уже за атакующего — оглушение длиннее на 4 кадра
				Fc::MatchState S;
				Fc::InitMatch(S, 800, 0, 0, 3500); // манекен в 100 мм от толпы
				S.F[1].NoGuard = 1;
				if (Pass == 1) S.Respect[0] = Fc::kRespectMax;
				bool bBounced = false, bEvent = false, bLay = false;
				int32 EdgeX = 0;
				for (int32 Frame = 1; Frame <= 140; ++Frame)
				{
					const int32 EventsBefore = S.EventCount;
					Fc::Step(S, CrowdData, Frame <= 2 ? (uint32)CrossDef.Buttons : 0u, 0);
					if (S.EventCount != EventsBefore && S.EventResult == Fc::Hr_CrowdBounce) { bEvent = true; EdgeX = S.F[1].X; }
					if (S.F[1].State == Fc::St_CrowdBounce) { bBounced = true; ++BounceFrames[Pass]; }
					bLay |= (S.F[1].State == Fc::St_Down);
					if (bBounced && Fc::IsActionable(S.F[1])) break;
				}
				TestTrue(TEXT("Живой круг: толпа вытолкнула бойца"), bBounced && bEvent);
				TestTrue(TEXT("Живой круг: отскок к центру"), S.F[1].X < EdgeX - 300);
				TestFalse(TEXT("Живой круг: боец остаётся на ногах"), bLay);
				if (Pass == 0) TestEqual(TEXT("Живой круг: уважение атакующему"), S.Respect[0], Fc::kRespectWall);
			}
			TestEqual(TEXT("Живой круг: толпа за атакующего — оглушение +4 кадра"), BounceFrames[1] - BounceFrames[0], Fc::kCrowdFavorBonus);

			// комбо после толпы режется сильнее, чем у стены: второй удар — 60%, а не 70%
			Fc::MatchState S;
			Fc::InitMatch(S, 800, 0, 0, 3500);
			S.F[1].NoGuard = 1;
			TArray<int32> Drops;
			bool bBounced = false;
			for (int32 Frame = 1; Frame <= 140 && Drops.Num() < 2; ++Frame)
			{
				uint32 In = 0;
				if (Frame <= 2) In = (uint32)CrossDef.Buttons;
				else if (bBounced) In = MashMove(JabDef, Frame);
				const int32 Before = S.F[1].Health;
				Fc::Step(S, CrowdData, In, 0);
				if (S.F[1].Health < Before) Drops.Add(Before - S.F[1].Health);
				bBounced |= (S.F[1].State == Fc::St_CrowdBounce);
			}
			if (TestEqual(TEXT("Живой круг: комбо после толпы достаёт"), Drops.Num(), 2))
			{
				TestEqual(TEXT("Живой круг: второй удар — 60%"), Drops[1], FMath::Max(1, San.Rows[Jab].Damage * 60 / 100));
			}
		}

		// контрхит и вырыв из броска поднимают уважение
		const Fc::MoveDef& L = San.Set.Moves[Launcher];
		Fc::MatchState S;
		Fc::InitMatch(S, 800);
		for (int32 Frame = 1; Frame <= 30; ++Frame)
		{
			// игрок 2 начинает лаунчер (d/f = вниз + влево), игрок 1 перебивает джебом
			Fc::Step(S, Data, Frame <= 2 ? (uint32)JabDef.Buttons : 0u, Frame <= 2 ? (kP2DownForward | (uint32)L.Buttons) : 0u);
		}
		TestEqual(TEXT("уважение: контрхит"), S.Respect[0], Fc::kRespectCounterHit);

		const int32 Throw = San.FindIndex(TEXT("SAN_030"));
		if (TestTrue(TEXT("у Сани есть бросок"), Throw >= 0))
		{
			const Fc::MoveDef& T = San.Set.Moves[Throw];
			Fc::InitMatch(S, 800);
			for (int32 Frame = 1; Frame <= 60; ++Frame)
			{
				const uint32 Break = (Frame == T.Startup + 8) ? (uint32)T.BreakButton : 0u;
				Fc::Step(S, Data, Frame <= 2 ? (uint32)T.Buttons : 0u, Break);
			}
			TestEqual(TEXT("уважение: вырыв из броска — тому, кто вырвался"), S.Respect[1], Fc::kRespectThrowBreak);
			TestEqual(TEXT("уважение: бросавшему за вырыв ничего"), S.Respect[0], 0);
		}
	}

	// --- разрушаемая арена (раздел 6) ---
	{
		const int32 Cross = San.FindIndex(TEXT("SAN_003"));   // с «Вмазкой», но лёгкий (хитстоп 6)
		const int32 Heavy = FindFirst(San, [](const Fc::MoveDef& M) { return IsPlainRoot(M) && M.WallSplat && M.Hitstop >= Fc::kHeavyHitstop; });
		if (TestTrue(TEXT("у Сани есть лёгкий и тяжёлый удары с Вмазкой"), Cross >= 0 && Heavy >= 0))
		{
			const Fc::MatchData BreakData = World.DataIn(0, 0, World.BoxBreak, &World.Zone2); // разрушаемая стена на X = +4000
			// 0 — лёгкий удар: обычная вмазка; 1 — тяжёлый: пролом; 2 — лёгкий в Кураже: пролом; 3 — тяжёлый в обычную стену: вмазка
			for (int32 Pass = 0; Pass < 4; ++Pass)
			{
				const Fc::MoveDef& M = San.Set.Moves[(Pass == 1 || Pass == 3) ? Heavy : Cross];
				const Fc::MatchData& UseData = (Pass == 3) ? World.Data(0, 0, true) : BreakData;
				const int32 Start = (Pass == 2) ? 6 : 1;
				Fc::MatchState S;
				Fc::InitMatch(S, 800, 60, 2, 3200);
				S.F[1].NoGuard = 1;
				bool bSplat = false, bBreak = false;
				int32 FreezeFrames = 0, TimerAtBreak = 0, StunAtBreak = 0;
				for (int32 Frame = 1; Frame <= 200; ++Frame)
				{
					uint32 In = 0;
					if (Pass == 2 && Frame <= 2) In = Fc::In_K;
					if (Frame == Start || Frame == Start + 1) In = (uint32)M.Buttons;
					const int32 EventsBefore = S.EventCount;
					Fc::Step(S, UseData, In, 0);
					if (S.EventCount != EventsBefore && S.EventResult == Fc::Hr_ArenaBreak)
					{
						bBreak = true;
						TimerAtBreak = S.Timer;
						StunAtBreak = S.F[1].Stun;
						TestTrue(TEXT("разрушение: бойцы перенесены в центр второй зоны"), FMath::Abs(S.F[0].X + S.F[1].X) <= 2);
					}
					else if (S.Freeze > 0)
					{
						++FreezeFrames;
						TestTrue(TEXT("разрушение: во время вставки симуляция стоит"), S.Timer == TimerAtBreak && S.F[1].Stun == StunAtBreak);
					}
					bSplat |= (S.F[1].State == Fc::St_WallSplat);
					if ((bSplat || bBreak) && Fc::IsActionable(S.F[1])) break;
				}
				if (Pass == 0 || Pass == 3)
				{
					TestTrue(TEXT("разрушение: без тяжёлого удара или не та стена — обычная вмазка"), bSplat && !bBreak && S.Zone == 0);
				}
				else
				{
					TestTrue(Pass == 1 ? TEXT("разрушение: тяжёлый удар проламывает стену") : TEXT("разрушение: в Кураже стену проламывает и лёгкий удар"), bBreak && !bSplat);
					TestEqual(TEXT("разрушение: бой во второй зоне"), S.Zone, 1);
					TestEqual(TEXT("разрушение: вставка 1,5 секунды"), FreezeFrames, Fc::kArenaBreakFreeze - 1);
				}
			}

			// вторая зона остаётся на следующие раунды, и её стены дальше
			Fc::MatchState S;
			Fc::InitMatch(S, 800, 0, 0, 0);
			S.Zone = 1;
			for (int32 Frame = 0; Frame < 400; ++Frame) Fc::Step(S, BreakData, Fc::In_Left, Fc::In_Left);
			TestTrue(TEXT("вторая зона: стены на 6 м, а не на 4"), S.F[0].X < -5000 && S.F[0].X >= -6000 + Fc::kPushRadius - 2);
		}
	}

	// --- у стены отталкивает не соперника, а атакующего ---
	{
		int32 Gap[2] = { 0, 0 };
		for (int32 Pass = 0; Pass < 2; ++Pass)
		{
			const Fc::MatchData WallData = World.Data(0, 0, true); // стены на ±4000
			Fc::MatchState S;
			Fc::InitMatch(S, 800, 0, 0, Pass == 0 ? 0 : 3200);     // во втором проходе манекен в 100 мм от стены
			for (int32 Frame = 1; Frame <= 70; ++Frame) Fc::Step(S, WallData, Frame <= 2 ? (uint32)JabDef.Buttons : 0u, 0);
			TestEqual(TEXT("джеб заблокирован"), S.F[0].LastHitResult, (int32)Fc::Hr_Block);
			Gap[Pass] = S.F[1].X - S.F[0].X;
			if (Pass == 1) TestTrue(TEXT("манекен упёрся в стену"), S.F[1].X >= 4000 - Fc::kPushRadius - 2);
		}
		TestTrue(TEXT("у стены атакующего отталкивает на ту же дистанцию"), FMath::Abs(Gap[0] - Gap[1]) <= 12);
	}

	// --- бег и сайдвок ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S, 7000);
		const int32 X0 = S.F[0].X;
		bool bRun = false;
		for (int32 Frame = 0; Frame < 60; ++Frame)
		{
			// f, f и держать «вперёд»
			const uint32 In = (Frame == 2 || Frame == 3) ? 0u : (uint32)Fc::In_Right;
			Fc::Step(S, Data, In, 0);
			bRun |= (S.F[0].State == Fc::St_Run);
		}
		TestTrue(TEXT("удержание «вперёд» после рывка — бег"), bRun && S.F[0].X - X0 > Fc::kDashFrames * Fc::kDashSpeed + 20 * Fc::kRunSpeed);
		for (int32 Frame = 0; Frame < 3; ++Frame) Fc::Step(S, Data, 0, 0);
		TestTrue(TEXT("отпустил «вперёд» — бег закончился"), Fc::IsActionable(S.F[0]));

		Fc::InitMatch(S, 3000);
		const int32 Y0 = S.F[0].Y;
		bool bWalk = false;
		for (int32 Frame = 0; Frame < 50; ++Frame)
		{
			Fc::Step(S, Data, Fc::In_Up, 0);
			bWalk |= (S.F[0].State == Fc::St_Sidewalk);
		}
		TestTrue(TEXT("удержание «вверх» после сайдстепа — сайдвок"), bWalk && FMath::Abs(S.F[0].Y - Y0) > Fc::kSidestepFrames * Fc::kSidestepSpeed + 300);
	}

	// --- парирование низа: d/f прямо перед ударом ---
	{
		const int32 Low = San.FindIndex(TEXT("SAN_006"));
		if (TestTrue(TEXT("у Сани есть лоу-кик"), Low >= 0))
		{
			const Fc::MoveDef& L = San.Set.Moves[Low];
			for (int32 Pass = 0; Pass < 2; ++Pass)
			{
				// проход 0: d/f за 4 кадра до удара — парирование; проход 1: d/f держится с самого начала — поздно, удар проходит
				const int32 ParryFrom = (Pass == 0) ? L.Startup - 4 : 1;
				Fc::MatchState S;
				Fc::InitMatch(S, 800);
				int32 HitFrame = 0;
				for (int32 Frame = 1; Frame <= 120; ++Frame)
				{
					const uint32 In0 = (Frame <= 2) ? (DirToRawP1(L.Dir) | (uint32)L.Buttons) : 0u;
					const uint32 In1 = (Frame >= ParryFrom && Frame <= L.Startup + 2) ? kP2DownForward : 0u;
					Fc::Step(S, Data, In0, In1);
					if (HitFrame == 0 && S.F[0].LastHitResult != Fc::Hr_None) HitFrame = S.Frame;
					if (HitFrame > 0 && Fc::IsActionable(S.F[0]) && Fc::IsActionable(S.F[1]) && S.F[0].ActionableSince > HitFrame) break;
				}
				if (Pass == 0)
				{
					TestEqual(TEXT("низ парирован"), S.F[0].LastHitResult, (int32)Fc::Hr_Parry);
					TestEqual(TEXT("парирование: урона нет"), S.F[1].Health, Fc::kMaxHealth);
					TestEqual(TEXT("парирование: +20 парировавшему"), S.F[0].ActionableSince - S.F[1].ActionableSince, Fc::kParriedFrames - Fc::kParryRecover);
				}
				else
				{
					TestEqual(TEXT("d/f заранее — не парирование"), S.F[0].LastHitResult, (int32)Fc::Hr_Hit);
				}
			}
		}
	}

	// --- Кураж (раздел 6) ---
	{
		const int32 Mid = San.FindIndex(TEXT("SAN_004"));
		const int32 Starter = FindFirst(San, [](const Fc::MoveDef& M) { return M.Special == Fc::Sp_KurazhStarter; });
		if (TestTrue(TEXT("у Сани есть мид-кик и заводила"), Mid >= 0 && Starter >= 0))
		{
			const Fc::MoveDef& MidDef = San.Set.Moves[Mid];
			const int32 MidDamage = San.Rows[Mid].Damage;

			// включение кнопкой «К», таймер 10 секунд, раз за раунд
			Fc::MatchState S;
			Fc::InitMatch(S, 3000);
			for (int32 Frame = 1; Frame <= 100; ++Frame) Fc::Step(S, Data, Frame <= 2 ? (uint32)Fc::In_K : 0u, 0);
			TestEqual(TEXT("Кураж включён и идёт 10 секунд"), S.F[0].KurazhFrames, Fc::kKurazhFrames - 100);
			for (int32 Frame = 0; Frame < Fc::kKurazhFrames; ++Frame) Fc::Step(S, Data, 0, 0);
			TestEqual(TEXT("Кураж закончился"), S.F[0].KurazhFrames, 0);
			for (int32 Frame = 0; Frame < 10; ++Frame) Fc::Step(S, Data, Frame < 2 ? (uint32)Fc::In_K : 0u, 0);
			TestEqual(TEXT("Кураж — раз за раунд"), S.F[0].KurazhFrames, 0);

			// +10% урона и остановка таймера на время оглушения соперника
			Fc::InitMatch(S, 800);
			S.F[1].NoGuard = 1;
			for (int32 Frame = 1; Frame <= 100; ++Frame)
			{
				uint32 In = 0;
				if (Frame <= 2) In = Fc::In_K;
				if (Frame == 6 || Frame == 7) In = (uint32)MidDef.Buttons;
				Fc::Step(S, Data, In, 0);
			}
			TestEqual(TEXT("Кураж: +10% урона"), Fc::kMaxHealth - S.F[1].Health, MidDamage * (100 + Fc::kKurazhDamagePct) / 100);
			TestTrue(TEXT("Кураж: таймер стоит, пока соперник оглушён"), S.F[0].KurazhFrames >= Fc::kKurazhFrames - 100 + San.Set.Moves[Mid].HitStun);

			// урон через блок: 15% урона приёма
			Fc::InitMatch(S, 800);
			for (int32 Frame = 1; Frame <= 60; ++Frame)
			{
				uint32 In = 0;
				if (Frame <= 2) In = Fc::In_K;
				if (Frame == 6 || Frame == 7) In = (uint32)MidDef.Buttons;
				Fc::Step(S, Data, In, 0);
			}
			TestEqual(TEXT("Кураж: удар заблокирован"), S.F[0].LastHitResult, (int32)Fc::Hr_Block);
			TestEqual(TEXT("Кураж: урон через блок 15%"), Fc::kMaxHealth - S.F[1].Health, FMath::Max(1, MidDamage * Fc::kKurazhChipPct / 100));

			// «Рывок»: f+К после заблокированного удара сжигает остаток Куража в рывок
			Fc::InitMatch(S, 800);
			bool bKDash = false;
			for (int32 Frame = 1; Frame <= 60; ++Frame)
			{
				uint32 In = 0;
				if (Frame <= 2) In = Fc::In_K;
				if (Frame == 6 || Frame == 7) In = (uint32)JabDef.Buttons;
				if (Frame >= 24 && Frame <= 26) In = Fc::In_Right | Fc::In_K;
				Fc::Step(S, Data, In, 0);
				bKDash |= (S.F[0].State == Fc::St_Dash && S.F[0].KDash);
			}
			TestTrue(TEXT("Кураж: «Рывок» из приёма"), bKDash);
			TestEqual(TEXT("Кураж: «Рывок» сжигает остаток"), S.F[0].KurazhFrames, 0);

			// «заводила»: попадание включает Кураж без кнопки
			const FProbe St = Probe(Data, Starter, EDummy::NoGuard);
			TestEqual(TEXT("заводила попал"), St.Result, (int32)Fc::Hr_Hit);
			Fc::InitMatch(S, 800);
			S.F[1].NoGuard = 1;
			const Fc::MoveDef& StDef = San.Set.Moves[Starter];
			for (int32 Frame = 1; Frame <= 40; ++Frame) Fc::Step(S, Data, Frame <= 2 ? (DirToRawP1(StDef.Dir) | (uint32)StDef.Buttons) : 0u, 0);
			TestTrue(TEXT("заводила включил Кураж"), S.F[0].KurazhFrames > 0 && S.F[0].KurazhUsed == 1);
		}
	}

	// --- злость и «Последний довод» (раздел 6) ---
	{
		const int32 Mid = San.FindIndex(TEXT("SAN_004"));
		const int32 Low = San.FindIndex(TEXT("SAN_006"));
		const int32 Dovod = FindFirst(San, [](const Fc::MoveDef& M) { return M.Special == Fc::Sp_Dovod; });
		if (TestTrue(TEXT("у Сани есть «Последний довод»"), Mid >= 0 && Low >= 0 && Dovod >= 0))
		{
			const Fc::MoveDef& MidDef = San.Set.Moves[Mid];
			const Fc::MoveDef& LowDef = San.Set.Moves[Low];
			const Fc::MoveDef& DovodDef = San.Set.Moves[Dovod];
			const int32 MidDamage = San.Rows[Mid].Damage;
			const uint32 DovodIn = DirToRawP1(DovodDef.Dir) | (uint32)DovodDef.Buttons;

			// на злости (здоровье ниже 25%) урон +10%
			Fc::MatchState S;
			Fc::InitMatch(S, 800);
			S.F[0].Health = 40;
			S.F[1].NoGuard = 1;
			for (int32 Frame = 1; Frame <= 40; ++Frame) Fc::Step(S, Data, Frame <= 2 ? (uint32)MidDef.Buttons : 0u, 0);
			TestEqual(TEXT("злость: +10% урона"), Fc::kMaxHealth - S.F[1].Health, MidDamage * (100 + Fc::kRageDamagePct) / 100);

			// при полном здоровье «Последний довод» недоступен
			Fc::InitMatch(S, 800);
			for (int32 Frame = 1; Frame <= 10; ++Frame) Fc::Step(S, Data, Frame <= 2 ? DovodIn : 0u, 0);
			TestTrue(TEXT("без злости «Последнего довода» нет"), S.F[0].LastMoveIdx != Dovod);

			// раз за раунд; кнопкой «К» — если Кураж уже потрачен
			Fc::InitMatch(S, 800);
			S.F[0].Health = 40;
			S.F[0].KurazhUsed = 1;
			int32 Starts = 0, PrevStart = -1;
			for (int32 Frame = 1; Frame <= 260; ++Frame)
			{
				const uint32 In = (Frame % 100 == 1 || Frame % 100 == 2) ? (uint32)Fc::In_K : 0u; // три попытки
				Fc::Step(S, Data, In, kP2CrouchGuard * 0);
				if (S.F[0].LastMoveIdx == Dovod && S.F[0].LastMoveStart != PrevStart) { ++Starts; PrevStart = S.F[0].LastMoveStart; }
			}
			TestEqual(TEXT("«Последний довод» кнопкой К — раз за раунд"), Starts, 1);

			// броня: средний удар соперника не прерывает, урон проходит, довод попадает
			Fc::InitMatch(S, 800);
			S.F[0].Health = 40;
			for (int32 Frame = 1; Frame <= 80; ++Frame)
			{
				Fc::Step(S, Data, Frame <= 2 ? DovodIn : 0u, Frame <= 2 ? (uint32)MidDef.Buttons : 0u);
			}
			TestEqual(TEXT("броня: урон от среднего удара прошёл"), S.F[0].Health, 40 - MidDamage);
			TestTrue(TEXT("броня: «Последний довод» не прерван и попал"), S.F[1].Health < Fc::kMaxHealth - 50);

			// низ пробивает броню
			Fc::InitMatch(S, 800);
			S.F[0].Health = 40;
			for (int32 Frame = 1; Frame <= 80; ++Frame)
			{
				// игрок 2: d+3 — чистое «вниз» и кнопка
				Fc::Step(S, Data, Frame <= 2 ? DovodIn : 0u, Frame <= 2 ? (Fc::In_Down | (uint32)LowDef.Buttons) : 0u);
			}
			TestEqual(TEXT("низ пробивает броню: довод прерван"), S.F[1].Health, Fc::kMaxHealth);
			TestTrue(TEXT("низ пробивает броню: урон получен"), S.F[0].Health < 40);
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
			Fc::Step(S, Data, Frame < (int32)UE_ARRAY_COUNT(Tape) ? Tape[Frame] : 0, 0);
			bDashed |= (S.F[0].State == Fc::St_Dash);
		}
		TestTrue(TEXT("f,f даёт рывок"), bDashed && S.F[0].X > X0 + 1000);

		Fc::InitMatch(S);
		const uint32 Tape2[] = { Fc::In_Left, Fc::In_Left, 0, 0, Fc::In_Left, Fc::In_Left };
		bool bBack = false;
		for (int32 Frame = 0; Frame < 30; ++Frame)
		{
			Fc::Step(S, Data, Frame < (int32)UE_ARRAY_COUNT(Tape2) ? Tape2[Frame] : 0, 0);
			bBack |= (S.F[0].State == Fc::St_Backdash);
		}
		TestTrue(TEXT("b,b даёт бэкдэш"), bBack && S.F[0].X < X0 - 800);

		// слишком медленное двойное нажатие рывком не считается
		Fc::InitMatch(S);
		bool bSlowDash = false;
		for (int32 Frame = 0; Frame < 40; ++Frame)
		{
			const uint32 In = (Frame < 2 || (Frame >= 16 && Frame < 18)) ? (uint32)Fc::In_Right : 0u;
			Fc::Step(S, Data, In, 0);
			bSlowDash |= (S.F[0].State == Fc::St_Dash);
		}
		TestFalse(TEXT("f ... f через 16 кадров — не рывок"), bSlowDash);
	}

	// --- push-box и стены: бойцы не проходят друг сквозь друга и не выходят из арены ---
	{
		Fc::MatchState S;
		Fc::InitMatch(S);
		int32 MinDist = 100000;
		for (int32 Frame = 0; Frame < 300; ++Frame)
		{
			Fc::Step(S, Data, Fc::In_Right, Fc::In_Left); // оба идут навстречу
			MinDist = FMath::Min(MinDist, S.F[1].X - S.F[0].X);
		}
		TestTrue(TEXT("push-box держит дистанцию"), MinDist >= 2 * Fc::kPushRadius - 2);

		const Fc::MatchData WallData = World.Data(0, 0, true);
		Fc::InitMatch(S);
		for (int32 Frame = 0; Frame < 600; ++Frame) Fc::Step(S, WallData, Fc::In_Left, Fc::In_Left); // оба пятятся/идут влево
		TestTrue(TEXT("стена не выпускает из арены"), S.F[0].X >= -4000 + Fc::kPushRadius - 2 && S.F[1].X <= 4000);
	}

	return true;
}
