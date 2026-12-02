using UnrealBuildTool;
public class Fd2Game : ModuleRules
{
    public Fd2Game(ReadOnlyTargetRules Target) : base(Target)
    {
        PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
        CppStandard = CppStandardVersion.Cpp20;
        PublicDependencyModuleNames.AddRange(new string[] {
            "Core", "CoreUObject", "Engine", "InputCore", "Slate", "SlateCore", "UMG",
            "Json", "JsonUtilities", "ImageCore", "ImageWrapper", "RenderCore", "RHI", "AudioExtensions", "Fd2Core"
        });
        if (Target.bBuildEditor)
        {
            PrivateDependencyModuleNames.AddRange(new string[] { "AudioMixer", "NonRealtimeAudioRenderer" });
        }

        // Preserve NonUFS for C stdio fopen paths (Fd2Core SourceHeapFile -> source_chunks)
        // and top-level DOS JSON / raw / archive / startup tables inspected by host scripts.
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/db.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/manifest.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/resource_inventory.json", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/raw/...", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/source_archives/...", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/source_chunks/...", StagedFileType.NonUFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/source_startup/...", StagedFileType.NonUFS);

        // Consolidate 39,072 FFileHelper-accessed DOS image/audio/palette/text files into UFS .pak
        // to eliminate macOS Gatekeeper / XProtect first-launch signature verification stalls.
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/images/...", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/audio/...", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/palettes/...", StagedFileType.UFS);
        RuntimeDependencies.Add("$(ProjectDir)/Content/Dos/text/...", StagedFileType.UFS);
    }
}
