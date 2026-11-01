using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;

namespace WVista;

public partial class MainWindow
{
    private void Poll(object? sender, EventArgs e)
    {
        if (closing) return;
        UpdateSubtitleControls();
        if (mediaFailed) return;
        if (slideShow && DateTime.UtcNow >= slideDue) {
            slideDue = DateTime.UtcNow.AddSeconds(3);
            Navigate(true, true);
        }
        if (currentPath is null || MediaFiles.GetKind(currentPath) != MediaKind.Video || player is null) return;
        VideoState state = player.State;
        if (!state.Loaded || state.Path != currentPath) return;
        EnsureMetadata();
        ViewMessage.Visibility = Visibility.Collapsed;
        PlaybackState = state.Ended ? "Finished" : state.Paused ? "Paused" : "Playing";
        PlayButton.Content = state.Paused || state.Ended ? "\uE768" : "\uE769";
        if (!seeking) {
            updating = true;
            PositionSlider.Maximum = Math.Max(state.Duration, 0.1);
            PositionSlider.Value = Math.Clamp(state.Position, 0, PositionSlider.Maximum);
            updating = false;
        }
        PositionSlider.IsEnabled = state.Duration > 0;
        TimeDisplay.Text = $"{MediaFiles.Time(seeking ? PositionSlider.Value : state.Position)} / {MediaFiles.Time(state.Duration)}";
        InfoFormat = state.Description;
        InfoColor = $"{state.Color} -> SDR sRGB / BT.2390 tone mapping";
        InfoAudio = $"{state.Audio} | Decoder: {(state.Decoder == "no" || state.Decoder.Length == 0 ? "software" : state.Decoder)}";
        if (state.Ended && !eofHandled) {
            eofHandled = true;
            Navigate(true, true);
        }
    }

    private void Navigate(bool next, bool ended = false)
    {
        if (folder is null || closing) return;
        string? target = next ? order.Next(folder.Files, currentPath, settings.Mode, ended)
            : order.Previous(folder.Files, currentPath, settings.Mode);
        if (target is null) {
            slideShow = false;
            PlaybackState = currentImage is not null ? "Image" : "Finished";
            PlayButton.Content = "\uE768";
            Status = "End of folder.";
            return;
        }
        StartOperation(() => OpenMediaAsync(target));
    }
    private void Previous_Click(object sender, RoutedEventArgs e) => Navigate(false);
    private void Next_Click(object sender, RoutedEventArgs e) => Navigate(true);
    private void Back_Click(object sender, RoutedEventArgs e) => Seek(-5);
    private void Forward_Click(object sender, RoutedEventArgs e) => Seek(5);
    private void Seek(double seconds)
    {
        if (player is null || MediaFiles.GetKind(currentPath ?? "") != MediaKind.Video || !player.State.Loaded) return;
        eofHandled = false;
        player.Seek(seconds);
    }
    private void PlayPause_Click(object sender, RoutedEventArgs e)
    {
        if (currentPath is null) return;
        if (MediaFiles.GetKind(currentPath) == MediaKind.Image) {
            slideShow = !slideShow;
            slideDue = DateTime.UtcNow.AddSeconds(3);
            PlaybackState = slideShow ? "Slideshow" : "Image";
            PlayButton.Content = slideShow ? "\uE769" : "\uE768";
        }
        else if (player?.State is { Loaded: true } state) {
            if (state.Ended) { eofHandled = false; player.Seek(0, true); player.Command("set", "pause", "no"); }
            else player.Pause();
        }
        else StartOperation(() => OpenMediaAsync(currentPath));
    }
    private void Stop_Click(object sender, RoutedEventArgs e)
    {
        CancelSeek();
        slideShow = false;
        mediaCancellation.Cancel();
        player?.Stop();
        if (currentImage is null) {
            Video.Visibility = Visibility.Collapsed;
            ViewMessage.Text = "Stopped";
            ViewMessage.Visibility = Visibility.Visible;
        }
        PlaybackState = currentImage is null ? "Stopped" : "Image";
        PlayButton.Content = "\uE768";
        PositionSlider.IsEnabled = false;
        PositionSlider.Value = 0;
        if (currentImage is null) TimeDisplay.Text = "0:00 / 0:00";
    }
    private void FrameNext_Click(object sender, RoutedEventArgs e) => StepFrame(false);
    private void FramePrevious_Click(object sender, RoutedEventArgs e) => StepFrame(true);
    private void StepFrame(bool backwards)
    {
        if (player?.State.Loaded == true && MediaFiles.GetKind(currentPath ?? "") == MediaKind.Video)
            player.FrameStep(backwards);
    }
    private double seekOffset;
    private void Position_Down(object sender, MouseButtonEventArgs e)
    {
        if (!PositionSlider.IsEnabled) return;
        PositionSlider.Focus();
        if (!PositionSlider.CaptureMouse()) return;
        seeking = true;
        var track = (Track)PositionSlider.Template.FindName("PART_Track", PositionSlider);
        seekOffset = track.Thumb.IsMouseOver
            ? e.GetPosition(track).X - track.Thumb.TranslatePoint(new Point(track.Thumb.ActualWidth / 2, 0), track).X : 0;
        PositionFromMouse(e);
        e.Handled = true;
    }
    private void Position_Move(object sender, MouseEventArgs e)
    {
        if (seeking && PositionSlider.IsMouseCaptured) PositionFromMouse(e);
    }
    private void PositionFromMouse(MouseEventArgs e)
    {
        var track = (Track)PositionSlider.Template.FindName("PART_Track", PositionSlider);
        Point point = e.GetPosition(track);
        point.X -= seekOffset;
        PositionSlider.Value = Math.Clamp(track.ValueFromPoint(point), PositionSlider.Minimum, PositionSlider.Maximum);
    }
    private void Position_Changed(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (!updating && !seeking && PositionSlider.IsKeyboardFocusWithin && player?.State.Loaded == true) {
            eofHandled = false;
            player.Seek(PositionSlider.Value, true);
        }
    }
    private void Position_Up(object sender, MouseButtonEventArgs e)
    {
        if (!seeking) return;
        PositionFromMouse(e);
        FinishSeek();
        PositionSlider.ReleaseMouseCapture();
        e.Handled = true;
    }
    private void Position_LostCapture(object sender, MouseEventArgs e) => FinishSeek();
    private void FinishSeek()
    {
        if (!seeking) return;
        seeking = false;
        if (closing) return;
        if (player?.State.Loaded == true) {
            eofHandled = false;
            player.Seek(PositionSlider.Value, true);
        }
        PlayButton.Focus();
    }
    private void CancelSeek()
    {
        seeking = false;
        if (PositionSlider.IsMouseCaptured) PositionSlider.ReleaseMouseCapture();
    }
    private void Volume_Changed(object sender, RoutedPropertyChangedEventArgs<double> e)
    {
        if (updating) return;
        settings.Volume = VolumeSlider.Value;
        player?.SetVolume(settings.Volume);
    }
    private void Volume_Wheel(object sender, MouseWheelEventArgs e)
    {
        VolumeSlider.Value = Math.Clamp(VolumeSlider.Value + Math.Sign(e.Delta), 0, 100);
        e.Handled = true;
    }
    private void LoadSubtitles_Click(object sender, RoutedEventArgs e)
    {
        if (player?.State.Loaded != true || currentPath is null ||
            MediaFiles.GetKind(currentPath) != MediaKind.Video) {
            Status = "Open a video before loading subtitles.";
            return;
        }
        var dialog = new Microsoft.Win32.OpenFileDialog {
            Title = "Load subtitles",
            Filter = "Subtitles (*.srt;*.ass)|*.srt;*.ass",
            CheckFileExists = true,
            InitialDirectory = System.IO.Path.GetDirectoryName(currentPath)
        };
        if (dialog.ShowDialog(this) == true) {
            player.Command("sub-add", dialog.FileName, "select");
            SubtitlesMenu.IsChecked = true;
            player.Command("set", "sub-visibility", "yes");
            Status = "Loading subtitles: " + System.IO.Path.GetFileName(dialog.FileName);
        }
    }
    private void SubtitlesVisible_Click(object sender, RoutedEventArgs e)
    {
        SetSubtitlesVisible(((MenuItem)sender).IsChecked);
    }
    private void Mute_Click(object sender, RoutedEventArgs e)
    {
        settings.Muted = !settings.Muted;
        player?.SetMuted(settings.Muted);
        MuteButton.Content = settings.Muted ? "\uE74F" : "\uE767";
    }
    private void Mode_Changed(object sender, SelectionChangedEventArgs e)
    {
        if (!updating && ModeBox.SelectedIndex >= 0) settings.Mode = (PlaybackMode)ModeBox.SelectedIndex;
    }
    private void Fit_Click(object sender, RoutedEventArgs e)
    {
        if (MediaFiles.GetKind(currentPath ?? "") != MediaKind.Image) return;
        settings.ActualSize = false;
        if (currentPath is not null && MediaFiles.GetKind(currentPath) == MediaKind.Image) StartOperation(() => OpenMediaAsync(currentPath));
    }
    private void ActualSize_Click(object sender, RoutedEventArgs e)
    {
        if (MediaFiles.GetKind(currentPath ?? "") != MediaKind.Image) return;
        settings.ActualSize = !settings.ActualSize;
        if (currentPath is not null && MediaFiles.GetKind(currentPath) == MediaKind.Image) StartOperation(() => OpenMediaAsync(currentPath));
    }
    private void HandleInput(string action)
    {
        if (closing) return;
        switch (action) {
            case "controls": ToggleFullscreenControls(); break;
            case "fullscreen": Fullscreen_Click(this, new()); break;
            case "escape": if (IsFullscreen) ExitFullscreen(); break;
            case "pause": PlayPause_Click(this, new()); break;
            case "right": MoveVideo(false); break;
            case "left": MoveVideo(true); break;
            case "next": Navigate(true); break;
            case "previous": Navigate(false); break;
            case "frame-next": StepFrame(false); break;
            case "frame-previous": StepFrame(true); break;
        }
    }
    private void MoveVideo(bool backwards)
    {
        if (player?.State.Paused == true) StepFrame(backwards);
        else Seek(backwards ? -5 : 5);
    }
    private void Window_KeyDown(object sender, KeyEventArgs e)
    {
        if (e.Key == Key.Escape && IsFullscreen) { ExitFullscreen(); e.Handled = true; return; }
        if (e.Key == Key.F11) { Fullscreen_Click(this, new()); e.Handled = true; return; }
        if (ModeBox.IsKeyboardFocusWithin || e.OriginalSource is System.Windows.Controls.Primitives.TextBoxBase) return;
        bool control = Keyboard.Modifiers.HasFlag(ModifierKeys.Control);
        if (!control && e.Key is (Key.Left or Key.Right or Key.Up or Key.Down) &&
            (PositionSlider.IsKeyboardFocusWithin || VolumeSlider.IsKeyboardFocusWithin)) return;
        bool shift = Keyboard.Modifiers.HasFlag(ModifierKeys.Shift);
        if (control && e.Key == Key.O) {
            if (shift) OpenFolder_Click(this, new()); else OpenFile_Click(this, new());
        }
        else if (control && e.Key == Key.N) NewWindow_Click(this, new());
        else if (e.Key == Key.Right) {
            if (control || settings.Kind == MediaKind.Image) Navigate(true); else MoveVideo(false);
        }
        else if (e.Key == Key.Left) {
            if (control || settings.Kind == MediaKind.Image) Navigate(false); else MoveVideo(true);
        }
        else if (e.Key == Key.Space) PlayPause_Click(this, new());
        else if (e.Key == Key.I) Info_Click(this, new());
        else if (e.Key is Key.D0 or Key.NumPad0) Fit_Click(this, new());
        else if (e.Key is Key.D1 or Key.NumPad1) ActualSize_Click(this, new());
        else if (e.Key == Key.OemPeriod) StepFrame(false);
        else if (e.Key == Key.OemComma) StepFrame(true);
        else if (e.Key == Key.F5) Refresh_Click(this, new());
        else if (e.Key == Key.Enter && FolderList.SelectedItem is FolderEntry { IsDirectory: true } entry)
            EnterFolder(entry);
        else return;
        e.Handled = true;
    }
}
