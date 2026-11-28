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

	FFightMoveLibrary() { FMemory::Memzero(Set); }

	int32 FindIndex(const FString& Id) const { return Ids.IndexOfByKey(Id); }

	/** Грузит оба CSV. Ошибки формата складываются в OutErrors; false, если приёмов не получилось. */
	bool LoadFromCsvFiles(const FString& MovesCsvPath, const FString& HitboxesCsvPath, TArray<FString>& OutErrors);

	/** Content/Data/Moves_<Fighter>.csv и Hitboxes_<Fighter>.csv. */
	bool LoadFighter(const FString& FighterFileName, TArray<FString>& OutErrors);
};
