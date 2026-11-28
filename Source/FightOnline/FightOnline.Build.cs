using UnrealBuildTool;

// FightOnline — сетевой слой поверх отката из FightCore (ТЗ, раздел 14).
// Пока здесь только транспорт: прямое UDP-соединение двух игроков. Лобби и матчмейкинг — позже.
public class FightOnline : ModuleRules
{
	public FightOnline(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[] { "Core", "FightCore" });
		PrivateDependencyModuleNames.AddRange(new string[] { "Sockets", "Networking" });
	}
}
