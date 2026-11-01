using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Threading;
using ImageMagick;
using Microsoft.Win32;

namespace WVista;

public partial class MainWindow : Window, INotifyPropertyChanged
{
    private readonly SettingsStore store;
    private readonly ViewerSettings settings;
    private readonly string? initialPath;
    private readonly ImageLoader images = new();
    private readonly NavigationOrder order = new();
    private readonly DispatcherTimer timer = new() { Interval = TimeSpan.FromMilliseconds(100) };
    private readonly DispatcherTimer resizeTimer = new() { Interval = TimeSpan.FromMilliseconds(250) };
    private readonly TaskCompletionSource<MpvPlayer> playerReady = new();
    private CancellationTokenSource folderCancellation = new();
    private CancellationTokenSource mediaCancellation = new();
    private CancellationTokenSource prefetchCancellation = new();
    private Task prefetch = Task.CompletedTask;
    private string? prefetchKey;
    private FolderView? folder;
    private MpvPlayer? player;
    private ImageFrame? currentImage;
    private string? currentPath;
    private string status = "Ready";
    private string infoFormat = "", infoColor = "", infoAudio = "";
    private string playbackState = "Stopped";
    private bool selecting;
    private bool updating;
    private bool seeking;
    private bool closing;
    private bool closeReady;
    private bool eofHandled;
    private bool slideShow;
    private DateTime slideDue;
    private bool mediaFailed;
    public event PropertyChangedEventHandler? PropertyChanged;
    public Task CurrentOperation { get; private set; } = Task.CompletedTask;
    public string Status { get => status; private set => Set(ref status, value); }
    public string InfoFormat { get => infoFormat; private set => Set(ref infoFormat, value); }
    public string InfoColor { get => infoColor; private set => Set(ref infoColor, value); }
    public string InfoAudio { get => infoAudio; private set => Set(ref infoAudio, value); }
    public string PlaybackState { get => playbackState; private set => Set(ref playbackState, value); }
    public string? CurrentPath => currentPath;
    public string FolderPath => folder?.Path ?? "";
    public string FolderHeading => folder is null ? "Choose a folder" : new DirectoryInfo(folder.Path).Name;
    public string FolderSummary => folder is null ? "" : $"{folder.Files.Count} {(folder.Kind == MediaKind.Image ? "images" : "videos")}";
    public string FileHeading => currentPath is null ? "No file open" : Path.GetFileName(currentPath);
    public IReadOnlyList<FolderEntry> Entries => folder?.Entries ?? [];
    internal MpvPlayer? Player => player;
    internal ImageFrame? DisplayedImage => currentImage;
    internal ViewerSettings Settings => settings;

    public MainWindow(SettingsStore store, ViewerSettings settings, string? initialPath = null)
    {
        this.store = store;
        this.settings = settings;
        this.initialPath = initialPath;
        InitializeComponent();
        windowKind = MediaFiles.GetKind(initialPath ?? settings.LastFile ?? "") ?? settings.Kind;
        RestoreWindowPlacement();
        ControlsPanel.PreviewKeyDown += Window_KeyDown;
        MainPanels.SizeChanged += (_, _) => {
            if (!IsFullscreen) FolderColumn.MaxWidth = Math.Clamp(MainPanels.ActualWidth - 617, 170, 480);
        };
        DataContext = this;
        updating = true;
        FolderColumn.Width = new GridLength(settings.SidebarWidth);
        VolumeSlider.Value = settings.Volume;
        HardwareMenu.IsChecked = settings.HardwareDecoding;
        ModeBox.ItemsSource = new[] { "One file only", "In order", "List loop", "Shuffle", "Random", "One file loop" };
        ModeBox.SelectedIndex = (int)settings.Mode;
        MuteButton.Content = settings.Muted ? "\uE74F" : "\uE767";
        updating = false;
        UpdateInfoVisibility();
        Video.Ready += InitializePlayer;
        timer.Tick += Poll;
        resizeTimer.Tick += (_, _) => {
            resizeTimer.Stop();
            if (currentPath is not null && currentImage is not null && !settings.ActualSize)
                StartOperation(() => OpenMediaAsync(currentPath));
        };
        timer.Start();
    }

    private void Set<T>(ref T field, T value, [CallerMemberName] string? name = null)
    {
        if (EqualityComparer<T>.Default.Equals(field, value)) return;
        field = value;
        Notify(name);
    }
    private void Notify(string? name) => PropertyChanged?.Invoke(this, new(name));
    private void RefreshBindings()
    {
        Title = currentPath is null ? "WVista" : $"{Path.GetFileName(currentPath)} - WVista";
        foreach (string property in new[] { nameof(CurrentPath), nameof(FileHeading), nameof(FolderPath), nameof(FolderHeading), nameof(FolderSummary), nameof(Entries) })
            Notify(property);
    }
    private void StartOperation(Func<Task> operation) => CurrentOperation = GuardAsync(operation);
    private async Task GuardAsync(Func<Task> operation)
    {
        try { await operation(); }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException or
            MagickException or InvalidOperationException or NotSupportedException or ArgumentException or
            DllNotFoundException or BadImageFormatException or EntryPointNotFoundException or Win32Exception) {
            ShowError(ex.Message);
        }
    }

    private void ShowError(string message)
    {
        if (closing) return;
        Status = message;
        slideShow = false;
        Video.Visibility = Visibility.Collapsed;
        ImageScroll.Visibility = Visibility.Collapsed;
        ViewMessage.Text = message;
        ViewMessage.Visibility = Visibility.Visible;
        if (IsFullscreen) ExitFullscreen();
        PlaybackState = "Error";
        mediaFailed = true;
        mediaCancellation.Cancel();
        prefetchCancellation.Cancel();
        prefetchKey = null;
        PositionSlider.IsEnabled = false;
        PlayButton.Content = "\uE768";
        if (player?.State.Path is not null) player.Stop();
    }

    private async void Window_Loaded(object sender, RoutedEventArgs e)
    {
        UpdateTabs();
        if (initialPath is not null) {
            StartOperation(() => OpenPathAsync(initialPath));
        }
        else {
            // The active tab of the last kind, resuming its remembered file and video position.
            MediaKind kind = settings.Kind;
            StartOperation(() => BrowseAsync(FolderTabs.Folder(settings, kind, FolderTabs.Active(settings, kind)), kind));
        }
        await Dispatcher.Yield(DispatcherPriority.Background);
        Focus();
    }

    public async Task OpenPathAsync(string path, bool restore = false)
    {
        path = Path.GetFullPath(path);
        if (Directory.Exists(path)) { await BrowseAsync(path, settings.Kind); return; }
        if (!File.Exists(path)) throw new FileNotFoundException("The selected file no longer exists.", path);
        MediaKind kind = MediaFiles.GetKind(path) ?? throw new NotSupportedException("This file extension is not supported.");
        if (folder is null || folder.Path != Path.GetDirectoryName(path) || folder.Kind != kind)
            await BrowseAsync(Path.GetDirectoryName(path)!, kind, autoSelect: false);
        await OpenMediaAsync(path, restore && kind == MediaKind.Video, restore ? settings.Position : 0);
    }

    // autoSelect resumes the folder's remembered file (or the first one). fromChild (going up with "..") keeps the
    // current file on screen and selects the folder that was left. tab makes that folder tab active once the folder is read.
    private async Task BrowseAsync(string path, MediaKind kind, bool autoSelect = true, string? fromChild = null, int? tab = null)
    {
        path = Path.GetFullPath(path);
        folderCancellation.Cancel();
        folderCancellation.Dispose();
        folderCancellation = new();
        CancellationToken token = folderCancellation.Token;
        RememberCurrent();
        bool keep = fromChild is not null && currentPath is not null && folder?.Kind == kind;
        if (!keep) {
            mediaCancellation.Cancel();
            prefetchCancellation.Cancel();
            prefetchKey = null;
            slideShow = false;
            player?.Stop();
            currentPath = null;
            ResetMetadata();
            mediaFailed = false;
            currentImage = null;
            Photo.Source = null;
            Video.Visibility = Visibility.Collapsed;
            ImageScroll.Visibility = Visibility.Collapsed;
            ViewMessage.Visibility = Visibility.Visible;
            ViewMessage.Text = "Reading folder...";
        }
        Status = $"Opening {path}";
        var result = await FolderBrowser.ReadAsync(path, kind, token);
        token.ThrowIfCancellationRequested();
        if (closing) return;
        if (windowKind != kind) {
            RememberWindowPlacement();
            windowKind = kind;
            RestoreWindowPlacement();
        }
        folder = result;
        order.Reset();
        settings.Kind = kind;
        settings.LastFolder = result.Path;
        if (tab is not null) FolderTabs.SetActive(settings, kind, tab.Value);
        FolderTabs.Tabs(settings, kind)[FolderTabs.Active(settings, kind)] = result.Path;
        RefreshBindings();
        UpdateTabs();
        Status = result.Path;
        if (keep) {
            if (currentPath is not null) order.Select(currentPath);
        }
        else {
            PlaybackState = "Stopped";
            InfoFormat = InfoColor = InfoAudio = "";
            PositionSlider.IsEnabled = false;
            ViewMessage.Text = result.Files.Count == 0 ? $"No {kind.ToString().ToLowerInvariant()} files in this folder." : "Select a file to view.";
        }
        if (fromChild is not null &&
            result.Entries.FirstOrDefault(e => e.IsDirectory && !e.IsParent && e.Path.Equals(fromChild, StringComparison.OrdinalIgnoreCase)) is { } left)
            SelectFolderEntry(left);
        if (autoSelect && !keep && currentPath is null) await ResumeFolderAsync();
    }

    private async Task ResumeFolderAsync()
    {
        if (folder is null) return;
        var memory = FolderTabs.Recall(settings, folder.Kind, folder.Path);
        string? target = FolderTabs.ResumeTarget(folder.Files, memory?.File);
        if (target is null) {
            // No media here: select the first subfolder instead of "..".
            if (folder.Entries.FirstOrDefault(e => e.IsDirectory && !e.IsParent) is { } subfolder) SelectFolderEntry(subfolder);
            return;
        }
        bool exact = memory is not null && target.Equals(memory.File, StringComparison.OrdinalIgnoreCase);
        bool video = folder.Kind == MediaKind.Video;
        // Videos are loaded paused so entering a folder or switching tabs never starts sound by itself.
        await OpenMediaAsync(target, video, exact && video ? memory!.Position : 0);
        if (memory is not null && !exact) Status = $"The last viewed file is no longer available: {memory.File}";
    }

    private void SelectFolderEntry(FolderEntry entry)
    {
        selecting = true;
        FolderList.SelectedItem = entry;
        FolderList.ScrollIntoView(entry);
        selecting = false;
    }

    private void RememberCurrent()
    {
        if (currentPath is null || MediaFiles.GetKind(currentPath) is not { } kind) return;
        double position = 0;
        if (kind == MediaKind.Video && player?.State is { Loaded: true, Ended: false } state &&
            currentPath.Equals(state.Path, StringComparison.OrdinalIgnoreCase))
            position = state.Position;
        FolderTabs.Remember(settings, kind, currentPath, position);
    }

    private Task SwitchTabAsync(int index)
    {
        MediaKind kind = settings.Kind;
        if (index == FolderTabs.Active(settings, kind) && folder?.Kind == kind) return Task.CompletedTask;
        return BrowseAsync(FolderTabs.Folder(settings, kind, index), kind, tab: index);
    }

    private Task SwitchKindAsync(MediaKind kind) => folder?.Kind == kind
        ? Task.CompletedTask
        : BrowseAsync(FolderTabs.Folder(settings, kind, FolderTabs.Active(settings, kind)), kind);

    private void UpdateTabs()
    {
        MediaKind kind = folder?.Kind ?? settings.Kind;
        int active = FolderTabs.Active(settings, kind);
        string home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        RadioButton[] tabs = [FolderTab0, FolderTab1, FolderTab2];
        for (int i = 0; i < tabs.Length; i++) {
            string path = FolderTabs.Folder(settings, kind, i);
            string name = path.Equals(home, StringComparison.OrdinalIgnoreCase) ? "Home" : Path.GetFileName(Path.TrimEndingDirectorySeparator(path));
            tabs[i].Content = name.Length > 0 ? name : path;
            tabs[i].ToolTip = path;
            AutomationProperties.SetName(tabs[i], $"Folder tab {i + 1}: {tabs[i].Content}");
            tabs[i].IsChecked = i == active;
        }
        ImagesButton.Tag = kind == MediaKind.Image ? "Active" : null;
        VideosButton.Tag = kind == MediaKind.Video ? "Active" : null;
    }

    private async Task OpenMediaAsync(string path, bool paused = false, double position = 0)
    {
        CancelSeek();
        folderCancellation.Cancel();
        mediaCancellation.Cancel();
        mediaCancellation.Dispose();
        mediaCancellation = new();
        CancellationToken token = mediaCancellation.Token;
        currentPath = path;
        ResetMetadata(path);
        mediaFailed = false;
        bool hadImage = currentImage is not null;
        currentImage = null;
        eofHandled = false;
        InfoFormat = InfoColor = InfoAudio = "";
        PlaybackState = "Loading";
        ViewMessage.Text = $"Opening {Path.GetFileName(path)}...";
        ViewMessage.Visibility = Visibility.Visible;
        Status = path;
        selecting = true;
        FolderList.SelectedItem = folder?.Entries.FirstOrDefault(e => !e.IsDirectory && e.Path.Equals(path, StringComparison.OrdinalIgnoreCase));
        FolderList.ScrollIntoView(FolderList.SelectedItem);
        selecting = false;
        order.Select(path);
        RefreshBindings();
        if (MediaFiles.GetKind(path) == MediaKind.Image) {
            player?.Stop();
            Video.Visibility = Visibility.Collapsed;
            ImageScroll.Visibility = Visibility.Visible;
            if (!hadImage) await Dispatcher.Yield(DispatcherPriority.Render);
            token.ThrowIfCancellationRequested();
            var size = PreviewSize();
            var frame = await images.LoadAsync(path, size.Width, size.Height, settings.ActualSize, token);
            token.ThrowIfCancellationRequested();
            if (closing) return;
            currentImage = frame;
            Photo.Source = frame.Bitmap;
            SetImageSizing();
            ViewMessage.Visibility = Visibility.Collapsed;
            InfoFormat = $"{frame.Format} | {frame.Width} x {frame.Height} | {frame.Depth}-bit | {frame.FileSize / 1024d:N0} KB";
            InfoColor = frame.ColorDescription;
            InfoAudio = frame.Format is "Heic" or "Heif"
                ? frame.ToneMapped
                    ? "HDR primary image rendered to SDR; auxiliary gain maps are not applied."
                    : "Primary SDR rendition; auxiliary HDR gain maps are not applied on SDR."
                : frame.Format is "Gif" or "Tiff" ? "First image/frame; animation and multi-page navigation are not enabled." : "Image";
            PlaybackState = slideShow ? "Slideshow" : "Image";
            PlayButton.Content = slideShow ? "\uE769" : "\uE768";
            int index = folder?.Files.ToList().FindIndex(p => p == path) ?? -1;
            TimeDisplay.Text = $"{index + 1} / {folder?.Files.Count ?? 0}";
            PositionSlider.IsEnabled = false;
            Status = frame.ToneMapped ? "HDR image tone-mapped to SDR sRGB" : "SDR sRGB image";
            QueuePrefetch(path, size);
            EnsureMetadata();
        }
        else {
            Photo.Source = null;
            ImageScroll.Visibility = Visibility.Collapsed;
            Video.Visibility = Visibility.Visible;
            if (Video.WindowHandle != IntPtr.Zero) InitializePlayer();
            var engine = await playerReady.Task.WaitAsync(token);
            token.ThrowIfCancellationRequested();
            engine.SetVolume(settings.Volume);
            engine.SetMuted(settings.Muted);
            engine.Open(path, paused, position);
        }
    }

    private (int Width, int Height) PreviewSize()
    {
        var dpi = VisualTreeHelper.GetDpi(ViewPanel);
        return ((int)Math.Clamp(Math.Ceiling(ViewPanel.ActualWidth * dpi.DpiScaleX / 128) * 128, 256, 4096),
            (int)Math.Clamp(Math.Ceiling(ViewPanel.ActualHeight * dpi.DpiScaleY / 128) * 128, 256, 4096));
    }
    private void QueuePrefetch(string path, (int Width, int Height) size)
    {
        if (folder is null) return;
        var files = folder.Files;
        int index = files.ToList().IndexOf(path);
        if (index < 0 || index + 1 >= files.Count) return;
        string next = files[index + 1];
        string key = $"{next}|{size}|{settings.ActualSize}";
        if (key == prefetchKey) return;
        prefetchCancellation.Cancel();
        prefetchCancellation.Dispose();
        prefetchCancellation = new();
        prefetchKey = key;
        Task nextLoad = PrefetchAsync(next, size, settings.ActualSize, prefetchCancellation.Token);
        prefetch = prefetch.IsCompleted ? nextLoad : Task.WhenAll(prefetch, nextLoad);
    }
    private async Task PrefetchAsync(string path, (int Width, int Height) size, bool actualSize, CancellationToken token)
    {
        try { await images.LoadAsync(path, size.Width, size.Height, actualSize, token); }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or MagickException or
            InvalidDataException or NotSupportedException or ArgumentException or InvalidOperationException) {
            Trace.TraceWarning("WVista could not prefetch {0}: {1}", path, ex.Message);
        }
    }

    private void InitializePlayer()
    {
        if (player is not null || closing || MediaFiles.GetKind(currentPath ?? "") != MediaKind.Video) return;
        try {
            player = new MpvPlayer(Video.WindowHandle, settings.HardwareDecoding);
            player.Command("set", "sub-visibility", SubtitlesMenu.IsChecked ? "yes" : "no");
            player.Error += message => {
                string? failedPath = player.State.Path;
                Dispatcher.BeginInvoke(() => {
                    if (MediaFiles.GetKind(currentPath ?? "") == MediaKind.Video &&
                        (failedPath is null || failedPath.Equals(currentPath, StringComparison.OrdinalIgnoreCase)))
                        ShowError(message);
                });
            };
            player.Input += action => Dispatcher.BeginInvoke(() => HandleInput(action));
            playerReady.TrySetResult(player);
        }
        catch (Exception ex) when (ex is DllNotFoundException or BadImageFormatException or EntryPointNotFoundException or InvalidOperationException) {
            playerReady.TrySetException(ex);
            ShowError($"Video engine initialization failed: {ex.Message}");
        }
    }

    private void SetImageSizing()
    {
        if (currentImage is null) return;
        var dpi = VisualTreeHelper.GetDpi(Photo);
        Photo.Width = settings.ActualSize ? currentImage.Bitmap.PixelWidth / dpi.DpiScaleX : double.NaN;
        Photo.Height = settings.ActualSize ? currentImage.Bitmap.PixelHeight / dpi.DpiScaleY : double.NaN;
        Photo.Stretch = settings.ActualSize ? Stretch.Fill : Stretch.Uniform;
        ImageScroll.HorizontalScrollBarVisibility = settings.ActualSize ? ScrollBarVisibility.Auto : ScrollBarVisibility.Disabled;
        ImageScroll.VerticalScrollBarVisibility = settings.ActualSize ? ScrollBarVisibility.Auto : ScrollBarVisibility.Disabled;
    }

    private void OpenFile_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFileDialog {
            Title = "Open image or video", CheckFileExists = true,
            Filter = $"Images and videos|{string.Join(";", MediaFiles.ImageExtensions.Concat(MediaFiles.VideoExtensions).Select(x => "*" + x))}|All files|*.*"
        };
        if (dialog.ShowDialog(this) == true) StartOperation(() => OpenPathAsync(dialog.FileName));
    }
    private void OpenFolder_Click(object sender, RoutedEventArgs e)
    {
        var dialog = new OpenFolderDialog { Title = "Open media folder", InitialDirectory = folder?.Path ?? "" };
        if (dialog.ShowDialog(this) == true) StartOperation(() => BrowseAsync(dialog.FolderName, settings.Kind));
    }
    private void Folder_SelectionChanged(object sender, SelectionChangedEventArgs e)
    {
        if (!selecting && FolderList.SelectedItem is FolderEntry { IsDirectory: false } entry) {
            slideShow = false;
            StartOperation(() => OpenMediaAsync(entry.Path));
        }
    }
    private void Folder_DoubleClick(object sender, MouseButtonEventArgs e)
    {
        if (FolderList.SelectedItem is FolderEntry { IsDirectory: true } entry) EnterFolder(entry);
        // Double-clicking the video loaded paused on entering the folder (or a finished one) plays it.
        else if (FolderList.SelectedItem is FolderEntry { IsDirectory: false } file && file.Path == currentPath
                 && MediaFiles.GetKind(file.Path) == MediaKind.Video
                 && player?.State is { Loaded: true } state && (state.Paused || state.Ended))
            PlayPause_Click(this, new());
    }
    private void EnterFolder(FolderEntry entry)
    {
        string? child = entry.IsParent ? folder?.Path : null;
        StartOperation(() => BrowseAsync(entry.Path, settings.Kind, fromChild: child));
    }
    private void Images_Click(object sender, RoutedEventArgs e) => StartOperation(() => SwitchKindAsync(MediaKind.Image));
    private void Videos_Click(object sender, RoutedEventArgs e) => StartOperation(() => SwitchKindAsync(MediaKind.Video));
    private void FolderTab_Click(object sender, RoutedEventArgs e)
    {
        int index = int.Parse((string)((FrameworkElement)sender).Tag, System.Globalization.CultureInfo.InvariantCulture);
        StartOperation(async () => {
            try { await SwitchTabAsync(index); }
            finally { UpdateTabs(); }
        });
    }
    private void Refresh_Click(object sender, RoutedEventArgs e)
    {
        if (folder is null) return;
        string path = folder.Path;
        string? file = currentPath;
        StartOperation(async () => {
            await BrowseAsync(path, settings.Kind, autoSelect: file is null || !File.Exists(file));
            if (file is not null && File.Exists(file)) await OpenMediaAsync(file);
        });
    }
    private void View_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        if (IsFullscreen) PositionFullscreenControls();
        if (currentImage is null || settings.ActualSize) return;
        resizeTimer.Stop();
        resizeTimer.Start();
    }
    private void Window_DragOver(object sender, DragEventArgs e)
    {
        e.Effects = e.Data.GetDataPresent(DataFormats.FileDrop) ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }
    private void Window_Drop(object sender, DragEventArgs e)
    {
        if (e.Data.GetData(DataFormats.FileDrop) is string[] { Length: > 0 } paths)
            StartOperation(() => OpenPathAsync(paths[0]));
        e.Handled = true;
    }
    private void Explorer_Click(object sender, RoutedEventArgs e)
    {
        string? path = FolderList.SelectedItem is FolderEntry entry ? entry.Path : currentPath ?? folder?.Path;
        if (path is null) return;
        try { Process.Start(new ProcessStartInfo("explorer.exe", $"/select,\"{path}\"") { UseShellExecute = true }); }
        catch (Win32Exception ex) { Status = $"Could not open Explorer: {ex.Message}"; }
    }
    private void NewWindow_Click(object sender, RoutedEventArgs e)
    {
        try { Process.Start(new ProcessStartInfo(Path.Combine(AppContext.BaseDirectory, "wvista.exe")) { UseShellExecute = true }); }
        catch (Win32Exception ex) { Status = $"Could not open a new window: {ex.Message}"; }
    }
    private void Theme_Click(object sender, RoutedEventArgs e)
    {
        settings.Theme = Enum.Parse<AppTheme>((string)((MenuItem)sender).Tag);
        Appearance.Apply(settings.Theme, settings.Accent);
    }
    private void Accent_Click(object sender, RoutedEventArgs e)
    {
        settings.Accent = Enum.Parse<AccentScheme>((string)((MenuItem)sender).Tag);
        Appearance.Apply(settings.Theme, settings.Accent);
    }
    private void Hardware_Click(object sender, RoutedEventArgs e)
    {
        settings.HardwareDecoding = HardwareMenu.IsChecked;
        player?.Command("set", "hwdec", settings.HardwareDecoding ? "auto-safe" : "no");
        Status = settings.HardwareDecoding ? "Hardware decoding: automatic; software fallback when unavailable." : "Software video decoding selected.";
    }
    private void Associations_Click(object sender, RoutedEventArgs e)
    {
        if (MessageBox.Show(this, "Register WVista in Open with for supported images and videos?\n\nThis does not change your default apps.",
            "WVista associations", MessageBoxButton.OKCancel, MessageBoxImage.Question) != MessageBoxResult.OK) return;
        try {
            FileAssociations.Register(Path.Combine(AppContext.BaseDirectory, "wvista.exe"));
            Status = "WVista registered in Open with. Right-click a file > Open with > Choose another app to set defaults.";
        }
        catch (Exception ex) when (ex is UnauthorizedAccessException or System.Security.SecurityException or IOException) { Status = $"Could not register associations: {ex.Message}"; }
    }
    private void About_Click(object sender, RoutedEventArgs e)
    {
        new AboutDialog(Icon) { Owner = this }.ShowDialog();
    }
    private void Exit_Click(object sender, RoutedEventArgs e) => Close();
}
