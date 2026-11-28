// Боец-заглушка: цилиндр-тело, шар-голова и «нос», показывающий, куда он смотрит.
// Актор только читает состояние симуляции и ставит себя в нужную позу.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FcSim.h"
#include "FighterActor.generated.h"

class UStaticMeshComponent;
class UMaterialInstanceDynamic;

UCLASS()
class FIGHTGAME_API AFighterActor : public AActor
{
	GENERATED_BODY()

public:
	AFighterActor();

	void SetBaseColor(const FLinearColor& InColor);
	void UpdateFromState(const Fc::Fighter& F);

	/** мм симуляции -> см Unreal */
	static FVector ToWorld(int32 X, int32 Y, int32 Z) { return FVector(X * 0.1, Y * 0.1, Z * 0.1); }

private:
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Body;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Head;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Nose;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material;

	FLinearColor BaseColor = FLinearColor::White;
};
