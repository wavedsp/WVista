using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Media.Imaging;

namespace WVista;

public sealed class AboutDialog : Window
{
    public AboutDialog(ImageSource icon)
    {
        Title = "About WVista";
        Icon = icon;
        Width = 570;
        SizeToContent = SizeToContent.Height;
        ResizeMode = ResizeMode.NoResize;
        WindowStartupLocation = WindowStartupLocation.CenterOwner;
        ShowInTaskbar = false;
        SetResourceReference(StyleProperty, typeof(Window));
        var panel = new DockPanel { Margin = new Thickness(20) };
        var close = new Button {
            Content = "OK", IsDefault = true, IsCancel = true, MinWidth = 85,
            HorizontalAlignment = HorizontalAlignment.Right, Margin = new Thickness(0, 18, 0, 0)
        };
        close.Click += (_, _) => DialogResult = true;
        DockPanel.SetDock(close, Dock.Bottom);
        panel.Children.Add(close);
        var image = new Image {
            Source = BitmapDecoder.Create(new Uri("pack://application:,,,/wvista;component/wvista.ico"),
                BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad).Frames.Single(f => f.PixelWidth == 64),
            Width = 64, Height = 64, VerticalAlignment = VerticalAlignment.Top, Margin = new Thickness(0, 0, 18, 0)
        };
        System.Windows.Automation.AutomationProperties.SetName(image, "WVista icon");
        DockPanel.SetDock(image, Dock.Left);
        panel.Children.Add(image);
        var text = new StackPanel();
        var version = typeof(AboutDialog).Assembly.GetName().Version
            ?? throw new InvalidOperationException("WVista assembly version is missing.");
        text.Children.Add(new TextBlock { Text = $"WVista {version.ToString(3)}", FontSize = 22, FontWeight = FontWeights.SemiBold });
        text.Children.Add(new TextBlock { Text = "WaveDSP folder-focused image and video viewer", Margin = new Thickness(0, 3, 0, 16),
            TextWrapping = TextWrapping.Wrap });
        text.Children.Add(new TextBlock {
            Text = "libmpv + bundled FFmpeg codecs; Magick.NET HDRI + libheif images.\n" +
                "Output: SDR sRGB. HDR display output is not enabled.\n\n" +
                "F11: fullscreen. Esc: main window. Left/Right: images or video seek.\n" +
                "Ctrl+Left/Right: previous/next file. Period/comma: video frame stepping.",
            TextWrapping = TextWrapping.Wrap
        });
        text.Children.Add(new TextBlock {
            Text = "Third-party licenses and source locations are in the licenses folder.",
            TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 16, 0, 0)
        });
        panel.Children.Add(text);
        Content = panel;
    }
}
