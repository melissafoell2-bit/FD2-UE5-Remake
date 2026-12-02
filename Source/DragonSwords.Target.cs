using UnrealBuildTool;
public class DragonSwordsTarget : TargetRules {
    public DragonSwordsTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Game; DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.AddRange(new string[] {"DragonSwords","Fd2Core","Fd2Game"});
        // Installed UE 5.8 shares UnrealGame's precompiled build environment in Shipping/Test
        // (bUseLoggingInShipping=false and bUseChecksInShipping=false are already UE Shipping defaults;
        // LTCG/ThinLTO require a Source Engine with TargetBuildEnvironment.Unique).
    }
}
