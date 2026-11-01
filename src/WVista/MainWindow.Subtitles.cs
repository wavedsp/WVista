using System.Globalization;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;

namespace WVista;

public partial class MainWindow
{
    private IReadOnlyList<SubtitleTrack> subtitleTracks = [];
    private string? subtitlePath;
    private string? subtitleTrackCount;

    private void Transport_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        double needed = TransportButtons.DesiredSize.Width + PlaybackOptions.DesiredSize.Width + 8;
        Grid.SetRow(PlaybackOptions, TransportLayout.ActualWidth < needed ? 1 : 0);
    }

    private void UpdateSubtitleControls()
    {
        bool image = MediaFiles.GetKind(currentPath ?? "") == MediaKind.Image;
        ActualSizeButton.IsEnabled = ActualSizeMenu.IsEnabled = FitButton.IsEnabled = FitMenu.IsEnabled = image;
        bool loaded = !mediaFailed && !image && player?.State is { Loaded: true } state && state.Path == currentPath;
        string? path = loaded ? currentPath : null;
        string? count = loaded ? player!.Property("track-list/count") : null;
        if (path != subtitlePath || count != subtitleTrackCount) {
            subtitlePath = path;
            subtitleTrackCount = count;
            subtitleTracks = loaded ? player!.ReadSubtitleTracks() : [];
            if (SubtitleTracksButton.ContextMenu is { } menu) menu.IsOpen = false;
        }
        bool available = loaded && subtitleTracks.Count > 0;
        SubtitlesButton.IsEnabled = SubtitleTracksButton.IsEnabled = SubtitlesMenu.IsEnabled = available;
        bool visible = available && player!.Property("sub-visibility") == "yes" && player.Property("sid") != "no";
        if (loaded) SubtitlesMenu.IsChecked = visible;
        SubtitlesButton.ToolTip = !available ? "No subtitles available" : visible ? "Turn subtitles off" : "Turn subtitles on";
        SubtitlesButton.SetResourceReference(ForegroundProperty, visible ? "AccentText" : "Muted");
        System.Windows.Automation.AutomationProperties.SetItemStatus(SubtitlesButton, visible ? "On" : "Off");
    }

    private void SetSubtitlesVisible(bool visible)
    {
        UpdateSubtitleControls();
        if (!SubtitlesButton.IsEnabled || player is null) return;
        if (visible && player.Property("sid") == "no")
            player.Command("set", "sid", subtitleTracks[0].Id.ToString(CultureInfo.InvariantCulture));
        SubtitlesMenu.IsChecked = visible;
        player.Command("set", "sub-visibility", visible ? "yes" : "no");
    }

    private void SubtitlesToggle_Click(object sender, RoutedEventArgs e)
    {
        UpdateSubtitleControls();
        SetSubtitlesVisible(!SubtitlesMenu.IsChecked);
        PlayButton.Focus();
    }

    private void SubtitleTracks_Click(object sender, RoutedEventArgs e)
    {
        UpdateSubtitleControls();
        if (!SubtitleTracksButton.IsEnabled || player is null) return;
        var menu = new ContextMenu { PlacementTarget = SubtitleTracksButton, Placement = PlacementMode.Bottom };
        string? path = currentPath;
        foreach (var track in player.ReadSubtitleTracks()) {
            string title = string.IsNullOrWhiteSpace(track.Title) ? $"Subtitle {track.Id}" : track.Title;
            if (!string.IsNullOrWhiteSpace(track.Language)) title += $" ({track.Language})";
            if (track.External) title += " [external]";
            var item = new MenuItem {
                Header = new TextBlock { Text = title },
                IsCheckable = true, IsChecked = track.Selected && SubtitlesMenu.IsChecked, Tag = track.Id
            };
            item.Click += (_, _) => {
                if (currentPath != path || player.State.Loaded != true) return;
                player.Command("set", "sid", track.Id.ToString(CultureInfo.InvariantCulture));
                SubtitlesMenu.IsChecked = true;
                player.Command("set", "sub-visibility", "yes");
                PlayButton.Focus();
            };
            menu.Items.Add(item);
        }
        SubtitleTracksButton.ContextMenu = menu;
        menu.IsOpen = true;
    }
}
