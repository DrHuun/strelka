// Режим тренировки: владеет симуляцией, шагает её строго по кадрам и раздаёт состояние отображению.
// Арена, свет, бойцы и камера создаются из C++ — карту в редакторе делать не нужно.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FightMoveLoader.h"
#include "FcSim.h"
#include "FightGameMode.generated.h"

class AFighterActor;
class AFightCameraActor;
class AFightPlayerController;
class SFightTrainingHud;

UCLASS()
class FIGHTGAME_API AFightGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AFightGameMode();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;

	const Fc::MatchState& GetMatchState() const { return State; }
	const FFightMoveLibrary& GetMoves() const { return Moves; }

	// --- то, что читает экран тренировки ---
	float GetHealthPercent(int32 Player) const { return (float)State.F[Player].Health / (float)Fc::kMaxHealth; }
	FText GetPlayerText(int32 Player) const { return PlayerText[Player]; }
	FText GetCenterText() const { return CenterText; }
	FText GetHelpText() const { return HelpText; }

private:
	/** Что последний раз получилось у приёма игрока — мерится наблюдением за состоянием, симуляцию не трогает. */
	struct FLastUse
	{
		int32 MoveIdx = -1;
		int32 Result = Fc::Hr_None;
		int32 HitFrame = -1;
		int32 Startup = 0;
		int32 Damage = 0;
		int32 DefenderState = -1;
		bool bPending = false;
		bool bHasAdvantage = false;
		int32 Advantage = 0;
	};

	void SpawnStage();
	void SetupPlayers();
	void ResetMatch();
	void HandleTrainingKeys();
	void StepSimulation();
	void ObserveFrameData();
	void UpdateActors(float DeltaSeconds, bool bSnapCamera);
	void DrawDebug();
	void RefreshHudText();
	FString DescribePlayer(int32 Player) const;
	uint32 DemoInput(int32 Player) const;
	void TickDemo();

	// --- симуляция ---
	Fc::MatchState State;
	FFightMoveLibrary Moves;
	double Accumulator = 0.0;
	int32 KoFrames = 0;

	// --- тренировка ---
	bool bShowHitboxes = true;
	int32 DummyMode = 0; // 0 — игрок 2, 1 — стоит без блока, 2 — сидит (блок низа)
	FLastUse LastUse[2];
	int32 SeenEvents = 0;
	int32 CounterFlashFrames = 0;
	FVector SparkLocation = FVector::ZeroVector;
	int32 SparkResult = Fc::Hr_None;
	int32 SparkFrames = 0;

	FText PlayerText[2];
	FText CenterText;
	FText HelpText;
	TArray<FString> LoadErrors;

	// --- демо для проверки без рук: -FightDemo ---
	bool bDemo = false;
	int32 DemoFrame = 0;
	double DemoStartTime = 0.0;

	UPROPERTY(Transient) TObjectPtr<AFighterActor> Fighters[2];
	UPROPERTY(Transient) TObjectPtr<AFightCameraActor> FightCamera;
	UPROPERTY(Transient) TObjectPtr<AFightPlayerController> Controllers[2];

	TSharedPtr<SFightTrainingHud> Hud;
};
