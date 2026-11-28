using UnrealBuildTool;

// FightCore — детерминированная симуляция боя.
// Код симуляции (файлы Fc*.h/.cpp) — чистый стандартный C++ без единого #include из Unreal.
// Зависимость от Core нужна только служебному FightCoreModule.cpp, чтобы UBT собрал это как модуль.
public class FightCore : ModuleRules
{
	public FightCore(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bUseUnity = false;
		PublicDependencyModuleNames.Add("Core");
	}
}
