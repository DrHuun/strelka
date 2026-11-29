#include "FightGameMode.h"
#include "FightCameraActor.h"
#include "FightPlayerController.h"
#include "FighterActor.h"
#include "SFightTrainingHud.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "DrawDebugHelpers.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/SkyLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "GameMapsSettings.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogFight, Log, All);

namespace
{
	const double kStepSeconds = 1.0 / Fc::kTickRate;
	const int32 kMaxStepsPerTick = 4;
	const int32 kMatchOverFrames = 300;      // сколько висит итог матча перед новым
	const int32 kArenaHalfMm = 8000;         // закрытая арена 16 x 16 м (ТЗ: 16–24 м)
	const int32 kArena2HalfMm = 11000;       // вторая зона после разрушения: 22 x 22 м
	const int32 kIntroFrames = 100;          // вступление раунда: «Раунд N» и «Понеслась!»
	const int32 kWallResetOffsetMm = 6450;   // «сброс к стене»: игрок 2 в 25 см от правой стены
	const int32 kTimeOptions[] = { 30, 45, 60, 99, 0 }; // секунд на раунд; 0 — без таймера

	// Профили имитатора сети: задержка в одну сторону (кадры), джиттер, потери (десятые доли процента), задержка ввода.
	struct FNetPreset { const TCHAR* Name; int32 Delay; int32 Jitter; int32 LossPermille; int32 InputDelay; };
	const FNetPreset kNetPresets[] = {
		{ TEXT("пинг 0, без потерь"),        0, 0,  0, 0 },
		{ TEXT("пинг 100 мс, потери 1%"),    3, 1, 10, 2 },
		{ TEXT("пинг 200 мс, потери 5%"),    6, 3, 50, 3 },
	};

	const TCHAR* StateName(int32 State)
	{
		switch (State)
		{
		case Fc::St_Run:       return TEXT("бег");
		case Fc::St_Sidewalk:  return TEXT("сайдвок");
		case Fc::St_CrowdBounce: return TEXT("вытолкнут толпой");
		case Fc::St_Idle:      return TEXT("стоит");
		case Fc::St_Crouch:    return TEXT("сидит");
		case Fc::St_Dash:      return TEXT("рывок");
		case Fc::St_Backdash:  return TEXT("бэкдэш");
		case Fc::St_Sidestep:  return TEXT("сайдстеп");
		case Fc::St_Attack:    return TEXT("атака");
		case Fc::St_HitStun:   return TEXT("оглушён ударом");
		case Fc::St_BlockStun: return TEXT("в блоке");
		case Fc::St_Air:       return TEXT("подброшен");
		case Fc::St_Down:      return TEXT("лежит");
		case Fc::St_ThrowHold: return TEXT("держит захват");
		case Fc::St_Thrown:    return TEXT("в захвате");
		case Fc::St_Recover:   return TEXT("восстановление");
		case Fc::St_KO:        return TEXT("нокаут");
		case Fc::St_GetUp:     return TEXT("встаёт");
		case Fc::St_Roll:      return TEXT("перекат");
		case Fc::St_Spin:      return TEXT("закручен (Подкрут)");
		case Fc::St_WallSplat: return TEXT("прибит к стене (Вмазка)");
		default:               return TEXT("?");
		}
	}

	const TCHAR* ResultName(int32 Result)
	{
		switch (Result)
		{
		case Fc::Hr_Block:      return TEXT("блок");
		case Fc::Hr_Hit:        return TEXT("попадание");
		case Fc::Hr_Counter:    return TEXT("КОНТРХИТ");
		case Fc::Hr_Throw:      return TEXT("бросок");
		case Fc::Hr_ThrowBreak: return TEXT("вырыв");
		case Fc::Hr_Parry:      return TEXT("ПАРИРОВАН");
		case Fc::Hr_Armor:      return TEXT("попадание в броню");
		default:                return TEXT("мимо");
		}
	}

	FString EffectOrAdvantage(int32 Effect, int32 Advantage)
	{
		if (Effect == Fc::Fx_Launch) return TEXT("подброс");
		if (Effect == Fc::Fx_Knockdown) return TEXT("нокдаун");
		return FString::Printf(TEXT("%+d"), Advantage);
	}

	void DrawCapsule(const UWorld* World, const Fc::Capsule& C, const FColor& Color, float Thickness)
	{
		const FVector A = AFighterActor::ToWorld(C.A.X, C.A.Y, C.A.Z);
		const FVector B = AFighterActor::ToWorld(C.B.X, C.B.Y, C.B.Z);
		const float Radius = C.R * 0.1f;
		const FVector Axis = B - A;
		const FQuat Rotation = Axis.IsNearlyZero() ? FQuat::Identity : FRotationMatrix::MakeFromZ(Axis).ToQuat();
		DrawDebugCapsule(World, (A + B) * 0.5f, Axis.Size() * 0.5f + Radius, Radius, Rotation, Color, false, -1.f, 0, Thickness);
	}
}

AFightGameMode::AFightGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PlayerControllerClass = AFightPlayerController::StaticClass();
	DefaultPawnClass = nullptr; // бойцами управляет симуляция, пешки не нужны
	HUDClass = nullptr;
	FMemory::Memzero(State);
	Fc::MakeBoxArena(Arena, kArenaHalfMm);
	Fc::MakeBoxArena(Arena2, kArena2HalfMm);
}

int32 AFightGameMode::RuleSeconds() const { return bVersus ? kTimeOptions[TimeSetting] : 0; }
int32 AFightGameMode::RuleWins() const { return bVersus ? RoundsSetting / 2 + 1 : 0; }

// Схема арены для симуляции и её видимые стены.
void AFightGameMode::ApplyArena()
{
	Fc::MakeBoxArena(Arena2, kArena2HalfMm);
	if (ArenaKind == 0)
	{
		Fc::MakeBoxArena(Arena, kArenaHalfMm);
		Arena.Walls[1].Breakable = 1; // правая стена — разрушаемый элемент (ТЗ: 1–2 на арену)
	}
	else if (ArenaKind == 1) Fc::MakeOpenArena(Arena, kArenaHalfMm);
	else Fc::MakeCrowdArena(Arena, kArenaHalfMm);
}

// Хэш данных приёмов: по сети матч начнётся только при одинаковых данных у обоих игроков.
uint64 AFightGameMode::ComputeDataHash() const
{
	uint64 H = 1469598103934665603ull;
	auto Mix = [&H](const void* Data, int32 Size)
	{
		const uint8* P = static_cast<const uint8*>(Data);
		for (int32 I = 0; I < Size; ++I) { H ^= P[I]; H *= 1099511628211ull; }
	};
	for (const FFightMoveLibrary& Fighter : Roster.Fighters) Mix(&Fighter.Set, sizeof(Fc::MoveSet));
	const int32 Layout = (int32)sizeof(Fc::MatchState);
	Mix(&Layout, sizeof(Layout));
	return H;
}

Fc::MatchData AFightGameMode::MakeData() const
{
	Fc::MatchData Data;
	Data.Moves[0] = &Lib(0).Set;
	Data.Moves[1] = &Lib(1).Set;
	Data.Arena = &Arena;
	Data.Zone2 = (ArenaKind == 0) ? &Arena2 : nullptr;
	return Data;
}

// ---------------------------------------------------------------------------- запуск

void AFightGameMode::BeginPlay()
{
	Super::BeginPlay();

	Roster.Load(LoadErrors);
	if (Roster.Fighters.Num() == 0)
	{
		// без данных играть нельзя, но и падать незачем: пустой боец, ошибка на экране
		LoadErrors.Add(TEXT("Ростер пуст: проверьте Content/Data/Fighters.csv"));
		Roster.Fighters.AddDefaulted();
	}
	for (const FString& Error : LoadErrors) UE_LOG(LogFight, Error, TEXT("Данные приёмов: %s"), *Error);
	for (const FFightMoveLibrary& Fighter : Roster.Fighters)
	{
		UE_LOG(LogFight, Display, TEXT("Боец %s: приёмов %d"), *Fighter.FighterName, Fighter.Set.Num);
	}

	bDemo = FParse::Param(FCommandLine::Get(), TEXT("FightDemo"));
	DemoStartTime = FPlatformTime::Seconds();
	if (bDemo && Roster.Fighters.Num() > 1) FighterChoice[1] = 1;
	bNet = FParse::Param(FCommandLine::Get(), TEXT("FightNet")); // сразу включить имитатор сети с откатом
	bLatencyLog = FParse::Param(FCommandLine::Get(), TEXT("FightLatencyLog"));
	// Проверочные и сетевые запуски идут сразу в бой, обычный запуск — в главное меню.
	const TCHAR* Cmd = FCommandLine::Get();
	const bool bSkipMenu = bDemo || bNet || bLatencyLog || FParse::Param(Cmd, TEXT("FightBot")) || FParse::Param(Cmd, TEXT("Training"))
		|| FCString::Stristr(Cmd, TEXT("-Host=")) || FCString::Stristr(Cmd, TEXT("-Join="));
	Screen = bSkipMenu ? EScreen::Fight : EScreen::MainMenu;
	bBot = FParse::Param(FCommandLine::Get(), TEXT("FightBot"));
	FParse::Value(FCommandLine::Get(), TEXT("Arena="), ArenaKind); // 0 / 1 / 2
	ArenaKind = FMath::Clamp(ArenaKind, 0, 2);
	int32 OutfitArg = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("Outfit="), OutfitArg)) OutfitChoice[0] = OutfitChoice[1] = FMath::Clamp(OutfitArg, 0, 2); // costume at start: 0 / 1 / 2
	StartSeconds = FPlatformTime::Seconds();
	float QuitAfter = 0.f;
	if (FParse::Value(FCommandLine::Get(), TEXT("FightQuitAfter="), QuitAfter)) QuitAtSeconds = StartSeconds + QuitAfter;

	int32 MyFighter = 0;
	FParse::Value(FCommandLine::Get(), TEXT("Fighter="), MyFighter);
	MyFighter = FMath::Clamp(MyFighter, 0, Roster.Fighters.Num() - 1);

	// Матч по сети: -Host=7777 у хозяина, -Join=192.168.0.5:7777 у гостя.
	int32 HostPort = 0;
	FString JoinTarget;
	if (FParse::Value(FCommandLine::Get(), TEXT("Host="), HostPort) && HostPort > 0)
	{
		bUdp = true;
		bVersus = true;
		bNet = false;
		FighterChoice[0] = MyFighter;
		FFightNetConfig Config;
		Config.Fighter[0] = MyFighter;
		Config.RoundSeconds = RuleSeconds();
		Config.RoundsToWin = RuleWins();
		Config.ArenaKind = ArenaKind;
		Config.DataHash = ComputeDataHash();
		Link.Host(HostPort, Config);
		UE_LOG(LogFight, Display, TEXT("Сеть: жду соперника на порту %d"), HostPort);
	}
	else if (FParse::Value(FCommandLine::Get(), TEXT("Join="), JoinTarget) && !JoinTarget.IsEmpty())
	{
		bUdp = true;
		bVersus = true;
		bNet = false;
		FString Address = JoinTarget;
		FString PortText;
		int32 Port = 7777;
		if (JoinTarget.Split(TEXT(":"), &Address, &PortText)) Port = FCString::Atoi(*PortText);
		Link.Join(Address, Port, MyFighter, ComputeDataHash());
		UE_LOG(LogFight, Display, TEXT("Сеть: подключаюсь к %s:%d"), *Address, Port);
	}

	ResetMatch();

	if (GEngine) GEngine->SetMaxFPS(60.f); // рендер не обязан быть 60, но так шаг симуляции ложится кадр в кадр

	SpawnStage();
	BuildScenery();
	ApplyMood();
	SetupPlayers();

	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	for (int32 I = 0; I < 2; ++I)
	{
		Fighters[I] = GetWorld()->SpawnActor<AFighterActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		Fighters[I]->SetupVisual(I, I == 0 ? FLinearColor(0.1f, 0.35f, 1.f) : FLinearColor(1.f, 0.15f, 0.1f));
	}
	FightCamera = GetWorld()->SpawnActor<AFightCameraActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	for (AFightPlayerController* PC : Controllers)
	{
		if (PC) PC->SetViewTarget(FightCamera);
	}

	if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
	{
		Hud = SNew(SFightTrainingHud).GameMode(this);
		Viewport->AddViewportWidgetContent(Hud.ToSharedRef(), 10);
	}

	// -FightScreen=0..5: start on a given screen (menu, settings, select, fight vs AI, pause, results).
	int32 StartScreen = -1;
	if (FParse::Value(FCommandLine::Get(), TEXT("FightScreen="), StartScreen) && StartScreen >= 0 && StartScreen <= 5)
	{
		if (StartScreen >= 3)
		{
			PendingMode = 2;
			if (Roster.Fighters.Num() > 1) FighterChoice[1] = 1;
			StartFight();
		}
		Screen = (EScreen)StartScreen;
		ShotName = FString::Printf(TEXT("screen_%d.png"), StartScreen);
	}
	float ShotAfter = 0.f;
	if (FParse::Value(FCommandLine::Get(), TEXT("FightShot="), ShotAfter))
	{
		ShotAtSeconds = FPlatformTime::Seconds() + ShotAfter;
		if (ShotName.IsEmpty()) ShotName = TEXT("screen.png");
	}

	UpdateActors(0.f, true);
	RefreshHudText();
	BuildHudModel();
}

void AFightGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (Hud.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(Hud.ToSharedRef());
		}
		Hud.Reset();
	}
	Super::EndPlay(EndPlayReason);
}

void AFightGameMode::SpawnStage()
{
	UWorld* World = GetWorld();
	UStaticMesh* Plane = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane"));
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* BaseMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));

	auto SpawnBlock = [&](UStaticMesh* Mesh, const FVector& Location, const FRotator& Rotation, const FVector& Scale, const FLinearColor& Color) -> AActor*
	{
		AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(Location, Rotation);
		if (!Actor) return nullptr;
		UStaticMeshComponent* Comp = Actor->GetStaticMeshComponent();
		Comp->SetMobility(EComponentMobility::Movable);
		Comp->SetStaticMesh(Mesh);
		Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision); // коллизии — только в симуляции
		Actor->SetActorScale3D(Scale);
		if (BaseMaterial)
		{
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(BaseMaterial, Actor);
			Material->SetVectorParameterValue(TEXT("Color"), Color);
			Comp->SetMaterial(0, Material);
		}
		return Actor;
	};

	// пол: плоскость 40 x 40 м
	if (AStaticMeshActor* Floor = Cast<AStaticMeshActor>(SpawnBlock(Plane, FVector::ZeroVector, FRotator::ZeroRotator, FVector(160.f, 160.f, 1.f), FLinearColor(0.16f, 0.16f, 0.18f))))
	{
		FloorMaterial = Cast<UMaterialInstanceDynamic>(Floor->GetStaticMeshComponent()->GetMaterial(0)); // цвет пола меняется с ареной
	}

	// Стены — картинка по схеме арены из симуляции. Низкий бортик, чтобы не закрывать бойцов от камеры;
	// полную высоту стены показывает отладочная отрисовка.
	Fc::ArenaDef Zone1, Zone2;
	Fc::MakeBoxArena(Zone1, kArenaHalfMm);
	Zone1.Walls[1].Breakable = 1;
	Fc::MakeBoxArena(Zone2, kArena2HalfMm);
	auto SpawnWalls = [&](const Fc::ArenaDef& Def, TArray<TObjectPtr<AActor>>& Out)
	{
		for (int32 W = 0; W < Def.NumWalls; ++W)
		{
			const Fc::WallDef& Wall = Def.Walls[W];
			const FVector A = AFighterActor::ToWorld(Wall.Ax, Wall.Ay, 0);
			const FVector B = AFighterActor::ToWorld(Wall.Bx, Wall.By, 0);
			const FVector Dir = B - A;
			const FVector Outward(Dir.Y, -Dir.X, 0.f); // арена слева от A->B, значит наружу — вправо
			const FVector Center = (A + B) * 0.5f + Outward.GetSafeNormal() * 10.f + FVector(0, 0, 15.f);
			// разрушаемая стена — жёлтая
			const FLinearColor Color = Wall.Breakable ? FLinearColor(0.9f, 0.7f, 0.05f) : FLinearColor(0.45f, 0.2f, 0.12f);
			Out.Add(SpawnBlock(Cube, Center, Dir.Rotation(), FVector(Dir.Size() / 100.f + 0.2f, 0.2f, 0.3f), Color));
		}
	};
	SpawnWalls(Zone1, WallActors);
	SpawnWalls(Zone2, WallActors2);

	// «Живой круг»: зрители стоят за границей. В симуляции толпа — только радиус и число шкалы;
	// эти фигурки на бой не влияют.
	UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static const FLinearColor Jackets[5] = {
		FLinearColor(0.25f, 0.05f, 0.05f), FLinearColor(0.05f, 0.12f, 0.3f), FLinearColor(0.1f, 0.25f, 0.1f),
		FLinearColor(0.3f, 0.25f, 0.05f), FLinearColor(0.12f, 0.12f, 0.14f) };
	const int32 NumSpectators = 44;
	for (int32 I = 0; I < NumSpectators; ++I)
	{
		const float Angle = 2.f * PI * I / NumSpectators;
		const float Radius = kArenaHalfMm * 0.1f + 55.f + ((I % 3) * 25.f); // два-три ряда
		const float Height = 1.6f + (I % 4) * 0.07f;
		CrowdActors.Add(SpawnBlock(Cylinder, FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, Height * 50.f),
			FRotator::ZeroRotator, FVector(0.5f, 0.5f, Height), Jackets[I % 5]));
	}

	// свет: солнце + небо, без запекания
	if (ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 1000), FRotator(-50.f, 35.f, 0.f)))
	{
		Sun->GetLightComponent()->SetMobility(EComponentMobility::Movable);
		SunActor = Sun;
	}
	World->SpawnActor<ASkyAtmosphere>(FVector::ZeroVector, FRotator::ZeroRotator);
	if (ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector(0, 0, 500), FRotator::ZeroRotator))
	{
		USkyLightComponent* SkyComp = Sky->GetLightComponent();
		SkyComp->SetMobility(EComponentMobility::Movable);
		SkyComp->SetRealTimeCapture(true);
		SkyActor = Sky;
	}
}

void AFightGameMode::SetupPlayers()
{
	UWorld* World = GetWorld();

	// -TwoPads: первый геймпад — игрок 1 (вместе с клавиатурой), второй — игрок 2.
	// По умолчанию: клавиатура — игрок 1, первый геймпад — игрок 2.
	const bool bTwoPads = FParse::Param(FCommandLine::Get(), TEXT("TwoPads"));
	GetMutableDefault<UGameMapsSettings>()->bOffsetPlayerGamepadIds = !bTwoPads;

	if (UGameViewportClient* Viewport = World->GetGameViewport())
	{
		Viewport->SetForceDisableSplitscreen(true); // два игрока, один экран
	}

	Controllers[0] = Cast<AFightPlayerController>(World->GetFirstPlayerController());
	Controllers[1] = Cast<AFightPlayerController>(UGameplayStatics::GetPlayerController(this, 1));
	if (!Controllers[1])
	{
		Controllers[1] = Cast<AFightPlayerController>(UGameplayStatics::CreatePlayer(this, 1, true));
	}

	if (Controllers[0]) Controllers[0]->SetupFightInput(true, bTwoPads);
	if (Controllers[1]) Controllers[1]->SetupFightInput(false, true);
	if (!Controllers[1]) UE_LOG(LogFight, Warning, TEXT("Второй локальный игрок не создан — игрок 2 будет манекеном"));

	// Режим игры должен тикать ПОСЛЕ контроллеров: тогда кадр симуляции получает ввод этого же кадра движка,
	// а не прошлого. Без этого задержка ввода была на кадр больше (замер: 1,7 кадра вместо ~0,7).
	for (AFightPlayerController* PC : Controllers)
	{
		if (PC) AddTickPrerequisiteActor(PC);
	}
}

void AFightGameMode::ResetMatch(bool bAtWall)
{
	// Тренировка: без таймера, раунды бесконечные. Бой: 60 секунд, до 2 побед (раздел 5 ТЗ).
	ApplyArena();
	// «сброс к стене»: у закрытой арены — к разрушаемой стене, у «Живого круга» — к толпе
	// В бою у каждого раунда есть вступление (реплика ведущего), в тренировке и проверочных прогонах — нет.
	const int32 Intro = (bVersus && !bBot && !bDemo) ? kIntroFrames : 0;
	Fc::InitMatch(State, Fc::kStartDistance, RuleSeconds(), RuleWins(), bAtWall ? (ArenaKind == 2 ? kWallResetOffsetMm + 400 : kWallResetOffsetMm) : 0, Intro);
	AI[0].Reset(0xA11CE000u + (uint32)State.Frame, bBot ? 3 : 2);
	AI[1].Reset(0xB0B00000u + (uint32)FighterChoice[1], bBot ? 3 : FMath::Max(OpponentAI, 1));
	if (bNet)
	{
		// Сетевой режим: состояние живёт в двух сессиях отката, на экран идёт копия от клиента 0.
		const Fc::MatchData Data = MakeData();
		for (int32 I = 0; I < 2; ++I)
		{
			if (!NetPeer[I]) NetPeer[I] = MakeUnique<Fc::RollbackSession>();
			NetPeer[I]->Init(Data, I, kNetPresets[NetProfile].InputDelay, Fc::kStartDistance, RuleSeconds(), RuleWins());
			NetWire[I].Reset(0x5EED0000u + (uint32)I);
		}
		ApplyNetProfile();
		NetTick = 0;
		Fc::LoadState(State, NetPeer[0]->Current());
	}
	MatchOverFrames = 0;
	SeenEvents = 0;
	PrevKurazh[0] = PrevKurazh[1] = 0;
	PrevMoveStart[0] = PrevMoveStart[1] = -1;
	LastUse[0] = FLastUse();
	LastUse[1] = FLastUse();
	Stats = FMatchStats();
	StatsSeenEvents = 0;
	ResultFrames = 0;
	if (TapeMode == ETape::Playing) { TapeCursor = 0; TapeGap = 0; }
}

// Соединение установлено: настройки матча пришли от хозяина, запускаем свою сессию отката.
void AFightGameMode::StartUdpMatch()
{
	const FFightNetConfig& Config = Link.GetConfig();
	const int32 Last = Roster.Fighters.Num() - 1;
	FighterChoice[0] = FMath::Clamp(Config.Fighter[0], 0, Last);
	FighterChoice[1] = FMath::Clamp(Config.Fighter[1], 0, Last);
	ArenaKind = Config.ArenaKind;
	ApplyArena();
	UdpLocal = Link.IsHost() ? 0 : 1;

	NetPeer[0] = MakeUnique<Fc::RollbackSession>();
	NetPeer[0]->Init(MakeData(), UdpLocal, Config.InputDelay, Fc::kStartDistance, Config.RoundSeconds, Config.RoundsToWin);
	NetTick = 0;
	UdpSyncSkips = 0;
	UdpLastSkipTick = -1000;
	UdpLoggedCheckpoint = 0;
	AI[UdpLocal].Reset(0xC0DE0000u + (uint32)UdpLocal, 3);
	Fc::LoadState(State, NetPeer[0]->Current());

	SeenEvents = 0;
	LastUse[0] = FLastUse();
	LastUse[1] = FLastUse();
	bUdpStarted = true;
	UE_LOG(LogFight, Display, TEXT("Сеть: матч начат. Я игрок %d, бойцы %s — %s, задержка ввода %d, раунд %d с, до %d побед"),
		UdpLocal + 1, *Lib(0).FighterName, *Lib(1).FighterName, Config.InputDelay, Config.RoundSeconds, Config.RoundsToWin);
}

// Один тик сетевого матча: принять ввод соперника, посчитать кадр (с откатом, если надо), отправить свой ввод.
void AFightGameMode::StepUdp()
{
	if (!bUdpStarted || !NetPeer[0]) return;
	Fc::RollbackSession& Session = *NetPeer[0];

	Fc::RbPacket Packet;
	while (Link.PopInput(Packet)) Session.Receive(Packet);

	// Свой боец управляется с любого устройства: клавиатура и геймпад складываются.
	uint32 In = (Controllers[0] ? Controllers[0]->PollInputMask() : 0) | (Controllers[1] ? Controllers[1]->PollInputMask() : 0);
	if (bBot) In = AI[UdpLocal].Think(Session.Current(), UdpLocal, Lib(UdpLocal).Set, Lib(1 - UdpLocal).Set);

	// Выравнивание скорости: если мы убежали вперёд на 2 кадра и больше, изредка пропускаем тик,
	// иначе соперник всё время видел бы нас «из будущего» и откатывался на максимум.
	const int32 RemoteFrame = Link.EstimateRemoteFrame(NetTick);
	const bool bAhead = RemoteFrame >= 0 && Session.CurrentFrame() - RemoteFrame >= 2 && NetTick - UdpLastSkipTick >= 20;
	if (bAhead)
	{
		UdpLastSkipTick = NetTick;
		++UdpSyncSkips;
	}
	else
	{
		Session.Advance(In);
	}

	Session.BuildPacket(Packet);
	Link.SendInput(Packet, Session.CurrentFrame(), NetTick);
	++NetTick;
	Fc::LoadState(State, Session.Current());

	// Контрольные точки в лог: по ним два лога сверяются построчно.
	int32 CheckFrame = 0;
	uint64 CheckHash = 0;
	if (Session.LastCheckpoint(CheckFrame, CheckHash) && CheckFrame != UdpLoggedCheckpoint)
	{
		UdpLoggedCheckpoint = CheckFrame;
		const Fc::RbStats& St = Session.Stats();
		UE_LOG(LogFight, Display, TEXT("Сеть: точка %d хэш %016llX | откатов %d, кадров отката %d, макс %d, ожиданий %d, пропусков %d, рассинхронов %d, пинг %d кадр."),
			CheckFrame, CheckHash, St.Rollbacks, St.RollbackFrames, St.MaxRollback, St.Stalls, UdpSyncSkips, St.Desyncs, Link.GetRttFrames());
	}
}

void AFightGameMode::ApplyNetProfile()
{
	const FNetPreset& P = kNetPresets[NetProfile];
	for (FFightNetSim& Wire : NetWire)
	{
		Wire.DelayFrames = P.Delay;
		Wire.JitterFrames = P.Jitter;
		Wire.LossPermille = P.LossPermille;
	}
}

// Один тик двух клиентов: принять пакеты, посчитать кадр (с откатом, если надо), отправить пакеты.
void AFightGameMode::StepNetwork(uint32 In0, uint32 In1)
{
	const uint32 In[2] = { In0, In1 };
	for (int32 I = 0; I < 2; ++I)
	{
		NetWire[1 - I].Deliver(NetTick, [this, I](const Fc::RbPacket& Packet) { NetPeer[I]->Receive(Packet); });
	}
	for (int32 I = 0; I < 2; ++I)
	{
		NetPeer[I]->Advance(In[I]); // false — клиент ждёт соперника; ввод этого тика пропадает
		Fc::RbPacket Packet;
		NetPeer[I]->BuildPacket(Packet);
		NetWire[I].Send(NetTick, Packet);
	}
	++NetTick;

	// Отображение читает состояние клиента 0 — предсказанное, оно может «передумать» после отката.
	Fc::LoadState(State, NetPeer[0]->Current());
}

// ---------------------------------------------------------------------------- кадр

void AFightGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	// В бою работают клавиши режима, на остальных экранах — навигация по меню.
	const bool bFighting = (Screen == EScreen::Fight);
	if (bFighting) HandleTrainingKeys();
	TickScreens();

	if (bUdp)
	{
		Link.Pump(FPlatformTime::Seconds());
		if (Link.IsConnected() && !bUdpStarted) StartUdpMatch();
	}
	if (ShotAtSeconds > 0.0 && FPlatformTime::Seconds() >= ShotAtSeconds)
	{
		ShotAtSeconds = 0.0;
		FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("Demo") / ShotName, true, false);
	}
	if (QuitAtSeconds > 0.0 && FPlatformTime::Seconds() >= QuitAtSeconds)
	{
		QuitAtSeconds = 0.0;
		FPlatformMisc::RequestExit(false);
	}

	// Фиксированный шаг. DeltaSeconds решает только, СКОЛЬКО кадров симуляции пора посчитать;
	// в саму симуляцию время не попадает — она шагает ровно на 1/60 с за вызов.
	int32 Steps = 0;
	if (FMath::Abs((double)DeltaSeconds - kStepSeconds) < kStepSeconds * 0.2)
	{
		Steps = 1; // рендер идёт на 60 FPS: кадр в кадр, без дрожания накопителя
		Accumulator = 0.0;
	}
	else
	{
		Accumulator += DeltaSeconds;
		while (Accumulator >= kStepSeconds && Steps < kMaxStepsPerTick)
		{
			Accumulator -= kStepSeconds;
			++Steps;
		}
		if (Accumulator > kStepSeconds) Accumulator = 0.0; // длинный фриз не догоняем
	}

	// Симуляция шагает только на экране боя: в меню и на паузе она стоит.
	if (bFighting && Screen == EScreen::Fight)
	{
		for (int32 I = 0; I < Steps; ++I) StepSimulation();
	}

	UpdateActors(DeltaSeconds, false);
	TickEffects(DeltaSeconds);
	DrawDebug();
	RefreshHudText();
	BuildHudModel();
	if (bDemo) TickDemo();
}

void AFightGameMode::HandleTrainingKeys()
{
	const AFightPlayerController* PC0 = Controllers[0];
	const AFightPlayerController* PC1 = Controllers[1];
	auto Key = [PC0](const FKey& K) { return PC0 && PC0->WasInputKeyJustPressed(K); };
	auto Pad = [PC0, PC1](const FKey& K) { return (PC0 && PC0->WasInputKeyJustPressed(K)) || (PC1 && PC1->WasInputKeyJustPressed(K)); };

	if (Key(EKeys::One)) bShowHitboxes = !bShowHitboxes;
	if (bUdp) return; // в сетевом матче правила задаёт хозяин при запуске, остальные клавиши отключены

	// настройки боя
	bool bRulesChanged = false;
	if (Key(EKeys::Z)) { RoundsSetting = RoundsSetting % 5 + 1; bRulesChanged = true; }
	if (Key(EKeys::X)) { TimeSetting = (TimeSetting + 1) % (int32)UE_ARRAY_COUNT(kTimeOptions); bRulesChanged = true; }
	if (Key(EKeys::C)) { ArenaKind = (ArenaKind + 1) % 3; bRulesChanged = true; }
	if (Key(EKeys::V)) { OpponentAI = (OpponentAI + 1) % 4; bRulesChanged = true; }
	if (bRulesChanged) ResetMatch(false);
	if (Key(EKeys::Two)) ResetMatch(false);
	if (Key(EKeys::Three) || Pad(EKeys::Gamepad_Special_Left)) DummyMode = (DummyMode + 1) % 3;

	// запись и повтор действий манекена
	if (Key(EKeys::Four) && TapeMode == ETape::Idle) TapeSlot = (TapeSlot + 1) % kNumSlots;
	if (Key(EKeys::Five))
	{
		if (TapeMode == ETape::Recording) TapeMode = ETape::Idle;
		else
		{
			TapeMode = ETape::Recording;
			Tapes[TapeSlot].Reset();
		}
	}
	if (Key(EKeys::Six))
	{
		if (TapeMode == ETape::Playing) TapeMode = ETape::Idle;
		else if (TapeMode == ETape::Idle && Tapes[TapeSlot].Num() > 0)
		{
			TapeMode = ETape::Playing;
			TapeCursor = 0;
			TapeGap = 0;
		}
	}

	if (Key(EKeys::Seven)) DummyBreakMode = (DummyBreakMode + 1) % 4;
	if (Key(EKeys::Eight)) ResetMatch(true);
	if (Key(EKeys::Nine))
	{
		bVersus = !bVersus;
		ResetMatch(false);
	}
	if (Key(EKeys::Hyphen))
	{
		bNet = !bNet;
		ResetMatch(false);
	}
	if (Key(EKeys::Equals))
	{
		NetProfile = (NetProfile + 1) % (int32)UE_ARRAY_COUNT(kNetPresets);
		if (bNet) ResetMatch(false); // задержка ввода задаётся при старте сессии
	}
	if (Key(EKeys::Zero) && Roster.Fighters.Num() > 1)
	{
		// перебор пар: игрок 2 меняется каждый раз, игрок 1 — когда игрок 2 прошёл круг
		FighterChoice[1] = (FighterChoice[1] + 1) % Roster.Fighters.Num();
		if (FighterChoice[1] == 0) FighterChoice[0] = (FighterChoice[0] + 1) % Roster.Fighters.Num();
		ResetMatch(false);
	}
}

void AFightGameMode::StepSimulation()
{
	if (bUdp)
	{
		StepUdp();
		ObserveFrameData();
		if (FlashFrames > 0) --FlashFrames;
		if (SparkFrames > 0) --SparkFrames;
		return;
	}

	uint32 In0 = Controllers[0] ? Controllers[0]->PollInputMask() : 0;
	uint32 In1 = Controllers[1] ? Controllers[1]->PollInputMask() : 0;

	// ИИ-соперник: такой же кадр ввода, как от геймпада (в бою; в тренировке соперник — манекен)
	const bool bAiOpponent = bVersus && OpponentAI > 0 && TapeMode == ETape::Idle;
	if (bAiOpponent || bBot) In1 = AI[1].Think(State, 1, Lib(1).Set, Lib(0).Set);
	if (bBot) In0 = AI[0].Think(State, 0, Lib(0).Set, Lib(1).Set);

	if (bDemo)
	{
		++DemoFrame;
		In0 = DemoInput(0);
		In1 = DemoInput(1);
	}

	// --- манекен (игрок 2 справа: его «назад» — вправо по экрану) ---
	// В сетевом режиме состояние принадлежит сессиям отката — напрямую его не правим.
	// в третьей части демо (с кадра 1070) манекен блокирует
	if (!bNet) State.F[1].NoGuard = ((DummyMode == 1 && !bVersus) || (bDemo && DemoFrame < 1070)) ? 1 : 0;
	if (TapeMode == ETape::Recording)
	{
		// Во время записи игрок 1 управляет манекеном со своего устройства, сам стоит.
		In1 = In0;
		In0 = 0;
		Tapes[TapeSlot].Add((uint16)In1);
		if (Tapes[TapeSlot].Num() >= kMaxTapeFrames) TapeMode = ETape::Idle;
	}
	else if (TapeMode == ETape::Playing)
	{
		// Повтор по кругу с короткой паузой — чтобы отрабатывать наказание раз за разом.
		const TArray<uint16>& Tape = Tapes[TapeSlot];
		if (TapeGap > 0) { --TapeGap; In1 = 0; }
		else
		{
			In1 = Tape[TapeCursor];
			if (++TapeCursor >= Tape.Num()) { TapeCursor = 0; TapeGap = kTapeGapFrames; }
		}
	}
	else if (!bDemo && !bAiOpponent && !bBot)
	{
		if (DummyMode == 1) In1 = 0;
		if (DummyMode == 2) In1 = Fc::In_Down | Fc::In_Right;
	}

	// настройка вырыва: манекен жмёт кнопку на 5-м кадре захвата
	if (DummyBreakMode != 0 && State.F[1].State == Fc::St_Thrown && State.F[1].StateFrame == 4)
	{
		In1 |= (DummyBreakMode == 1) ? (uint32)Fc::In_1 : (DummyBreakMode == 2 ? (uint32)Fc::In_2 : (uint32)(Fc::In_1 | Fc::In_2));
	}

	if (bNet) StepNetwork(In0, In1);
	else Fc::Step(State, MakeData(), In0, In1);
	ObserveFrameData();

	if (FlashFrames > 0) --FlashFrames;
	if (SparkFrames > 0) --SparkFrames;

	// итог матча повисел — начинаем новый
	// (при игре человека вместо этого открывается экран итогов — см. TickScreens)
	if ((bBot || bDemo) && State.Phase == Fc::Ph_MatchOver && ++MatchOverFrames >= kMatchOverFrames) ResetMatch(false);

	if (State.F[0].LastMoveStart != LatencySeenStart && State.F[0].LastMoveIdx >= 0)
	{
		LatencySeenStart = State.F[0].LastMoveStart;
		// Задержка ввода игрока 1: от нажатия, полученного движком, до первого кадра приёма.
		// Приёмы из буфера (нажато заранее, во время другого приёма) сюда не идут: там ждали не мы, а правила.
		const double Ms = Controllers[0] ? (FPlatformTime::Seconds() - Controllers[0]->LastPressSeconds) * 1000.0 : -1.0;
		if (Ms >= 0.0 && Ms < 50.0)
		{
			LatencyLastMs = Ms;
			LatencySumMs += Ms;
			LatencyMaxMs = FMath::Max(LatencyMaxMs, Ms);
			++LatencyCount;
		}
		// Для замера снаружи: метка времени в тех же единицах, что у отправителя нажатий (QPC).
		if (bLatencyLog) UE_LOG(LogFight, Display, TEXT("Задержка: приём начат cycles=%llu кадр=%d, внутри движка %.2f мс"), FPlatformTime::Cycles64(), State.Frame, Ms);
	}
}

void AFightGameMode::ObserveFrameData()
{
	// Счётчик событий может уменьшиться: новый матч или откат отменил событие, которого «не случилось».
	// Тогда просто встаём на новое значение — эффект не дублируется.
	if (State.EventCount < SeenEvents) SeenEvents = State.EventCount;

	for (int32 P = 0; P < 2; ++P)
	{
		const Fc::Fighter& F = State.F[P];
		if (F.KurazhFrames > 0 && PrevKurazh[P] == 0) { FlashText = FString::Printf(TEXT("КУРАЖ! (игрок %d)"), P + 1); FlashFrames = 60; }
		PrevKurazh[P] = F.KurazhFrames;
		if (F.LastMoveStart != PrevMoveStart[P] && F.LastMoveIdx >= 0 && F.LastMoveIdx < Lib(P).Set.Num)
		{
			const int32 Special = Lib(P).Set.Moves[F.LastMoveIdx].Special;
			// замах: свист воздуха в начале приёма
			if (F.State == Fc::St_Attack) PlayFx(Lib(P).Set.Moves[F.LastMoveIdx].Hitstop >= Fc::kHeavyHitstop ? TEXT("whoosh_heavy") : TEXT("whoosh_light"), 0.7f);
			if (Special == Fc::Sp_Dovod) { FlashText = TEXT("ПОСЛЕДНИЙ ДОВОД!"); FlashFrames = 60; }
			if (Special == Fc::Sp_Koronny) { FlashText = TEXT("КОРОННЫЙ!"); FlashFrames = 60; }
		}
		PrevMoveStart[P] = F.LastMoveStart;
		// падение на пол
		const bool bLying = (F.State == Fc::St_Down || F.State == Fc::St_KO);
		const bool bWasLying = (PrevSoundState[P] == Fc::St_Down || PrevSoundState[P] == Fc::St_KO);
		if (bLying && !bWasLying && PrevSoundState[P] >= 0) PlayFx(TEXT("fall"));
		PrevSoundState[P] = F.State;
	}
	if (State.EventCount != SeenEvents)
	{
		SeenEvents = State.EventCount;
		SparkLocation = AFighterActor::ToWorld(State.EventX, State.EventY, State.EventZ);
		SparkResult = State.EventResult;
		SparkFrames = 10;
		PlayHitFeedback(State.EventResult, State.Hitstop >= Fc::kHeavyHitstop);

		if (State.EventResult == Fc::Hr_WallSplat || State.EventResult == Fc::Hr_CrowdBounce || State.EventResult == Fc::Hr_ArenaBreak)
		{
			FlashText = (State.EventResult == Fc::Hr_WallSplat) ? TEXT("ВМАЗКА!")
				: (State.EventResult == Fc::Hr_CrowdBounce ? TEXT("В ТОЛПУ!") : TEXT("СТЕНА ПРОЛОМЛЕНА!"));
			FlashFrames = (State.EventResult == Fc::Hr_ArenaBreak) ? Fc::kArenaBreakFreeze : 45;
		}
		else
		{
			const int32 A = State.EventAttacker;
			FLastUse& Use = LastUse[A];
			Use.MoveIdx = State.F[A].LastMoveIdx;
			Use.Result = State.EventResult;
			Use.HitFrame = State.EventFrame;
			Use.Damage = State.EventDamage;
			Use.Startup = State.EventFrame - State.F[A].LastMoveStart + 1;
			Use.DefenderState = State.F[1 - A].State;
			Use.bPending = true;
			Use.bHasAdvantage = false;

			if (State.EventResult == Fc::Hr_Counter) { FlashText = TEXT("КОНТРА!"); FlashFrames = 45; }
			else if (State.EventResult == Fc::Hr_Parry) { FlashText = TEXT("ПАРИРОВАНО!"); FlashFrames = 45; }
			else if (State.F[1 - A].State == Fc::St_Spin) { FlashText = TEXT("ПОДКРУТ!"); FlashFrames = 45; }
		}
	}

	for (int32 A = 0; A < 2; ++A)
	{
		FLastUse& Use = LastUse[A];
		if (!Use.bPending) continue;
		const Fc::Fighter& Att = State.F[A];
		const Fc::Fighter& Def = State.F[1 - A];
		if (Fc::IsActionable(Att) && Fc::IsActionable(Def) && Att.ActionableSince > Use.HitFrame && Def.ActionableSince > Use.HitFrame)
		{
			Use.Advantage = Def.ActionableSince - Att.ActionableSince;
			Use.bHasAdvantage = true;
			Use.bPending = false;
		}
	}
}

// Костюм бойца меняется на экране выбора; актор перекрашивается только когда выбор изменился.
void AFightGameMode::ApplyCostumes()
{
	for (int32 I = 0; I < 2; ++I)
	{
		if (!Fighters[I]) continue;
		int32* Applied = CostumeApplied[I];
		if (Applied[0] == FighterChoice[I] && Applied[1] == OutfitChoice[I] && Applied[2] == ColorChoice[I]) continue;
		Applied[0] = FighterChoice[I];
		Applied[1] = OutfitChoice[I];
		Applied[2] = ColorChoice[I];
		Fighters[I]->SetCostume(Lib(I).FighterId, Lib(I).Model, OutfitChoice[I], ColorChoice[I]);
	}
}

void AFightGameMode::UpdateActors(float DeltaSeconds, bool bSnapCamera)
{
	for (int32 I = 0; I < 2; ++I)
	{
		if (!Fighters[I]) continue;
		const Fc::Fighter& F = State.F[I];
		const Fc::MoveSet& Set = Lib(I).Set;
		const Fc::MoveDef* Move = (F.State == Fc::St_Attack && F.MoveIdx >= 0 && F.MoveIdx < Set.Num) ? &Set.Moves[F.MoveIdx] : nullptr;
		// боец светлеет на время хитстопа, если ударили его
		const bool bHitFlash = State.Hitstop > 0 && State.EventFrame >= State.Frame - 20 && State.EventAttacker == 1 - I
			&& (State.EventResult == Fc::Hr_Hit || State.EventResult == Fc::Hr_Counter);
		const FFightMoveRow* Row = (Move && Lib(I).Rows.IsValidIndex(F.MoveIdx)) ? &Lib(I).Rows[F.MoveIdx] : nullptr;
		const Fc::Fighter& Other = State.F[1 - I];
		const Fc::MoveSet& OtherSet = Lib(1 - I).Set;
		if (Other.LastMoveIdx >= 0 && Other.LastMoveIdx < OtherSet.Num) Fighters[I]->IncomingLevel = OtherSet.Moves[Other.LastMoveIdx].Level;
		const Fc::Fighter& Victim = (F.State == Fc::St_Thrown) ? F : Other;
		if (Victim.State == Fc::St_Thrown) Fighters[I]->ThrowVariant = Victim.ThrowMoveIdx & 1;
		Fighters[I]->ThrowPhase = (Victim.State == Fc::St_Thrown) ? FMath::Clamp((float)Victim.StateFrame / (float)Fc::kThrowBreakWindow, 0.f, 1.f) : 0.f;
		Fighters[I]->UpdateFromState(F, State.Frame, Move, bHitFlash, Row ? &Row->Clip : nullptr, Row ? Row->ClipHit : 0);
	}

	ApplyCostumes();

	// Какая зона арены сейчас видна — читается из состояния симуляции.
	const bool bZone1 = (ArenaKind == 0 && State.Zone == 0);
	const bool bZone2 = (ArenaKind == 0 && State.Zone == 1);
	for (AActor* Wall : WallActors) { if (Wall) Wall->SetActorHiddenInGame(!bZone1); }
	for (AActor* Wall : WallActors2) { if (Wall) Wall->SetActorHiddenInGame(!bZone2); }
	if (FightCamera) FightCamera->UpdateFromState(State, DeltaSeconds, bSnapCamera);

	// Передний план скрывается (раздел 9 ТЗ): зрители между камерой и бойцами не должны их закрывать.
	const FVector Mid = (AFighterActor::ToWorld(State.F[0].X, State.F[0].Y, 0) + AFighterActor::ToWorld(State.F[1].X, State.F[1].Y, 0)) * 0.5f;
	FVector ToCamera = FightCamera ? (FightCamera->GetActorLocation() - Mid) : FVector::ForwardVector;
	ToCamera.Z = 0.f;
	ToCamera = ToCamera.GetSafeNormal();
	for (AActor* Spectator : CrowdActors)
	{
		if (!Spectator) continue;
		FVector ToSpectator = Spectator->GetActorLocation() - Mid;
		ToSpectator.Z = 0.f;
		const bool bInFront = FVector::DotProduct(ToSpectator.GetSafeNormal(), ToCamera) > 0.15f;
		Spectator->SetActorHiddenInGame(ArenaKind != 2 || bInFront);
	}
}

// ---------------------------------------------------------------------------- отладочная отрисовка

void AFightGameMode::DrawDebug()
{
	const UWorld* World = GetWorld();

	const Fc::ArenaDef& Active = (ArenaKind == 0 && State.Zone == 1) ? Arena2 : Arena;
	const bool bDebugLines = bShowHitboxes; // схема арены и «конечности» — инструмент тренировки
	if (bDebugLines && Active.Radius > 0)
	{
		// открытая арена: граница без стены
		DrawDebugCircle(World, FVector(0, 0, 1), Active.Radius * 0.1f, 96, FColor(90, 90, 90), false, -1.f, 0, 3.f, FVector(1, 0, 0), FVector(0, 1, 0), false);
	}
	if (bDebugLines && Active.CrowdRadius > 0)
	{
		// «Живой круг»: граница толпы; зелёная, когда толпа за кого-то из бойцов
		const bool bFavor = State.Respect[0] >= Fc::kRespectMax || State.Respect[1] >= Fc::kRespectMax;
		DrawDebugCircle(World, FVector(0, 0, 2), Active.CrowdRadius * 0.1f, 96, bFavor ? FColor(80, 220, 90) : FColor(230, 200, 60), false, -1.f, 0, 4.f, FVector(1, 0, 0), FVector(0, 1, 0), false);
	}

	// стены арены из схемы симуляции: линия на высоте бортика и на высоте головы; разрушаемая — жёлтая
	for (int32 W = 0; bDebugLines && W < Active.NumWalls; ++W)
	{
		const Fc::WallDef& Wall = Active.Walls[W];
		for (int32 Z : { 300, 2000 })
		{
			DrawDebugLine(World, AFighterActor::ToWorld(Wall.Ax, Wall.Ay, Z), AFighterActor::ToWorld(Wall.Bx, Wall.By, Z),
				Wall.Breakable ? FColor(240, 200, 30) : FColor(200, 110, 60), false, -1.f, 0, 3.f);
		}
	}

	for (int32 I = 0; I < 2; ++I)
	{
		const Fc::Fighter& F = State.F[I];
		const Fc::MoveSet& Moves = Lib(I).Set;
		const FColor LimbColor = (I == 0) ? FColor(80, 150, 255) : FColor(255, 90, 70);

		if (F.State == Fc::St_Attack && F.MoveIdx >= 0 && F.MoveIdx < Moves.Num)
		{
			const Fc::MoveDef& M = Moves.Moves[F.MoveIdx];
			const int32 LastActive = M.Startup + M.Active - 1;
			for (int32 H = 0; H < M.NumHitboxes; ++H)
			{
				// «Конечность»-заглушка: линия, которая выезжает за стартап и убирается за восстановление.
				Fc::Capsule Full;
				const int32 RefFrame = (M.Hitboxes[H].FromFrame > 0) ? M.Hitboxes[H].FromFrame : M.Startup;
				if (Fc::GetHitbox(F, M, H, RefFrame, Full))
				{
					float T = 1.f;
					if (F.MoveFrame < M.Startup) T = (float)F.MoveFrame / (float)M.Startup;
					else if (F.MoveFrame > LastActive && M.Recovery > 0) T = 1.f - (float)(F.MoveFrame - LastActive) / (float)M.Recovery;
					const FVector A = AFighterActor::ToWorld(Full.A.X, Full.A.Y, Full.A.Z);
					const FVector B = AFighterActor::ToWorld(Full.B.X, Full.B.Y, Full.B.Z);
					// у манекена конечности свои; линия нужна заглушке и как подсказка дальности в тренировке
					const bool bHasBody = Fighters[I] && Fighters[I]->HasMannequin();
					if (!bHasBody || bShowHitboxes) DrawDebugLine(World, A, FMath::Lerp(A, B, FMath::Clamp(T, 0.f, 1.f)), LimbColor, false, -1.f, 0, bHasBody ? 2.f : 7.f);
				}

				// хитбокс: красный на активных кадрах
				Fc::Capsule Hit;
				if (bShowHitboxes && Fc::GetHitbox(F, M, H, F.MoveFrame, Hit))
				{
					DrawCapsule(World, Hit, M.Level == Fc::Lv_Throw ? FColor::Magenta : FColor::Red, 2.5f);
				}
			}
		}

		if (bShowHitboxes)
		{
			// хёртбокс: зелёный; жёлтый — пока боец в ударе (контрхит); серый — неуязвим;
			// голубой — лежит (достаётся только частью приёмов)
			FColor HurtColor = FColor::Green;
			if (F.State == Fc::St_Attack) HurtColor = FColor::Yellow;
			if (F.State == Fc::St_Down) HurtColor = FColor(80, 200, 255);
			if (F.State == Fc::St_KO || F.State == Fc::St_Thrown || F.State == Fc::St_ThrowHold || F.State == Fc::St_GetUp || F.State == Fc::St_Roll) HurtColor = FColor(120, 120, 120);
			DrawCapsule(World, Fc::GetHurtbox(F), HurtColor, 1.f);

			// push-box
			if (F.State != Fc::St_Air && F.State != Fc::St_Down && F.State != Fc::St_KO && F.State != Fc::St_Roll)
			{
				DrawDebugCircle(World, AFighterActor::ToWorld(F.X, F.Y, 20), Fc::kPushRadius * 0.1f, 32, FColor(0, 200, 255), false, -1.f, 0, 1.f, FVector(1, 0, 0), FVector(0, 1, 0), false);
			}
		}
	}

	// искра попадания
	if (SparkFrames > 0 && bShowHitboxes)
	{
		const FColor Color = (SparkResult == Fc::Hr_Block) ? FColor(140, 200, 255) : (SparkResult == Fc::Hr_Counter ? FColor::Red : FColor::Orange);
		DrawDebugSphere(World, SparkLocation, 6.f + 2.f * (10 - SparkFrames), 10, Color, false, -1.f, 0, 2.f);
	}
}

// ---------------------------------------------------------------------------- текст на экране

FString AFightGameMode::DescribePlayer(int32 Player) const
{
	const Fc::Fighter& F = State.F[Player];
	const Fc::Fighter& Other = State.F[1 - Player];
	const FFightMoveLibrary& Moves = Lib(Player);
	FString Out;

	Out += FString::Printf(TEXT("ИГРОК %d — %s      Здоровье: %d / %d      Побед: %d\n"), Player + 1, *Moves.FighterName, F.Health, Fc::kMaxHealth, State.Wins[Player]);
	{
		// Кураж и злость (раздел 6)
		FString Kurazh = F.KurazhFrames > 0 ? FString::Printf(TEXT("АКТИВЕН, %.1f с"), F.KurazhFrames / 60.f) : (F.KurazhUsed ? FString(TEXT("потрачен")) : FString(TEXT("готов [К]")));
		const bool bRage = F.Health > 0 && F.Health * 100 < Fc::kMaxHealth * Fc::kRageHealthPct;
		Out += FString::Printf(TEXT("Кураж: %s"), *Kurazh);
		if (ArenaKind == 2 || State.Respect[Player] > 0)
		{
			Out += FString::Printf(TEXT("      Уважение толпы: %d / %d%s"), State.Respect[Player], Fc::kRespectMax,
				State.Respect[Player] >= Fc::kRespectMax ? TEXT(" — ТОЛПА ЗА ТЕБЯ") : TEXT(""));
		}
		if (bRage) Out += F.RageUsed ? TEXT("      НА ЗЛОСТИ (довод потрачен)") : TEXT("      НА ЗЛОСТИ — «Последний довод» готов");
		Out += TEXT("\n");
	}
	Out += FString::Printf(TEXT("Состояние: %s"), StateName(F.State));
	if (F.State == Fc::St_Attack && F.MoveIdx >= 0 && F.MoveIdx < Moves.Set.Num)
	{
		const Fc::MoveDef& M = Moves.Set.Moves[F.MoveIdx];
		const TCHAR* Phase = (F.MoveFrame < M.Startup) ? TEXT("стартап") : (F.MoveFrame <= M.Startup + M.Active - 1 ? TEXT("АКТИВНЫЙ") : TEXT("восстановление"));
		Out += FString::Printf(TEXT("   кадр приёма: %d / %d (%s)"), F.MoveFrame, Fc::MoveTotalFrames(M), Phase);
	}
	else if (F.Stun > 0)
	{
		Out += FString::Printf(TEXT("   осталось кадров: %d"), F.Stun);
	}
	else if (F.State == Fc::St_Thrown)
	{
		Out += FString::Printf(TEXT("   окно вырыва: %d / %d"), F.StateFrame, Fc::kThrowBreakWindow);
	}
	Out += TEXT("\n");

	if (F.LastMoveIdx >= 0 && Moves.Rows.IsValidIndex(F.LastMoveIdx))
	{
		const FFightMoveRow& Row = Moves.Rows[F.LastMoveIdx];
		const Fc::MoveDef& M = Moves.Set.Moves[F.LastMoveIdx];
		Out += FString::Printf(TEXT("Последний приём: %s %s [%s] %s, урон %d\n"), *Moves.Ids[F.LastMoveIdx], *Row.Name, *Row.Input, *Row.Level, Row.Damage);
		if (M.Level == Fc::Lv_Throw)
		{
			Out += FString::Printf(TEXT("  данные: стартап %d, вырыв кнопкой %d, окно %d кадров\n"), Row.Startup, Row.BreakButton, Fc::kThrowBreakWindow);
		}
		else
		{
			Out += FString::Printf(TEXT("  данные: стартап %d | на блоке %+d | на попадании %s | на контре %s\n"),
				Row.Startup, Row.OnBlock, *EffectOrAdvantage(M.HitEffect, Row.OnHit), *EffectOrAdvantage(M.CHEffect, Row.OnCH));
		}

		const FLastUse& Use = LastUse[Player];
		if (Use.MoveIdx == F.LastMoveIdx && F.LastHitResult != Fc::Hr_None)
		{
			FString Fact = FString::Printf(TEXT("  факт: %s"), ResultName(Use.Result));
			if (Use.Result == Fc::Hr_Parry)
			{
				if (Use.bHasAdvantage) Fact += FString::Printf(TEXT(", преимущество %+d"), Use.Advantage);
			}
			else if (Use.Result == Fc::Hr_Block || Use.Result == Fc::Hr_Hit || Use.Result == Fc::Hr_Counter || Use.Result == Fc::Hr_Armor)
			{
				Fact += FString::Printf(TEXT(", стартап %d, урон %d"), Use.Startup, Use.Damage);
				if (Use.DefenderState == Fc::St_Air) Fact += TEXT(", подброс");
				else if (Use.DefenderState == Fc::St_Spin) Fact += TEXT(", Подкрут");
				else if (Use.DefenderState == Fc::St_Down || Use.DefenderState == Fc::St_KO) Fact += TEXT(", нокдаун / по лежачему");
				else if (Use.DefenderState == Fc::St_WallSplat) Fact += TEXT(", по прибитому к стене");
				else if (Use.bHasAdvantage) Fact += FString::Printf(TEXT(", преимущество %+d"), Use.Advantage);
				else Fact += TEXT(", преимущество …");
			}
			else if (Use.Result == Fc::Hr_Throw)
			{
				Fact += FString::Printf(TEXT(", урон %d"), Use.Damage);
			}
			Out += Fact + TEXT("\n");
		}
		else
		{
			Out += TEXT("  факт: мимо\n");
		}
	}
	else
	{
		Out += TEXT("Последний приём: —\n");
	}

	if (Other.ComboDamage > 0)
	{
		Out += FString::Printf(TEXT("Комбо по сопернику: ударов %d, урон %d"), FMath::Max(Other.ComboHits, 1), Other.ComboDamage);
	}
	return Out;
}

void AFightGameMode::RefreshHudText()
{
	FString First = DescribePlayer(0);
	if (LatencyCount > 0)
	{
		First += FString::Printf(TEXT("\nЗадержка ввода (нажатие → кадр приёма): %.1f мс, средняя %.1f, макс. %.1f (%d нажатий)"),
			LatencyLastMs, LatencySumMs / LatencyCount, LatencyMaxMs, LatencyCount);
	}
	PlayerText[0] = FText::FromString(First);
	PlayerText[1] = FText::FromString(DescribePlayer(1));

	FString Center;
	if (bVersus)
	{
		Center = TEXT(""); // раунд, таймер и счёт показывает сам HUD
	}
	else
	{
		Center = FString::Printf(TEXT("кадр %d"), State.Frame);
	}
	if (State.Hitstop > 0) Center += FString::Printf(TEXT("\nхитстоп %d"), State.Hitstop);
	if (State.Freeze > 0) Center += TEXT("\nпереход во вторую зону арены");
	else if (ArenaKind == 0 && State.Zone == 1) Center += TEXT("\nвторая зона арены");
	if (FlashFrames > 0) Center += TEXT("\n") + FlashText;

	if (State.Phase == Fc::Ph_RoundEnd)
	{
		const bool bTimeUp = State.RoundFrames > 0 && State.Timer <= 0 && State.F[0].Health > 0 && State.F[1].Health > 0;
		Center += bTimeUp ? TEXT("\nВРЕМЯ ВЫШЛО!") : TEXT("\nНОКАУТ!");
		Center += (State.RoundWinner < 0) ? FString(TEXT("\nничья — очко обоим")) : FString::Printf(TEXT("\nраунд за игроком %d"), State.RoundWinner + 1);
	}
	else if (State.Phase == Fc::Ph_MatchOver)
	{
		Center += (State.MatchWinner < 0) ? FString(TEXT("\nМАТЧ: НИЧЬЯ")) : FString::Printf(TEXT("\nМАТЧ ЗА ИГРОКОМ %d — %s"), State.MatchWinner + 1, *Lib(State.MatchWinner).FighterName);
	}

	if (bUdp)
	{
		Center += FString::Printf(TEXT("\nСЕТЬ (UDP, %s): %s"), Link.IsHost() ? TEXT("хозяин") : TEXT("гость"), *Link.GetStatusText());
		if (bUdpStarted && NetPeer[0])
		{
			const Fc::RbStats& St = NetPeer[0]->Stats();
			const float Avg = St.Rollbacks > 0 ? (float)St.RollbackFrames / St.Rollbacks : 0.f;
			Center += FString::Printf(TEXT("\nвы — игрок %d   задержка ввода %d\nоткат сейчас %d   средний %.2f   макс. %d\nожиданий %d   рассинхронов %d"),
				UdpLocal + 1, Link.GetConfig().InputDelay, St.LastRollback, Avg, St.MaxRollback, St.Stalls, St.Desyncs);
		}
	}
	else if (bNet && NetPeer[0] && NetPeer[1])
	{
		const Fc::RbStats& A = NetPeer[0]->Stats();
		const Fc::RbStats& B = NetPeer[1]->Stats();
		const int32 Rollbacks = A.Rollbacks + B.Rollbacks;
		const float Avg = Rollbacks > 0 ? (float)(A.RollbackFrames + B.RollbackFrames) / Rollbacks : 0.f;
		Center += FString::Printf(TEXT("\nСЕТЬ (имитация): %s\nзадержка ввода %d   откат сейчас %d\nсредний %.2f   макс. %d\nожиданий %d   рассинхронов %d"),
			kNetPresets[NetProfile].Name, kNetPresets[NetProfile].InputDelay, A.LastRollback, Avg,
			FMath::Max(A.MaxRollback, B.MaxRollback), A.Stalls + B.Stalls, A.Desyncs + B.Desyncs);
	}

	if (TapeMode == ETape::Recording) Center += FString::Printf(TEXT("\n● ЗАПИСЬ, слот %d: %d / %d кадров"), TapeSlot + 1, Tapes[TapeSlot].Num(), kMaxTapeFrames);
	if (TapeMode == ETape::Playing) Center += FString::Printf(TEXT("\n▶ ПОВТОР, слот %d: %d / %d"), TapeSlot + 1, TapeCursor, Tapes[TapeSlot].Num());

	for (const FString& Error : LoadErrors) Center += TEXT("\nОШИБКА ДАННЫХ: ") + Error;
	CenterText = FText::FromString(Center);

	static const TCHAR* DummyNames[3] = { TEXT("игрок 2"), TEXT("стоит без блока"), TEXT("сидит, блок низа") };
	static const TCHAR* ArenaNames[3] = { TEXT("закрытая, жёлтая стена ломается"), TEXT("открытая"), TEXT("Живой круг") };
	static const TCHAR* AiNames[4] = { TEXT("человек"), TEXT("ИИ лёгкий"), TEXT("ИИ средний"), TEXT("ИИ сложный") };
	static const TCHAR* BreakNames[4] = { TEXT("нет"), TEXT("кнопкой 1"), TEXT("кнопкой 2"), TEXT("1+2") };
	HelpText = FText::FromString(FString::Printf(
		TEXT("Игрок 1: WASD — движение, U I J K — 1 2 3 4, O — Кураж, Y — 1+2, H — 3+4      Игрок 2: геймпад (X Y A B, RB — Кураж)\n")
		TEXT("[1] хитбоксы: %s   [2] сброс   [8] сброс к стене   [3] манекен: %s   [7] вырыв манекена: %s\n")
		TEXT("[4] слот записи: %d (%d кадров)   [5] запись   [6] повтор   [9] режим: %s   [0] бойцы: %s — %s\n")
		TEXT("[-] сеть с откатом: %s   [=] профиль сети: %s\n")
		TEXT("Бой: [Z] раундов: %d   [X] время: %s   [C] арена: %s   [V] соперник: %s"),
		bShowHitboxes ? TEXT("вкл") : TEXT("выкл"), DummyNames[DummyMode], BreakNames[DummyBreakMode],
		TapeSlot + 1, Tapes[TapeSlot].Num(), bVersus ? TEXT("бой") : TEXT("тренировка"),
		*Lib(0).FighterName, *Lib(1).FighterName,
		bNet ? TEXT("ВКЛ") : TEXT("выкл"), kNetPresets[NetProfile].Name,
		RoundsSetting, kTimeOptions[TimeSetting] > 0 ? *FString::Printf(TEXT("%d с"), kTimeOptions[TimeSetting]) : TEXT("без таймера"),
		ArenaNames[ArenaKind], AiNames[OpponentAI]));
}

// ---------------------------------------------------------------------------- демо (-FightDemo)

// Записанный ввод для проверки сборки без человека. Числа кадров — номера кадров демо.
// Часть 1 (центр арены): джеб, двойка, лаунчер и Подкрут, бросок, подсечка и добивание лежачего.
// Часть 2 (у стены): кросс с Вмазкой и джебы по прибитому.
uint32 AFightGameMode::DemoInput(int32 Player) const
{
	if (Player == 1) return 0;
	const int32 F = DemoFrame;
	const uint32 Fwd = Fc::In_Right, DownFwd = Fc::In_Down | Fc::In_Right, DownBack = Fc::In_Down | Fc::In_Left;

	if (F >= 10 && F < 46) return Fwd;                                    // подойти
	if (F >= 60 && F < 62) return Fc::In_1;                               // джеб
	if (F >= 110 && F < 112) return Fc::In_1;                             // двойка: 1 ...
	if (F >= 115 && F < 117) return Fc::In_2;                             // ... 2
	if (F >= 160 && F < 175) return Fwd;
	if (F >= 180 && F < 182) return DownFwd | Fc::In_2;                   // лаунчер d/f+2
	if (F >= 200 && F < 245 && (F % 6) < 2) return Fc::In_4;              // хай-кик по летящему: Подкрут
	if (F >= 245 && F < 300 && (F % 6) < 2) return Fc::In_1;              // джебы после Подкрута
	if (F >= 420 && F < 450) return Fwd;
	if (F >= 460 && F < 462) return Fc::In_1 | Fc::In_3;                  // бросок 1+3
	if (F >= 620 && F < 650) return Fwd;
	if (F >= 660 && F < 662) return DownBack | Fc::In_4;                  // подсечка d/b+4
	if (F >= 690 && F < 740) return ((F % 6) < 2) ? (Fc::In_Down | Fc::In_3) : (uint32)Fc::In_Down; // лоу-кик по лежачему
	// часть 2: у стены (сброс к стене делает TickDemo на кадре 900)
	if (F >= 910 && F < 940) return Fwd;
	if (F >= 950 && F < 952) return Fc::In_2;                             // кросс: Вмазка
	if (F >= 960 && F < 1010 && (F % 6) < 2) return Fc::In_1;             // джебы по прибитому
	// часть 3: движение (сброс в центр делает TickDemo на кадре 1070, манекен блокирует)
	if (F >= 1080 && F < 1116) return Fwd;
	if (F >= 1130 && F < 1132) return Fc::In_1;                           // джеб в блок
	if (F >= 1170 && F < 1172) return Fc::In_Left;                        // бэкдэш b,b
	if (F >= 1176 && F < 1178) return Fc::In_Left;
	if (F >= 1220 && F < 1222) return Fwd;                                // рывок f,f
	if (F >= 1226 && F < 1228) return Fwd;
	if (F >= 1270 && F < 1272) return Fc::In_Up;                          // сайдстеп от камеры
	if (F >= 1310 && F < 1312) return Fc::In_Down;                        // сайдстеп к камере
	if (F >= 1350 && F < 1390) return Fc::In_Down;                        // присед
	return 0;
}

void AFightGameMode::TickDemo()
{
	// Первые секунды движок компилирует шейдеры — снимки делаем по кадрам демо, а само демо стартует с задержкой.
	static const int32 ShotFrames[] = { 69, 215, 254, 475, 715, 968, 990 };
	static int32 NextShot = 0;
	static bool bWallReset = false;

	const double Elapsed = FPlatformTime::Seconds() - DemoStartTime;
	float Delay = 20.f;
	FParse::Value(FCommandLine::Get(), TEXT("FightDemoDelay="), Delay);
	if (Elapsed < Delay)
	{
		DemoFrame = 0;
		ResetMatch();
		// -FightDemoHealth=N: соперник начинает с N здоровья — чтобы посмотреть нокаут
		int32 DemoHealth = 0;
		if (FParse::Value(FCommandLine::Get(), TEXT("FightDemoHealth="), DemoHealth) && DemoHealth > 0) State.F[1].Health = DemoHealth;
		return;
	}

	static bool bCentreReset = false;
	if (DemoFrame >= 1070 && !bCentreReset)
	{
		bCentreReset = true;
		ResetMatch();
	}
	if (DemoFrame >= 900 && !bWallReset)
	{
		bWallReset = true;
		ResetMatch(true);
	}

	if (NextShot < (int32)UE_ARRAY_COUNT(ShotFrames) && DemoFrame >= ShotFrames[NextShot])
	{
		const FString File = FPaths::ProjectSavedDir() / TEXT("Demo") / FString::Printf(TEXT("demo_%04d.png"), ShotFrames[NextShot]);
		FScreenshotRequest::RequestScreenshot(File, true, false);
		UE_LOG(LogFight, Display, TEXT("Демо: снимок %s (кадр симуляции %d, игрок 2: %s, здоровье %d)"), *File, State.Frame, StateName(State.F[1].State), State.F[1].Health);
		++NextShot;
	}
	// -FightDemoFrom=A -FightDemoTo=B: a strip of shots, every second frame, to look at the motion
	int32 StripFrom = 0, StripTo = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("FightDemoFrom="), StripFrom) && FParse::Value(FCommandLine::Get(), TEXT("FightDemoTo="), StripTo))
	{
		if (DemoFrame >= StripFrom && DemoFrame <= StripTo && (DemoFrame % 2) == 0)
		{
			FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("Demo") / FString::Printf(TEXT("strip_%04d.png"), DemoFrame), false, false);
		}
		if (DemoFrame > StripTo + 2) FPlatformMisc::RequestExit(false);
	}
	if (DemoFrame > 1400)
	{
		FPlatformMisc::RequestExit(false);
	}
}
