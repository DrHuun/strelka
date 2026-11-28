// FightCore — шаг симуляции. Один вызов Step = один кадр (1/60 с).
//
// Порядок кадра:
//   1. буфер ввода (всегда, даже в хитстопе)
//   2. хитстоп: оба бойца стоят, кадр на этом заканчивается
//   3. автоматы состояний обоих бойцов
//   4. окно вырыва из броска
//   5. разворот к сопернику, подшаг приёма, push-box, граница арены
//   6. попадания: сначала находим оба, потом применяем оба (размен честный, порядок игроков не важен)
#include "FcInternal.h"

namespace Fc
{
	// ---------------------------------------------------------------- служебное

	bool IsActionable(const Fighter& F)
	{
		return F.State == St_Idle || F.State == St_Crouch;
	}

	void InitMatch(MatchState& S, int32_t DistanceMm)
	{
		std::memset(&S, 0, sizeof(MatchState));
		for (int32_t I = 0; I < 2; ++I)
		{
			Fighter& F = S.F[I];
			F.X = (I == 0) ? -(DistanceMm / 2) : (DistanceMm - DistanceMm / 2);
			F.FaceX = (I == 0) ? kUnit : -kUnit;
			F.Health = kMaxHealth;
			F.Gravity = kGravity;
			F.MoveIdx = -1;
			F.ThrowMoveIdx = -1;
			F.LastMoveIdx = -1;
			F.LastHitFrame = -1;
			for (int32_t B = 0; B < 4; ++B) F.PressAge[B] = 255;
			F.FwdTapAge = F.BackTapAge = F.DashBufAge = F.StepBufAge = 255;
		}
	}

	uint64_t HashState(const MatchState& S)
	{
		// FNV-1a по сырым байтам: в структуре нет дыр и указателей, так что это честный хэш состояния.
		const unsigned char* P = reinterpret_cast<const unsigned char*>(&S);
		uint64_t H = 1469598103934665603ull;
		for (size_t I = 0; I < sizeof(MatchState); ++I)
		{
			H ^= P[I];
			H *= 1099511628211ull;
		}
		return H;
	}

	static void RecordEvent(MatchState& S, int32_t Attacker, int32_t Result, int32_t Damage, int32_t Z)
	{
		const Fighter& D = S.F[1 - Attacker];
		S.EventCount++;
		S.EventFrame = S.Frame;
		S.EventAttacker = Attacker;
		S.EventResult = Result;
		S.EventDamage = Damage;
		S.EventX = D.X;
		S.EventY = D.Y;
		S.EventZ = D.Z + Z;
	}

	static inline void MoveAlongFacing(Fighter& F, int32_t Mm)
	{
		F.X += (int32_t)((int64_t)F.FaceX * Mm / kUnit);
		F.Y += (int32_t)((int64_t)F.FaceY * Mm / kUnit);
	}

	static inline void ApplyPush(Fighter& D, const Fighter& From, int32_t Mm)
	{
		D.PushVX = (int32_t)((int64_t)From.FaceX * Mm / (kPushFrames * kUnit));
		D.PushVY = (int32_t)((int64_t)From.FaceY * Mm / (kPushFrames * kUnit));
		D.PushFrames = kPushFrames;
	}

	static void ToNeutral(const MatchState& S, Fighter& F)
	{
		F.State = St_Idle;
		F.StateFrame = 0;
		F.Stun = 0;
		F.Crouching = 0;
		F.MoveIdx = -1;
		F.MoveFrame = 0;
		F.ComboHits = 0;
		F.Z = 0;
		F.ActionableSince = S.Frame;
	}

	static void StartMove(const MatchState& S, const MoveSet& Moves, Fighter& F, int32_t Idx)
	{
		F.State = St_Attack;
		F.StateFrame = 0;
		F.MoveIdx = Idx;
		F.MoveFrame = 1;
		F.MoveHasHit = 0;
		F.Crouching = Moves.Moves[Idx].LowStance;
		F.LastMoveIdx = Idx;
		F.LastMoveStart = S.Frame;
		F.LastHitFrame = -1;
		F.LastHitResult = Hr_None;
	}

	// ---------------------------------------------------------------- автомат состояний

	static void TickNeutral(const MatchState& S, const MoveSet& Moves, Fighter& F, uint32_t Rel, int32_t Ax, int32_t Ay)
	{
		const int32_t MoveIdx = SelectBufferedMove(F, Moves);
		if (MoveIdx >= 0)
		{
			StartMove(S, Moves, F, MoveIdx);
			return;
		}

		if (F.DashBuf != 0)
		{
			const int32_t Kind = F.DashBuf;
			const bool bFresh = F.DashBufAge <= kInputBuffer;
			F.DashBuf = 0;
			if (bFresh)
			{
				F.State = (Kind == 1) ? St_Dash : St_Backdash;
				F.StateFrame = 1;
				F.Crouching = 0;
				MoveAlongFacing(F, (Kind == 1) ? kDashSpeed : -kBackdashSpeed);
				return;
			}
		}

		if (F.StepBuf != 0)
		{
			const int32_t Sign = F.StepBuf;
			const bool bFresh = F.StepBufAge <= kInputBuffer;
			F.StepBuf = 0;
			if (bFresh)
			{
				F.State = St_Sidestep;
				F.StateFrame = 1;
				F.Crouching = 0;
				F.SideSign = Sign;
				// «к камере» = вправо от оси игрок1 -> игрок2: (-ay, ax)
				F.X += (int32_t)((int64_t)(-Ay) * Sign * kSidestepSpeed / kUnit);
				F.Y += (int32_t)((int64_t)Ax * Sign * kSidestepSpeed / kUnit);
				return;
			}
		}

		const int32_t Dir = DirOf(Rel);
		// d/b — присед сразу; чистое d — только после окна сайдстепа.
		const bool bCrouch = (Dir == Dir_DB) || (Dir == Dir_D && F.DownHeld > kSidestepTapMax);
		F.State = bCrouch ? St_Crouch : St_Idle;
		F.Crouching = bCrouch ? 1 : 0;
		if (!bCrouch)
		{
			if (Dir == Dir_F) MoveAlongFacing(F, kWalkFwd);
			else if (Dir == Dir_B) MoveAlongFacing(F, -kWalkBack);
		}
	}

	static bool TryCancelIntoString(const MatchState& S, const MoveSet& Moves, Fighter& F)
	{
		const MoveDef& M = Moves.Moves[F.MoveIdx];
		if (M.CancelTo <= 0 || F.MoveFrame < M.CancelFrom || F.MoveFrame > M.CancelTo) return false;

		for (int32_t N = 0; N < Moves.Num; ++N)
		{
			const MoveDef& Next = Moves.Moves[N];
			if (Next.Parent != F.MoveIdx) continue;

			// Продолжение можно ввести в любой момент с начала текущего приёма.
			bool bAll = Next.Buttons != 0;
			for (int32_t B = 0; B < 4; ++B)
			{
				if ((Next.Buttons & BtnBit(B)) && F.PressAge[B] >= F.MoveFrame) bAll = false;
			}
			if (!bAll) continue;

			for (int32_t B = 0; B < 4; ++B)
			{
				if (Next.Buttons & BtnBit(B)) F.PressAge[B] = 255;
			}
			StartMove(S, Moves, F, N);
			return true;
		}
		return false;
	}

	// 1, а через кадр-два 3: одиночный удар уже начался — превращаем его в приём на две кнопки.
	static bool TryUpgradeToSimultaneous(const MatchState& S, const MoveSet& Moves, Fighter& F, uint32_t Rel)
	{
		const MoveDef& M = Moves.Moves[F.MoveIdx];
		if (M.Parent >= 0 || F.MoveFrame > 1 + kSimulWindow) return false;

		const int32_t Held = (int32_t)(Rel & In_BtnMask);
		if (Held == M.Buttons || (Held & M.Buttons) != M.Buttons) return false;

		const int32_t Dir = DirOf(Rel);
		int32_t Found = -1;
		for (int32_t N = 0; N < Moves.Num && Found < 0; ++N)
		{
			const MoveDef& C = Moves.Moves[N];
			if (C.Parent < 0 && C.Buttons == Held && (C.Dir == Dir || C.Dir == Dir_N)) Found = N;
		}
		if (Found < 0) return false;

		for (int32_t B = 0; B < 4; ++B)
		{
			if (Held & BtnBit(B)) F.PressAge[B] = 255;
		}
		StartMove(S, Moves, F, Found);
		return true;
	}

	static void TickFighter(const MatchState& S, const MoveSet& Moves, Fighter& F, uint32_t Rel, int32_t Ax, int32_t Ay)
	{
		if (F.PushFrames > 0)
		{
			F.X += F.PushVX;
			F.Y += F.PushVY;
			F.PushFrames--;
		}

		switch (F.State)
		{
		case St_Idle:
		case St_Crouch:
			TickNeutral(S, Moves, F, Rel, Ax, Ay);
			break;

		case St_Dash:
		{
			F.StateFrame++;
			const int32_t MoveIdx = SelectBufferedMove(F, Moves);
			if (MoveIdx >= 0) { StartMove(S, Moves, F, MoveIdx); break; }
			if (F.StateFrame > kDashFrames) { ToNeutral(S, F); TickNeutral(S, Moves, F, Rel, Ax, Ay); }
			else MoveAlongFacing(F, kDashSpeed);
			break;
		}

		case St_Backdash:
		{
			F.StateFrame++;
			const int32_t Dir = DirOf(Rel);
			if (F.StateFrame > kBackdashFrames)
			{
				ToNeutral(S, F);
				TickNeutral(S, Moves, F, Rel, Ax, Ay);
			}
			else if (F.StateFrame > kBackdashCrouchCancel && (Dir == Dir_D || Dir == Dir_DB))
			{
				// бэкдэш с отменой в присед
				ToNeutral(S, F);
				F.State = St_Crouch;
				F.Crouching = 1;
			}
			else MoveAlongFacing(F, -kBackdashSpeed);
			break;
		}

		case St_Sidestep:
		{
			F.StateFrame++;
			if (F.StateFrame > kSidestepAttackCancel)
			{
				const int32_t MoveIdx = SelectBufferedMove(F, Moves);
				if (MoveIdx >= 0) { StartMove(S, Moves, F, MoveIdx); break; }
			}
			if (F.StateFrame > kSidestepFrames) { ToNeutral(S, F); TickNeutral(S, Moves, F, Rel, Ax, Ay); }
			else
			{
				F.X += (int32_t)((int64_t)(-Ay) * F.SideSign * kSidestepSpeed / kUnit);
				F.Y += (int32_t)((int64_t)Ax * F.SideSign * kSidestepSpeed / kUnit);
			}
			break;
		}

		case St_Attack:
		{
			F.MoveFrame++;
			if (TryCancelIntoString(S, Moves, F)) break;
			if (TryUpgradeToSimultaneous(S, Moves, F, Rel)) break;
			if (F.MoveFrame > MoveTotalFrames(Moves.Moves[F.MoveIdx]))
			{
				ToNeutral(S, F);
				TickNeutral(S, Moves, F, Rel, Ax, Ay);
			}
			break;
		}

		case St_HitStun:
		case St_BlockStun:
		case St_Recover:
		case St_Down:
			if (F.Stun <= 0) { ToNeutral(S, F); TickNeutral(S, Moves, F, Rel, Ax, Ay); }
			else F.Stun--;
			break;

		case St_Air:
			F.Z += F.VelZ;
			F.VelZ -= F.Gravity;
			if (F.Z <= 0)
			{
				F.Z = 0;
				F.VelZ = 0;
				F.Gravity = kGravity;
				F.Crouching = 0;
				if (F.Health <= 0) F.State = St_KO;
				else { F.State = St_Down; F.Stun = kDownFrames; }
			}
			break;

		default: // St_ThrowHold, St_Thrown — ждут фазу броска; St_KO — лежит
			break;
		}
	}

	// ---------------------------------------------------------------- бросок

	static void TickThrows(MatchState& S, const MoveSet& Moves)
	{
		for (int32_t V = 0; V < 2; ++V)
		{
			Fighter& Victim = S.F[V];
			if (Victim.State != St_Thrown) continue;
			Fighter& Thrower = S.F[1 - V];
			const MoveDef& M = Moves.Moves[Victim.ThrowMoveIdx];

			Victim.StateFrame++;
			const bool bP1 = Victim.PressAge[0] == 0; // кнопка 1 нажата в этом кадре
			const bool bP2 = Victim.PressAge[1] == 0;
			if (!Victim.ThrowFailed && (bP1 || bP2))
			{
				const bool bRight = (M.BreakButton == In_1 && bP1 && !bP2) || (M.BreakButton == In_2 && bP2 && !bP1);
				if (bRight)
				{
					Victim.State = St_Recover;  Victim.Stun = kThrowBreakRecover;  Victim.StateFrame = 0;
					Thrower.State = St_Recover; Thrower.Stun = kThrowBreakRecover; Thrower.StateFrame = 0;
					Thrower.MoveIdx = -1;
					ApplyPush(Victim, Thrower, 300);
					ApplyPush(Thrower, Victim, 300);
					Thrower.LastHitResult = Hr_ThrowBreak;
					Thrower.LastHitFrame = S.Frame;
					RecordEvent(S, 1 - V, Hr_ThrowBreak, 0, 1100);
					continue;
				}
				Victim.ThrowFailed = 1; // неверная кнопка — второго шанса нет
			}

			if (Victim.StateFrame > kThrowBreakWindow)
			{
				Victim.Health -= M.Damage;
				Victim.ComboHits = 1;
				Victim.ComboDamage = M.Damage;
				Victim.State = St_Down;
				Victim.Stun = kDownFrames;
				Victim.StateFrame = 0;
				ApplyPush(Victim, Thrower, 800);

				Thrower.State = St_Recover;
				Thrower.Stun = kThrowRecover;
				Thrower.StateFrame = 0;
				Thrower.MoveIdx = -1;
				Thrower.LastHitResult = Hr_Throw;
				Thrower.LastHitFrame = S.Frame;
				RecordEvent(S, 1 - V, Hr_Throw, M.Damage, 1100);

				if (Victim.Health <= 0)
				{
					Victim.Health = 0;
					Victim.State = St_KO;
					S.RoundOver = 1;
				}
			}
		}
	}

	// ---------------------------------------------------------------- положение

	static void UpdateFacing(MatchState& S, const MoveSet& Moves)
	{
		for (int32_t I = 0; I < 2; ++I)
		{
			Fighter& F = S.F[I];
			const Fighter& O = S.F[1 - I];
			bool bTrack = false;
			switch (F.State)
			{
			case St_Idle: case St_Crouch: case St_Dash: case St_Backdash: case St_Sidestep:
			case St_HitStun: case St_BlockStun: case St_Recover:
				bTrack = true;
				break;
			case St_Attack:
			{
				// Приём наводится в первый кадр и дальше бьёт туда, куда начал, — так работает сайдстеп.
				// Самонаводящийся доворачивается весь стартап.
				const MoveDef& M = Moves.Moves[F.MoveIdx];
				bTrack = (F.MoveFrame == 1) || (M.Homing && F.MoveFrame <= M.Startup);
				break;
			}
			default:
				break;
			}
			if (bTrack) Normalize2(O.X - F.X, O.Y - F.Y, F.FaceX, F.FaceY);
		}
	}

	static void ApplyRootMotion(MatchState& S, const MoveSet& Moves)
	{
		for (int32_t I = 0; I < 2; ++I)
		{
			Fighter& F = S.F[I];
			if (F.State != St_Attack) continue;
			const MoveDef& M = Moves.Moves[F.MoveIdx];
			if (M.Advance != 0 && M.Startup > 0 && F.MoveFrame <= M.Startup) MoveAlongFacing(F, M.Advance / M.Startup);
		}
	}

	static inline bool HasPushBox(const Fighter& F)
	{
		return F.State != St_Air && F.State != St_Down && F.State != St_KO;
	}

	static void ResolvePush(MatchState& S)
	{
		Fighter& A = S.F[0];
		Fighter& B = S.F[1];
		if (!HasPushBox(A) || !HasPushBox(B)) return;

		const int32_t Dx = B.X - A.X, Dy = B.Y - A.Y;
		const int32_t Dist = (int32_t)ISqrt((int64_t)Dx * Dx + (int64_t)Dy * Dy);
		const int32_t Min = 2 * kPushRadius;
		if (Dist >= Min) return;

		int32_t Nx = A.FaceX, Ny = A.FaceY;
		Normalize2(Dx, Dy, Nx, Ny);
		const int32_t Overlap = Min - Dist;
		const int32_t Ha = (Overlap + 1) / 2;
		const int32_t Hb = Overlap - Ha;
		A.X -= (int32_t)((int64_t)Nx * Ha / kUnit);
		A.Y -= (int32_t)((int64_t)Ny * Ha / kUnit);
		B.X += (int32_t)((int64_t)Nx * Hb / kUnit);
		B.Y += (int32_t)((int64_t)Ny * Hb / kUnit);
	}

	static void ClampToArena(Fighter& F)
	{
		const int64_t D2 = (int64_t)F.X * F.X + (int64_t)F.Y * F.Y;
		if (D2 <= (int64_t)kArenaRadius * kArenaRadius) return;
		const int64_t D = ISqrt(D2);
		F.X = (int32_t)((int64_t)F.X * kArenaRadius / D);
		F.Y = (int32_t)((int64_t)F.Y * kArenaRadius / D);
	}

	// ---------------------------------------------------------------- попадания

	// 0 — не блокирует, 1 — блок стоя (верх и середина), 2 — блок сидя (низ)
	static int32_t GuardType(const Fighter& D)
	{
		if (D.NoGuard) return 0;
		switch (D.State)
		{
		case St_Idle:      return (D.PrevIn & In_Fwd) ? 0 : 1; // без ввода или «назад»
		case St_Backdash:  return 1;
		case St_Crouch:    return 2;
		case St_BlockStun: return D.Crouching ? 2 : 1;
		default:           return 0;
		}
	}

	static int32_t DetectHit(const MatchState& S, const MoveSet& Moves, int32_t Attacker)
	{
		const Fighter& A = S.F[Attacker];
		const Fighter& D = S.F[1 - Attacker];
		if (A.State != St_Attack || A.MoveHasHit) return Hr_None;

		const MoveDef& M = Moves.Moves[A.MoveIdx];
		if (A.MoveFrame < M.Startup || A.MoveFrame > M.Startup + M.Active - 1) return Hr_None;

		// лежачий неуязвим (в прототипе), бойцы в захвате — тоже
		if (D.State == St_Down || D.State == St_KO || D.State == St_ThrowHold || D.State == St_Thrown) return Hr_None;

		if (M.Level == Lv_Throw)
		{
			const bool bGrabbable = D.State == St_Idle || D.State == St_Dash || D.State == St_Backdash
				|| D.State == St_Sidestep || D.State == St_Attack;
			if (!bGrabbable || D.Crouching) return Hr_None; // присед уходит под бросок
		}
		if (M.Level == Lv_High && D.Crouching) return Hr_None; // верхний проходит над сидящим

		const Capsule Hurt = GetHurtbox(D);
		bool bTouch = false;
		for (int32_t H = 0; H < M.NumHitboxes && !bTouch; ++H)
		{
			Capsule Hit;
			if (GetHitbox(A, M, H, A.MoveFrame, Hit)) bTouch = CapsulesOverlap(Hit, Hurt);
		}
		if (!bTouch) return Hr_None;

		if (M.Level == Lv_Throw) return Hr_Throw;

		const int32_t Guard = GuardType(D);
		const bool bBlocked = (Guard == 1 && (M.Level == Lv_High || M.Level == Lv_Mid)) || (Guard == 2 && M.Level == Lv_Low);
		if (bBlocked) return Hr_Block;
		return (D.State == St_Attack) ? Hr_Counter : Hr_Hit;
	}

	static void ApplyStrike(MatchState& S, const MoveSet& Moves, int32_t Attacker, int32_t Result)
	{
		Fighter& A = S.F[Attacker];
		Fighter& D = S.F[1 - Attacker];
		const MoveDef& M = Moves.Moves[A.MoveIdx];

		A.MoveHasHit = 1;
		A.LastHitFrame = S.Frame;
		A.LastHitResult = Result;

		int32_t Damage = 0;
		int32_t Stop = M.Hitstop;

		if (Result == Hr_Block)
		{
			const bool bLow = D.Crouching != 0;
			D.State = St_BlockStun;
			D.Stun = M.BlockStun;
			D.Crouching = bLow ? 1 : 0;
			D.StateFrame = 0;
			ApplyPush(D, A, M.PushBlock);
		}
		else
		{
			const bool bCounter = (Result == Hr_Counter);
			const bool bAir = (D.State == St_Air);

			Damage = M.Damage;
			if (bCounter) Damage = Damage * (100 + kCounterHitBonusPct) / 100;
			if (bAir)
			{
				// джаггл: каждый следующий удар слабее
				static const int32_t Scale[6] = { 100, 70, 60, 50, 40, 30 };
				Damage = Damage * Scale[D.ComboHits < 5 ? D.ComboHits : 5] / 100;
				if (Damage < 1) Damage = 1;
			}
			if (D.ComboHits == 0) D.ComboDamage = 0;
			D.ComboHits++;
			D.ComboDamage += Damage;
			D.Health -= Damage;

			D.MoveIdx = -1;
			D.MoveFrame = 0;
			D.Crouching = 0;
			D.StateFrame = 0;

			const int32_t Effect = bCounter ? M.CHEffect : M.HitEffect;
			if (bAir)
			{
				// ...и подбрасывает ниже, а гравитация комбо растёт
				int32_t Pop = kJugglePop - kJugglePopDecay * D.ComboHits;
				if (Pop < kJugglePopMin) Pop = kJugglePopMin;
				D.VelZ = Pop;
				D.Gravity += kJuggleGravityGrowth;
			}
			else if (Effect == Fx_Launch)
			{
				D.State = St_Air;
				D.Z = 0;
				D.VelZ = M.LaunchVel;
				D.Gravity = kGravity;
			}
			else if (Effect == Fx_Knockdown)
			{
				D.State = St_Down;
				D.Stun = kDownFrames;
			}
			else
			{
				D.State = St_HitStun;
				D.Stun = bCounter ? M.CHStun : M.HitStun;
			}
			ApplyPush(D, A, M.PushHit);

			if (bCounter) Stop += kCounterHitStopBonus;

			if (D.Health <= 0)
			{
				D.Health = 0;
				S.RoundOver = 1;
				if (D.State != St_Air) D.State = St_KO; // в воздухе сначала упадёт
			}
		}

		if (Stop > S.Hitstop) S.Hitstop = Stop;
		RecordEvent(S, Attacker, Result, Damage, M.NumHitboxes > 0 ? M.Hitboxes[0].B.Z : 1000);
	}

	static void ApplyThrow(MatchState& S, int32_t Attacker)
	{
		Fighter& A = S.F[Attacker];
		Fighter& D = S.F[1 - Attacker];
		A.MoveHasHit = 1;
		A.State = St_ThrowHold;
		A.StateFrame = 0;
		D.ThrowMoveIdx = A.MoveIdx;
		D.ThrowFailed = 0;
		D.State = St_Thrown;
		D.StateFrame = 0;
		D.Crouching = 0;
		D.MoveIdx = -1;
		D.MoveFrame = 0;
	}

	static void ResolveHits(MatchState& S, const MoveSet& Moves)
	{
		int32_t R0 = DetectHit(S, Moves, 0);
		int32_t R1 = DetectHit(S, Moves, 1);

		if (R0 == Hr_Throw && R1 == Hr_Throw)
		{
			// оба схватили в один кадр — расходятся
			for (int32_t I = 0; I < 2; ++I)
			{
				Fighter& F = S.F[I];
				F.MoveHasHit = 1;
				F.State = St_Recover;
				F.Stun = kThrowBreakRecover;
				F.MoveIdx = -1;
				F.LastHitResult = Hr_ThrowBreak;
				F.LastHitFrame = S.Frame;
			}
			RecordEvent(S, 0, Hr_ThrowBreak, 0, 1100);
			return;
		}
		// удар в тот же кадр перебивает бросок
		if (R0 == Hr_Throw && R1 != Hr_None) R0 = Hr_None;
		if (R1 == Hr_Throw && R0 != Hr_None) R1 = Hr_None;

		if (R0 == Hr_Throw) { ApplyThrow(S, 0); return; }
		if (R1 == Hr_Throw) { ApplyThrow(S, 1); return; }

		// Размен: оба удара найдены до применения, поэтому применяются оба.
		// ApplyStrike читает приём атакующего, поэтому сохраняем индексы до того, как удар соперника их сбросит.
		const int32_t Move1 = S.F[1].MoveIdx;
		if (R0 != Hr_None) ApplyStrike(S, Moves, 0, R0);
		if (R1 != Hr_None)
		{
			const int32_t After = S.F[1].MoveIdx; // -1, если игрока 2 только что ударили
			S.F[1].MoveIdx = Move1;
			ApplyStrike(S, Moves, 1, R1);
			S.F[1].MoveIdx = After;
		}
	}

	// ---------------------------------------------------------------- кадр

	void Step(MatchState& S, const MoveSet& Moves, uint32_t Raw0, uint32_t Raw1)
	{
		S.Frame++;

		const uint32_t Rel[2] = { ToRelative(Raw0, 0), ToRelative(Raw1, 1) };
		const bool bFrozen = S.Hitstop > 0;
		UpdateInputBuffer(S.F[0], Rel[0], bFrozen);
		UpdateInputBuffer(S.F[1], Rel[1], bFrozen);

		if (bFrozen)
		{
			S.Hitstop--; // хитстоп одинаков для обоих, на фреймдату не влияет
			return;
		}

		int32_t Ax, Ay;
		GetAxis(S, Ax, Ay);

		TickFighter(S, Moves, S.F[0], Rel[0], Ax, Ay);
		TickFighter(S, Moves, S.F[1], Rel[1], Ax, Ay);

		TickThrows(S, Moves);

		UpdateFacing(S, Moves);
		ApplyRootMotion(S, Moves);
		ResolvePush(S);
		ClampToArena(S.F[0]);
		ClampToArena(S.F[1]);

		ResolveHits(S, Moves);
	}
}
