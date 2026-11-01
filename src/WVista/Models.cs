using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace WVista;

public enum MediaKind { Image, Video }
public enum AppTheme { System, Light, Dark }
public enum AccentScheme { Blue, Green, Red, Purple, Grey }
public enum PlaybackMode { SingleFile, InOrder, ListLoop, Shuffle, Random, RepeatOne }

public static class MediaFiles
{
    public static readonly string[] ImageExtensions = [".jpg", ".jpeg", ".jpe", ".heic", ".heif",
        ".png", ".bmp", ".webp", ".avif", ".gif", ".tif", ".tiff", ".jxl", ".hdr", ".exr"];
    public static readonly string[] VideoExtensions = [".mp4", ".m4v", ".mov", ".wmv", ".avi",
        ".mkv", ".webm", ".mpg", ".mpeg", ".ts", ".m2ts", ".mts"];

    public static MediaKind? GetKind(string path)
    {
        string extension = Path.GetExtension(path);
        if (ImageExtensions.Contains(extension, StringComparer.OrdinalIgnoreCase)) return MediaKind.Image;
        if (VideoExtensions.Contains(extension, StringComparer.OrdinalIgnoreCase)) return MediaKind.Video;
        return null;
    }

    public static string Time(double seconds) => double.IsFinite(seconds) && seconds >= 0
        ? TimeSpan.FromSeconds(seconds).ToString(seconds >= 3600 ? @"h\:mm\:ss" : @"m\:ss", CultureInfo.InvariantCulture)
        : "0:00";
}

public sealed record FolderEntry(string Path, string Name, bool IsDirectory, bool IsParent = false)
{
    public string Glyph => IsDirectory ? "\uE8B7" : MediaFiles.GetKind(Path) == MediaKind.Image ? "\uEB9F" : "\uE714";
}

public sealed record FolderView(string Path, MediaKind Kind, IReadOnlyList<FolderEntry> Entries)
{
    public IReadOnlyList<string> Files => Entries.Where(e => !e.IsDirectory).Select(e => e.Path).ToArray();
}

public static class FolderBrowser
{
    public static Task<FolderView> ReadAsync(string path, MediaKind kind, CancellationToken cancellationToken) =>
        Task.Run(() => {
            path = System.IO.Path.GetFullPath(path);
            var directories = new List<FolderEntry>();
            var files = new List<FolderEntry>();
            foreach (var entry in new DirectoryInfo(path).EnumerateFileSystemInfos()) {
                cancellationToken.ThrowIfCancellationRequested();
                bool directory = (entry.Attributes & FileAttributes.Directory) != 0;
                if (directory) directories.Add(new(entry.FullName, entry.Name, true));
                else if (MediaFiles.GetKind(entry.Name) == kind) files.Add(new(entry.FullName, entry.Name, false));
            }
            Comparison<FolderEntry> comparison = (a, b) => NaturalCompare(a.Name, b.Name);
            directories.Sort(comparison);
            files.Sort(comparison);
            var parent = Directory.GetParent(path);
            if (parent is not null) directories.Insert(0, new(parent.FullName, "..", true, true));
            cancellationToken.ThrowIfCancellationRequested();
            return new FolderView(path, kind, directories.Concat(files).ToArray());
        }, cancellationToken);

    [DllImport("shlwapi.dll", CharSet = CharSet.Unicode)]
    private static extern int StrCmpLogicalW(string first, string second);
    internal static int NaturalCompare(string first, string second)
    {
        int comparison = StrCmpLogicalW(first, second);
        return comparison != 0 ? comparison : StringComparer.Ordinal.Compare(first, second);
    }
}

public sealed class NavigationOrder
{
    private readonly Random random;
    private readonly List<string> history = [];
    private readonly List<string> bag = [];
    private int historyIndex = -1;
    private PlaybackMode lastMode;
    private bool shuffleStarted;

    public NavigationOrder(Random? random = null) => this.random = random ?? Random.Shared;

    public void Reset()
    {
        history.Clear();
        bag.Clear();
        historyIndex = -1;
        shuffleStarted = false;
    }

    public void Select(string path)
    {
        if (historyIndex >= 0 && history[historyIndex].Equals(path, StringComparison.OrdinalIgnoreCase)) return;
        if (historyIndex + 1 < history.Count) history.RemoveRange(historyIndex + 1, history.Count - historyIndex - 1);
        history.Add(path);
        historyIndex = history.Count - 1;
        bag.RemoveAll(p => p.Equals(path, StringComparison.OrdinalIgnoreCase));
    }

    public string? Next(IReadOnlyList<string> files, string? current, PlaybackMode mode, bool ended = false)
    {
        if (files.Count == 0 || ended && mode == PlaybackMode.SingleFile) return null;
        if (ended && mode == PlaybackMode.RepeatOne) return current;
        if (lastMode != mode) { bag.Clear(); shuffleStarted = false; lastMode = mode; }
        if (mode is PlaybackMode.Shuffle or PlaybackMode.Random) {
            while (historyIndex + 1 < history.Count) {
                string path = history[++historyIndex];
                if (files.Contains(path, StringComparer.OrdinalIgnoreCase)) return path;
            }
        }
        string next;
        if (mode == PlaybackMode.Shuffle) {
            bag.RemoveAll(p => !files.Contains(p, StringComparer.OrdinalIgnoreCase));
            if (bag.Count == 0) {
                bag.AddRange(files.Where(p => shuffleStarted || !p.Equals(current, StringComparison.OrdinalIgnoreCase)).OrderBy(_ => random.Next()));
                shuffleStarted = true;
                if (bag.Count == 0) bag.Add(files[0]);
                if (bag.Count > 1 && bag[0] == current) (bag[0], bag[1]) = (bag[1], bag[0]);
            }
            next = bag[0];
            bag.RemoveAt(0);
        }
        else if (mode == PlaybackMode.Random) {
            var candidates = files.Where(p => !p.Equals(current, StringComparison.OrdinalIgnoreCase)).ToArray();
            next = candidates.Length == 0 ? files[0] : candidates[random.Next(candidates.Length)];
        }
        else {
            int index = current is null ? -1 : files.ToList().FindIndex(p => p.Equals(current, StringComparison.OrdinalIgnoreCase));
            if (index + 1 >= files.Count && ended && mode is PlaybackMode.InOrder or PlaybackMode.RepeatOne) return null;
            next = files[(index + 1) % files.Count];
        }
        Select(next);
        return next;
    }

    public string? Previous(IReadOnlyList<string> files, string? current, PlaybackMode mode)
    {
        if (files.Count == 0) return null;
        if (mode is PlaybackMode.Shuffle or PlaybackMode.Random) {
            while (historyIndex > 0) {
                string path = history[--historyIndex];
                if (files.Contains(path, StringComparer.OrdinalIgnoreCase)) return path;
            }
            return current ?? files[0];
        }
        int index = current is null ? 0 : files.ToList().FindIndex(p => p.Equals(current, StringComparison.OrdinalIgnoreCase));
        string previous = files[(Math.Max(index, 0) - 1 + files.Count) % files.Count];
        Select(previous);
        return previous;
    }
}

public sealed record ViewerWindowPlacement(double Left, double Top, double Width, double Height, bool Maximized)
{
    public bool IsValid => double.IsFinite(Left) && double.IsFinite(Top) &&
        double.IsFinite(Width) && double.IsFinite(Height) &&
        Math.Abs(Left) <= 1_000_000 && Math.Abs(Top) <= 1_000_000 &&
        Width is >= 900 and <= 32768 && Height is >= 550 and <= 32768;
}

public sealed class ViewerSettings
{
    public string? LastFile { get; set; }
    public string? LastFolder { get; set; }
    public MediaKind Kind { get; set; }
    public double Position { get; set; }
    public bool InfoExpanded { get; set; }
    public bool ActualSize { get; set; }
    public double SidebarWidth { get; set; } = 245;
    public double Volume { get; set; } = 75;
    public bool Muted { get; set; }
    public AppTheme Theme { get; set; }
    public AccentScheme Accent { get; set; }
    public PlaybackMode Mode { get; set; } = PlaybackMode.InOrder;
    public bool HardwareDecoding { get; set; } = true;
    public ViewerWindowPlacement? ImageWindow { get; set; }
    public ViewerWindowPlacement? VideoWindow { get; set; }
    // Folder tabs per media kind; a null folder means the default folder (see FolderTabs.DefaultFolder).
    public string?[] ImageTabs { get; set; } = new string?[FolderTabs.Count];
    public string?[] VideoTabs { get; set; } = new string?[FolderTabs.Count];
    public int ImageTab { get; set; }
    public int VideoTab { get; set; }
    // Most recent first; null only in settings saved before folder tabs existed.
    public List<FolderMemory>? FolderMemory { get; set; }
}

// The file last selected in a folder, and its playback position for videos.
public sealed class FolderMemory
{
    public MediaKind Kind { get; set; }
    public string Folder { get; set; } = "";
    public string File { get; set; } = "";
    public double Position { get; set; }
}

public static class FolderTabs
{
    public const int Count = 3;
    public const int MaxFolderMemory = 200;

    // The user's Pictures / Videos folder, or the profile folder when it does not exist.
    public static string DefaultFolder(MediaKind kind)
    {
        string folder = Environment.GetFolderPath(kind == MediaKind.Image
            ? Environment.SpecialFolder.MyPictures : Environment.SpecialFolder.MyVideos);
        return folder.Length > 0 && Directory.Exists(folder)
            ? folder : Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
    }

    public static string?[] Tabs(ViewerSettings settings, MediaKind kind) =>
        kind == MediaKind.Image ? settings.ImageTabs : settings.VideoTabs;

    public static int Active(ViewerSettings settings, MediaKind kind) =>
        kind == MediaKind.Image ? settings.ImageTab : settings.VideoTab;

    public static void SetActive(ViewerSettings settings, MediaKind kind, int index)
    {
        index = Math.Clamp(index, 0, Count - 1);
        if (kind == MediaKind.Image) settings.ImageTab = index;
        else settings.VideoTab = index;
    }

    // The tab's folder when it still exists, otherwise the default folder.
    public static string Folder(ViewerSettings settings, MediaKind kind, int index)
    {
        string? folder = Tabs(settings, kind)[Math.Clamp(index, 0, Count - 1)];
        return folder is not null && Directory.Exists(folder) ? folder : DefaultFolder(kind);
    }

    // Remembers file as its folder's selection. The oldest entries beyond MaxFolderMemory are dropped, except tab folders.
    public static void Remember(ViewerSettings settings, MediaKind kind, string file, double position = 0)
    {
        string folder = Path.GetDirectoryName(file) ?? "";
        var memory = settings.FolderMemory ??= [];
        memory.RemoveAll(item => item.Kind == kind && item.Folder.Equals(folder, StringComparison.OrdinalIgnoreCase));
        memory.Insert(0, new() { Kind = kind, Folder = folder, File = file,
            Position = double.IsFinite(position) ? Math.Max(0, position) : 0 });
        bool IsTab(FolderMemory item) => Tabs(settings, item.Kind).Any(tab => item.Folder.Equals(tab, StringComparison.OrdinalIgnoreCase));
        for (int i = memory.Count - 1; i >= 0 && memory.Count > MaxFolderMemory; i--)
            if (!IsTab(memory[i])) memory.RemoveAt(i);
    }

    public static FolderMemory? Recall(ViewerSettings settings, MediaKind kind, string folder) =>
        settings.FolderMemory?.FirstOrDefault(item => item.Kind == kind && item.Folder.Equals(folder, StringComparison.OrdinalIgnoreCase));

    // The remembered file; if it was deleted, the file now sorted in its place; otherwise the first file.
    public static string? ResumeTarget(IReadOnlyList<string> files, string? remembered)
    {
        if (files.Count == 0) return null;
        if (remembered is null) return files[0];
        string? exact = files.FirstOrDefault(file => file.Equals(remembered, StringComparison.OrdinalIgnoreCase));
        if (exact is not null) return exact;
        string name = Path.GetFileName(remembered);
        return files.FirstOrDefault(file => FolderBrowser.NaturalCompare(Path.GetFileName(file), name) > 0) ?? files[^1];
    }
}

public sealed class SettingsStore
{
    private readonly string path;
    private readonly string mutexName;
    public SettingsStore(string directory)
    {
        Directory.CreateDirectory(directory);
        path = Path.GetFullPath(Path.Combine(directory, "settings.json"));
        mutexName = @"Local\WVista.Settings." + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(path.ToUpperInvariant())));
    }

    public ViewerSettings Load() => WithLock(Read);

    private ViewerSettings Read()
    {
        if (!File.Exists(path)) return new();
        var settings = JsonSerializer.Deserialize<ViewerSettings>(File.ReadAllText(path))
            ?? throw new InvalidDataException($"Empty settings document: {path}");
        if (!Enum.IsDefined(settings.Theme) || !Enum.IsDefined(settings.Accent) ||
            !Enum.IsDefined(settings.Kind) || !Enum.IsDefined(settings.Mode) ||
            !double.IsFinite(settings.Volume) || !double.IsFinite(settings.Position) ||
            !double.IsFinite(settings.SidebarWidth) ||
            settings.ImageWindow is { IsValid: false } || settings.VideoWindow is { IsValid: false } ||
            settings.ImageTabs is null || settings.ImageTabs.Length > FolderTabs.Count ||
            settings.VideoTabs is null || settings.VideoTabs.Length > FolderTabs.Count ||
            settings.ImageTab is < 0 or >= FolderTabs.Count || settings.VideoTab is < 0 or >= FolderTabs.Count ||
            settings.FolderMemory?.Any(item => item is null || !Enum.IsDefined(item.Kind) || item.Folder is null ||
                item.File is null || !double.IsFinite(item.Position)) == true)
            throw new InvalidDataException($"Invalid viewer settings: {path}");
        settings.Volume = Math.Clamp(settings.Volume, 0, 100);
        settings.Position = Math.Max(0, settings.Position);
        settings.SidebarWidth = Math.Clamp(settings.SidebarWidth, 170, 480);
        if (settings.ImageTabs.Length < FolderTabs.Count) settings.ImageTabs = [.. settings.ImageTabs, .. new string?[FolderTabs.Count - settings.ImageTabs.Length]];
        if (settings.VideoTabs.Length < FolderTabs.Count) settings.VideoTabs = [.. settings.VideoTabs, .. new string?[FolderTabs.Count - settings.VideoTabs.Length]];
        if (settings.FolderMemory is null) {
            // Settings from before folder tabs: the last folder becomes the first tab of its kind.
            settings.FolderMemory = [];
            if (settings.LastFolder is not null) {
                FolderTabs.Tabs(settings, settings.Kind)[0] = settings.LastFolder;
                FolderTabs.SetActive(settings, settings.Kind, 0);
                if (settings.LastFile is not null && settings.LastFolder.Equals(Path.GetDirectoryName(settings.LastFile), StringComparison.OrdinalIgnoreCase))
                    settings.FolderMemory.Add(new() { Kind = settings.Kind, Folder = settings.LastFolder, File = settings.LastFile, Position = settings.Position });
            }
        }
        foreach (var item in settings.FolderMemory) item.Position = Math.Max(0, item.Position);
        if (settings.FolderMemory.Count > FolderTabs.MaxFolderMemory)
            settings.FolderMemory.RemoveRange(FolderTabs.MaxFolderMemory, settings.FolderMemory.Count - FolderTabs.MaxFolderMemory);
        return settings;
    }

    public void Save(ViewerSettings settings, IReadOnlySet<MediaKind>? changedWindows = null) => WithLock(() => {
        if (changedWindows is not null && File.Exists(path)) {
            var latest = Read();
            if (!changedWindows.Contains(MediaKind.Image)) settings.ImageWindow = latest.ImageWindow;
            if (!changedWindows.Contains(MediaKind.Video)) settings.VideoWindow = latest.VideoWindow;
        }
        string temporary = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try {
            File.WriteAllText(temporary, JsonSerializer.Serialize(settings, new JsonSerializerOptions { WriteIndented = true }));
            File.Move(temporary, path, true);
        }
        finally {
            if (File.Exists(temporary)) File.Delete(temporary);
        }
        return true;
    });

    private T WithLock<T>(Func<T> action)
    {
        using var mutex = new Mutex(false, mutexName);
        bool acquired;
        try { acquired = mutex.WaitOne(TimeSpan.FromSeconds(5)); }
        catch (AbandonedMutexException) {
            System.Diagnostics.Trace.TraceWarning("Recovering an abandoned WVista settings lock: {0}", path);
            acquired = true;
        }
        if (!acquired) throw new IOException("Another WVista instance is still saving settings. Try again.");
        try {
            return action();
        }
        finally { mutex.ReleaseMutex(); }
    }
}
