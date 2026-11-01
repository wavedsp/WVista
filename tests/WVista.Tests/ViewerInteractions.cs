using System.IO;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using WVista;

internal static partial class Program
{
    private static async Task TestMetadataAsync(MainWindow window)
    {
        Check(window.MetadataGrid.ItemsSource is null, "Collapsed metadata does not read the image");
        await window.OpenPathAsync(Path.Combine(root, "profile.jpg"));
        window.MetadataExpander.IsExpanded = true;
        await window.MetadataLoading;
        await WaitAsync(() => window.MetadataGrid.ItemsSource is IReadOnlyList<MediaDetail> fields &&
            fields.Any(f => f.Name == "EXIF / Make" && f.Value == "WaveDSP camera"),
            "Expanded EXIF displays camera metadata from the actual file");
        var rows = window.MetadataGrid.ItemsSource;
        await Task.Delay(750);
        await window.CurrentOperation;
        Check(ReferenceEquals(rows, window.MetadataGrid.ItemsSource),
            "Refitting an image after metadata expansion does not clear/reload metadata or cause a layout/decode loop");
        Check(window.MetadataGrid.MaxHeight == 180, "Metadata scrolls in a bounded region rather than pushing playback controls offscreen");
        window.MetadataExpander.IsExpanded = false;
    }

    private static async Task TestVideoControlsAsync(MainWindow window)
    {
        string original = window.CurrentPath!;
        await window.OpenPathAsync(Path.Combine(root, "control video", "controls.mp4"));
        var player = window.Player!;
        window.Activate();
        await WaitAsync(() => player.State.Loaded && player.State.Duration > 10, "Long control-test video is ready");
        await WaitAsync(() => !window.ActualSizeButton.IsEnabled && !window.FitButton.IsEnabled &&
            !window.SubtitlesButton.IsEnabled && !window.SubtitleTracksButton.IsEnabled,
            "Video without subtitles disables subtitle buttons and image-only sizing controls");
        player.Command("set", "pause", "yes");
        player.Seek(1, true);
        await WaitAsync(() => player.State.Paused && Math.Abs(player.State.Position - 1) < 0.1, "Video pauses at the test position");
        player.Command("sub-add", Path.Combine(root, "different name \u97f3.ass"), "select");
        await WaitAsync(() => player.Property("sub-text")?.Contains("WVista ASS subtitle") == true,
            "ASS subtitles reach the real video renderer");
        await WaitAsync(() => window.SubtitlesButton.IsEnabled && window.SubtitleTracksButton.IsEnabled,
            "Toolbar subtitle controls enable when a subtitle becomes available");
        window.SubtitlesMenu.IsChecked = false;
        window.SubtitlesMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        await WaitAsync(() => player.Property("sub-visibility") == "no", "Subtitle menu hides rendered subtitles");
        string hidden = Path.Combine(root, "subtitles-hidden.png");
        player.Command("screenshot-to-file", hidden, "subtitles");
        await WaitAsync(() => File.Exists(hidden) && new FileInfo(hidden).Length > 100,
            "Video screenshot without subtitles is written");
        await Task.Delay(150);
        window.SubtitlesMenu.IsChecked = true;
        window.SubtitlesMenu.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        await WaitAsync(() => player.Property("sub-visibility") == "yes", "Subtitle menu restores rendered subtitles");
        string shown = Path.Combine(root, "subtitles-shown.png");
        player.Command("screenshot-to-file", shown, "subtitles");
        await WaitAsync(() => File.Exists(shown) && new FileInfo(shown).Length > 100,
            "Video screenshot with subtitles is written");
        await Task.Delay(150);
        using (var without = new ImageMagick.MagickImage(hidden))
        using (var with = new ImageMagick.MagickImage(shown))
            Check(without.Compare(with, ImageMagick.ErrorMetric.Absolute) > 0,
                "Enabling ASS subtitles changes the actual paused video pixels");
        Click(window.SubtitlesButton);
        await WaitAsync(() => player.Property("sub-visibility") == "no", "CC button turns subtitles off");
        Click(window.SubtitlesButton);
        await WaitAsync(() => player.Property("sub-visibility") == "yes", "CC button turns subtitles back on");
        player.Command("sub-add", Path.Combine(root, "subtitles space \u97f3.srt"), "auto");
        await WaitAsync(() => player.ReadSubtitleTracks().Count == 2, "A second subtitle track is available");
        Click(window.SubtitleTracksButton);
        var subtitleMenu = window.SubtitleTracksButton.ContextMenu!;
        Check(subtitleMenu.IsOpen && subtitleMenu.Items.Count == 2,
            "Subtitle arrow opens a choice for every available subtitle");
        long targetId = player.ReadSubtitleTracks().Single(t => !t.Selected).Id;
        var choice = subtitleMenu.Items.OfType<MenuItem>().Single(i => (long)i.Tag == targetId);
        choice.RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
        subtitleMenu.IsOpen = false;
        await WaitAsync(() => player.Property("sid") == targetId.ToString(System.Globalization.CultureInfo.InvariantCulture) &&
            player.Property("sub-visibility") == "yes", "Selecting a subtitle from the arrow menu activates and shows it");
        window.EnterFullscreen();
        player.Command("script-message", "wvista", "controls");
        await WaitAsync(() => window.FullscreenControls.IsOpen, "Fullscreen controls open for subtitle selection");
        Click(window.SubtitleTracksButton);
        Check(window.SubtitleTracksButton.ContextMenu!.IsOpen &&
            window.SubtitleTracksButton.ContextMenu.Items.Count == 2,
            "Subtitle track dropdown also works inside fullscreen controls");
        window.SubtitleTracksButton.ContextMenu.IsOpen = false;
        window.ExitFullscreen();
        window.PlayButton.Focus();
        double start = player.State.Position;
        SendKey(window, Key.Right);
        await WaitAsync(() => player.State.Position > start, "Paused WPF Right arrow advances a frame");
        Check(player.State.Position - start < 0.1 && player.State.Paused, "Paused Right advances only one frame");
        SendKey(window, Key.Left);
        await WaitAsync(() => Math.Abs(player.State.Position - start) < 0.025, "Paused WPF Left arrow returns one frame");
        player.Command("keypress", "RIGHT");
        await WaitAsync(() => player.State.Position > start, "Native video keyboard input also frame-steps while paused");
        player.Command("keypress", "LEFT");
        await WaitAsync(() => Math.Abs(player.State.Position - start) < 0.025, "Native video Left frame-steps backward");
        if (testMouse) {
            await TestVideoSeekAsync(window, false);
            window.EnterFullscreen();
            player.Command("script-message", "wvista", "controls");
            await WaitAsync(() => window.FullscreenControls.IsOpen, "Fullscreen seek controls appear");
            await Task.Delay(100);
            await TestVideoSeekAsync(window, true);
            window.ExitFullscreen();
        }
        else {
            Console.WriteLine("SKIP (--no-input): physical mouse seek checks require an unlocked interactive desktop.");
            player.Seek(8.4, true);
            await WaitAsync(() => Math.Abs(player.State.Position - 8.4) < 0.1, "Video is positioned for keyboard rewind checks");
        }
        IntPtr child = FindWindowEx(window.Video.WindowHandle, IntPtr.Zero, null, null);
        PostMessage(child, 0x0204, new IntPtr(2), new IntPtr(0x00640064));
        PostMessage(child, 0x0205, IntPtr.Zero, new IntPtr(0x00640064));
        await WaitAsync(() => !player.State.Paused, "Right-clicking the native video resumes playback");
        double playingPosition = player.State.Position;
        SendKey(window, Key.Left);
        await WaitAsync(() => Math.Abs(player.State.Position - (playingPosition - 5)) < 0.4,
            "Playing Left arrow rewinds five seconds rather than one frame");
        playingPosition = player.State.Position;
        player.Command("keypress", "RIGHT");
        await WaitAsync(() => Math.Abs(player.State.Position - (playingPosition + 5)) < 0.4,
            "Playing native Right arrow advances five seconds rather than one frame");
        PostMessage(child, 0x0204, new IntPtr(2), new IntPtr(0x00640064));
        PostMessage(child, 0x0205, IntPtr.Zero, new IntPtr(0x00640064));
        await WaitAsync(() => player.State.Paused, "A second native video right-click pauses playback");
        window.MetadataExpander.IsExpanded = true;
        await window.MetadataLoading;
        Check(window.MetadataGrid.ItemsSource is IReadOnlyList<MediaDetail> fields &&
            fields.Any(f => f.Name.Contains("track-list") && f.Name.EndsWith("codec")),
            "Video metadata displays real codec/stream fields");
        window.MetadataExpander.IsExpanded = false;
        Button stop = Descendants(window.ControlsPanel).OfType<Button>()
            .Single(b => AutomationProperties.GetName(b) == "Stop");
        Click(stop);
        foreach (AppTheme theme in new[] { AppTheme.Light, AppTheme.Dark }) {
            Appearance.Apply(theme, AccentScheme.Blue);
            Check(!window.Video.IsVisible &&
                ((SolidColorBrush)window.ViewPanel.Background).Color == ((SolidColorBrush)Application.Current.Resources["WindowBackground"]).Color,
                "Stopped video exposes the themed background instead of a white native HWND");
        }
        Click(window.PlayButton);
        await WaitAsync(() => player.State.Loaded && window.Video.IsVisible, "Play reopens a video after Stop hides its native surface");
        await window.OpenPathAsync(original);
        await WaitAsync(() => player.State.Loaded && player.State.Path == original, "Original video is restored after the control checks");
        await WaitAsync(() => !window.SubtitlesButton.IsEnabled && !window.SubtitleTracksButton.IsEnabled,
            "Moving to a video without subtitles clears stale subtitle availability");
    }

    private static async Task TestVideoSeekAsync(MainWindow window, bool drag)
    {
        var slider = window.PositionSlider;
        var track = (Track)slider.Template.FindName("PART_Track", slider);
        async Task Move(double fraction)
        {
            Point point = track.PointToScreen(new Point(track.Thumb.ActualWidth / 2 +
                (track.ActualWidth - track.Thumb.ActualWidth) * fraction, track.ActualHeight / 2));
            Check(SetCursorPos((int)point.X, (int)point.Y), "Position the test pointer over the actual seek track");
            await Task.Delay(50);
        }
        await Move(0.6);
        await MouseButtonAsync(2);
        double target = slider.Maximum * (drag ? 0.7 : 0.6);
        try {
            Check(slider.IsMouseCaptured && slider.FocusVisualStyle is null &&
                slider.Template.FindName("FocusBorder", slider) is null,
                "Seeking captures the complete gesture without a rectangular focus box");
            if (drag) await Move(0.7);
            Check(Math.Abs(slider.Value - target) < 0.04, "Click/drag selects the requested video time");
        }
        finally { await MouseButtonAsync(4); }
        await WaitAsync(() => Math.Abs(window.Player!.State.Position - target) < 0.1, "Mouse seeking reaches the actual native video position");
        Check(window.PlayButton.IsKeyboardFocused && !slider.IsMouseCaptured,
            "Windowed and fullscreen seeking return focus to Play on release");
    }

    private static void SendKey(MainWindow window, Key key) =>
        window.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(window), 0, key) {
            RoutedEvent = Keyboard.PreviewKeyDownEvent
        });

    private static async Task TestWindowPlacementsAsync()
    {
        var store = new SettingsStore(Path.Combine(root, "independent placements"));
        var image = new MainWindow(store, store.Load(), Path.Combine(root, "image1.png"));
        var video = new MainWindow(store, store.Load(), Path.Combine(root, "h264.mp4"));
        windows.Add(image);
        windows.Add(video);
        image.Show();
        video.Show();
        await WaitAsync(() => image.DisplayedImage is not null && video.Player?.State.Loaded == true, "Image and video comparison windows load simultaneously");
        video.WindowState = WindowState.Normal;
        video.Left = 110; video.Top = 80; video.Width = 1010; video.Height = 650;
        await Task.Delay(100);
        image.Close();
        await WaitAsync(() => !image.IsVisible, "Image window saves its maximized placement");
        video.Close();
        await WaitAsync(() => !video.IsVisible, "Video window saves its separate normal placement");
        var saved = store.Load();
        Check(saved.ImageWindow?.Maximized == true && saved.VideoWindow?.Maximized == false,
            "Last-closing video does not overwrite the image's maximized state");
        Check(saved.VideoWindow is { Width: 1010, Height: 650, Left: 110, Top: 80 }, "Video size and position persist exactly");
        var imageAgain = new MainWindow(store, store.Load(), Path.Combine(root, "image1.png"));
        var videoAgain = new MainWindow(store, store.Load(), Path.Combine(root, "h264.mp4"));
        windows.Add(imageAgain); windows.Add(videoAgain);
        imageAgain.Show(); videoAgain.Show();
        await WaitAsync(() => imageAgain.DisplayedImage is not null && videoAgain.Player?.State.Loaded == true, "Both media kinds reopen from shared settings");
        Check(imageAgain.WindowState == WindowState.Maximized && !imageAgain.IsFullscreen,
            "Image startup restores maximized rather than inheriting the video window or forcing fullscreen");
        Check(videoAgain.WindowState == WindowState.Normal && videoAgain.Width == 1010 && videoAgain.Height == 650 &&
            videoAgain.Left == 110 && videoAgain.Top == 80, "Video startup restores its own smaller window and coordinates");
        videoAgain.EnterFullscreen();
        videoAgain.Close();
        await WaitAsync(() => !videoAgain.IsVisible, "Fullscreen video can close");
        Check(store.Load().VideoWindow is { Maximized: false, Width: 1010, Height: 650 },
            "Closing fullscreen saves the underlying main-window placement, not the monitor size");
        imageAgain.Close();
        await WaitAsync(() => !imageAgain.IsVisible, "Reopened image window closes");
    }

    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern bool SetCursorPos(int x, int y);

    [System.Runtime.InteropServices.StructLayout(System.Runtime.InteropServices.LayoutKind.Explicit, Size = 40)]
    private struct TestMouseInput
    {
        [System.Runtime.InteropServices.FieldOffset(20)] public uint Flags;
    }
    [System.Runtime.InteropServices.DllImport("user32.dll")]
    private static extern uint SendInput(uint count, TestMouseInput[] input, int size);
    private static async Task MouseButtonAsync(uint flags)
    {
        Check(SendInput(1, [new TestMouseInput { Flags = flags }], 40) == 1, "Send a real mouse button gesture to the test window");
        await Task.Delay(50);
    }
}
