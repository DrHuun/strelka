// Боец на экране. Актор только читает состояние симуляции и ставит позу по номеру кадра (ТЗ, раздел 13).
//
// Три уровня картинки, от лучшего к запасному:
//   1. модели Quaternius (CC0, лежат в репозитории, Content/Fighters) — люди с одеждой и боевыми клипами;
//   2. манекены Unreal (контент Epic, в репозиторий не входят, Content/Characters/Mannequins);
//   3. заглушка: цилиндр-тело, шар-голова и «нос».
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

	/** PlayerIndex нужен запасным вариантам: манекен Мэнни или Куинн, цвет заглушки. */
	void SetupVisual(int32 PlayerIndex, const FLinearColor& InColor);

	/** Модель и костюм бойца (раздел 4 ТЗ: 3 костюма по 4 цвета). Model — «Male» / «Female» из Fighters.csv. */
	void SetCostume(const FString& FighterId, const FString& Model, int32 Outfit, int32 ColorIndex);
	static constexpr int32 kNumOutfits = 3;
	static constexpr int32 kNumColors = 4;
	static const TCHAR* OutfitName(const FString& FighterId, int32 Outfit);
	static const TCHAR* ColorName(int32 ColorIndex);

	/** MatchFrame — номер кадра матча: по нему крутятся циклические анимации. Move — текущий приём или nullptr.
	 *  bHitFlash — бойца только что ударили (идёт хитстоп): он на мгновение светлеет.
	 *  MoveClip / ClipHitPct — клип приёма и момент удара в нём из таблицы приёмов (столбцы Clip, ClipHit). */
	void UpdateFromState(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move, bool bHitFlash = false,
		const FString* MoveClip = nullptr, int32 ClipHitPct = 0);

	bool HasMannequin() const { return Body3D != EBody::Placeholder; }

	/** мм симуляции -> см Unreal */
	static FVector ToWorld(int32 X, int32 Y, int32 Z) { return FVector(X * 0.1, Y * 0.1, Z * 0.1); }

private:
	enum class EBody : uint8 { Placeholder, EpicMannequin, Quaternius };

	enum EClip
	{
		C_Idle, C_WalkFwd, C_WalkBack, C_WalkLeft, C_WalkRight, C_JogFwd, C_JogBack,
		C_Attack1, C_Attack2, C_Attack3, C_AttackHeavy,
		C_HitLight, C_HitMedium, C_HitHeavy, C_Death, C_Fall, C_Land,
		// есть только в наборе Quaternius:
		C_Crouch, C_Block, C_GetUp, C_Roll, C_Hook,
		C_Num
	};

	bool LoadQuaternius(const FString& Model);
	bool LoadEpicMannequin();
	void UpdatePlaceholder(const Fc::Fighter& F);
	void UpdateMannequin(const Fc::Fighter& F, int32 MatchFrame, const Fc::MoveDef* Move, const FString* MoveClip, int32 ClipHitPct);
	/** Клип по имени из таблицы приёмов; грузится при первом обращении. nullptr — такого клипа у модели нет. */
	UAnimSequence* NamedClip(const FString& Name);
	void PoseAnim(UAnimSequence* Anim, float Seconds, bool bLoop, bool bReverse = false);
	/** Клип по имени, если он есть у модели; false — клипа нет, показывать запасной. */
	bool PoseNamed(const TCHAR* Name, float Seconds, bool bLoop, bool bReverse = false);

public:
	/** Уровень последнего удара соперника (Fc::ELevel) — по нему выбирается реакция: в голову, в корпус, по ногам. */
	int32 IncomingLevel = 0;
	/** Доля прошедшего окна броска, 0..1 — ставится обоим бойцам, чтобы бросающий и брошенный двигались вместе. */
	float ThrowPhase = 0.f;
	/** Какой из бросков показывать (по номеру приёма) — одинаковый у обоих бойцов. */
	int32 ThrowVariant = 0;

private:
	// только для картинки: с какого кадра матча боец в нокауте и откуда он в него попал
	int32 KoSinceFrame = -1;
	bool bKoFromFall = false;
	int32 ShownState = -1;

public:

private:
	void UpdateAccessories();
	void ApplyPaint(bool bHitFlash);
	/** Ставит позу: клип и время в нём. bLoop — по модулю длины клипа; bReverse — клип идёт задом наперёд. */
	void Pose(EClip Clip, float Seconds, bool bLoop, bool bReverse = false);
	float ClipLength(EClip Clip) const;

	struct FAccessory
	{
		FName Bone;
		FVector Offset = FVector::ZeroVector; // в системе бойца: X — вперёд, Y — вправо, Z — вверх, см
	};
	TArray<FAccessory> Accessories;

	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Body;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Head;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<UStaticMeshComponent> Nose;
	UPROPERTY(VisibleAnywhere, Category = "Fighter") TObjectPtr<USkeletalMeshComponent> Mannequin;
	UPROPERTY(Transient) TArray<TObjectPtr<USkeletalMeshComponent>> FollowerMeshes; // брови, глаза — следуют за телом
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> AccessoryMeshes;
	UPROPERTY(Transient) TArray<TObjectPtr<UMaterialInstanceDynamic>> PaintMaterials;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> ClothMaterial;
	UPROPERTY(Transient) TObjectPtr<UMaterialInstanceDynamic> Material;
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> Clips[C_Num];
	UPROPERTY(Transient) TObjectPtr<UAnimSequence> CurrentClip;
	UPROPERTY(Transient) TMap<FString, TObjectPtr<UAnimSequence>> NamedClips;

	FLinearColor BaseColor = FLinearColor::White;
	FLinearColor PaintColors[2] = { FLinearColor::White, FLinearColor::White };
	EBody Body3D = EBody::Placeholder;
	FString LoadedModel;
	int32 Player = 0;
	bool bFlashApplied = false;
};
