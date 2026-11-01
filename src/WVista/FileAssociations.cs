using System.IO;
using System.Runtime.InteropServices;
using Microsoft.Win32;

namespace WVista;

public static class FileAssociations
{
    public static void Register(string executable)
    {
        executable = Path.GetFullPath(executable);
        if (!File.Exists(executable)) throw new FileNotFoundException("WVista executable was not found.", executable);
        using var classes = Registry.CurrentUser.CreateSubKey(@"Software\Classes", true);
        Register(classes, executable);
        SHChangeNotify(0x08000000, 0, IntPtr.Zero, IntPtr.Zero);
    }

    internal static void Register(RegistryKey classes, string executable)
    {
        const string application = @"Applications\wvista.exe";
        using (var app = classes.CreateSubKey(application)) {
            app.SetValue("FriendlyAppName", "WVista");
            using var command = app.CreateSubKey(@"shell\open\command");
            command.SetValue("", $"\"{executable}\" \"%1\"");
            using var icon = app.CreateSubKey("DefaultIcon");
            icon.SetValue("", $"\"{executable}\",0");
            using var types = app.CreateSubKey("SupportedTypes");
            foreach (string extension in MediaFiles.ImageExtensions.Concat(MediaFiles.VideoExtensions)) {
                types.SetValue(extension, "", RegistryValueKind.String);
                using var associations = classes.CreateSubKey(extension + @"\OpenWithList\wvista.exe");
            }
        }
    }

    [DllImport("shell32.dll")] private static extern void SHChangeNotify(uint eventId, uint flags, IntPtr first, IntPtr second);
}
