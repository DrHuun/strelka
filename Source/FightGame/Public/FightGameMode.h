// Режим игры: владеет симуляцией, шагает её строго по кадрам и раздаёт состояние отображению.
// Два режима: тренировка (без таймера, бесконечные раунды) и бой (3 раунда по 60 с, до 2 побед).
// Арена, свет, бойцы и камера создаются из C++ — карту в редакторе делать не нужно.
#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "FightAI.h"
#include "FightMoveLoader.h"
#include "FightNetSim.h"
#include "FightUdpLink.h"
#include "FcRollback.h"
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

	// --- то, что читает экран ---
	float GetHealthPercent(int32 Player) const { return (float)State.F[Player].Health / (float)Fc::kMaxHealth; }
	FText GetPlayerText(int32 Player) const { return PlayerText[Player]; }
	FText GetCenterText() const { return CenterText; }
	FText GetHelpText() const { return HelpText; }

	/** Всё, что рисует экран (раздел 12 ТЗ). Собирается раз в кадр; виджет только читает. */
	struct FHudModel
	{
		float Health[2] = { 1.f, 1.f };
		float Kurazh[2] = { 1.f, 1.f };     // 1 — готов, доля — идёт, 0 — потрачен
		bool bKurazhActive[2] = { false, false };
		FText Name[2];
		FText Timer;
		FText RoundText;
		FText Combo[2];
		FText Center;
		FText Announce;                     // крупная реплика ведущего: «Раунд первый — понеслась!», «Нокаут!»
		FText Detail[2];                    // подробности тренировки под полосами
		FText Help;
		bool bDetail = false;
		bool bHelp = false;
		// экраны поверх боя: меню, настройки, выбор бойца, пауза, итоги
		bool bOverlay = false;
		FText OverlayTitle;
		FText OverlayBody;
		FText OverlayFooter;
		TArray<FText> MoveColumns;          // мувлист в паузе: столбцы таблицы
		float Scale = 1.f;                  // масштаб HUD, 0.8–1.2
		FLinearColor ScreenFlash = FLinearColor::Transparent; // вспышка экрана: красная на контрхите, белая на вмазке
		bool bVhsOverlay = false;           // полный VHS-фильтр: плашка PLAY и дата в углу
	};
	const FHudModel& GetHud() const { return HudModel; }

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

	/** Запись действий манекена (ТЗ, раздел 8: 5 слотов). */
	enum class ETape { Idle, Recording, Playing };
	static constexpr int32 kNumSlots = 5;
	static constexpr int32 kMaxTapeFrames = 600; // 10 секунд
	static constexpr int32 kTapeGapFrames = 40;  // пауза между повторами

	void SpawnStage();
	void SetupPlayers();
	void ResetMatch(bool bAtWall = false);
	void StepNetwork(uint32 In0, uint32 In1);
	void StepUdp();
	void StartUdpMatch();
	void ApplyArena();
	uint64 ComputeDataHash() const;
	int32 RuleSeconds() const;
	int32 RuleWins() const;
	void ApplyNetProfile();
	void HandleTrainingKeys();
	void StepSimulation();
	void ObserveFrameData();
	void UpdateActors(float DeltaSeconds, bool bSnapCamera);
	void DrawDebug();
	void RefreshHudText();
	FString DescribePlayer(int32 Player) const;
	uint32 DemoInput(int32 Player) const;
	void TickDemo();

	// --- визуал арен и эффекты ударов (FightStage.cpp) ---
	void BuildScenery();
	void ApplyMood();
	void TickEffects(float DeltaSeconds);
	void PlayHitFeedback(int32 Result, bool bHeavy);
	/** Звук из /Game/Sounds по имени файла; если его нет — тишина. Высота чуть гуляет, чтобы удары не звучали одинаково. */
	void PlayFx(FName Name, float Volume = 1.f, float Pitch = 1.f);

	int32 VhsSetting = 1;      // VHS-фильтр в бою: 0 — выкл, 1 — лёгкий, 2 — полный (раздел 10)
	int32 MoodApplied = -1;
	float HitFlashSeconds = 0.f;
	float HitFlashPower = 0.f;
	FLinearColor HitFlashColor = FLinearColor::White;
	float ScreenFlashAlpha = 0.f;
	FLinearColor ScreenFlashColor = FLinearColor::White;

	// --- экраны: меню, настройки, выбор бойца, пауза, итоги (FightGameFlow.cpp) ---
	enum class EScreen : uint8 { MainMenu, Settings, Select, Fight, Pause, Results };
	enum EMenuKey { M_Up, M_Down, M_Left, M_Right, M_Ok, M_Back, M_Pause };
	struct FMatchStats
	{
		int32 Damage[2] = { 0, 0 };
		int32 MaxCombo[2] = { 0, 0 };
		int32 Counters[2] = { 0, 0 };
		int32 Throws[2] = { 0, 0 };
		int32 Breaks[2] = { 0, 0 };
		int32 Walls[2] = { 0, 0 };
	};
	bool MenuPressed(EMenuKey Key) const;
	void TickScreens();
	void StartFight();
	void BuildHudModel();
	void BuildOverlay();
	void BuildMoveList();
	void CollectStats();

	EScreen Screen = EScreen::MainMenu;
	int32 Cursor = 0;
	int32 PendingMode = 0;     // 0 — тренировка, 1 — бой вдвоём, 2 — бой против ИИ
	int32 AiLevelSetting = 2;
	int32 HudScalePct = 100;   // 80–120
	int32 MoveFilter = 0;
	int32 MovePlayer = 0;
	int32 ResultFrames = 0;
	int32 StatsSeenEvents = 0;
	bool bLatencyLog = false;
	double ShotAtSeconds = 0.0; // -FightShot=N: screenshot N seconds after start (for checking screens without a person)
	FString ShotName;
	int32 LatencySeenStart = -1;
	// задержка ввода: от момента, когда движок получил нажатие, до первого кадра приёма в симуляции
	double LatencyLastMs = 0.0, LatencySumMs = 0.0, LatencyMaxMs = 0.0;
	int32 LatencyCount = 0;
	FMatchStats Stats;
	FHudModel HudModel;

	const FFightMoveLibrary& Lib(int32 Player) const { return Roster.Fighters[FighterChoice[Player]]; }
	Fc::MatchData MakeData() const;

	// --- симуляция ---
	Fc::MatchState State;
	Fc::ArenaDef Arena;        // первая зона выбранной арены
	Fc::ArenaDef Arena2;       // вторая зона закрытой арены — после разрушения стены
	FFightRoster Roster;
	int32 FighterChoice[2] = { 0, 0 };
	int32 OutfitChoice[2] = { 0, 0 };
	int32 ColorChoice[2] = { 0, 1 };    // у игроков по умолчанию разные цвета
	int32 CostumeApplied[2][3] = { { -1, -1, -1 }, { -1, -1, -1 } };
	void ApplyCostumes();
	double Accumulator = 0.0;
	int32 MatchOverFrames = 0;
	bool bVersus = false;

	// --- настройки боя (ТЗ, разделы 5 и 8) ---
	int32 RoundsSetting = 3;   // 1–5 раундов; побед для матча = раундов / 2 + 1
	int32 TimeSetting = 2;     // индекс в списке: 30 / 45 / 60 / 99 секунд / без таймера
	int32 ArenaKind = 0;       // 0 — закрытая с разрушаемой стеной, 1 — открытая, 2 — «Живой круг»
	int32 OpponentAI = 0;      // 0 — человек, 1–3 — ИИ лёгкий / средний / сложный
	FFightAI AI[2];
	bool bBot = false;         // -FightBot: бойцами управляет ИИ (проверка без человека)
	double QuitAtSeconds = 0.0;
	double StartSeconds = 0.0;

	// --- матч по сети: прямое UDP-соединение (-Host=порт / -Join=адрес:порт) ---
	bool bUdp = false;
	bool bUdpStarted = false;
	int32 UdpLocal = 0;        // каким игроком мы играем: хозяин — 1-м, гость — 2-м
	int32 UdpSyncSkips = 0;    // сколько тиков пропустили, чтобы соперник догнал
	int32 UdpLastSkipTick = -1000;
	int32 UdpLoggedCheckpoint = 0;
	FFightUdpLink Link;

	// --- тренировка ---
	bool bShowHitboxes = true;
	int32 DummyMode = 0;       // 0 — игрок 2, 1 — стоит без блока, 2 — сидит (блок низа)
	int32 DummyBreakMode = 0;  // 0 — не вырывается, 1 — жмёт 1, 2 — жмёт 2, 3 — жмёт 1+2
	FLastUse LastUse[2];
	int32 SeenEvents = 0;
	int32 FlashFrames = 0;
	FString FlashText;
	FVector SparkLocation = FVector::ZeroVector;
	int32 SparkResult = Fc::Hr_None;
	int32 SparkFrames = 0;

	int32 PrevKurazh[2] = { 0, 0 };
	int32 PrevMoveStart[2] = { -1, -1 };
	int32 PrevSoundState[2] = { -1, -1 };
	UPROPERTY(Transient) TMap<FName, TObjectPtr<class USoundBase>> FxSounds;

	// --- имитатор сети: два клиента с откатом на одном ПК (ТЗ, раздел 14) ---
	// Клиент 0 — игрок 1, клиент 1 — игрок 2; на экране то, что видит клиент 0.
	bool bNet = false;
	int32 NetProfile = 1;
	int32 NetTick = 0;
	TUniquePtr<Fc::RollbackSession> NetPeer[2];
	FFightNetSim NetWire[2];

	// запись и повтор
	ETape TapeMode = ETape::Idle;
	int32 TapeSlot = 0;
	int32 TapeCursor = 0;
	int32 TapeGap = 0;
	TArray<uint16> Tapes[kNumSlots];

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
	UPROPERTY(Transient) TArray<TObjectPtr<AActor>> WallActors;   // стены первой зоны
	UPROPERTY(Transient) TArray<TObjectPtr<AActor>> WallActors2;  // стены второй зоны
	UPROPERTY(Transient) TArray<TObjectPtr<AActor>> CrowdActors;  // зрители «Живого круга» — только оформление
	UPROPERTY(Transient) TArray<TObjectPtr<AActor>> SceneryGarages;
	UPROPERTY(Transient) TArray<TObjectPtr<AActor>> SceneryPlatform;
	UPROPERTY(Transient) TArray<TObjectPtr<AActor>> SceneryYard;
	UPROPERTY(Transient) TObjectPtr<class ADirectionalLight> SunActor;
	UPROPERTY(Transient) TObjectPtr<class ASkyLight> SkyActor;
	UPROPERTY(Transient) TObjectPtr<class AExponentialHeightFog> FogActor;
	UPROPERTY(Transient) TObjectPtr<class APointLight> HitFlashLight;
	UPROPERTY(Transient) TObjectPtr<AActor> SparkActor;
	UPROPERTY(Transient) TObjectPtr<class UMaterialInstanceDynamic> FloorMaterial;

	TSharedPtr<SFightTrainingHud> Hud;
};
