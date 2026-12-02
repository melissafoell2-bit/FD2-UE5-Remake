using UnrealBuildTool;
public class DragonSwordsEditorTarget : TargetRules {
    public DragonSwordsEditorTarget(TargetInfo Target) : base(Target) {
        Type = TargetType.Editor; DefaultBuildSettings = BuildSettingsVersion.Latest;
        IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
        ExtraModuleNames.AddRange(new string[] {"DragonSwords","Fd2Core","Fd2Game"});
    }
}
