using UnrealBuildTool;

/**
 * HVPNameEntry: a name-entry actor drawn with HVPText. A keyboard of letters to pinch off their keys
 * (HandGrab, through HVPText's grab bridge) and an entry bar to drop them in. Depends on HVPSystems'
 * own modules and the engine only; ships no assets (the font is HVPText's default, the panel material
 * is set per instance).
 */
public class HVPNameEntry : ModuleRules
{
	public HVPNameEntry(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core", "CoreUObject", "Engine",
			// NameEntryActor.h carries ETextRenderTechnique, and the actor owns a UTextGrabBridge.
			"HVPText",
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// The grab bridge's events and params (FHandGrabbableParams).
			"HVPHandGrab",
			// UTextRenderSettings derives from UDeveloperSettings.
			"DeveloperSettings",
		});
	}
}
