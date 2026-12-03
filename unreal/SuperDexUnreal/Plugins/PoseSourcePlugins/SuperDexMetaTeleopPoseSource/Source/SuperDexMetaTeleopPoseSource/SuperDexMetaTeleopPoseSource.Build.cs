using UnrealBuildTool;

public class SuperDexMetaTeleopPoseSource : ModuleRules
{
    public SuperDexMetaTeleopPoseSource(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = ModuleRules.PCHUsageMode.UseExplicitOrSharedPCHs;

        // mochi is built with AVX2, which changes the layout of its SIMD types (and the structs
        // holding them), so every module that sees mochi headers must build with AVX2 too. The
        // editor's shared PCH is built without AVX2 and can't be reused, so these modules build their own.
        if (Target.Platform == UnrealTargetPlatform.Linux)
        {
            MinCpuArchX64 = MinimumCpuArchitectureX64.AVX2;
            PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
            PrivatePCHHeaderFile = "Private/LinuxPCH.h";
        }

        PublicDependencyModuleNames.AddRange(new string[] {
            "Core",
            "DeveloperSettings",
            "SuperDexPose",
        });

        PrivateDependencyModuleNames.AddRange(new string[] {
            "CoreUObject",
            "Engine",
            "HeadMountedDisplay",
            "Networking",
            "Sockets",
            "SuperDexOpenXRPoseSource",
            "SuperDexPhysics",
        });
    }
}
