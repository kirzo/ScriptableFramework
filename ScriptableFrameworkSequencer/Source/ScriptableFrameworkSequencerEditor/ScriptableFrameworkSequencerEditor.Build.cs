// Copyright 2026 kirzo

using UnrealBuildTool;

public class ScriptableFrameworkSequencerEditor : ModuleRules
{
	public ScriptableFrameworkSequencerEditor(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

		PrivateDependencyModuleNames.AddRange(
			new string[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"KzLib",
				"MovieScene",
				"MovieSceneTools",
				"ScriptableFramework",
				"ScriptableFrameworkSequencer",
				"Sequencer",
				"SequencerCore",
				"Slate",
				"SlateCore",
				"UnrealEd"
			}
			);
	}
}