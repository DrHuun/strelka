// Камера боя: держит обоих бойцов в кадре и поворачивается за сайдстепом.
// Игрок 1 всегда слева, игрок 2 справа — на это опирается перевод «влево/вправо» в «назад/вперёд».
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FcSim.h"
#include "FightCameraActor.generated.h"

class UCameraComponent;

UCLASS()
class FIGHTGAME_API AFightCameraActor : public AActor
{
	GENERATED_BODY()

public:
	AFightCameraActor();

	void UpdateFromState(const Fc::MatchState& S, float DeltaSeconds, bool bSnap);

private:
	UPROPERTY(VisibleAnywhere, Category = "Camera") TObjectPtr<UCameraComponent> Camera;

	float AxisYaw = 0.f;
	FVector Focus = FVector::ZeroVector;
	float Distance = 600.f;
};
