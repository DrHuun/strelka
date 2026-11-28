// FightCore — свои коллизии: капсулы в целых миллиметрах. Chaos Physics не используется.
#include "FcInternal.h"

namespace Fc
{
	static constexpr int64_t kParamOne = 1024; // параметры отрезков — Q10

	static inline int64_t Dot(const Vec3& A, const Vec3& B)
	{
		return (int64_t)A.X * B.X + (int64_t)A.Y * B.Y + (int64_t)A.Z * B.Z;
	}

	static inline Vec3 Sub(const Vec3& A, const Vec3& B) { return Vec3{ A.X - B.X, A.Y - B.Y, A.Z - B.Z }; }

	static inline int64_t ClampParam(int64_t Num, int64_t Den)
	{
		if (Num <= 0) return 0;
		if (Num >= Den) return kParamOne;
		return Num * kParamOne / Den;
	}

	// Квадрат расстояния между отрезками P1Q1 и P2Q2 (алгоритм Эриксона в фиксированной точке).
	static int64_t SegSegDistSq(const Vec3& P1, const Vec3& Q1, const Vec3& P2, const Vec3& Q2)
	{
		const Vec3 D1 = Sub(Q1, P1);
		const Vec3 D2 = Sub(Q2, P2);
		const Vec3 R = Sub(P1, P2);
		const int64_t A = Dot(D1, D1);
		const int64_t E = Dot(D2, D2);
		const int64_t F = Dot(D2, R);
		int64_t S = 0, T = 0;

		if (A == 0 && E == 0)
		{
			return Dot(R, R);
		}
		if (A == 0)
		{
			T = ClampParam(F, E);
		}
		else
		{
			const int64_t C = Dot(D1, R);
			if (E == 0)
			{
				S = ClampParam(-C, A);
			}
			else
			{
				const int64_t B = Dot(D1, D2);
				const int64_t Den = A * E - B * B;
				S = (Den > 0) ? ClampParam(B * F - C * E, Den) : 0;
				const int64_t TNum = B * S + F * kParamOne; // Q10, делится на E
				if (TNum <= 0)
				{
					T = 0;
					S = ClampParam(-C, A);
				}
				else if (TNum >= E * kParamOne)
				{
					T = kParamOne;
					S = ClampParam(B - C, A);
				}
				else
				{
					T = TNum / E;
				}
			}
		}

		const int64_t Cx = (int64_t)R.X + (int64_t)D1.X * S / kParamOne - (int64_t)D2.X * T / kParamOne;
		const int64_t Cy = (int64_t)R.Y + (int64_t)D1.Y * S / kParamOne - (int64_t)D2.Y * T / kParamOne;
		const int64_t Cz = (int64_t)R.Z + (int64_t)D1.Z * S / kParamOne - (int64_t)D2.Z * T / kParamOne;
		return Cx * Cx + Cy * Cy + Cz * Cz;
	}

	bool CapsulesOverlap(const Capsule& A, const Capsule& B)
	{
		// Грубый отсев: держит числа малыми и экономит время.
		const int32_t Dx = A.A.X - B.A.X, Dy = A.A.Y - B.A.Y, Dz = A.A.Z - B.A.Z;
		constexpr int32_t kFar = 6000;
		if (Dx > kFar || Dx < -kFar || Dy > kFar || Dy < -kFar || Dz > kFar || Dz < -kFar) return false;

		const int64_t RSum = (int64_t)A.R + B.R;
		return SegSegDistSq(A.A, A.B, B.A, B.B) <= RSum * RSum;
	}

	static inline Vec3 LocalToWorld(const Fighter& F, const Vec3& L)
	{
		// вперёд = (fx, fy), вправо = (-fy, fx)
		Vec3 W;
		W.X = F.X + (int32_t)(((int64_t)F.FaceX * L.X - (int64_t)F.FaceY * L.Y) / kUnit);
		W.Y = F.Y + (int32_t)(((int64_t)F.FaceY * L.X + (int64_t)F.FaceX * L.Y) / kUnit);
		W.Z = F.Z + L.Z;
		return W;
	}

	Capsule GetHurtbox(const Fighter& F)
	{
		Capsule C;
		if (F.State == St_Air || F.State == St_Down || F.State == St_KO || F.State == St_Roll)
		{
			// лежит / летит горизонтально вдоль своего «вперёд»
			C.A = LocalToWorld(F, Vec3{ -600, 0, 250 });
			C.B = LocalToWorld(F, Vec3{ 600, 0, 250 });
			C.R = 250;
		}
		else if (F.Crouching || F.State == St_GetUp)
		{
			C.A = LocalToWorld(F, Vec3{ 0, 0, 300 });
			C.B = LocalToWorld(F, Vec3{ 0, 0, 850 });
			C.R = 300;
		}
		else
		{
			C.A = LocalToWorld(F, Vec3{ 0, 0, 300 });
			C.B = LocalToWorld(F, Vec3{ 0, 0, 1500 });
			C.R = 280;
		}
		return C;
	}

	bool GetHitbox(const Fighter& F, const MoveDef& M, int32_t HitboxIdx, int32_t Frame, Capsule& Out)
	{
		if (HitboxIdx < 0 || HitboxIdx >= M.NumHitboxes) return false;
		const HitboxDef& H = M.Hitboxes[HitboxIdx];
		int32_t From = H.FromFrame, To = H.ToFrame;
		if (From == 0 && To == 0)
		{
			From = M.Startup;
			To = M.Startup + M.Active - 1;
		}
		if (Frame < From || Frame > To) return false;
		Out.A = LocalToWorld(F, H.A);
		Out.B = LocalToWorld(F, H.B);
		Out.R = H.Radius;
		return true;
	}

	void GetAxis(const MatchState& S, int32_t& AxOut, int32_t& AyOut)
	{
		AxOut = S.F[0].FaceX;
		AyOut = S.F[0].FaceY;
		Normalize2(S.F[1].X - S.F[0].X, S.F[1].Y - S.F[0].Y, AxOut, AyOut);
	}
}
