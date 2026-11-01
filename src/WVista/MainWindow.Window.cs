using System.ComponentModel;
using System.IO;
using System.Runtime.InteropServices;
using System.Text.Json;
using System.Windows;
using System.Windows.Input;
using System.Windows.Interop;

namespace WVista;

public partial class MainWindow
{
    private WindowState previousWindowState;
    private Rect previousBounds;
    public bool IsFullscreen { get; private set; }
    private MediaKind windowKind;
    private readonly HashSet<MediaKind> changedWindows = [];

    private void RememberWindowPlacement()
    {
        Rect bounds = IsFullscreen ? previousBounds : RestoreBounds;
        if (bounds.IsEmpty) return;
        bool maximized = (IsFullscreen ? previousWindowState : WindowState) == WindowState.Maximized;
        var placement = new ViewerWindowPlacement(bounds.Left, bounds.Top,
            Math.Max(MinWidth, bounds.Width), Math.Max(MinHeight, bounds.Height), maximized);
        if (!placement.IsValid) return;
        if (windowKind == MediaKind.Image) settings.ImageWindow = placement;
        else settings.VideoWindow = placement;
        changedWindows.Add(windowKind);
    }

    private void RestoreWindowPlacement()
    {
        var placement = windowKind == MediaKind.Image ? settings.ImageWindow : settings.VideoWindow;
        var desktop = new Rect(SystemParameters.VirtualScreenLeft, SystemParameters.VirtualScreenTop,
            SystemParameters.VirtualScreenWidth, SystemParameters.VirtualScreenHeight);
        var bounds = placement is null ? new Rect(0, 0, 1180, 780)
            : new Rect(placement.Left, placement.Top, placement.Width, placement.Height);
        var visible = Rect.Intersect(bounds, desktop);
        bool onScreen = placement is not null && visible.Width >= 100 && visible.Height >= 100;
        if (!onScreen) bounds.Location = new Point(desktop.Left + Math.Max(0, (desktop.Width - bounds.Width) / 2),
            desktop.Top + Math.Max(0, (desktop.Height - bounds.Height) / 2));
        WindowState state = placement?.Maximized != false ? WindowState.Maximized : WindowState.Normal;
        if (IsFullscreen) {
            previousBounds = bounds;
            previousWindowState = state;
            return;
        }
        WindowState = WindowState.Normal;
        WindowStartupLocation = WindowStartupLocation.Manual;
        Left = bounds.Left;
        Top = bounds.Top;
        Width = bounds.Width;
        Height = bounds.Height;
        WindowState = state;
    }

    internal void EnterFullscreen()
    {
        if (IsFullscreen) return;
        previousWindowState = WindowState;
        previousBounds = RestoreBounds;
        IsFullscreen = true;
        MainMenu.Visibility = StatusLine.Visibility = FolderPanel.Visibility = PanelDivider.Visibility = Visibility.Collapsed;
        FolderColumn.MinWidth = 0;
        FolderColumn.Width = new GridLength(0);
        DividerColumn.Width = new GridLength(0);
        MainPanels.Margin = new Thickness(0);
        ViewPanel.BorderThickness = new Thickness(0);
        ControlsDock.Children.Remove(ControlsPanel);
        FullscreenControls.Child = ControlsPanel;
        ControlsPanel.DataContext = this;
        WindowState = WindowState.Normal;
        WindowStyle = WindowStyle.None;
        ResizeMode = ResizeMode.NoResize;
        var handle = new WindowInteropHelper(this).Handle;
        var monitor = new MonitorInfo { Size = Marshal.SizeOf<MonitorInfo>() };
        if (!GetMonitorInfo(MonitorFromWindow(handle, 2), ref monitor))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        if (!SetWindowPos(handle, IntPtr.Zero, monitor.Monitor.Left, monitor.Monitor.Top,
            monitor.Monitor.Right - monitor.Monitor.Left, monitor.Monitor.Bottom - monitor.Monitor.Top, 0x0034))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        FullscreenControls.IsOpen = false;
    }

    internal void ExitFullscreen()
    {
        if (!IsFullscreen) return;
        FullscreenControls.IsOpen = false;
        FullscreenControls.Child = null;
        ControlsPanel.Width = double.NaN;
        ControlsDock.Children.Add(ControlsPanel);
        IsFullscreen = false;
        WindowStyle = WindowStyle.SingleBorderWindow;
        ResizeMode = ResizeMode.CanResize;
        WindowState = WindowState.Normal;
        if (!previousBounds.IsEmpty && previousBounds.Width > 0 && previousBounds.Height > 0) {
            Left = previousBounds.Left;
            Top = previousBounds.Top;
            Width = previousBounds.Width;
            Height = previousBounds.Height;
        }
        WindowState = previousWindowState == WindowState.Minimized ? WindowState.Maximized : previousWindowState;
        MainMenu.Visibility = StatusLine.Visibility = FolderPanel.Visibility = PanelDivider.Visibility = Visibility.Visible;
        FolderColumn.MinWidth = 170;
        FolderColumn.Width = new GridLength(settings.SidebarWidth);
        DividerColumn.Width = new GridLength(7);
        MainPanels.Margin = new Thickness(8);
        ViewPanel.BorderThickness = new Thickness(1);
        Focus();
    }

    private void PositionFullscreenControls()
    {
        if (!IsFullscreen) return;
        ControlsPanel.Width = Math.Max(610, ViewPanel.ActualWidth);
        ControlsPanel.Measure(new Size(ControlsPanel.Width, double.PositiveInfinity));
        FullscreenControls.VerticalOffset = -ControlsPanel.DesiredSize.Height;
    }
    private void ToggleFullscreenControls()
    {
        if (!IsFullscreen) return;
        PositionFullscreenControls();
        FullscreenControls.IsOpen = !FullscreenControls.IsOpen;
    }
    private void Fullscreen_Click(object sender, RoutedEventArgs e)
    {
        if (IsFullscreen) ExitFullscreen(); else EnterFullscreen();
    }
    private void Image_Click(object sender, MouseButtonEventArgs e)
    {
        if (e.ClickCount == 2) Fullscreen_Click(sender, e);
        else ToggleFullscreenControls();
    }
    private void Info_Click(object sender, RoutedEventArgs e)
    {
        settings.InfoExpanded = !settings.InfoExpanded;
        UpdateInfoVisibility();
    }
    private void UpdateInfoVisibility()
    {
        InfoLines.Visibility = settings.InfoExpanded ? Visibility.Visible : Visibility.Collapsed;
        InfoButton.Content = settings.InfoExpanded ? "\uE70D" : "\uE70E";
        InfoButton.ToolTip = settings.InfoExpanded ? "Hide file information (I)" : "Show file information (I)";
        if (IsFullscreen) PositionFullscreenControls();
    }

    private async void Window_Closing(object? sender, CancelEventArgs e)
    {
        if (closeReady) return;
        e.Cancel = true;
        if (closing) return;
        closing = true;
        CancelSeek();
        timer.Stop();
        resizeTimer.Stop();
        FullscreenControls.IsOpen = false;
        RememberCurrent();
        settings.LastFile = currentPath;
        settings.LastFolder = folder?.Path;
        if (!IsFullscreen) settings.SidebarWidth = FolderColumn.ActualWidth;
        var videoState = player?.State;
        settings.Position = videoState is not null && videoState.Path == currentPath ? videoState.Position : 0;
        folderCancellation.Cancel();
        mediaCancellation.Cancel();
        prefetchCancellation.Cancel();
        metadataCancellation.Cancel();
        try {
            RememberWindowPlacement();
            store.Save(settings, changedWindows);
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException) {
            MessageBox.Show(this, $"WVista could not save its last-view settings.\n\n{ex.Message}",
                "WVista", MessageBoxButton.OK, MessageBoxImage.Error);
        }
        try {
            await CurrentOperation;
            await prefetch;
            await metadataLoading;
            if (player is not null) await player.DisposeAsync();
        }
        catch (Exception ex) when (ex is InvalidOperationException or OperationCanceledException) {
            MessageBox.Show(this, $"The media engine did not shut down normally.\n\n{ex.Message}",
                "WVista", MessageBoxButton.OK, MessageBoxImage.Error);
        }
        images.Clear();
        folderCancellation.Dispose();
        mediaCancellation.Dispose();
        prefetchCancellation.Dispose();
        metadataCancellation.Dispose();
        closeReady = true;
        _ = Dispatcher.BeginInvoke(() => Close());
    }

    [StructLayout(LayoutKind.Sequential)]
    private struct NativeRect { public int Left, Top, Right, Bottom; }
    [StructLayout(LayoutKind.Sequential)]
    private struct MonitorInfo { public int Size; public NativeRect Monitor; public NativeRect Work; public uint Flags; }
    [DllImport("user32.dll")] private static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);
    [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);
    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
}
