using UnrealBuildTool;

/**
 * HVPRecorderEditor: Window > HVP Recorder. Launches background captures (the project as its own off-screen game
 * process, recorded by the HVP Recorder), lists the ones running and recently finished, and opens or deletes them.
 * Editor only; nothing here is serialised into an asset.
 */
public class HVPRecorderEditor : ModuleRules
{
	public HVPRecorderEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"Slate", "SlateCore", "InputCore",
			// The window's entry in the level editor's Window menu.
			"ToolMenus",
			// UHVPRecorderSettings: what a capture is launched with.
			"HVPRecorder", "DeveloperSettings",
			// ISettingsModule: the window's Settings button opens Project Settings > Plugins > HVP Recorder.
			"Settings",
			// IPluginManager: whether the Python plugin is on, for the startup scripts.
			"Projects",
			// Each capture's status file (capture.json), written by the game.
			"Json",
		});
	}
}
