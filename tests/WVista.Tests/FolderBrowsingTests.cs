using System.IO;
using System.Windows;
using System.Windows.Input;
using WVista;

internal static partial class Program
{
    private static async Task TestImageFolderBrowsingAsync()
    {
        string pictures = Path.Combine(root, "auto-open pictures");
        string nested = Path.Combine(pictures, "0 subfolder");
        string empty = Path.Combine(root, "empty pictures");
        string explicitFolder = Path.Combine(root, "explicit picture target");
        Directory.CreateDirectory(nested);
        Directory.CreateDirectory(empty);
        Directory.CreateDirectory(explicitFolder);
        string first = Path.Combine(pictures, "image2.png");
        string second = Path.Combine(pictures, "image10.png");
        File.Copy(Path.Combine(root, "image2.png"), first);
        File.Copy(Path.Combine(root, "image10.png"), second);
        File.Copy(Path.Combine(root, "image1.png"), Path.Combine(nested, "image1.png"));
        string videosFolder = Path.Combine(root, "video folder without selection");
        Directory.CreateDirectory(videosFolder);
        File.Copy(Path.Combine(root, "h264.mp4"), Path.Combine(videosFolder, "video1.mp4"));
        var window = new MainWindow(new SettingsStore(Path.Combine(root, "folder browsing settings")),
            new ViewerSettings { VideoTabs = [videosFolder, null, null] }, pictures);
        windows.Add(window);
        window.Show();
        await WaitAsync(() => window.CurrentPath == first && window.DisplayedImage is not null,
            "Launching an image folder automatically displays its first naturally sorted file");
        Check(window.FolderList.SelectedItem is FolderEntry { IsDirectory: false } entry && entry.Path == first,
            "Automatic first-picture display also selects the corresponding file row, not a subfolder or parent");
        Check(window.PlaybackState == "Image", "Automatic first-picture display does not start a slideshow");
        await window.OpenPathAsync(second);
        File.WriteAllText(Path.Combine(pictures, "image1.jpg"), "Invalid image that must not replace a selected file on refresh.");
        SendKey(window, Key.F5);
        await window.CurrentOperation;
        Check(window.CurrentPath == second && window.DisplayedImage is not null && window.PlaybackState == "Image",
            "Refresh preserves the selected picture without opening the first file before it");
        await window.OpenPathAsync(empty);
        Check(window.CurrentPath is null && window.DisplayedImage is null && window.FolderList.SelectedItem is null &&
            window.ViewMessage.Text == "No image files in this folder.",
            "An empty image folder keeps the empty-folder message and clears the preceding picture");
        await window.OpenPathAsync(nested);
        Check(window.CurrentPath == Path.Combine(nested, "image1.png") && window.DisplayedImage is not null,
            "Browsing another image folder immediately displays its first picture");
        File.WriteAllText(Path.Combine(explicitFolder, "image1.jpg"), "Invalid first image that must not open before an explicit target.");
        string target = Path.Combine(explicitFolder, "image2.png");
        File.Copy(Path.Combine(root, "image2.png"), target);
        await window.OpenPathAsync(target);
        Check(window.CurrentPath == target && window.DisplayedImage is not null && window.PlaybackState == "Image",
            "Opening a specific picture in a different folder never decodes the folder's first picture instead");
        Click(window.VideosButton);
        await window.CurrentOperation;
        await WaitAsync(() => window.CurrentPath == Path.Combine(videosFolder, "video1.mp4") &&
            window.Player?.State is { Loaded: true, Paused: true },
            "Entering a video folder selects its first video and loads it paused");
        await Task.Delay(300);
        Check(window.Player?.State.Paused == true, "A video selected by entering its folder does not start playing by itself");
        window.Close();
        await WaitAsync(() => !window.IsVisible, "Folder browsing test window closes normally");
    }

    private static void TestFolderMemory()
    {
        var settings = new ViewerSettings();
        string tabFolder = Path.Combine(root, "memory tab");
        settings.ImageTabs[1] = tabFolder;
        FolderTabs.Remember(settings, MediaKind.Image, Path.Combine(tabFolder, "kept.png"));
        for (int i = 0; i < FolderTabs.MaxFolderMemory + 5; i++)
            FolderTabs.Remember(settings, MediaKind.Image, Path.Combine(root, $"memory {i}", "a.png"));
        Check(settings.FolderMemory!.Count == FolderTabs.MaxFolderMemory, "At most 200 folders are remembered");
        Check(FolderTabs.Recall(settings, MediaKind.Image, tabFolder)?.File == Path.Combine(tabFolder, "kept.png"),
            "A folder tab's remembered file is never evicted");
        Check(FolderTabs.Recall(settings, MediaKind.Image, Path.Combine(root, "memory 0")) is null &&
            FolderTabs.Recall(settings, MediaKind.Image, Path.Combine(root, $"memory {FolderTabs.MaxFolderMemory + 4}")) is not null,
            "The oldest folder memory is evicted first");
        FolderTabs.Remember(settings, MediaKind.Video, Path.Combine(tabFolder, "clip.mp4"), 4.5);
        Check(FolderTabs.Recall(settings, MediaKind.Video, tabFolder)?.Position == 4.5 &&
            FolderTabs.Recall(settings, MediaKind.Image, tabFolder)?.File.EndsWith("kept.png") == true,
            "Image and video selections of one folder are remembered separately, with the video position");
        string[] files = [@"C:\f\a1.png", @"C:\f\a3.png", @"C:\f\a10.png"];
        Check(FolderTabs.ResumeTarget(files, @"C:\f\a3.png") == files[1] && FolderTabs.ResumeTarget(files, null) == files[0] &&
            FolderTabs.ResumeTarget(files, @"C:\f\a2.png") == files[1] && FolderTabs.ResumeTarget(files, @"C:\f\b.png") == files[2] &&
            FolderTabs.ResumeTarget([], @"C:\f\a2.png") is null,
            "A deleted remembered file resumes the file now sorted in its place");

        string directory = Path.Combine(root, "legacy folder settings");
        Directory.CreateDirectory(directory);
        string legacyFile = Path.Combine(root, "image1.png");
        File.WriteAllText(Path.Combine(directory, "settings.json"), System.Text.Json.JsonSerializer.Serialize(
            new { LastFile = legacyFile, LastFolder = root, Kind = 0, Position = 0 }));
        var legacy = new SettingsStore(directory).Load();
        Check(legacy.ImageTabs.Length == FolderTabs.Count && legacy.ImageTabs[0] == root && legacy.ImageTab == 0 &&
            FolderTabs.Recall(legacy, MediaKind.Image, root)?.File == legacyFile,
            "Settings from before folder tabs make the last folder the first tab and remember its last file");
        var store = new SettingsStore(directory);
        store.Save(settings);
        var saved = store.Load();
        Check(saved.ImageTabs[1] == tabFolder && saved.FolderMemory!.Count == FolderTabs.MaxFolderMemory,
            "Folder tabs and folder memory persist");
        File.WriteAllText(Path.Combine(directory, "settings.json"), """{ "ImageTab": 3 }""");
        try {
            store.Load();
            Check(false, "An out-of-range folder tab is rejected");
        }
        catch (InvalidDataException) { }
    }

    private static async Task TestFolderTabsAsync()
    {
        string tabA = Path.Combine(root, "tab A pictures");
        string sub = Path.Combine(tabA, "sub");
        string tabB = Path.Combine(root, "tab B pictures");
        string noMedia = Path.Combine(root, "tab no media");
        string clips = Path.Combine(root, "tab videos");
        foreach (string directory in new[] { sub, tabB, Path.Combine(noMedia, "z child"), Path.Combine(noMedia, "a child"), clips })
            Directory.CreateDirectory(directory);
        File.Copy(Path.Combine(root, "image2.png"), Path.Combine(tabA, "image2.png"));
        File.Copy(Path.Combine(root, "image10.png"), Path.Combine(tabA, "image10.png"));
        File.Copy(Path.Combine(root, "image1.png"), Path.Combine(sub, "image1.png"));
        File.Copy(Path.Combine(root, "image1.png"), Path.Combine(tabB, "image1.png"));
        File.Copy(Path.Combine(root, "h264.mp4"), Path.Combine(clips, "video1.mp4"));
        File.Copy(Path.Combine(root, "h264.mp4"), Path.Combine(clips, "video2.mp4"));
        var store = new SettingsStore(Path.Combine(root, "folder tab settings"));
        var settings = new ViewerSettings { ImageTabs = [tabA, tabB, null], VideoTabs = [clips, null, null], FolderMemory = [] };
        FolderTabs.Remember(settings, MediaKind.Image, Path.Combine(tabA, "image10.png"));
        FolderTabs.Remember(settings, MediaKind.Video, Path.Combine(clips, "video2.mp4"), 1.0);
        var window = new MainWindow(store, settings);
        windows.Add(window);
        window.Show();
        await WaitAsync(() => window.CurrentPath == Path.Combine(tabA, "image10.png") && window.DisplayedImage is not null,
            "Launching without a path opens the active folder tab and its remembered file");
        Check(window.FolderTab0.IsChecked == true && window.FolderTab0.Content as string == "tab A pictures" &&
            window.FolderTab1.Content as string == "tab B pictures" && window.FolderTab2.ToolTip as string == FolderTabs.DefaultFolder(MediaKind.Image),
            "Three folder tabs show their folder names; an unset tab uses the Pictures folder");
        Check(window.ImagesButton.Tag as string == "Active" && window.VideosButton.Tag is null, "The kind switch marks Images active");

        window.FolderTab1.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        await window.CurrentOperation;
        await WaitAsync(() => window.CurrentPath == Path.Combine(tabB, "image1.png") && window.DisplayedImage is not null,
            "Switching tabs opens the other tab's folder and selects its first file");
        Check(window.FolderPath == tabB && window.FolderTab1.IsChecked == true && window.Settings.ImageTab == 1, "The clicked tab becomes active");
        window.FolderTab0.RaiseEvent(new RoutedEventArgs(System.Windows.Controls.Primitives.ButtonBase.ClickEvent));
        await window.CurrentOperation;
        await WaitAsync(() => window.CurrentPath == Path.Combine(tabA, "image10.png") && window.DisplayedImage is not null,
            "Returning to a tab reselects its remembered file");

        window.FolderList.SelectedItem = window.Entries.Single(e => e.Path == sub);
        SendKey(window, Key.Enter);
        await window.CurrentOperation;
        await WaitAsync(() => window.CurrentPath == Path.Combine(sub, "image1.png") && window.DisplayedImage is not null,
            "Entering a folder selects its first file");
        Check(window.FolderList.SelectedItem is FolderEntry { IsParent: false, IsDirectory: false }, "Entering a folder never selects \"..\"");
        Check(window.Settings.ImageTabs[0] == sub, "Browsing changes the active tab's folder");
        window.FolderList.SelectedItem = window.Entries.Single(e => e.IsParent);
        SendKey(window, Key.Enter);
        await window.CurrentOperation;
        Check(window.FolderPath == tabA && window.CurrentPath == Path.Combine(sub, "image1.png") && window.DisplayedImage is not null,
            "Going up keeps the current file on screen");
        Check(window.FolderList.SelectedItem is FolderEntry { IsDirectory: true } left && left.Path == sub,
            "Going up selects the folder that was left");

        await window.OpenPathAsync(noMedia);
        Check(window.CurrentPath is null && window.FolderList.SelectedItem is FolderEntry { IsParent: false } first && first.Name == "a child",
            "A folder without media selects its first subfolder instead of \"..\"");

        Click(window.VideosButton);
        await window.CurrentOperation;
        await WaitAsync(() => window.CurrentPath == Path.Combine(clips, "video2.mp4") &&
            window.Player?.State is { Loaded: true, Paused: true } state && state.Position >= 0.9,
            "Switching to videos resumes the remembered video paused at its saved position");
        Check(window.VideosButton.Tag as string == "Active" && window.FolderTab0.Content as string == "tab videos",
            "Video tabs are separate from image tabs");
        Click(window.ImagesButton);
        await window.CurrentOperation;
        Check(window.FolderPath == noMedia && window.ImagesButton.Tag as string == "Active", "Switching back to images returns to the image tab's folder");
        window.Close();
        await WaitAsync(() => !window.IsVisible, "Folder tab test window closes");
        var saved = store.Load();
        Check(saved.ImageTabs[0] == noMedia && saved.ImageTabs[1] == tabB && saved.VideoTabs[0] == clips &&
            FolderTabs.Recall(saved, MediaKind.Image, sub)?.File == Path.Combine(sub, "image1.png") &&
            FolderTabs.Recall(saved, MediaKind.Video, clips)?.File == Path.Combine(clips, "video2.mp4"),
            "Folder tabs and per-folder selections persist when the window closes");
    }
}
