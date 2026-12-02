using UnrealBuildTool;

// Editor module: the DAB Builder mode (palette, tools, panel, gizmo), icons, details customisations, bake
// (M5), and the automation tests. Everything that needs UnrealEd lives here.
public class UEDABToolEditor : ModuleRules
{
	public UEDABToolEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"UEDABTool",
			"GeometryCore", "GeometryFramework", "GeometryScriptingCore", "ModelingComponentsEditorOnly",
			"UnrealEd", "Settings", "PropertyEditor", "Slate", "SlateCore", "InputCore",
			"EditorFramework", "LevelEditor", "ToolMenus", "Projects",
			"InteractiveToolsFramework", "EditorInteractiveToolsFramework", "AssetRegistry",
			"UMG", "RenderCore"
		});
	}
}
