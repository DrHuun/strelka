using UnrealBuildTool;

// FightGame — отображение и обвязка движка: ввод, акторы-заглушки, камера, тренировка.
public class FightGame : ModuleRules
{
	public FightGame(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "InputCore", "EnhancedInput", "EngineSettings", "Slate", "SlateCore", "FightCore", "FightOnline"
		});
	}
}
