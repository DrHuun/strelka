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
	SetActorLocationAndRotation(Location, (LookAt - Location).Rotation());
}
