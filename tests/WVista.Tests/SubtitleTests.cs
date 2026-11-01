using System.IO;
using WVista;

internal static partial class Program
{
    private static async Task TestSubtitlesAsync(MpvPlayer engine)
    {
        string video = Path.Combine(root, "subtitles space \u97f3.mp4");
        File.Copy(videos[0], video);
        string srt = Path.ChangeExtension(video, ".srt");
        File.WriteAllText(srt, "1\n00:00:00,000 --> 00:00:02,800\nWVista SRT subtitle\n");
        engine.Open(video, true, 0.5);
        await WaitAsync(() => engine.State.Loaded && engine.Property("current-tracks/sub/external") == "yes",
            "Matching SRT sidecar loads automatically for a Unicode video path");
        await WaitAsync(() => engine.Property("sub-text")?.Contains("WVista SRT subtitle") == true,
            "SRT cue is decoded at the current playback position");
        engine.Command("set", "sub-visibility", "no");
        await WaitAsync(() => engine.Property("sub-visibility") == "no", "Subtitles can be hidden");
        string ass = Path.Combine(root, "different name \u97f3.ass");
        File.WriteAllText(ass, """
            [Script Info]
            ScriptType: v4.00+
            PlayResX: 192
            PlayResY: 108
            [V4+ Styles]
            Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding
            Style: Default,Arial,16,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,1,0,2,5,5,5,1
            [Events]
            Format: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text
            Dialogue: 0,0:00:00.00,0:00:02.80,Default,,0,0,0,,{\b1}WVista ASS subtitle
            """);
        engine.Command("sub-add", ass, "select");
        engine.Command("set", "sub-visibility", "yes");
        await WaitAsync(() => engine.Property("sub-text")?.Contains("WVista ASS subtitle") == true,
            "Manually selected ASS subtitle decodes styled cues");
        var externalTracks = engine.ReadSubtitleTracks();
        Check(externalTracks.Count == 2 && externalTracks.All(t => t.External) &&
            externalTracks.Count(t => t.Selected) == 1 && externalTracks.All(t => t.Id > 0),
            "Track enumeration exposes both external subtitles and their selected state");
        Check(engine.Property("sub-visibility") == "yes", "Subtitle display can be restored");
        File.Delete(srt);
        File.Copy(ass, Path.ChangeExtension(video, ".ass"));
        engine.Open(video, true, 0.5);
        await WaitAsync(() => engine.State.Loaded &&
            engine.Property("current-tracks/sub/external") == "yes" &&
            engine.Property("sub-text")?.Contains("WVista ASS subtitle") == true,
            "Matching ASS sidecar is automatically selected and decoded");
        engine.Open(videos[0], true, 0.5);
        await WaitAsync(() => engine.State.Loaded && engine.Property("sid") == "no",
            "External subtitle selection does not leak to the next video");
        File.WriteAllText(srt, "1\n00:00:00,000 --> 00:00:02,800\nEmbedded English subtitle\n");
        string embedded = Path.Combine(root, "embedded subtitles.mkv");
        await Task.Run(() => RunFfmpeg(["-i", videos[0], "-i", srt, "-i", ass,
            "-map", "0:v", "-map", "1:0", "-map", "2:0", "-c", "copy",
            "-metadata:s:s:0", "language=eng", "-metadata:s:s:0", "title=English",
            "-metadata:s:s:1", "language=jpn", "-metadata:s:s:1", "title=Japanese", embedded]));
        engine.Open(embedded, true, 0.5);
        await WaitAsync(() => engine.State.Loaded && engine.State.Path == embedded &&
            engine.ReadSubtitleTracks().Count == 2, "Embedded subtitles appear in the available track list");
        var embeddedTracks = engine.ReadSubtitleTracks();
        Check(embeddedTracks.All(t => !t.External) &&
            embeddedTracks.Any(t => t.Language == "eng" && t.Title == "English") &&
            embeddedTracks.Any(t => t.Language == "jpn" && t.Title == "Japanese"),
            "Embedded subtitle choices preserve language and title metadata");
    }
}
