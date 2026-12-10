using UnrealBuildTool;

public class HVPNameEntryEditor : ModuleRules
{
	public HVPNameEntryEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreUObject",
			"Engine"
		});

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			// The Name Entry actor's details order.
			"HVPNameEntry",
			"PropertyEditor",
			"Slate",
			"SlateCore",
			"UnrealEd",
			// The HVP.NameEntry automation tests reach into HVPText (the render subsystem, the grab bridge).
			"HVPText",
			"HVPHandGrab"
		});
	}
}
