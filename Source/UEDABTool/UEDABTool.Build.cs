using UnrealBuildTool;

// Runtime module: the actors, the pure geometry and graph code, the settings. A game must build with it,
// so editor modules are added only for editor targets and every use sits behind WITH_EDITOR
// (transactions, actor labels, outliner folders). Tools\build.ps1 -Target UEDABToolHost proves it.
public class UEDABTool : ModuleRules
{
	public UEDABTool(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine", "DeveloperSettings", "AssetRegistry",
			"GeometryCore", "GeometryFramework", "GeometryScriptingCore"
		});

		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
	}
}
