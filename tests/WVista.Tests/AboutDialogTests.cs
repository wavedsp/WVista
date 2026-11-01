using System.IO;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using WVista;

internal static partial class Program
{
    private static async Task TestAboutAsync(MainWindow window)
    {
        foreach (AppTheme theme in new[] { AppTheme.Light, AppTheme.Dark }) {
            Appearance.Apply(theme, AccentScheme.Purple);
            var completion = new TaskCompletionSource();
            _ = window.Dispatcher.BeginInvoke(async () => {
                try {
                    var dialog = Application.Current.Windows.OfType<AboutDialog>().Single();
                    await WaitAsync(() => dialog.IsLoaded, "About dialog finishes loading");
                    dialog.UpdateLayout();
                    Check(dialog.Owner == window && dialog.Icon == window.Icon && !dialog.ShowInTaskbar,
                        "About is owned by the viewer and uses its app icon without a separate taskbar entry");
                    var labels = Descendants(dialog).OfType<TextBlock>().ToArray();
                    string version = typeof(AboutDialog).Assembly.GetName().Version!.ToString(3);
                    Check(labels.Any(t => t.Text == $"WVista {version}"), "About shows the application assembly version");
                    Check(labels.Any(t => t.Text.Contains("SDR sRGB")) && labels.Any(t => t.Text.Contains("licenses folder")),
                        "About retains media/color information and the third-party license location");
                    var image = Descendants(dialog).OfType<Image>().Single();
                    Check(image.ActualWidth == 64 && image.ActualHeight == 64 &&
                        image.Source is BitmapSource { PixelWidth: 64, PixelHeight: 64 },
                        "About shows a large native-resolution flower-ring app icon");
                    Color background = ((SolidColorBrush)dialog.Background).Color;
                    Check(background == ((SolidColorBrush)Application.Current.Resources["WindowBackground"]).Color &&
                        (theme == AppTheme.Dark ? background.R < 50 : background.R > 200),
                        "About background follows the selected light/dark theme");
                    Check(labels.All(t => t.Foreground is SolidColorBrush brush &&
                        brush.Color == ((SolidColorBrush)Application.Current.Resources["Text"]).Color),
                        "All About text follows the theme foreground");
                    var button = Descendants(dialog).OfType<Button>().Single(b => Equals(b.Content, "OK"));
                    Check(button.IsDefault && button.IsCancel && button.Background is SolidColorBrush surface &&
                        surface.Color == ((SolidColorBrush)Application.Current.Resources["Surface"]).Color,
                        "About OK button is themed and supports Enter/Escape");
                    var capture = new RenderTargetBitmap((int)dialog.ActualWidth, (int)dialog.ActualHeight, 96, 96, PixelFormats.Pbgra32);
                    capture.Render(dialog);
                    Point iconPosition = image.TranslatePoint(new Point(), dialog);
                    byte[] pixels = new byte[64 * 64 * 4];
                    capture.CopyPixels(new Int32Rect((int)iconPosition.X, (int)iconPosition.Y, 64, 64), pixels, 64 * 4, 0);
                    Check(Enumerable.Range(0, 64 * 64).Count(i =>
                        Math.Max(pixels[i * 4], Math.Max(pixels[i * 4 + 1], pixels[i * 4 + 2])) -
                        Math.Min(pixels[i * 4], Math.Min(pixels[i * 4 + 1], pixels[i * 4 + 2])) > 100) > 100,
                        "Rendered About contains the colorful app icon rather than an empty image");
                    string preview = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\..\..\artifacts\previews"));
                    Directory.CreateDirectory(preview);
                    var encoder = new PngBitmapEncoder();
                    encoder.Frames.Add(BitmapFrame.Create(capture));
                    using (var file = File.Create(Path.Combine(preview, $"about-{theme.ToString().ToLowerInvariant()}.png")))
                        encoder.Save(file);
                    Click(button);
                    completion.SetResult();
                }
                catch (Exception ex) {
                    completion.SetException(ex);
                    Application.Current.Windows.OfType<AboutDialog>().FirstOrDefault()?.Close();
                }
            });
            window.MainMenu.Items.OfType<MenuItem>().Single(m => Equals(m.Header, "_Help"))
                .Items.OfType<MenuItem>().Single(m => Equals(m.Header, "_About WVista"))
                .RaiseEvent(new RoutedEventArgs(MenuItem.ClickEvent));
            await completion.Task;
            Check(!Application.Current.Windows.OfType<AboutDialog>().Any(), "OK closes the modal About dialog");
        }
        Appearance.Apply(AppTheme.Dark, AccentScheme.Blue);
    }
}
