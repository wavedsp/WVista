using System.IO;
using System.Text.Json;
using System.Windows;

namespace WVista;

public partial class App : Application
{
    internal bool StartMainWindow { get; init; } = true;
    protected override void OnStartup(StartupEventArgs e)
    {
        base.OnStartup(e);
        if (!StartMainWindow) return;
        string? file = null;
        string settingsDirectory = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".wvista");
        try {
            for (int i = 0; i < e.Args.Length; i++) {
                if (e.Args[i] == "--settings-dir") {
                    if (++i == e.Args.Length) throw new ArgumentException("--settings-dir requires a directory.");
                    settingsDirectory = Path.GetFullPath(e.Args[i]);
                }
                else if (file is null) file = Path.GetFullPath(e.Args[i]);
                else throw new ArgumentException("Open one file or folder per WVista instance.");
            }
            var store = new SettingsStore(settingsDirectory);
            var settings = store.Load();
            Appearance.Apply(settings.Theme, settings.Accent);
            var window = new MainWindow(store, settings, file);
            MainWindow = window;
            window.Show();
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or JsonException or InvalidDataException or ArgumentException or NotSupportedException) {
            MessageBox.Show($"WVista could not start.\n\n{ex.Message}", "WVista", MessageBoxButton.OK, MessageBoxImage.Error);
            Shutdown(1);
        }
    }
}
