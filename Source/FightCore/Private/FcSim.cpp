// FightCore — шаг симуляции. Один вызов Step = один кадр (1/60 с).
//
// Порядок кадра:
//   1. буфер ввода (всегда, даже в хитстопе); вне фазы боя ввод считается пустым
//   2. таймер раунда и пауза между раундами
//   3. хитстоп: оба бойца стоят, кадр на этом заканчивается
//   4. автоматы состояний обоих бойцов
//   5. окно вырыва из броска и цепные броски
//   6. разворот к сопернику, подшаг приёма, push-box, стены и граница арены («Вмазка»)
//   7. попадания: сначала находим оба, потом применяем оба (размен честный, порядок игроков не важен)
//   8. конец раунда: нокаут или время
#include "FcInternal.h"

namespace Fc
{
	// ---------------------------------------------------------------- служебное

	bool IsActionable(const Fighter& F)
	{
		return F.State == St_Idle || F.State == St_Crouch;
	}

	static void ResetFighter(const MatchState& S, Fighter& F, int32_t Index)
	{
		const int32_t NoGuard = F.NoGuard;
		std::memset(&F, 0, sizeof(Fighter));
		F.NoGuard = NoGuard;

		const int32_t D = S.StartDistance;
		F.X = S.StartOffsetX + ((Index == 0) ? -(D / 2) : (D - D / 2));
		F.FaceX = (Index == 0) ? kUnit : -kUnit;
		F.Health = kMaxHealth;
		F.Gravity = kGravity;
		F.MoveIdx = -1;
		F.ThrowMoveIdx = -1;
		F.LastMoveIdx = -1;
		F.LastHitFrame = -1;
		F.ActionableSince = S.Frame;
		for (int32_t B = 0; B < 4; ++B) F.PressAge[B] = 255;
		F.FwdTapAge = F.BackTapAge = F.DashBufAge = F.StepBufAge = F.RiseAge = 255;
	}

	static void StartRound(MatchState& S)
	{
		S.Round++;
		S.Phase = Ph_Fight;
		S.PhaseFrames = 0;
		S.Timer = S.RoundFrames;
		S.Hitstop = 0;
		S.RoundWinner = -1;
		ResetFighter(S, S.F[0], 0);
		ResetFighter(S, S.F[1], 1);
	}

	void InitMatch(MatchState& S, int32_t DistanceMm, int32_t RoundSeconds, int32_t RoundsToWin, int32_t OffsetX)
	{
		std::memset(&S, 0, sizeof(MatchState));
		S.RoundFrames = RoundSeconds * kTickRate;
		S.RoundsToWin = RoundsToWin;
		S.StartDistance = DistanceMm;
		S.StartOffsetX = OffsetX;
		S.MatchWinner = -1;
		StartRound(S);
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

	// «К камере» = вправо от оси игрок1 -> игрок2: (-ay, ax).
	static inline void MoveSideways(Fighter& F, int32_t Ax, int32_t Ay, int32_t Mm)
	{
		F.X += (int32_t)((int64_t)(-Ay) * Mm / kUnit);
		F.Y += (int32_t)((int64_t)Ax * Mm / kUnit);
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
		F.Z = 0;
		F.ActionableSince = S.Frame;
		// комбо по этому бойцу закончилось
		F.ComboHits = 0;
		F.SplatArmed = 0;
		F.WallUsed = 0;
		F.SpinUsed = 0;
	}

	static void StartMove(const MatchState& S, const MoveSet& Moves, Fighter& F, int32_t Idx)
	{
		F.State = St_Attack;
		F.StateFrame = 0;
		F.MoveIdx = Idx;
		F.MoveFrame = 1;
		F.MoveHasHit = 0;
		F.Crouching = Moves.Moves[Idx].LowStance;
		F.RiseAge = 255;
		F.LastMoveIdx = Idx;
		F.LastMoveStart = S.Frame;
		F.LastHitFrame = -1;
		F.LastHitResult = Hr_None;
	}

	static void ToDown(Fighter& F)
	{
		F.State = (F.Health <= 0) ? St_KO : St_Down;
		F.StateFrame = 0;
		F.Stun = 0;
		F.Z = 0;
		F.VelZ = 0;
		F.Gravity = kGravity;
		F.Crouching = 0;
		F.MoveIdx = -1;
		F.MoveFrame = 0;
	}

	// ---------------------------------------------------------------- автомат состояний

	static void TickNeutral(const MatchState& S, const MoveSet& Moves, Fighter& F, uint32_t Rel, int32_t Ax, int32_t Ay)
	{
		const int32_t Dir = DirOf(Rel);
		const bool bDownHeld = (Dir == Dir_D || Dir == Dir_DB || Dir == Dir_DF);
		const bool bWasCrouch = (F.State == St_Crouch);

		// Из какого положения пойдёт приём: сидит и держит низ — FC; только что встал — WS.
		int32_t Stance = Sn_Stand;
		if (bWasCrouch) Stance = bDownHeld ? Sn_FullCrouch : Sn_WhileStanding;
		else if (F.RiseAge <= kWsWindow) Stance = Sn_WhileStanding;

		const int32_t MoveIdx = SelectBufferedMove(F, Moves, Stance);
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
				F.RiseAge = 255;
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
				F.RiseAge = 255;
				F.SideSign = Sign;
				MoveSideways(F, Ax, Ay, Sign * kSidestepSpeed);
				return;
			}
		}

		// d/b — присед сразу; чистое d — только после окна сайдстепа.
		const bool bCrouch = (Dir == Dir_DB) || (Dir == Dir_D && F.DownHeld > kSidestepTapMax);
		F.State = bCrouch ? St_Crouch : St_Idle;
		F.Crouching = bCrouch ? 1 : 0;
		if (bWasCrouch && !bCrouch) F.RiseAge = 0;
		else if (F.RiseAge < 255) F.RiseAge++;

		if (!bCrouch)
		{
			if (Dir == Dir_F) MoveAlongFacing(F, Moves.WalkFwd);
			else if (Dir == Dir_B) MoveAlongFacing(F, -Moves.WalkBack);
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
			if (C.Parent < 0 && C.Stance == M.Stance && C.Buttons == Held && (C.Dir == Dir || C.Dir == Dir_N)) Found = N;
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
			const int32_t MoveIdx = SelectBufferedMove(F, Moves, Sn_Stand);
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
				const int32_t MoveIdx = SelectBufferedMove(F, Moves, Sn_Stand);
				if (MoveIdx >= 0) { StartMove(S, Moves, F, MoveIdx); break; }
			}
			if (F.StateFrame > kSidestepFrames) { ToNeutral(S, F); TickNeutral(S, Moves, F, Rel, Ax, Ay); }
			else MoveSideways(F, Ax, Ay, F.SideSign * kSidestepSpeed);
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
			if (F.Stun <= 0)
			{
				// После блока сидя боец всё ещё в приседе: отпустил низ — доступны удары при вставании (WS).
				const bool bFromLowBlock = (F.State == St_BlockStun && F.Crouching);
				ToNeutral(S, F);
				if (bFromLowBlock) { F.State = St_Crouch; F.Crouching = 1; }
				TickNeutral(S, Moves, F, Rel, Ax, Ay);
			}
			else F.Stun--;
			break;

		case St_Spin:
		case St_WallSplat:
			// докрутился / сполз со стены — падает
			if (F.Stun <= 0) ToDown(F);
			else F.Stun--;
			break;

		case St_Air:
			F.Z += F.VelZ;
			F.VelZ -= F.Gravity;
			if (F.Z <= 0)
			{
				// Технический подъём: кнопка незадолго до приземления.
				bool bTech = false;
				for (int32_t B = 0; B < 4; ++B)
				{
					if (F.PressAge[B] <= kTechWindow) { bTech = true; F.PressAge[B] = 255; }
				}
				ToDown(F);
				if (bTech && F.State == St_Down)
				{
					F.State = St_GetUp;
					F.StateFrame = kGetUpFrames - kTechGetUpFrames;
				}
			}
			break;

		case St_Down:
		{
			F.StateFrame++;
			if (F.StateFrame <= kDownMinFrames) break;

			// удар с пола
			const int32_t MoveIdx = SelectBufferedMove(F, Moves, Sn_Grounded);
			if (MoveIdx >= 0) { StartMove(S, Moves, F, MoveIdx); break; }

			const int32_t Dir = DirOf(Rel);
			if (Dir == Dir_U || Dir == Dir_D)
			{
				// перекат в сторону
				F.State = St_Roll;
				F.StateFrame = 0;
				F.SideSign = (Dir == Dir_U) ? -1 : 1;
			}
			else if (Dir == Dir_F || Dir == Dir_B || F.StateFrame > kDownMaxFrames)
			{
				// встать: по вводу или когда лежать больше нельзя
				F.State = St_GetUp;
				F.StateFrame = 0;
			}
			break;
		}

		case St_GetUp:
			F.StateFrame++;
			if (F.StateFrame > kGetUpFrames) { ToNeutral(S, F); TickNeutral(S, Moves, F, Rel, Ax, Ay); }
			break;

		case St_Roll:
			F.StateFrame++;
			if (F.StateFrame > kRollFrames) { ToNeutral(S, F); TickNeutral(S, Moves, F, Rel, Ax, Ay); }
			else MoveSideways(F, Ax, Ay, F.SideSign * kRollSpeed);
			break;

		default: // St_ThrowHold, St_Thrown — ждут фазу броска; St_KO — лежит
			break;
		}
	}

	// ---------------------------------------------------------------- бросок

	// Что нажато из кнопок вырыва (1 и 2) за последние кадры; 0 — в этом кадре ничего нового.
	static int32_t BreakPressMask(const Fighter& Victim)
	{
		if (Victim.PressAge[0] != 0 && Victim.PressAge[1] != 0) return 0;
		int32_t Mask = 0;
		if (Victim.PressAge[0] <= kSimulWindow) Mask |= In_1;
		if (Victim.PressAge[1] <= kSimulWindow) Mask |= In_2;
		return Mask;
	}

	// Следующее звено цепного броска, если бросающий успел его ввести за время захвата.
	static int32_t FindChainLink(const MoveSet& Moves, Fighter& Thrower, int32_t CurrentIdx, int32_t HoldFrames)
	{
		for (int32_t N = 0; N < Moves.Num; ++N)
		{
			const MoveDef& Next = Moves.Moves[N];
			if (Next.Parent != CurrentIdx || Next.Level != Lv_Throw || Next.Buttons == 0) continue;
			bool bAll = true;
			for (int32_t B = 0; B < 4; ++B)
			{
				if ((Next.Buttons & BtnBit(B)) && Thrower.PressAge[B] >= HoldFrames) bAll = false;
			}
			if (!bAll) continue;
			for (int32_t B = 0; B < 4; ++B)
			{
				if (Next.Buttons & BtnBit(B)) Thrower.PressAge[B] = 255;
			}
			return N;
		}
		return -1;
	}

	static void TickThrows(MatchState& S, const MatchData& Data)
	{
		for (int32_t V = 0; V < 2; ++V)
		{
			Fighter& Victim = S.F[V];
			if (Victim.State != St_Thrown) continue;
			Fighter& Thrower = S.F[1 - V];
			const MoveSet& Moves = *Data.Moves[1 - V];
			const MoveDef& M = Moves.Moves[Victim.ThrowMoveIdx];

			Victim.StateFrame++;
			const int32_t Pressed = BreakPressMask(Victim);
			if (!Victim.ThrowFailed && Pressed != 0)
			{
				if (Pressed == M.BreakButton)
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
				// Неверная кнопка — второго шанса нет. Одна кнопка из двух нужных ещё не ошибка: вторая может дойти.
				if ((Pressed & ~M.BreakButton) != 0) Victim.ThrowFailed = 1;
			}

			if (Victim.StateFrame > kThrowBreakWindow)
			{
				const int32_t Damage = M.Damage * Data.Moves[V]->DamageTakenPct / 100;
				Victim.Health -= Damage;
				if (Victim.ComboHits == 0) Victim.ComboDamage = 0;
				Victim.ComboHits++;
				Victim.ComboDamage += Damage;
				Thrower.LastHitResult = Hr_Throw;
				Thrower.LastHitFrame = S.Frame;
				RecordEvent(S, 1 - V, Hr_Throw, Damage, 1100);

				// Цепной бросок: следующее звено со своим окном вырыва.
				const int32_t Link = (Victim.Health > 0) ? FindChainLink(Moves, Thrower, Victim.ThrowMoveIdx, Victim.StateFrame) : -1;
				if (Link >= 0)
				{
					Victim.ThrowMoveIdx = Link;
					Victim.StateFrame = 0;
					Victim.ThrowFailed = 0;
					Thrower.LastMoveIdx = Link;
					Thrower.LastMoveStart = S.Frame;
					continue;
				}

				if (Victim.Health < 0) Victim.Health = 0;
				ToDown(Victim);
				ApplyPush(Victim, Thrower, 800);

				Thrower.State = St_Recover;
				Thrower.Stun = kThrowRecover;
				Thrower.StateFrame = 0;
				Thrower.MoveIdx = -1;
			}
		}
	}

	// ---------------------------------------------------------------- положение

	static void UpdateFacing(MatchState& S, const MatchData& Data)
	{
		for (int32_t I = 0; I < 2; ++I)
		{
			Fighter& F = S.F[I];
			const Fighter& O = S.F[1 - I];
			bool bTrack = false;
			switch (F.State)
			{
			case St_Idle: case St_Crouch: case St_Dash: case St_Backdash: case St_Sidestep:
			case St_HitStun: case St_BlockStun: case St_Recover: case St_GetUp:
				bTrack = true;
				break;
			case St_Attack:
			{
				// Приём наводится в первый кадр и дальше бьёт туда, куда начал, — так работает сайдстеп.
				// Самонаводящийся доворачивается весь стартап.
				const MoveDef& M = Data.Moves[I]->Moves[F.MoveIdx];
				bTrack = (F.MoveFrame == 1) || (M.Homing && F.MoveFrame <= M.Startup);
				break;
			}
			default:
				break;
			}
			if (bTrack) Normalize2(O.X - F.X, O.Y - F.Y, F.FaceX, F.FaceY);
		}
	}

	static void ApplyRootMotion(MatchState& S, const MatchData& Data)
	{
		for (int32_t I = 0; I < 2; ++I)
		{
			Fighter& F = S.F[I];
			if (F.State != St_Attack) continue;
			const MoveDef& M = Data.Moves[I]->Moves[F.MoveIdx];
			if (M.Advance != 0 && M.Startup > 0 && F.MoveFrame <= M.Startup) MoveAlongFacing(F, M.Advance / M.Startup);
		}
	}

	static inline bool HasPushBox(const Fighter& F)
	{
		return F.State != St_Air && F.State != St_Down && F.State != St_KO && F.State != St_Roll;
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

	// Не выпускает бойца за стены и границу арены. true — упёрся в СТЕНУ (круглая граница стеной не считается).
	static bool ResolveArena(const ArenaDef& Arena, Fighter& F)
	{
		bool bTouchedWall = false;
		for (int32_t W = 0; W < Arena.NumWalls; ++W)
		{
			const WallDef& Wall = Arena.Walls[W];
			const int32_t Dx = Wall.Bx - Wall.Ax, Dy = Wall.By - Wall.Ay;
			const int32_t Len = (int32_t)ISqrt((int64_t)Dx * Dx + (int64_t)Dy * Dy);
			if (Len == 0) continue;
			// нормаль внутрь арены — слева от A->B
			const int32_t Nx = (int32_t)((int64_t)(-Dy) * kUnit / Len);
			const int32_t Ny = (int32_t)((int64_t)Dx * kUnit / Len);
			const int32_t Px = F.X - Wall.Ax, Py = F.Y - Wall.Ay;
			const int32_t Along = (int32_t)(((int64_t)Px * Dx + (int64_t)Py * Dy) / Len);
			if (Along < -kPushRadius || Along > Len + kPushRadius) continue;
			const int32_t Dist = (int32_t)(((int64_t)Px * Nx + (int64_t)Py * Ny) / kUnit);
			if (Dist >= kPushRadius) continue;
			const int32_t Fix = kPushRadius - Dist;
			F.X += (int32_t)((int64_t)Nx * Fix / kUnit);
			F.Y += (int32_t)((int64_t)Ny * Fix / kUnit);
			bTouchedWall = true;
		}

		if (Arena.Radius > 0)
		{
			const int64_t D2 = (int64_t)F.X * F.X + (int64_t)F.Y * F.Y;
			if (D2 > (int64_t)Arena.Radius * Arena.Radius)
			{
				const int64_t D = ISqrt(D2);
				F.X = (int32_t)((int64_t)F.X * Arena.Radius / D);
				F.Y = (int32_t)((int64_t)F.Y * Arena.Radius / D);
			}
		}
		return bTouchedWall;
	}

	static void ResolveArenaAndWallSplat(MatchState& S, const MatchData& Data)
	{
		for (int32_t I = 0; I < 2; ++I)
		{
			Fighter& F = S.F[I];
			// «летит» от удара: оглушён, в воздухе, закручен или только что сбит с ног
			const bool bFlying = F.PushFrames > 0 && (F.State == St_HitStun || F.State == St_Air || F.State == St_Spin || F.State == St_Down);
			const bool bTouched = ResolveArena(*Data.Arena, F);
			if (!bTouched || !bFlying || !F.SplatArmed || F.WallUsed) continue;

			// «Вмазка»: соперника отбросило в стену ударом с этой меткой — он прилипает, один раз за комбо.
			F.State = St_WallSplat;
			F.StateFrame = 0;
			F.Stun = kWallSplatFrames;
			F.Z = 0;
			F.VelZ = 0;
			F.Gravity = kGravity;
			F.Crouching = 0;
			F.PushFrames = 0;
			F.SplatArmed = 0;
			F.WallUsed = 1;
			if (S.Hitstop < kWallSplatHitstop) S.Hitstop = kWallSplatHitstop;
			RecordEvent(S, 1 - I, Hr_WallSplat, 0, 1100);
		}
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

	static int32_t DetectHit(const MatchState& S, const MatchData& Data, int32_t Attacker)
	{
		const Fighter& A = S.F[Attacker];
		const Fighter& D = S.F[1 - Attacker];
		if (A.State != St_Attack || A.MoveHasHit) return Hr_None;

		const MoveDef& M = Data.Moves[Attacker]->Moves[A.MoveIdx];
		if (A.MoveFrame < M.Startup || A.MoveFrame > M.Startup + M.Active - 1) return Hr_None;

		// неуязвимы: нокаут, захват, подъём и перекат
		if (D.State == St_KO || D.State == St_ThrowHold || D.State == St_Thrown || D.State == St_GetUp || D.State == St_Roll) return Hr_None;
		// лежачего достаёт только часть приёмов
		if (D.State == St_Down && (!M.HitsGround || M.Level == Lv_Throw)) return Hr_None;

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

	static void ApplyStrike(MatchState& S, const MatchData& Data, int32_t Attacker, int32_t MoveIdx, int32_t Result)
	{
		Fighter& A = S.F[Attacker];
		Fighter& D = S.F[1 - Attacker];
		const MoveDef& M = Data.Moves[Attacker]->Moves[MoveIdx];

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
			const bool bAir = (D.State == St_Air || D.State == St_Spin);
			const bool bWall = (D.State == St_WallSplat);
			const bool bGround = (D.State == St_Down);

			Damage = M.Damage;
			if (bCounter) Damage = Damage * (100 + kCounterHitBonusPct) / 100;
			if (bAir || bWall)
			{
				// джаггл и комбо у стены: каждый следующий удар слабее
				static const int32_t Scale[6] = { 100, 70, 60, 50, 40, 30 };
				Damage = Damage * Scale[D.ComboHits < 5 ? D.ComboHits : 5] / 100;
			}
			if (bGround) Damage = Damage * kGroundDamagePct / 100; // добивание лежачего
			Damage = Damage * Data.Moves[1 - Attacker]->DamageTakenPct / 100;
			if (Damage < 1) Damage = 1;

			if (D.ComboHits == 0) D.ComboDamage = 0;
			D.ComboHits++;
			D.ComboDamage += Damage;
			D.Health -= Damage;

			const int32_t Effect = bCounter ? M.CHEffect : M.HitEffect;
			if (bGround || bWall)
			{
				// лежит дальше / висит на стене дальше: удар только снимает здоровье
			}
			else
			{
				D.MoveIdx = -1;
				D.MoveFrame = 0;
				D.Crouching = 0;
				D.StateFrame = 0;

				if (bAir && M.Spin && !D.SpinUsed && D.State == St_Air)
				{
					// «Подкрут»: соперник закручен и стоит на ногах, комбо продолжается на земле
					D.State = St_Spin;
					D.Stun = kSpinFrames;
					D.SpinUsed = 1;
					D.Z = 0;
					D.VelZ = 0;
				}
				else if (bAir)
				{
					// ...подбрасывает ниже, а гравитация комбо растёт
					int32_t Pop = kJugglePop - kJugglePopDecay * D.ComboHits;
					if (Pop < kJugglePopMin) Pop = kJugglePopMin;
					D.State = St_Air;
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
					ToDown(D);
				}
				else
				{
					D.State = St_HitStun;
					D.Stun = bCounter ? M.CHStun : M.HitStun;
				}
				ApplyPush(D, A, M.PushHit);
				D.SplatArmed = M.WallSplat;
			}

			if (bCounter) Stop += kCounterHitStopBonus;

			if (D.Health <= 0)
			{
				D.Health = 0;
				if (D.State != St_Air) ToDown(D); // в воздухе сначала упадёт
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

	static void ResolveHits(MatchState& S, const MatchData& Data)
	{
		int32_t R0 = DetectHit(S, Data, 0);
		int32_t R1 = DetectHit(S, Data, 1);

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
		// Индексы приёмов запоминаем заранее: удар соперника сбрасывает MoveIdx у того, в кого попал.
		const int32_t Move0 = S.F[0].MoveIdx, Move1 = S.F[1].MoveIdx;
		if (R0 != Hr_None) ApplyStrike(S, Data, 0, Move0, R0);
		if (R1 != Hr_None) ApplyStrike(S, Data, 1, Move1, R1);
	}

	// ---------------------------------------------------------------- раунды

	static void CheckRoundEnd(MatchState& S)
	{
		const bool bKo0 = S.F[0].Health <= 0, bKo1 = S.F[1].Health <= 0;
		const bool bTimeUp = S.RoundFrames > 0 && S.Timer <= 0;
		if (!bKo0 && !bKo1 && !bTimeUp) return;

		int32_t Winner = -1; // ничья: двойной нокаут или равное здоровье по времени
		if (bKo0 != bKo1) Winner = bKo1 ? 0 : 1;
		else if (!bKo0 && S.F[0].Health != S.F[1].Health) Winner = (S.F[0].Health > S.F[1].Health) ? 0 : 1;

		S.Phase = Ph_RoundEnd;
		S.PhaseFrames = 0;
		S.RoundWinner = Winner;
		if (Winner != 1) S.Wins[0]++; // при ничьей очко обоим
		if (Winner != 0) S.Wins[1]++;
	}

	static void TickRoundEnd(MatchState& S)
	{
		if (++S.PhaseFrames < kRoundEndFrames) return;

		const bool bWon0 = S.RoundsToWin > 0 && S.Wins[0] >= S.RoundsToWin;
		const bool bWon1 = S.RoundsToWin > 0 && S.Wins[1] >= S.RoundsToWin;
		if (bWon0 || bWon1)
		{
			S.Phase = Ph_MatchOver;
			S.PhaseFrames = 0;
			S.MatchWinner = (bWon0 && bWon1) ? -1 : (bWon0 ? 0 : 1);
			return;
		}
		StartRound(S);
	}

	// ---------------------------------------------------------------- кадр

	void Step(MatchState& S, const MatchData& Data, uint32_t Raw0, uint32_t Raw1)
	{
		S.Frame++;

		// Вне боя (пауза между раундами, конец матча) бойцы ввод не получают.
		const bool bFight = (S.Phase == Ph_Fight);
		const uint32_t Rel[2] = { bFight ? ToRelative(Raw0, 0) : 0u, bFight ? ToRelative(Raw1, 1) : 0u };
		const bool bFrozen = S.Hitstop > 0;
		UpdateInputBuffer(S.F[0], Rel[0], bFrozen);
		UpdateInputBuffer(S.F[1], Rel[1], bFrozen);

		if (S.Phase == Ph_MatchOver) return;
		if (S.Phase == Ph_RoundEnd)
		{
			TickRoundEnd(S);
			if (S.Phase != Ph_RoundEnd) return; // начался новый раунд или матч закончен
		}
		else if (S.RoundFrames > 0 && S.Timer > 0)
		{
			S.Timer--;
		}

		if (bFrozen)
		{
			S.Hitstop--; // хитстоп одинаков для обоих, на фреймдату не влияет
			return;
		}

		int32_t Ax, Ay;
		GetAxis(S, Ax, Ay);

		TickFighter(S, *Data.Moves[0], S.F[0], Rel[0], Ax, Ay);
		TickFighter(S, *Data.Moves[1], S.F[1], Rel[1], Ax, Ay);

		TickThrows(S, Data);

		UpdateFacing(S, Data);
		ApplyRootMotion(S, Data);
		ResolvePush(S);
		ResolveArenaAndWallSplat(S, Data);

		if (S.Phase == Ph_Fight)
		{
			ResolveHits(S, Data);
			CheckRoundEnd(S);
		}
	}
}
