using System.Globalization;
using System.Runtime.InteropServices;
using System.Windows.Interop;

namespace WVista;

public sealed record VideoState(string? Path = null, bool Loaded = false, bool Paused = false,
    bool Ended = false, double Position = 0, double Duration = 0, string Description = "",
    string Color = "", string Decoder = "", string Audio = "", double Frames = 0);

public sealed record SubtitleTrack(long Id, string Title, string Language, bool External, bool Selected);

internal static class MpvNative
{
    private const string Library = "libmpv-2.dll";
    static MpvNative()
    {
        NativeLibrary.SetDllImportResolver(typeof(MpvNative).Assembly, (name, assembly, searchPath) =>
            name == Library ? NativeLibrary.Load(System.IO.Path.Combine(AppContext.BaseDirectory, Library),
                assembly, DllImportSearchPath.UseDllDirectoryForDependencies | DllImportSearchPath.System32) : IntPtr.Zero);
    }

    [StructLayout(LayoutKind.Sequential)]
    internal struct Event { public int Id; public int Error; public ulong Userdata; public IntPtr Data; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct Property { public IntPtr Name; public int Format; public IntPtr Data; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct EndFile { public int Reason; public int Error; public long Entry; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct ClientMessage { public int Count; public IntPtr Arguments; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct LogMessage { public IntPtr Prefix; public IntPtr Level; public IntPtr Text; public int NumericLevel; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct Node { public long Data; public int Format; }
    [StructLayout(LayoutKind.Sequential)]
    internal struct NodeList { public int Count; public IntPtr Values; public IntPtr Keys; }

    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr mpv_create();
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int mpv_initialize(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern void mpv_terminate_destroy(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern void mpv_wakeup(IntPtr handle);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern void mpv_free(IntPtr memory);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr mpv_error_string(int error);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr mpv_wait_event(IntPtr handle, double timeout);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int mpv_set_option_string(
        IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [MarshalAs(UnmanagedType.LPUTF8Str)] string value);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int mpv_command_async(IntPtr handle, ulong id, IntPtr arguments);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern IntPtr mpv_get_property_string(
        IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string name);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int mpv_get_property(
        IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, int format, ref Node value);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern void mpv_free_node_contents(ref Node node);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int mpv_observe_property(
        IntPtr handle, ulong id, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, int format);
    [DllImport(Library, CallingConvention = CallingConvention.Cdecl)] internal static extern int mpv_request_log_messages(
        IntPtr handle, [MarshalAs(UnmanagedType.LPUTF8Str)] string level);
}

public sealed class MpvPlayer : IAsyncDisposable
{
    private readonly IntPtr handle;
    private readonly object stateLock = new();
    private readonly CancellationTokenSource stopping = new();
    private readonly Queue<string> logs = new();
    private readonly Task eventLoop;
    private VideoState state = new();
    private ulong generation;
    private bool disposed;
    private long currentEntry = -1;
    public event Action<string>? Error;
    public event Action<string>? Input;
    public VideoState State { get { lock (stateLock) return state; } }
    public string Diagnostics { get { lock (stateLock) return string.Join(Environment.NewLine, logs); } }

    public MpvPlayer(IntPtr window, bool hardwareDecoding = true, bool headless = false)
    {
        handle = MpvNative.mpv_create();
        if (handle == IntPtr.Zero) throw new InvalidOperationException("libmpv could not create a playback context.");
        try {
            Option("config", "no");
            Option("load-scripts", "no");
            Option("ytdl", "no");
            Option("terminal", "no");
            Option("osc", "no");
            Option("input-default-bindings", "no");
            Option("input-vo-keyboard", "yes");
            Option("input-cursor", "yes");
            Option("window-dragging", "no");
            Option("idle", "yes");
            Option("keep-open", "yes");
            Option("keep-open-pause", "yes");
            Option("sub-auto", "exact");
            Option("audio-file-auto", "no");
            Option("access-references", "no");
            Option("demuxer-lavf-o", "protocol_whitelist=file");
            Option("demuxer-max-bytes", "33554432");
            Option("demuxer-max-back-bytes", "8388608");
            Option("hwdec", headless || !hardwareDecoding ? "no" : "auto-safe");
            if (headless) {
                Option("vo", "null");
                Option("ao", "null");
            }
            else {
                Option("wid", unchecked((uint)window.ToInt64()).ToString(CultureInfo.InvariantCulture));
                Option("vo", "gpu-next");
                Option("gpu-api", "d3d11");
                Option("gpu-context", "d3d11");
                Option("d3d11-output-csp", "srgb");
                Option("target-trc", "srgb");
                Option("target-prim", "bt.709");
                Option("target-peak", "100");
                Option("target-colorspace-hint", "yes");
                Option("tone-mapping", "bt.2390");
                Option("gamut-mapping-mode", "perceptual");
            }
            Check(MpvNative.mpv_initialize(handle), "initialize playback");
            Check(MpvNative.mpv_request_log_messages(handle, "warn"), "enable diagnostic messages");
            foreach (var (name, format) in new[] { ("time-pos", 5), ("duration", 5), ("pause", 3), ("eof-reached", 3) })
                Check(MpvNative.mpv_observe_property(handle, 0, name, format), $"observe {name}");
            Command("define-section", "wvista",
                "MBTN_LEFT script-message wvista controls\n" +
                "MBTN_RIGHT script-message wvista pause\n" +
                "MBTN_RIGHT_DBL ignore\n" +
                "MBTN_LEFT_DBL script-message wvista fullscreen\n" +
                "ESC script-message wvista escape\nF11 script-message wvista fullscreen\n" +
                "SPACE script-message wvista pause\nRIGHT script-message wvista right\n" +
                "LEFT script-message wvista left\nCtrl+RIGHT script-message wvista next\n" +
                "Ctrl+LEFT script-message wvista previous\n" +
                ". script-message wvista frame-next\n, script-message wvista frame-previous\n", "force");
            Command("enable-section", "wvista");
            eventLoop = Task.Run(ReadEvents);
        }
        catch {
            stopping.Cancel();
            MpvNative.mpv_terminate_destroy(handle);
            stopping.Dispose();
            throw;
        }
    }

    private void Option(string name, string value) => Check(MpvNative.mpv_set_option_string(handle, name, value), $"set {name}");
    private static string ErrorText(int error) => Marshal.PtrToStringUTF8(MpvNative.mpv_error_string(error)) ?? $"Error {error}";
    private static void Check(int result, string operation)
    {
        if (result < 0) throw new InvalidOperationException($"libmpv could not {operation}: {ErrorText(result)}");
    }

    public string? Property(string name)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        return ReadProperty(name);
    }

    public IReadOnlyList<MediaDetail> ReadMetadata()
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        var details = new List<MediaDetail>();
        foreach (string property in new[] { "file-format", "duration", "metadata", "track-list", "chapter-list",
            "video-params", "audio-params", "video-bitrate", "audio-bitrate" }) {
            var node = new MpvNative.Node();
            int result = MpvNative.mpv_get_property(handle, property, 6, ref node);
            if (result is -8 or -10) continue;
            Check(result, $"read {property} metadata");
            try { AppendMetadata(details, property, node); }
            finally { MpvNative.mpv_free_node_contents(ref node); }
        }
        return details;
    }

    public IReadOnlyList<SubtitleTrack> ReadSubtitleTracks()
    {
        var tracks = new List<SubtitleTrack>();
        if (!int.TryParse(Property("track-list/count"), CultureInfo.InvariantCulture, out int count)) return tracks;
        for (int i = 0; i < count; i++) {
            string prefix = $"track-list/{i}/";
            if (Property(prefix + "type") != "sub" ||
                !long.TryParse(Property(prefix + "id"), CultureInfo.InvariantCulture, out long id)) continue;
            string title = Property(prefix + "title") ?? "";
            if (string.IsNullOrWhiteSpace(title))
                title = System.IO.Path.GetFileName(Property(prefix + "external-filename") ?? "");
            tracks.Add(new(id, title, Property(prefix + "lang") ?? "",
                Property(prefix + "external") == "yes", Property(prefix + "selected") == "yes"));
        }
        return tracks;
    }

    private static void AppendMetadata(List<MediaDetail> details, string name, MpvNative.Node node, int depth = 0)
    {
        if (depth > 16) throw new InvalidOperationException("Video metadata is nested too deeply.");
        if (node.Format is 7 or 8) {
            var list = Marshal.PtrToStructure<MpvNative.NodeList>(new IntPtr(node.Data));
            for (int i = 0; i < list.Count; i++) {
                string key = node.Format == 8
                    ? Marshal.PtrToStringUTF8(Marshal.ReadIntPtr(list.Keys, i * IntPtr.Size)) ?? i.ToString(CultureInfo.InvariantCulture)
                    : i.ToString(CultureInfo.InvariantCulture);
                AppendMetadata(details, name + " / " + key,
                    Marshal.PtrToStructure<MpvNative.Node>(list.Values + i * Marshal.SizeOf<MpvNative.Node>()), depth + 1);
            }
        }
        else if (node.Format != 0) {
            string value = node.Format switch {
                1 => Marshal.PtrToStringUTF8(new IntPtr(node.Data)) ?? "",
                3 => unchecked((int)node.Data) != 0 ? "Yes" : "No",
                4 => node.Data.ToString(CultureInfo.InvariantCulture),
                5 => BitConverter.Int64BitsToDouble(node.Data).ToString("G", CultureInfo.InvariantCulture),
                _ => $"[Binary metadata, format {node.Format}]"
            };
            details.Add(new(name, value));
        }
    }

    private string? ReadProperty(string name)
    {
        IntPtr value = MpvNative.mpv_get_property_string(handle, name);
        if (value == IntPtr.Zero) return null;
        try { return Marshal.PtrToStringUTF8(value); }
        finally { MpvNative.mpv_free(value); }
    }

    public void Command(params string[] arguments)
    {
        ObjectDisposedException.ThrowIf(disposed, this);
        var strings = arguments.Select(Marshal.StringToCoTaskMemUTF8).ToArray();
        IntPtr vector = Marshal.AllocHGlobal((strings.Length + 1) * IntPtr.Size);
        try {
            for (int i = 0; i < strings.Length; i++) Marshal.WriteIntPtr(vector, i * IntPtr.Size, strings[i]);
            Marshal.WriteIntPtr(vector, strings.Length * IntPtr.Size, IntPtr.Zero);
            Check(MpvNative.mpv_command_async(handle, generation, vector), $"execute {arguments[0]}");
        }
        finally {
            Marshal.FreeHGlobal(vector);
            foreach (IntPtr item in strings) Marshal.FreeCoTaskMem(item);
        }
    }

    public void Open(string path, bool paused = false, double position = 0)
    {
        path = System.IO.Path.GetFullPath(path);
        lock (stateLock) {
            generation++;
            currentEntry = -1;
            state = new(Path: path, Paused: paused);
        }
        // Per-file options make autoplay/resume independent of the preceding file's pause/EOF state.
        string options = "pause=" + (paused ? "yes" : "no");
        if (position > 0 && double.IsFinite(position)) options += ",start=" + position.ToString("R", CultureInfo.InvariantCulture);
        Command("loadfile", path, "replace", "-1", options);
    }

    public void Stop()
    {
        lock (stateLock) { generation++; currentEntry = -1; state = new(); }
        Command("stop");
    }

    public void Pause() => Command("cycle", "pause");
    public void Seek(double seconds, bool absolute = false)
    {
        if (!double.IsFinite(seconds)) throw new ArgumentOutOfRangeException(nameof(seconds));
        Command("seek", seconds.ToString("R", CultureInfo.InvariantCulture), absolute ? "absolute+exact" : "relative+exact");
    }
    public void SetVolume(double volume) => Command("set", "volume", Math.Clamp(volume, 0, 100).ToString("R", CultureInfo.InvariantCulture));
    public void SetMuted(bool muted) => Command("set", "mute", muted ? "yes" : "no");
    public void FrameStep(bool backwards = false) => Command(backwards ? "frame-back-step" : "frame-step");

    private void ReadEvents()
    {
        while (!stopping.IsCancellationRequested) {
            var message = Marshal.PtrToStructure<MpvNative.Event>(MpvNative.mpv_wait_event(handle, 0.2));
            if (message.Id == 1) return;
            if (message.Id == 22 && message.Data != IntPtr.Zero) {
                var property = Marshal.PtrToStructure<MpvNative.Property>(message.Data);
                string? name = Marshal.PtrToStringUTF8(property.Name);
                if (property.Data == IntPtr.Zero) continue;
                double number = property.Format == 5 ? Marshal.PtrToStructure<double>(property.Data) : 0;
                bool flag = property.Format == 3 && Marshal.ReadInt32(property.Data) != 0;
                lock (stateLock) {
                    state = name switch {
                        "time-pos" when double.IsFinite(number) => state with { Position = Math.Max(0, number) },
                        "duration" when double.IsFinite(number) => state with { Duration = Math.Max(0, number) },
                        "pause" => state with { Paused = flag },
                        "eof-reached" => state with { Ended = flag },
                        _ => state
                    };
                }
            }
            else if (message.Id is 6 or 8 or 17 or 18) {
                string? path = ReadProperty("path");
                lock (stateLock) {
                    if (state.Path is null || !state.Path.Equals(path, StringComparison.OrdinalIgnoreCase)) continue;
                    if (message.Id == 6 && message.Data != IntPtr.Zero) currentEntry = Marshal.ReadInt64(message.Data);
                    if (message.Id is 8 or 17 or 18) {
                        string dimensions = $"{ReadProperty("video-params/w")} x {ReadProperty("video-params/h")}";
                        string description = $"{ReadProperty("video-codec")} | {dimensions} | {ReadProperty("container-fps")} fps";
                        string color = $"{ReadProperty("video-params/primaries")} / {ReadProperty("video-params/gamma")} / {ReadProperty("video-params/pixelformat")}";
                        state = state with {
                            Loaded = true, Description = description, Color = color,
                            Decoder = ReadProperty("hwdec-current") ?? "no",
                            Audio = $"{ReadProperty("audio-codec")} | {ReadProperty("audio-params/samplerate")} Hz | {ReadProperty("audio-params/channel-count")} channels"
                        };
                    }
                }
            }
            else if (message.Id == 7 && message.Data != IntPtr.Zero) {
                var end = Marshal.PtrToStructure<MpvNative.EndFile>(message.Data);
                if (end.Reason == 4 && end.Entry == currentEntry)
                    Error?.Invoke($"Cannot play {State.Path}: {ErrorText(end.Error)}");
            }
            else if (message.Id == 5 && message.Error < 0 && message.Userdata == generation)
                Error?.Invoke($"Playback command failed: {ErrorText(message.Error)}");
            else if (message.Id == 16 && message.Data != IntPtr.Zero) {
                var input = Marshal.PtrToStructure<MpvNative.ClientMessage>(message.Data);
                if (input.Count == 2 && Marshal.PtrToStringUTF8(Marshal.ReadIntPtr(input.Arguments)) == "wvista")
                    Input?.Invoke(Marshal.PtrToStringUTF8(Marshal.ReadIntPtr(input.Arguments, IntPtr.Size)) ?? "");
            }
            else if (message.Id == 2 && message.Data != IntPtr.Zero) {
                var log = Marshal.PtrToStructure<MpvNative.LogMessage>(message.Data);
                string text = $"{Marshal.PtrToStringUTF8(log.Prefix)}: {Marshal.PtrToStringUTF8(log.Text)}".Trim();
                lock (stateLock) {
                    logs.Enqueue(text);
                    while (logs.Count > 40) logs.Dequeue();
                }
            }
            else if (message.Id == 24) Error?.Invoke("The playback event queue overflowed. Stop and reopen this file.");
        }
    }

    public async ValueTask DisposeAsync()
    {
        if (disposed) return;
        disposed = true;
        stopping.Cancel();
        MpvNative.mpv_wakeup(handle);
        try { await eventLoop.ConfigureAwait(false); }
        finally {
            await Task.Run(() => MpvNative.mpv_terminate_destroy(handle)).ConfigureAwait(false);
            stopping.Dispose();
        }
    }
}

public sealed class VideoHost : HwndHost
{
    public IntPtr WindowHandle { get; private set; }
    public event Action? Ready;
    protected override HandleRef BuildWindowCore(HandleRef parent)
    {
        WindowHandle = CreateWindowEx(0, "static", "", 0x56000000, 0, 0, 1, 1, parent.Handle, IntPtr.Zero, IntPtr.Zero, IntPtr.Zero);
        if (WindowHandle == IntPtr.Zero) throw new System.ComponentModel.Win32Exception(Marshal.GetLastWin32Error());
        Dispatcher.BeginInvoke(() => Ready?.Invoke());
        return new HandleRef(this, WindowHandle);
    }
    protected override void DestroyWindowCore(HandleRef window)
    {
        DestroyWindow(window.Handle);
        WindowHandle = IntPtr.Zero;
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateWindowEx(int extended, string className, string name, int style,
        int x, int y, int width, int height, IntPtr parent, IntPtr menu, IntPtr instance, IntPtr parameter);
    [DllImport("user32.dll")] private static extern bool DestroyWindow(IntPtr window);
}
