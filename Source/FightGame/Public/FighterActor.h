// Боец на экране. Если в проекте есть манекены Unreal (Content/Characters/Mannequins) — это манекен,
// поза которого ставится по номеру кадра симуляции (ТЗ, раздел 13). Если ассетов нет — прежняя
// заглушка: цилиндр-тело, шар-голова и «нос». Актор только читает состояние симуляции.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "FcSim.h"
#include "FighterActor.generated.h"

class UStaticMeshComponent;
class USkeletalMeshComponent;
class UMaterialInstanceDynamic;
class UAnimSequence;

UCLASS()
class FIGHTGAME_API AFighterActor : public AActor
{
	GENERATED_BODY()

public:
	AFighterActor();

	/** PlayerIndex: 0 — Мэнни, 1 — Куинн; цвет нужен заглушке. */
	void SetupVisual(int32 PlayerIndex, const FLinearColor& InColor);

	/** Костюм (раздел 4 ТЗ: 3 костюма по 4 цвета). Собран из примитивов на костях манекена и краски. */
	void SetCostume(const FString& FighterId, int32 Outfit, int32 ColorIndex);
	static constexpr int32 kNumOutfits = 3;
	static constexpr int32 kNumColors = 4;
	static const TCHAR* OutfitName(const FString& FighterId, int32 Outfit);
	static const TCHAR* ColorName(int32 ColorIndex);

	/** MatchFrame — номер кадра матча: по нему крутятся циклические анимации. Move — текущий приём или nullptr.
	 *  bHitFlash — бойца только что ударили (идёт хитстоп): он на мгновение светлеет. */
	void UpdateFromState(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move, bool bHitFlash = false);

	bool HasMannequin() const { return bMannequin; }

	/** мм симуляции -> см Unreal */
	static FVector ToWorld(int32 X, int32 Y, int32 Z) { return FVector(X * 0.1, Y * 0.1, Z * 0.1); }

private:
	enum EClip
	{
		C_Idle, C_WalkFwd, C_WalkBack, C_WalkLeft, C_WalkRight, C_JogFwd, C_JogBack,
		C_Attack1, C_Attack2, C_Attack3, C_AttackHeavy,
		C_HitLight, C_HitMedium, C_HitHeavy, C_Death, C_Fall, C_Land, C_Num
	};

	void UpdatePlaceholder(const Fc::Fighter& F);
	void UpdateAccessories();
	void ApplyPaint(bool bHitFlash);

	struct FAccessory
	{
		FName Bone;
		FVector Offset = FVector::ZeroVector; // в системе бойца: X — вперёд, Y — вправо, Z — вверх, см
	};
	TArray<FAccessory> Accessories;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> AccessoryMeshes;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> PaintMaterials;
	FLinearColor PaintColors[2] = { FLinearColor::White, FLinearColor::White };
	bool bFlashApplied = false;
	void UpdateMannequin(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move);
	/** Ставит позу: клип и время в нём. bLoop — время берётся по модулю длины клипа. */
	void Pose(EClip Clip, float Seconds, bool bLoop);

	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Body;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Head;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Nose;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<USkeletalMeshComponent> Mannequin;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> Clips[C_Num];
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> CurrentClip;

	FLinearColor BaseColor = FLinearColor::White;
	bool bMannequin = false;
};
