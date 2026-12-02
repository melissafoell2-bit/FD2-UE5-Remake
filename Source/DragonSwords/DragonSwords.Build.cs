using UnrealBuildTool;
public class DragonSwords : ModuleRules {
    public DragonSwords(ReadOnlyTargetRules Target) : base(Target) {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PublicDependencyModuleNames.AddRange(new string[] {"Core","CoreUObject","Engine","ImageCore","AssetRegistry","InputCore","Slate","SlateCore","UMG","Json","JsonUtilities","CinematicCamera","RenderCore","RHI","Fd2Core","Fd2Game","Niagara","LevelSequence","MovieScene","ProceduralMeshComponent"});
        // Batch 216: Official Xiph.org libOpus static library (same upstream open-source codec as foobar2000) for 48 kHz BGM
        AddEngineThirdPartyPrivateStaticDependencies(Target, "libOpus");
        if (Target.bBuildEditor) PrivateDependencyModuleNames.AddRange(new string[] {"UnrealEd","TextureFormat","TextureCompressor"});
        if (Target.Platform == UnrealTargetPlatform.Mac)
        {
            PrivateDependencyModuleNames.AddRange(new string[] {"Renderer","MetalRHI","ApplicationCore"});
            PublicIncludePathModuleNames.Add("MetalCPP");
            AddEngineThirdPartyPrivateStaticDependencies(Target, "MetalCPP");
            PublicFrameworks.AddRange(new string[] {"Metal","QuartzCore","AppKit"});
            PublicWeakFrameworks.Add("MetalFX");
        }
        PublicDependencyModuleNames.AddRange(new string[] {"AudioExtensions","AudioMixer"});

        // JSON data & UI manifests remain NonUFS for external verification scripts;
        // bulk UI .cmip/.png/.zlib and lossless .flac BGM pack into compressed UFS .pak.
        RuntimeDependencies.Add("$(ProjectDir)/Content/Prologue/Data/...", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/Data/...", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/BattleNumbers/manifest.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/DialoguePortraits/manifest.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/InfoPortraits/manifest.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/Theme/manifest.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/Town/manifest.json", StagedFileType.NonUFS);

        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/BattleNumbers/glyphs.zlib", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/DialoguePortraits/*.cmip", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/InfoPortraits/*.cmip", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/SystemPortrait/...", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/Theme/*.cmip", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/Theme/*.png", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/Town/*.cmip", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/UI/cmd/...", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Remake/Audio/...", StagedFileType.UFS);
    }
}
