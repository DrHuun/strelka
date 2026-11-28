// Общие помощники автотестов: ростер, арены, записи ввода и «проба» приёма по манекену.
#pragma once

#include "CoreMinimal.h"
#include "FightMoveLoader.h"
#include "FcSim.h"

namespace FightTest
{
	struct FWorld
	{
		FFightRoster Roster;
		Fc::ArenaDef Open;      // открытая арена, стен нет
		Fc::ArenaDef Box;       // закрытая 8 x 8 м
		Fc::ArenaDef BoxBreak;  // такая же, но правая стена разрушаемая
		Fc::ArenaDef Zone2;     // вторая зона после разрушения, 12 x 12 м
		Fc::ArenaDef Crowd;     // «Живой круг» радиусом 4 м

		bool Load(TArray<FString>& Errors)
		{
			Fc::MakeOpenArena(Open, 8000);
			Fc::MakeBoxArena(Box, 4000);
			Fc::MakeBoxArena(BoxBreak, 4000);
			BoxBreak.Walls[1].Breakable = 1;
			Fc::MakeBoxArena(Zone2, 6000);
			Fc::MakeCrowdArena(Crowd, 4000);
			return Roster.Load(Errors);
		}

		Fc::MatchData DataIn(int32 P1, int32 P2, const Fc::ArenaDef& Arena, const Fc::ArenaDef* SecondZone = nullptr) const
		{
			Fc::MatchData D;
			D.Moves[0] = &Roster.Fighters[P1].Set;
			D.Moves[1] = &Roster.Fighters[P2].Set;
			D.Arena = &Arena;
			D.Zone2 = SecondZone;
			return D;
		}

		Fc::MatchData Data(int32 P1, int32 P2, bool bWalls = false) const
		{
			Fc::MatchData D;
			D.Moves[0] = &Roster.Fighters[P1].Set;
			D.Moves[1] = &Roster.Fighters[P2].Set;
			D.Arena = bWalls ? &Box : &Open;
			D.Zone2 = nullptr;
			return D;
		}
	};

	// ---------------------------------------------------------------- записи ввода

	// Генератор записи ввода. Он живёт в тестах, а не в симуляции: в логике боя случайных чисел нет.
	struct FInputTape
	{
		TArray<uint16> P[2];
	};

	inline uint32 NextRand(uint32& Seed)
	{
		Seed = Seed * 1664525u + 1013904223u;
		return Seed >> 8;
	}

	inline FInputTape MakeTape(uint32 Seed, int32 NumFrames)
	{
		static const uint16 Dirs[] = {
			0, 0, Fc::In_Right, Fc::In_Right, Fc::In_Right, Fc::In_Left, Fc::In_Down, Fc::In_Up,
			Fc::In_Down | Fc::In_Right, Fc::In_Down | Fc::In_Left, Fc::In_Left | Fc::In_Right /* SOCD */ };
		static const uint16 Btns[] = {
			0, 0, 0, Fc::In_1, Fc::In_1, Fc::In_2, Fc::In_3, Fc::In_4,
			Fc::In_1 | Fc::In_3, Fc::In_2 | Fc::In_4, Fc::In_1 | Fc::In_2, Fc::In_K };

		FInputTape Tape;
		for (int32 Pl = 0; Pl < 2; ++Pl)
		{
			Tape.P[Pl].Reserve(NumFrames);
			while (Tape.P[Pl].Num() < NumFrames)
			{
				const uint16 Dir = Dirs[NextRand(Seed) % UE_ARRAY_COUNT(Dirs)];
				const uint16 Btn = Btns[NextRand(Seed) % UE_ARRAY_COUNT(Btns)];
				const uint16 Mask = (uint16)(Dir | Btn);
				const int32 Hold = 1 + (int32)(NextRand(Seed) % 9);
				for (int32 K = 0; K < Hold && Tape.P[Pl].Num() < NumFrames; ++K) Tape.P[Pl].Add(Mask);
			}
		}
		return Tape;
	}

	// ---------------------------------------------------------------- проба приёма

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
		int32 ConnectFrame = 0;
	};

	inline uint32 DirToRawP1(int32 Dir)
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

	// Игрок 1 слева: его d/b — вниз + влево. Игрок 2 справа: его «назад» — вправо по экрану.
	const uint32 kP1CrouchBack = Fc::In_Down | Fc::In_Left;
	const uint32 kP2CrouchGuard = Fc::In_Down | Fc::In_Right;
	const uint32 kP2DownForward = Fc::In_Down | Fc::In_Left;

	// Цепочка приёма от корня до него самого: связка ударов или звенья цепного броска.
	inline TArray<int32> ChainOf(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		TArray<int32> Chain;
		for (int32 I = MoveIdx; I >= 0; I = Moves.Moves[I].Parent) Chain.Insert(I, 0);
		return Chain;
	}

	// Нужен ли приёму включённый Кураж: «Коронный» или звено, доступное только в Кураже.
	inline bool NeedsKurazh(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		for (int32 I : ChainOf(Moves, MoveIdx))
		{
			if (Moves.Moves[I].Special == Fc::Sp_NeedsKurazh || Moves.Moves[I].Special == Fc::Sp_Koronny) return true;
		}
		return false;
	}

	// Кадр, на котором нажимаются кнопки корневого приёма (зависит от положения и от того, нужен ли Кураж).
	inline int32 PressFrame(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		const Fc::MoveDef& Root = Moves.Moves[ChainOf(Moves, MoveIdx)[0]];
		int32 T0 = 1;
		if (Root.Stance == Fc::Sn_FullCrouch || Root.Stance == Fc::Sn_WhileStanding) T0 = 8;
		if (Root.Stance == Fc::Sn_Grounded) T0 = Fc::kDownMinFrames + 2;
		if (NeedsKurazh(Moves, MoveIdx)) T0 += 5; // сначала включаем Кураж кнопкой «К»
		return T0;
	}

	// Кадры, на которых соединяется каждое звено цепочки бросков (для ударов — только последний элемент важен).
	inline TArray<int32> ConnectFrames(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		const TArray<int32> Chain = ChainOf(Moves, MoveIdx);
		const Fc::MoveDef& Root = Moves.Moves[Chain[0]];
		TArray<int32> Frames;
		Frames.Add(PressFrame(Moves, MoveIdx) + Root.Startup - 1);
		// каждое следующее звено броска начинается сразу после окна вырыва предыдущего
		for (int32 K = 1; K < Chain.Num(); ++K) Frames.Add(Frames.Last() + Fc::kThrowBreakWindow + 1);
		return Frames;
	}

	inline int32 ExpectedConnectFrame(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		return ConnectFrames(Moves, MoveIdx).Last();
	}

	// Ввод атакующего (игрок 1) на кадре Frame, чтобы выполнить приём MoveIdx.
	inline uint32 AttackerInput(const Fc::MoveSet& Moves, int32 MoveIdx, int32 Frame)
	{
		const TArray<int32> Chain = ChainOf(Moves, MoveIdx);
		const Fc::MoveDef& Root = Moves.Moves[Chain[0]];
		const int32 T0 = PressFrame(Moves, MoveIdx);
		const bool bPress = (Frame == T0 || Frame == T0 + 1);
		uint32 In = 0;

		switch (Root.Stance)
		{
		case Fc::Sn_FullCrouch:
			if (Frame <= T0 + 1) In = kP1CrouchBack;        // сидим и не отпускаем низ
			if (bPress) In |= (uint32)Root.Buttons;
			break;
		case Fc::Sn_WhileStanding:
			if (Frame <= T0 - 2) In = kP1CrouchBack;        // сели, отпустили — и удар при вставании
			if (bPress) In = (uint32)Root.Buttons;
			break;
		default:
			if (bPress) In = DirToRawP1(Root.Dir) | (uint32)Root.Buttons;
			break;
		}

		if (NeedsKurazh(Moves, MoveIdx) && Frame <= 2) In |= Fc::In_K;

		if (Chain.Num() > 1)
		{
			if (Root.Level == Fc::Lv_Throw)
			{
				// звенья цепного броска вводятся во время захвата предыдущего звена
				const TArray<int32> Connects = ConnectFrames(Moves, MoveIdx);
				for (int32 K = 1; K < Chain.Num(); ++K)
				{
					const int32 At = Connects[K - 1] + 5;
					if (Frame == At || Frame == At + 1) In = (uint32)Moves.Moves[Chain[K]].Buttons;
				}
			}
			else if (Frame == T0 + 4 || Frame == T0 + 5)
			{
				In = (uint32)Moves.Moves[Chain[1]].Buttons; // продолжение связки — через 4 кадра после первого удара
			}
		}
		return In;
	}

	// Сколько урона приём должен нанести в пробе с учётом её условий (Кураж, злость).
	inline int32 ExpectedDamage(const FFightMoveLibrary& Lib, int32 MoveIdx)
	{
		const Fc::MoveDef& M = Lib.Set.Moves[MoveIdx];
		int32 Damage = Lib.Rows[MoveIdx].Damage;
		// «Коронный» сжигает Кураж в момент запуска, поэтому бонуса у него нет; звено «только в Кураже» бьёт с бонусом
		bool bKurazhActive = false;
		for (int32 I : ChainOf(Lib.Set, MoveIdx)) bKurazhActive |= (Lib.Set.Moves[I].Special == Fc::Sp_NeedsKurazh);
		if (bKurazhActive) Damage = Damage * (100 + Fc::kKurazhDamagePct) / 100;
		if (M.Special == Fc::Sp_Dovod) Damage = Damage * (100 + Fc::kRageDamagePct) / 100; // проба идёт на злости
		return Damage;
	}

	// Подготовка состояния под приём: лёжа для ударов с пола, мало здоровья для «Последнего довода».
	inline void PrepareAttacker(const Fc::MoveSet& Moves, int32 MoveIdx, Fc::MatchState& S)
	{
		const Fc::MoveDef& Root = Moves.Moves[ChainOf(Moves, MoveIdx)[0]];
		if (Root.Stance == Fc::Sn_Grounded)
		{
			S.F[0].State = Fc::St_Down;
			S.F[0].StateFrame = 0;
		}
		if (Root.Special == Fc::Sp_Dovod) S.F[0].Health = 40; // ниже четверти — «на злости»
	}

	// Выполняет приём MoveIdx игроком 1 в упор по манекену (игрок 2) и меряет, что получилось.
	inline FProbe Probe(const Fc::MatchData& Data, int32 MoveIdx, EDummy Dummy, uint32 DefenderExtra = 0, int32 ExtraFromFrame = 0)
	{
		const Fc::MoveSet& Moves = *Data.Moves[0];
		const Fc::MoveDef& M = Moves.Moves[MoveIdx];
		Fc::MatchState S;
		Fc::InitMatch(S, 800);
		PrepareAttacker(Moves, MoveIdx, S);

		uint32 DefHold = 0;
		if (Dummy == EDummy::NoGuard) S.F[1].NoGuard = 1;
		if (Dummy == EDummy::CrouchGuard) DefHold = kP2CrouchGuard;
		if (Dummy == EDummy::GuardRight && M.Level == Fc::Lv_Low) DefHold = kP2CrouchGuard;

		FProbe Out;
		int32 StartFrame = 0;
		for (int32 Frame = 1; Frame <= 500; ++Frame)
		{
			const int32 HealthBefore = S.F[1].Health;
			uint32 Def = DefHold;
			if (DefenderExtra != 0 && Frame >= ExtraFromFrame && Frame < ExtraFromFrame + 2) Def |= DefenderExtra;
			Fc::Step(S, Data, AttackerInput(Moves, MoveIdx, Frame), Def);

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
					Out.ConnectFrame = S.Frame;
					Out.Startup = S.Frame - StartFrame + 1;
					Out.DefenderStateAtHit = D.State;
					Out.Hitstop = S.Hitstop;
					Out.Result = bGrab ? (int32)Fc::Hr_Throw : A.LastHitResult;
				}
			}
			if (Out.bConnected)
			{
				Out.Damage += HealthBefore - D.Health;
				if (A.LastMoveIdx == MoveIdx && A.LastHitResult != Fc::Hr_None) Out.Result = A.LastHitResult; // итог броска
				if (Fc::IsActionable(A) && Fc::IsActionable(D) && A.ActionableSince > Out.ConnectFrame && D.ActionableSince > Out.ConnectFrame)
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
