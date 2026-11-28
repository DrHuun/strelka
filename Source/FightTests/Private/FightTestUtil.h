// Общие помощники автотестов: ростер, арены и «проба» приёма по манекену.
#pragma once

#include "CoreMinimal.h"
#include "FightMoveLoader.h"
#include "FcSim.h"

namespace FightTest
{
	struct FWorld
	{
		FFightRoster Roster;
		Fc::ArenaDef Open;   // открытая арена, стен нет
		Fc::ArenaDef Box;    // закрытая 8 x 8 м

		bool Load(TArray<FString>& Errors)
		{
			Fc::MakeOpenArena(Open, 8000);
			Fc::MakeBoxArena(Box, 4000);
			return Roster.Load(Errors);
		}

		Fc::MatchData Data(int32 P1, int32 P2, bool bWalls = false) const
		{
			Fc::MatchData D;
			D.Moves[0] = &Roster.Fighters[P1].Set;
			D.Moves[1] = &Roster.Fighters[P2].Set;
			D.Arena = bWalls ? &Box : &Open;
			return D;
		}
	};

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

	inline const Fc::MoveDef& RootOf(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		const Fc::MoveDef* M = &Moves.Moves[MoveIdx];
		while (M->Parent >= 0) M = &Moves.Moves[M->Parent];
		return *M;
	}

	// Кадр, на котором нажимаются кнопки корневого приёма (зависит от положения: стоя / FC / WS / лёжа).
	inline int32 PressFrame(const Fc::MoveDef& Root)
	{
		switch (Root.Stance)
		{
		case Fc::Sn_FullCrouch:
		case Fc::Sn_WhileStanding: return 8;
		case Fc::Sn_Grounded:      return Fc::kDownMinFrames + 2;
		default:                   return 1;
		}
	}

	// Кадр, на котором приём MoveIdx должен соединиться (первый активный кадр / момент захвата).
	inline int32 ExpectedConnectFrame(const Fc::MoveSet& Moves, int32 MoveIdx)
	{
		const Fc::MoveDef& M = Moves.Moves[MoveIdx];
		const Fc::MoveDef& Root = RootOf(Moves, MoveIdx);
		const int32 T0 = PressFrame(Root);
		if (M.Parent < 0) return T0 + M.Startup - 1;
		// звено цепного броска начинается сразу после окна вырыва первого броска
		return T0 + Root.Startup - 1 + Fc::kThrowBreakWindow + 1;
	}

	// Ввод атакующего (игрок 1) на кадре Frame, чтобы выполнить приём MoveIdx.
	inline uint32 AttackerInput(const Fc::MoveSet& Moves, int32 MoveIdx, int32 Frame)
	{
		const Fc::MoveDef& M = Moves.Moves[MoveIdx];
		const Fc::MoveDef& Root = RootOf(Moves, MoveIdx);
		const int32 T0 = PressFrame(Root);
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

		if (M.Parent >= 0)
		{
			// продолжение: удар связки — через 4 кадра после первого; звено броска — во время захвата
			const int32 Next = (M.Level == Fc::Lv_Throw) ? (T0 + Root.Startup - 1 + 5) : (T0 + 4);
			if (Frame == Next || Frame == Next + 1) In = (uint32)M.Buttons;
		}
		return In;
	}

	// Выполняет приём MoveIdx игроком 1 в упор по манекену (игрок 2) и меряет, что получилось.
	inline FProbe Probe(const Fc::MatchData& Data, int32 MoveIdx, EDummy Dummy, uint32 DefenderExtra = 0, int32 ExtraFromFrame = 0)
	{
		const Fc::MoveSet& Moves = *Data.Moves[0];
		const Fc::MoveDef& M = Moves.Moves[MoveIdx];
		Fc::MatchState S;
		Fc::InitMatch(S, 800);

		if (RootOf(Moves, MoveIdx).Stance == Fc::Sn_Grounded)
		{
			S.F[0].State = Fc::St_Down; // приём с пола: атакующий начинает лёжа
			S.F[0].StateFrame = 0;
		}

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
