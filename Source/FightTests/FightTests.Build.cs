using UnrealBuildTool;

// FightTests — автотесты ядра: детерминизм и сверка фреймдаты с данными.
public class FightTests : ModuleRules
{
	public FightTests(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine", "FightCore", "FightGame" });
	}
}
