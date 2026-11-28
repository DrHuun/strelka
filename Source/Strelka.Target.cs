using UnrealBuildTool;

public class StrelkaTarget : TargetRules
{
	public StrelkaTarget(TargetInfo Target) : base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.V7;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_8;
		ExtraModuleNames.AddRange(new string[] { "FightCore", "FightOnline", "FightGame" });
	}
}
