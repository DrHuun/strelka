#include "FightCameraActor.h"
#include "Camera/CameraComponent.h"
#include "FighterActor.h"

namespace
{
	const float kFov = 45.f;
	const float kMarginCm = 230.f;
	const float kMinDistance = 720.f;
	const float kCameraHeight = 125.f;
	const float kLookHeight = 95.f;
}

AFightCameraActor::AFightCameraActor()
{
	PrimaryActorTick.bCanEverTick = false;
	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	SetRootComponent(Camera);
	Camera->SetFieldOfView(kFov);
	Camera->bConstrainAspectRatio = false;
}

// Фильтр собран из штатных настроек постобработки: зерно, цветные каёмки по краям, виньетка, приглушённый цвет.
// Дрожания строк здесь нет — для него нужен свой материал постобработки.
void AFightCameraActor::SetVhsLevel(int32 Level)
{
	if (Level == VhsLevel) return;
	VhsLevel = Level;

	FPostProcessSettings& P = Camera->PostProcessSettings;
	Camera->PostProcessBlendWeight = 1.f;

	// экспозиция подстраивается под сумерки и туман, чтобы бойцы оставались читаемыми
	P.bOverride_AutoExposureMethod = true;
	P.AutoExposureMethod = AEM_Histogram;
	P.bOverride_AutoExposureMinBrightness = true;
	P.AutoExposureMinBrightness = 0.03f;
	P.bOverride_AutoExposureMaxBrightness = true;
	P.AutoExposureMaxBrightness = 8.f;
	P.bOverride_AutoExposureBias = true;
	P.AutoExposureBias = -0.4f;

	static const float Grain[3] = { 0.f, 0.22f, 0.55f };
	static const float Fringe[3] = { 0.f, 0.7f, 2.6f };
	static const float Vignette[3] = { 0.25f, 0.5f, 0.75f };
	static const float Saturation[3] = { 1.f, 0.9f, 0.78f };
	static const float Contrast[3] = { 1.f, 1.06f, 1.14f };
	const int32 L = FMath::Clamp(Level, 0, 2);

	P.bOverride_FilmGrainIntensity = true;
	P.FilmGrainIntensity = Grain[L];
	P.bOverride_SceneFringeIntensity = true;
	P.SceneFringeIntensity = Fringe[L];
	P.bOverride_VignetteIntensity = true;
	P.VignetteIntensity = Vignette[L];
	P.bOverride_ColorSaturation = true;
	P.ColorSaturation = FVector4(Saturation[L], Saturation[L], Saturation[L], 1.f);
	P.bOverride_ColorContrast = true;
	P.ColorContrast = FVector4(Contrast[L], Contrast[L], Contrast[L], 1.f);
	P.bOverride_BloomIntensity = true;
	P.BloomIntensity = (L == 0) ? 0.5f : 0.9f;
}

void AFightCameraActor::UpdateFromState(const Fc::MatchState& S, float DeltaSeconds, bool bSnap)
{
	// Камера только читает состояние. Сглаживание по времени здесь допустимо: это картинка, не логика боя.
	const FVector P0 = AFighterActor::ToWorld(S.F[0].X, S.F[0].Y, 0);
	const FVector P1 = AFighterActor::ToWorld(S.F[1].X, S.F[1].Y, 0);
	const FVector Delta = P1 - P0;

	const float TargetYaw = Delta.IsNearlyZero() ? AxisYaw : FMath::RadiansToDegrees(FMath::Atan2(Delta.Y, Delta.X));
	const FVector TargetFocus = (P0 + P1) * 0.5f + FVector(0, 0, FMath::Max(S.F[0].Z, S.F[1].Z) * 0.04f);
	const float HalfWidth = Delta.Size2D() * 0.5f + kMarginCm;
	// подброшенный боец не должен улетать за кадр: камера отъезжает и поднимает взгляд
	const float AirHeight = FMath::Max(S.F[0].Z, S.F[1].Z) * 0.1f;
	const float TargetDistance = FMath::Max(kMinDistance, HalfWidth / FMath::Tan(FMath::DegreesToRadians(kFov * 0.5f))) + AirHeight * 1.2f;

	if (bSnap)
	{
		AxisYaw = TargetYaw;
		Focus = TargetFocus;
		Distance = TargetDistance;
	}
	else
	{
		AxisYaw += FMath::FindDeltaAngleDegrees(AxisYaw, TargetYaw) * FMath::Clamp(DeltaSeconds * 6.f, 0.f, 1.f);
		Focus = FMath::VInterpTo(Focus, TargetFocus, DeltaSeconds, 8.f);
		Distance = FMath::FInterpTo(Distance, TargetDistance, DeltaSeconds, 5.f);
	}

	// Ось боя a = (cos, sin). Камера стоит справа от неё: (-ay, ax) — тогда игрок 1 на экране слева.
	const float Rad = FMath::DegreesToRadians(AxisYaw);
	const FVector Side(-FMath::Sin(Rad), FMath::Cos(Rad), 0.f);
	const FVector Location = Focus + Side * Distance + FVector(0, 0, kCameraHeight);
	const FVector LookAt = Focus + FVector(0, 0, kLookHeight);
	// тряска: быстро затухающее дрожание по вертикали и вдоль взгляда вбок
	ShakeTime += DeltaSeconds;
	ShakeAmp = FMath::FInterpTo(ShakeAmp, 0.f, DeltaSeconds, 11.f);
	const FVector Shake = (FVector(0, 0, 1) * FMath::Sin(ShakeTime * 71.f) + FVector(FMath::Cos(Rad), FMath::Sin(Rad), 0.f) * FMath::Sin(ShakeTime * 53.f)) * ShakeAmp;
	SetActorLocationAndRotation(Location + Shake, (LookAt - Location).Rotation());
}
