using UnrealBuildTool;

/**
 * HVPShapedVolume: Shaped Volumes, editable zones (box, curved box, sphere) that actors lay things out
 * in. Pure data and layout: a shape, its segments, and queries for points in it (single, random,
 * scattered evenly). Whatever an actor spawns there stays the actor's.
 */
public class HVPShapedVolume : ModuleRules
{
	public HVPShapedVolume(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;

		PublicDependencyModuleNames.AddRange(new string[] { "Core", "CoreUObject", "Engine" });

		// The outline's scene proxy.
		PrivateDependencyModuleNames.AddRange(new string[] { "RenderCore" });
	}
}
