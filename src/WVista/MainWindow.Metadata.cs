using System.IO;
using System.Windows;
using ImageMagick;

namespace WVista;

public partial class MainWindow
{
    private string? metadataPath;
    private string? metadataIdentity;
    private CancellationTokenSource metadataCancellation = new();
    private Task metadataLoading = Task.CompletedTask;
    internal Task MetadataLoading => metadataLoading;

    private void Metadata_Expanded(object sender, RoutedEventArgs e) => EnsureMetadata();

    private void ResetMetadata(string? path = null)
    {
        string? identity = null;
        if (path is not null) {
            var file = new FileInfo(path);
            identity = $"{file.FullName}|{file.Length}|{file.LastWriteTimeUtc.Ticks}";
            if (identity == metadataIdentity) return;
        }
        metadataCancellation.Cancel();
        metadataCancellation.Dispose();
        metadataCancellation = new();
        metadataIdentity = identity;
        metadataPath = null;
        MetadataGrid.ItemsSource = null;
        MetadataStatus.Text = "Open a file to read its metadata.";
    }

    private void EnsureMetadata()
    {
        if (!MetadataExpander.IsExpanded || currentPath is null || metadataPath == currentPath || closing) return;
        if (MediaFiles.GetKind(currentPath) == MediaKind.Video && player?.State.Loaded != true) {
            MetadataStatus.Text = "Metadata is available after the video has loaded.";
            return;
        }
        metadataPath = currentPath;
        Task nextLoad = LoadMetadataAsync(currentPath, metadataCancellation.Token);
        metadataLoading = metadataLoading.IsCompleted ? nextLoad : Task.WhenAll(metadataLoading, nextLoad);
    }

    private async Task LoadMetadataAsync(string path, CancellationToken token)
    {
        MetadataStatus.Text = "Reading metadata...";
        try {
            IReadOnlyList<MediaDetail> details = MediaFiles.GetKind(path) == MediaKind.Image
                ? await Task.Run(() => MediaMetadata.ReadImage(path, token), token)
                : player!.ReadMetadata();
            token.ThrowIfCancellationRequested();
            if (closing || currentPath != path) return;
            var file = new FileInfo(path);
            MetadataGrid.ItemsSource = new[] {
                new MediaDetail("File / Path", file.FullName),
                new MediaDetail("File / Size", $"{file.Length:N0} bytes"),
                new MediaDetail("File / Modified", file.LastWriteTime.ToString("yyyy-MM-dd HH:mm:ss"))
            }.Concat(details).ToArray();
            MetadataStatus.Text = $"{details.Count:N0} metadata fields. Values can be selected and copied.";
            if (IsFullscreen) PositionFullscreenControls();
        }
        catch (OperationCanceledException) { }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or MagickException or
            InvalidOperationException or NotSupportedException or System.Xml.XmlException) {
            if (!token.IsCancellationRequested && !closing && currentPath == path)
                MetadataStatus.Text = "Could not read metadata: " + ex.Message;
        }
    }
}
