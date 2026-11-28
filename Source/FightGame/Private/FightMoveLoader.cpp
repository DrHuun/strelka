#include "FightMoveLoader.h"
#include "Engine/DataTable.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "UObject/Package.h"

namespace
{
	UDataTable* MakeTableFromCsv(const FString& Path, UScriptStruct* RowStruct, TArray<FString>& OutErrors)
	{
		FString Csv;
		if (!FFileHelper::LoadFileToString(Csv, *Path))
		{
			OutErrors.Add(FString::Printf(TEXT("Не удалось прочитать %s"), *Path));
			return nullptr;
		}
		UDataTable* Table = NewObject<UDataTable>(GetTransientPackage());
		Table->RowStruct = RowStruct;
		for (const FString& Problem : Table->CreateTableFromCSVString(Csv))
		{
			OutErrors.Add(FString::Printf(TEXT("%s: %s"), *FPaths::GetCleanFilename(Path), *Problem));
		}
		return Table;
	}

	bool ParseLevel(const FString& S, int32& Out)
	{
		if (S.Equals(TEXT("high"), ESearchCase::IgnoreCase)) { Out = Fc::Lv_High; return true; }
		if (S.Equals(TEXT("mid"), ESearchCase::IgnoreCase)) { Out = Fc::Lv_Mid; return true; }
		if (S.Equals(TEXT("low"), ESearchCase::IgnoreCase)) { Out = Fc::Lv_Low; return true; }
		if (S.Equals(TEXT("throw"), ESearchCase::IgnoreCase)) { Out = Fc::Lv_Throw; return true; }
		return false;
	}

	bool ParseEffect(const FString& S, int32& Out)
	{
		if (S.IsEmpty() || S.Equals(TEXT("stun"), ESearchCase::IgnoreCase)) { Out = Fc::Fx_Stun; return true; }
		if (S.Equals(TEXT("launch"), ESearchCase::IgnoreCase)) { Out = Fc::Fx_Launch; return true; }
		if (S.Equals(TEXT("knockdown"), ESearchCase::IgnoreCase)) { Out = Fc::Fx_Knockdown; return true; }
		return false;
	}

	bool ParseSpecial(const FString& S, int32& Out)
	{
		if (S.IsEmpty()) { Out = Fc::Sp_None; return true; }
		if (S.Equals(TEXT("starter"), ESearchCase::IgnoreCase)) { Out = Fc::Sp_KurazhStarter; return true; }
		if (S.Equals(TEXT("koronny"), ESearchCase::IgnoreCase)) { Out = Fc::Sp_Koronny; return true; }
		if (S.Equals(TEXT("dovod"), ESearchCase::IgnoreCase)) { Out = Fc::Sp_Dovod; return true; }
		if (S.Equals(TEXT("kurazh"), ESearchCase::IgnoreCase)) { Out = Fc::Sp_NeedsKurazh; return true; }
		return false;
	}

	// "d/f+2" -> направление d/f, кнопка 2. "1,2" -> последний шаг связки: кнопка 2.
	bool ParseInput(const FString& Input, int32& OutButtons, int32& OutDir, int32& OutStance)
	{
		OutButtons = 0;
		OutDir = Fc::Dir_N;
		OutStance = Fc::Sn_Stand;

		FString Step = Input;
		int32 Comma;
		if (Input.FindLastChar(TEXT(','), Comma)) Step = Input.Mid(Comma + 1);
		Step = Step.TrimStartAndEnd();

		TArray<FString> Tokens;
		Step.ParseIntoArray(Tokens, TEXT("+"));
		for (FString Token : Tokens)
		{
			Token = Token.TrimStartAndEnd().ToLower();
			if (Token == TEXT("1")) OutButtons |= Fc::In_1;
			else if (Token == TEXT("2")) OutButtons |= Fc::In_2;
			else if (Token == TEXT("3")) OutButtons |= Fc::In_3;
			else if (Token == TEXT("4")) OutButtons |= Fc::In_4;
			else if (Token == TEXT("k")) OutButtons |= Fc::In_K;
			else if (Token == TEXT("f")) OutDir = Fc::Dir_F;
			else if (Token == TEXT("b")) OutDir = Fc::Dir_B;
			else if (Token == TEXT("d")) OutDir = Fc::Dir_D;
			else if (Token == TEXT("u")) OutDir = Fc::Dir_U;
			else if (Token == TEXT("d/f")) OutDir = Fc::Dir_DF;
			else if (Token == TEXT("d/b")) OutDir = Fc::Dir_DB;
			else if (Token == TEXT("u/f")) OutDir = Fc::Dir_UF;
			else if (Token == TEXT("u/b")) OutDir = Fc::Dir_UB;
			else if (Token == TEXT("ws")) OutStance = Fc::Sn_WhileStanding;
			else if (Token == TEXT("fc")) OutStance = Fc::Sn_FullCrouch;
			else if (Token == TEXT("gnd")) OutStance = Fc::Sn_Grounded;
			else return false;
		}
		return OutButtons != 0;
	}
}

bool FFightMoveLibrary::LoadFighter(const FString& FighterFileName, TArray<FString>& OutErrors)
{
	const FString Dir = FPaths::ProjectContentDir() / TEXT("Data");
	return LoadFromCsvFiles(
		Dir / FString::Printf(TEXT("Moves_%s.csv"), *FighterFileName),
		Dir / FString::Printf(TEXT("Hitboxes_%s.csv"), *FighterFileName),
		OutErrors);
}

bool FFightMoveLibrary::LoadFromCsvFiles(const FString& MovesCsvPath, const FString& HitboxesCsvPath, TArray<FString>& OutErrors)
{
	const int32 KeepDamage = Set.DamageTakenPct, KeepFwd = Set.WalkFwd, KeepBack = Set.WalkBack;
	FMemory::Memzero(Set);
	Set.DamageTakenPct = KeepDamage;
	Set.WalkFwd = KeepFwd;
	Set.WalkBack = KeepBack;
	Rows.Reset();
	Ids.Reset();

	UDataTable* MoveTable = MakeTableFromCsv(MovesCsvPath, FFightMoveRow::StaticStruct(), OutErrors);
	UDataTable* BoxTable = MakeTableFromCsv(HitboxesCsvPath, FFightHitboxRow::StaticStruct(), OutErrors);
	if (!MoveTable || !BoxTable) return false;

	// --- приёмы (порядок строк CSV сохраняется) ---
	for (const TPair<FName, uint8*>& Pair : MoveTable->GetRowMap())
	{
		if (Rows.Num() >= Fc::kMaxMoves)
		{
			OutErrors.Add(FString::Printf(TEXT("Приёмов больше %d — лишние пропущены"), Fc::kMaxMoves));
			break;
		}
		Ids.Add(Pair.Key.ToString());
		Rows.Add(*reinterpret_cast<const FFightMoveRow*>(Pair.Value));
	}

	for (int32 I = 0; I < Rows.Num(); ++I)
	{
		const FFightMoveRow& Row = Rows[I];
		const FString& Id = Ids[I];
		Fc::MoveDef& M = Set.Moves[I];

		FCStringAnsi::Strncpy(M.Id, TCHAR_TO_ANSI(*Id), UE_ARRAY_COUNT(M.Id));

		if (!ParseInput(Row.Input, M.Buttons, M.Dir, M.Stance)) OutErrors.Add(FString::Printf(TEXT("%s: непонятный ввод '%s'"), *Id, *Row.Input));
		if (!ParseLevel(Row.Level, M.Level)) OutErrors.Add(FString::Printf(TEXT("%s: непонятный уровень '%s'"), *Id, *Row.Level));
		if (!ParseEffect(Row.HitEffect, M.HitEffect)) OutErrors.Add(FString::Printf(TEXT("%s: непонятный эффект '%s'"), *Id, *Row.HitEffect));
		if (!ParseEffect(Row.CHEffect, M.CHEffect)) OutErrors.Add(FString::Printf(TEXT("%s: непонятный эффект '%s'"), *Id, *Row.CHEffect));

		M.Parent = -1;
		if (!Row.Parent.IsEmpty())
		{
			M.Parent = FindIndex(Row.Parent);
			if (M.Parent < 0) OutErrors.Add(FString::Printf(TEXT("%s: нет родительского приёма '%s'"), *Id, *Row.Parent));
		}

		M.Damage = Row.Damage;
		M.Startup = Row.Startup;
		M.Active = Row.Active;
		M.Recovery = Row.Recovery;
		if (M.Startup < 1 || M.Active < 1 || M.Recovery < 0) OutErrors.Add(FString::Printf(TEXT("%s: неверные кадры"), *Id));

		// Преимущество из карточки -> оглушение в кадрах.
		M.BlockStun = Fc::StunFromAdvantage(M, Row.OnBlock);
		M.HitStun = Fc::StunFromAdvantage(M, Row.OnHit);
		M.CHStun = Fc::StunFromAdvantage(M, Row.OnCH);
		if (M.Level != Fc::Lv_Throw && (M.BlockStun < 1 || (M.HitEffect == Fc::Fx_Stun && M.HitStun < 1) || (M.CHEffect == Fc::Fx_Stun && M.CHStun < 1)))
		{
			OutErrors.Add(FString::Printf(TEXT("%s: преимущество не достижимо при таком восстановлении"), *Id));
		}

		M.Hitstop = Row.Hitstop;
		M.Advance = Row.Advance;
		M.PushBlock = Row.PushBlock;
		M.PushHit = Row.PushHit;
		M.LaunchVel = Row.LaunchVel;
		M.Homing = Row.Homing;
		M.LowStance = Row.LowStance;
		M.BreakButton = (Row.BreakButton == 1) ? Fc::In_1 : (Row.BreakButton == 2 ? Fc::In_2 : (Row.BreakButton == 12 ? (Fc::In_1 | Fc::In_2) : 0));
		M.WallSplat = Row.WallSplat;
		M.Spin = Row.Spin;
		M.HitsGround = Row.HitsGround;
		M.Armor = Row.Armor;
		M.GrabsCrouch = Row.GrabsCrouch;
		if (!ParseSpecial(Row.Special, M.Special)) OutErrors.Add(FString::Printf(TEXT("%s: непонятная роль '%s'"), *Id, *Row.Special));
		if (M.Special == Fc::Sp_NeedsKurazh && M.Parent < 0) OutErrors.Add(FString::Printf(TEXT("%s: роль kurazh бывает только у продолжений"), *Id));
		M.CancelFrom = Row.CancelFrom;
		M.CancelTo = Row.CancelTo;
		if (M.Level == Fc::Lv_Throw && M.BreakButton == 0) OutErrors.Add(FString::Printf(TEXT("%s: у броска нет кнопки вырыва"), *Id));
	}
	Set.Num = Rows.Num();

	// --- хитбоксы ---
	for (const TPair<FName, uint8*>& Pair : BoxTable->GetRowMap())
	{
		const FFightHitboxRow& Box = *reinterpret_cast<const FFightHitboxRow*>(Pair.Value);
		const int32 MoveIdx = FindIndex(Box.MoveId);
		if (MoveIdx < 0)
		{
			OutErrors.Add(FString::Printf(TEXT("Хитбокс %s: нет приёма '%s'"), *Pair.Key.ToString(), *Box.MoveId));
			continue;
		}
		Fc::MoveDef& M = Set.Moves[MoveIdx];
		if (M.NumHitboxes >= Fc::kMaxHitboxes)
		{
			OutErrors.Add(FString::Printf(TEXT("%s: хитбоксов больше %d"), *Box.MoveId, Fc::kMaxHitboxes));
			continue;
		}
		Fc::HitboxDef& H = M.Hitboxes[M.NumHitboxes++];
		H.FromFrame = Box.FromFrame;
		H.ToFrame = Box.ToFrame;
		H.A = Fc::Vec3{ Box.AX, Box.AY, Box.AZ };
		H.B = Fc::Vec3{ Box.BX, Box.BY, Box.BZ };
		H.Radius = Box.Radius;
	}

	for (int32 I = 0; I < Set.Num; ++I)
	{
		if (Set.Moves[I].NumHitboxes == 0) OutErrors.Add(FString::Printf(TEXT("%s: нет ни одного хитбокса"), *Ids[I]));
	}

	return Set.Num > 0;
}

bool FFightRoster::Load(TArray<FString>& OutErrors)
{
	Fighters.Reset();
	const FString Path = FPaths::ProjectContentDir() / TEXT("Data") / TEXT("Fighters.csv");
	UDataTable* Table = MakeTableFromCsv(Path, FFightFighterRow::StaticStruct(), OutErrors);
	if (!Table) return false;

	for (const TPair<FName, uint8*>& Pair : Table->GetRowMap())
	{
		const FFightFighterRow& Row = *reinterpret_cast<const FFightFighterRow*>(Pair.Value);
		FFightMoveLibrary& Lib = Fighters.AddDefaulted_GetRef();
		Lib.FighterId = Pair.Key.ToString();
		Lib.FighterName = Row.Name;
		Lib.Style = Row.Style;
		Lib.Archetype = Row.Archetype;
		Lib.Difficulty = Row.Difficulty;
		if (!Row.Model.IsEmpty()) Lib.Model = Row.Model;
		Lib.Set.DamageTakenPct = Row.DamageTakenPct;
		Lib.Set.WalkFwd = Row.WalkFwd;
		Lib.Set.WalkBack = Row.WalkBack;
		if (!Lib.LoadFighter(Row.File, OutErrors))
		{
			OutErrors.Add(FString::Printf(TEXT("Боец %s: приёмы не загрузились"), *Lib.FighterId));
			Fighters.Pop();
		}
	}
	return Fighters.Num() > 0;
}
