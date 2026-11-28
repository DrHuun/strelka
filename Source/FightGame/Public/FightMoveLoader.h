// CSV -> UDataTable -> Fc::MoveSet. Единственное место, где данные приёмов попадают в симуляцию.
#pragma once

#include "CoreMinimal.h"
#include "FightMoveRow.h"
#include "FcSim.h"

struct FIGHTGAME_API FFightMoveLibrary
{
	Fc::MoveSet Set;
	/** Карточки приёмов; индекс совпадает с индексом в Set.Moves. */
	TArray<FFightMoveRow> Rows;
	TArray<FString> Ids;
	FString FighterId;
	FString FighterName;
	FString Style;
	FString Archetype;
	int32 Difficulty = 1;
	FString Model = TEXT("Male");

	FFightMoveLibrary() { ResetSet(); }

	void ResetSet()
	{
		FMemory::Memzero(Set);
		Set.DamageTakenPct = 100;
		Set.WalkFwd = 30;
		Set.WalkBack = 24;
	}

	int32 FindIndex(const FString& Id) const { return Ids.IndexOfByKey(Id); }

	/** Грузит оба CSV. Ошибки формата складываются в OutErrors; false, если приёмов не получилось. */
	bool LoadFromCsvFiles(const FString& MovesCsvPath, const FString& HitboxesCsvPath, TArray<FString>& OutErrors);

	/** Content/Data/Moves_<Fighter>.csv и Hitboxes_<Fighter>.csv. */
	bool LoadFighter(const FString& FighterFileName, TArray<FString>& OutErrors);
};

/** Все бойцы из Content/Data/Fighters.csv. */
struct FIGHTGAME_API FFightRoster
{
	TArray<FFightMoveLibrary> Fighters;

	bool Load(TArray<FString>& OutErrors);
};
