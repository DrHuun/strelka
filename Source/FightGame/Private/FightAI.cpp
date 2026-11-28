#include "FightAI.h"

namespace
{
	// Ввод в системе бойца -> сырой экранный. Игрок 1 слева («вперёд» — вправо), игрок 2 справа.
	uint32 ToRaw(uint32 Rel, int32 Me)
	{
		if (Me == 0) return Rel;
		uint32 Out = Rel & ~(uint32)(Fc::In_Back | Fc::In_Fwd);
		if (Rel & Fc::In_Fwd) Out |= Fc::In_Left;
		if (Rel & Fc::In_Back) Out |= Fc::In_Right;
		return Out;
	}

	uint32 DirToRel(int32 Dir)
	{
		switch (Dir)
		{
		case Fc::Dir_F:  return Fc::In_Fwd;
		case Fc::Dir_B:  return Fc::In_Back;
		case Fc::Dir_D:  return Fc::In_Down;
		case Fc::Dir_U:  return Fc::In_Up;
		case Fc::Dir_DF: return Fc::In_Down | Fc::In_Fwd;
		case Fc::Dir_DB: return Fc::In_Down | Fc::In_Back;
		case Fc::Dir_UF: return Fc::In_Up | Fc::In_Fwd;
		case Fc::Dir_UB: return Fc::In_Up | Fc::In_Back;
		default:         return 0;
		}
	}

	// Примерная дальность приёма: дальний конец первого хитбокса плюс его радиус и радиус соперника.
	int32 ReachOf(const Fc::MoveDef& M)
	{
		if (M.NumHitboxes == 0) return 0;
		const Fc::HitboxDef& H = M.Hitboxes[0];
		return FMath::Max(H.A.X, H.B.X) + H.Radius + 250 + M.Advance;
	}
}

void FFightAI::Reset(uint32 InSeed, int32 InLevel)
{
	Seed = InSeed ? InSeed : 1;
	Level = FMath::Clamp(InLevel, 1, 3);
	Plan.Reset();
	PlanCursor = 0;
	Wait = 30;
	SeenAttackStart = -1;
	SeenThrowFrame = -1;
	Defence = 0;
}

uint32 FFightAI::Rand()
{
	Seed = Seed * 1664525u + 1013904223u;
	return Seed >> 8;
}

void FFightAI::PlanMove(const Fc::MoveDef& M)
{
	const uint32 In = DirToRel(M.Dir) | (uint32)M.Buttons;
	Plan.Reset();
	PlanCursor = 0;
	if (M.Dir != Fc::Dir_N) Plan.Add(DirToRel(M.Dir)); // сначала направление, потом кнопка
	Plan.Add(In);
	Plan.Add(In);
	Plan.Add(0);
}

uint32 FFightAI::Think(const Fc::MatchState& S, int32 Me, const Fc::MoveSet& Mine, const Fc::MoveSet& Theirs)
{
	const Fc::Fighter& F = S.F[Me];
	const Fc::Fighter& O = S.F[1 - Me];
	if (S.Phase != Fc::Ph_Fight) return 0;

	// заготовленный ввод доигрывается до конца
	if (PlanCursor < Plan.Num()) return ToRaw(Plan[PlanCursor++], Me);

	const float Dx = (float)(O.X - F.X), Dy = (float)(O.Y - F.Y);
	const int32 Dist = (int32)FMath::Sqrt(Dx * Dx + Dy * Dy);

	// --- в захвате: пробуем вырваться ---
	if (F.State == Fc::St_Thrown)
	{
		if (SeenThrowFrame != S.Frame - F.StateFrame && F.StateFrame >= 6)
		{
			SeenThrowFrame = S.Frame - F.StateFrame;
			const int32 Need = (F.ThrowMoveIdx >= 0 && F.ThrowMoveIdx < Theirs.Num) ? Theirs.Moves[F.ThrowMoveIdx].BreakButton : 0;
			static const int32 Guess[3] = { Fc::In_1, Fc::In_2, Fc::In_1 | Fc::In_2 };
			// сложный чаще угадывает нужную кнопку, лёгкий жмёт наугад и не всегда
			const int32 Break = Chance(Level * 25) ? Need : Guess[Rand() % 3];
			if (Chance(40 + Level * 20)) return ToRaw((uint32)Break, Me);
		}
		return 0;
	}

	// --- на полу ---
	if (F.State == Fc::St_Down)
	{
		if (F.StateFrame < Fc::kDownMinFrames + 2) return 0;
		const uint32 Pick = Rand() % 4;
		if (Pick == 0) return ToRaw(Fc::In_Up, Me);
		if (Pick == 1) return ToRaw(Fc::In_Down, Me);
		if (Pick == 2) return ToRaw(Fc::In_Back, Me);
		return 0; // полежать
	}

	// --- защита: соперник начал приём рядом — решаем один раз на приём, блокировать ли ---
	if (O.State == Fc::St_Attack && O.MoveIdx >= 0 && O.MoveIdx < Theirs.Num)
	{
		if (SeenAttackStart != O.LastMoveStart)
		{
			SeenAttackStart = O.LastMoveStart;
			const Fc::MoveDef& M = Theirs.Moves[O.MoveIdx];
			Defence = 0;
			if (Dist < ReachOf(M) + 500 && Chance(20 + Level * 22))
			{
				// лёгкий не различает уровни ударов, средний и сложный — различают чаще
				const bool bReadsLevel = Chance(Level * 30);
				Defence = (M.Level == Fc::Lv_Low && bReadsLevel) ? 2 : 1;
				if (M.Level == Fc::Lv_Throw) Defence = bReadsLevel ? 2 : 1; // от броска — присесть
			}
		}
		if (Defence != 0 && (Fc::IsActionable(F) || F.State == Fc::St_BlockStun))
		{
			return ToRaw(Defence == 2 ? (uint32)(Fc::In_Down | Fc::In_Back) : (uint32)Fc::In_Back, Me);
		}
	}
	else
	{
		Defence = 0;
	}

	if (!Fc::IsActionable(F)) return 0;

	// --- Кураж: включить, когда соперник близко ---
	if (!F.KurazhUsed && Dist < 1500 && Chance(Level)) return ToRaw(Fc::In_K, Me);

	if (Wait > 0)
	{
		--Wait;
		// пока думает — держит дистанцию: подходит, если далеко
		return (Dist > 1500) ? ToRaw(Fc::In_Fwd, Me) : 0u;
	}

	// --- нападение: выбрать приём, который достаёт с текущей дистанции ---
	int32 Candidates[Fc::kMaxMoves];
	int32 Num = 0;
	for (int32 I = 0; I < Mine.Num; ++I)
	{
		const Fc::MoveDef& M = Mine.Moves[I];
		if (M.Parent >= 0 || M.Stance != Fc::Sn_Stand) continue;
		if (M.Special == Fc::Sp_Koronny || M.Special == Fc::Sp_Dovod) continue;
		if (O.State == Fc::St_Down && !M.HitsGround) continue;
		if (ReachOf(M) >= Dist) Candidates[Num++] = I;
	}

	if (Num == 0)
	{
		// не достаём — подойти; сложный иногда делает рывок
		if (Level >= 3 && Dist > 2200 && Chance(8))
		{
			Plan = { (uint32)Fc::In_Fwd, 0u, (uint32)Fc::In_Fwd, (uint32)Fc::In_Fwd };
			PlanCursor = 0;
		}
		return ToRaw(Fc::In_Fwd, Me);
	}

	PlanMove(Mine.Moves[Candidates[Rand() % (uint32)Num]]);
	// лёгкий долго собирается с мыслями, сложный давит почти без пауз
	Wait = (Level == 1) ? 35 + (int32)(Rand() % 40) : (Level == 2 ? 14 + (int32)(Rand() % 26) : 3 + (int32)(Rand() % 12));
	return ToRaw(Plan[PlanCursor++], Me);
}
