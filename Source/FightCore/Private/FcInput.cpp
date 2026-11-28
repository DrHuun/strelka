// FightCore — кадр ввода и буфер ввода (ТЗ, раздел 7).
#include "FcInternal.h"

namespace Fc
{
	uint32_t CleanSocd(uint32_t Raw)
	{
		if ((Raw & In_Left) && (Raw & In_Right)) Raw &= ~(uint32_t)(In_Left | In_Right);
		if ((Raw & In_Up) && (Raw & In_Down)) Raw &= ~(uint32_t)(In_Up | In_Down);
		return Raw;
	}

	uint32_t ToRelative(uint32_t Raw, int32_t Player)
	{
		// Камера всегда держит игрока 1 слева, игрока 2 справа (см. GetAxis),
		// поэтому «вперёд» для игрока 1 — вправо по экрану, для игрока 2 — влево.
		Raw = CleanSocd(Raw);
		if (Player == 0) return Raw;
		uint32_t Out = Raw & ~(uint32_t)(In_Left | In_Right);
		if (Raw & In_Left) Out |= In_Fwd;
		if (Raw & In_Right) Out |= In_Back;
		return Out;
	}

	int32_t DirOf(uint32_t Rel)
	{
		const bool U = (Rel & In_Up) != 0, D = (Rel & In_Down) != 0;
		const bool B = (Rel & In_Back) != 0, F = (Rel & In_Fwd) != 0;
		if (D) return F ? Dir_DF : (B ? Dir_DB : Dir_D);
		if (U) return F ? Dir_UF : (B ? Dir_UB : Dir_U);
		return F ? Dir_F : (B ? Dir_B : Dir_N);
	}

	void UpdateInputBuffer(Fighter& F, uint32_t Rel, bool bFrozen)
	{
		const uint32_t Prev = (uint32_t)F.PrevIn;
		const uint32_t Pressed = Rel & ~Prev;
		const int32_t Dir = DirOf(Rel);
		const int32_t PrevDir = DirOf(Prev);

		// --- кнопки ---
		for (int32_t B = 0; B < kNumButtons; ++B)
		{
			if (Pressed & (uint32_t)BtnBit(B))
			{
				F.PressAge[B] = 0;
				F.PressDir[B] = Dir;
			}
			else if (!bFrozen && F.PressAge[B] < 255)
			{
				F.PressAge[B]++;
			}
		}

		if (!bFrozen)
		{
			if (F.FwdTapAge < 255) F.FwdTapAge++;
			if (F.BackTapAge < 255) F.BackTapAge++;
			if (F.DashBufAge < 255) F.DashBufAge++;
			if (F.StepBufAge < 255) F.StepBufAge++;
			if (F.ParryAge < 255) F.ParryAge++;
		}
		if (Dir == Dir_DF && PrevDir != Dir_DF) F.ParryAge = 0;

		// --- f,f и b,b: второе нажатие в окне 12 кадров ---
		if (Dir == Dir_F && PrevDir != Dir_F)
		{
			if (F.FwdTapAge <= kDoubleTapWindow) { F.DashBuf = 1; F.DashBufAge = 0; F.FwdTapAge = 255; }
			else F.FwdTapAge = 0;
		}
		if (Dir == Dir_B && PrevDir != Dir_B)
		{
			if (F.BackTapAge <= kDoubleTapWindow) { F.DashBuf = 2; F.DashBufAge = 0; F.BackTapAge = 255; }
			else F.BackTapAge = 0;
		}

		// --- сайдстеп: u — сразу (прыжка в прототипе нет), d — только коротким нажатием ---
		if (Dir == Dir_U && PrevDir != Dir_U)
		{
			F.StepBuf = -1; // от камеры
			F.StepBufAge = 0;
		}
		if (Dir == Dir_D)
		{
			if (F.DownHeld < 255) F.DownHeld++;
		}
		else
		{
			if (PrevDir == Dir_D && Dir == Dir_N && F.DownHeld <= kSidestepTapMax)
			{
				F.StepBuf = 1; // к камере
				F.StepBufAge = 0;
			}
			F.DownHeld = 0;
		}

		F.PrevIn = (int32_t)Rel;
	}

	static int32_t FindRootMove(const MoveSet& Moves, int32_t Buttons, int32_t Dir, int32_t Stance)
	{
		for (int32_t I = 0; I < Moves.Num; ++I)
		{
			const MoveDef& M = Moves.Moves[I];
			// «Коронный» и «Последний довод» запускаются отдельно: у них свои условия
			if (M.Special == Sp_Koronny || M.Special == Sp_Dovod) continue;
			if (M.Parent < 0 && M.Buttons == Buttons && M.Stance == Stance && M.Dir == Dir) return I;
		}
		return -1;
	}

	int32_t FindMoveForInput(const MoveSet& Moves, int32_t Buttons, int32_t Dir, int32_t Stance)
	{
		// Приёмы из особого положения (FC / WS / лёжа) направления обычно не требуют.
		if (Stance != Sn_Stand)
		{
			int32_t Idx = FindRootMove(Moves, Buttons, Dir, Stance);
			if (Idx < 0) Idx = FindRootMove(Moves, Buttons, Dir_N, Stance);
			if (Idx >= 0 || Stance == Sn_Grounded) return Idx; // лёжа обычные приёмы недоступны
		}
		int32_t Idx = FindRootMove(Moves, Buttons, Dir, Sn_Stand);
		// d/b без своего приёма читается как d; всё остальное — как нейтраль.
		if (Idx < 0 && Dir == Dir_DB) Idx = FindRootMove(Moves, Buttons, Dir_D, Sn_Stand);
		if (Idx < 0 && Dir != Dir_N) Idx = FindRootMove(Moves, Buttons, Dir_N, Sn_Stand);
		return Idx;
	}

	int32_t SelectBufferedMove(Fighter& F, const MoveSet& Moves, int32_t Stance)
	{
		// самая свежая кнопка в буфере
		int32_t Newest = -1;
		for (int32_t B = 0; B < 4; ++B)
		{
			if (F.PressAge[B] <= kInputBuffer && (Newest < 0 || F.PressAge[B] < F.PressAge[Newest])) Newest = B;
		}
		if (Newest < 0) return -1;

		// одновременные нажатия: всё, что отстало от неё не больше чем на 2 кадра
		int32_t Mask = 0;
		for (int32_t B = 0; B < 4; ++B)
		{
			if (F.PressAge[B] <= kInputBuffer && F.PressAge[B] - F.PressAge[Newest] <= kSimulWindow) Mask |= BtnBit(B);
		}

		const int32_t Dir = F.PressDir[Newest];
		int32_t Used = Mask;
		int32_t Idx = FindMoveForInput(Moves, Mask, Dir, Stance);
		if (Idx < 0 && Mask != BtnBit(Newest))
		{
			Used = BtnBit(Newest);
			Idx = FindMoveForInput(Moves, Used, Dir, Stance);
		}
		if (Idx < 0) return -1;

		for (int32_t B = 0; B < 4; ++B)
		{
			if (Used & BtnBit(B)) F.PressAge[B] = 255;
		}
		return Idx;
	}
}
