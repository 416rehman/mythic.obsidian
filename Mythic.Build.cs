// Copyright Epic Games, Inc. All Rights Reserved.

using UnrealBuildTool;

public class Mythic : ModuleRules
{
	public Mythic(ReadOnlyTargetRules Target) : base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// Development games and servers call the same combat probes as the editor.
		bForceIncludeTestsFolder = Target.WithAutomationTests;

		// Will use the Mythic folder as the root for includes
		PublicIncludePaths.AddRange(
			new string[]
			{
				"Mythic",
			}
		);

		PrivateIncludePaths.AddRange(
			new string[]
			{
			}
		);

		PublicDependencyModuleNames.AddRange(new string[]
		{
			"Core",
			"CoreOnline",
			"CoreUObject",
			"ApplicationCore",
			"Engine",
			"PhysicsCore",
			"GameplayTags",
			"GameplayTasks",
			"GameplayAbilities",
			"GameplayCameras",
			"AIModule",
			"AnimGraphRuntime",
			"ModularGameplay",
			"ModularGameplayActors",
			"DataRegistry",
			"PCG",
			"GameFeatures",
			"SignificanceManager",
			"Hotfix",
			"Niagara",
			"AsyncMixin",
			"ControlFlows",
			"PropertyPath",
			// EOS
			"OnlineSubsystem",
			"OnlineSubsystemUtils",
			"OnlineSubsystemEOS",
			"NavigationSystem",
			"DataConfigCore",
			"Json",
			"JsonUtilities",
			// MASS ECS — Living World population layer
			"MassCore",   // UE 5.8: FMassElement/FMassFragment/FMassTag base reflection types split into MassCore
			"MassEntity",
			"MassSpawner",
			"MassSimulation",
			"MassSignals",
			"MassCommon",
			"MassLOD",
			"MassReplication",
			"MassRepresentation"
		});
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		PrivateDependencyModuleNames.AddRange(new[]
		{
			"CinematicCamera",
			"MassAbilities", "MassAbilityNet", "MassAbilityRules", "MassActors", "MassMovement", "MassNavigation",
			"MassNavMeshNavigation", "MassNetwork", "NavCorridor", "ZoneGraph"
		});

		// NVIDIA DLSS is an optional, separately-licensed plugin. Depend on it only when it is actually
		// present, so the game still builds for anyone who has not installed it, and gate the code on the
		// define rather than assuming the headers exist.
		bool bHasDLSS = Target.Type != TargetType.Server && System.IO.Directory.Exists(
			System.IO.Path.Combine(ModuleDirectory, "..", "..", "Plugins", "DLSS"));
		PublicDefinitions.Add("MYTHIC_WITH_DLSS=" + (bHasDLSS ? "1" : "0"));
		if (bHasDLSS)
		{
			PrivateDependencyModuleNames.AddRange(new string[] { "DLSSBlueprint", "StreamlineDLSSGBlueprint" });
		}
		if (Target.Type != TargetType.Server)
		{
			PrivateDependencyModuleNames.Add("DynamicWind");
			// UE 5.9's public wind subsystem header includes its module's internal log header.
			PrivateIncludePaths.Add(System.IO.Path.Combine(GetModuleDirectory("DynamicWind"), "Internal"));
		}

		PrivateDependencyModuleNames.AddRange(new string[]
		{
			"InputCore",
			"GameplayStateTreeModule",
			"Landscape",
			"Slate",
			"SlateCore",
			"RenderCore",
			"DeveloperSettings",
			"EnhancedInput",
			"NetCore",
			"RHI",
			"Projects",
			"AssetRegistry",
			"Gauntlet",
			"UMG",
			"CommonUI",
			"CommonInput",
			"GameSettings",
			"CommonGame",
			"CommonUser",
			"GameSubtitles",
			"GameplayMessageRuntime",
			"AudioMixer",
			"NetworkReplayStreaming",
			"UIExtension",
			"ClientPilot",
			"AudioModulation",
			"EngineSettings",
			"DTLSHandlerComponent",
			"CommonLoadingScreen",
			"ModelViewViewModel",
			// INotifyFieldValueChanged, which UMVVMView::SetViewModelByClass takes. ModelViewViewModel alone links
			// the view but not the interface's UClass.
			"FieldNotification",
		});

		DynamicallyLoadedModuleNames.AddRange(
			new string[]
			{
			}
		);

		// Generate compile errors if using DrawDebug functions in test/shipping builds.
		PublicDefinitions.Add("SHIPPING_DRAW_DEBUG_ERROR=1");

		SetupGameplayDebuggerSupport(Target);
		SetupIrisSupport(Target, true);
	}
}
