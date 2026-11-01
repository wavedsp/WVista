using System.Diagnostics;
using System.IO;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using ImageMagick;
using Microsoft.Win32;
using WVista;

internal static partial class Program
{
    private static int assertions;
    private static bool testMouse = true;
    private static string root = "";
    private static readonly List<string> bindingErrors = [];
    private static readonly List<string> videos = [];
    private static readonly List<MainWindow> windows = [];

    [STAThread]
    private static int Main(string[] args)
    {
        var app = new App { StartMainWindow = false };
        app.InitializeComponent();
        app.ShutdownMode = ShutdownMode.OnExplicitShutdown;
        SynchronizationContext.SetSynchronizationContext(new DispatcherSynchronizationContext());
        root = Path.Combine(Path.GetTempPath(), "WVistaTests", Guid.NewGuid().ToString("N") + " \u97f3\u9891");
        Directory.CreateDirectory(root);
        var trace = new BindingTrace();
        PresentationTraceSources.DataBindingSource.Listeners.Add(trace);
        testMouse = args is not ["--no-input"];
        Task task = args switch {
            ["--image-benchmark"] => BenchmarkImagesAsync(),
            ["--image-file", var path] => TestImageFileAsync(path),
            [] or ["--no-input"] => RunAsync(),
            _ => Task.FromException(new ArgumentException("Use --image-benchmark, --image-file <path>, or --no-input."))
        };
        var dispatcher = Dispatcher.CurrentDispatcher;
        _ = task.ContinueWith(_ => dispatcher.BeginInvokeShutdown(DispatcherPriority.Background), TaskScheduler.Default);
        Dispatcher.Run();
        try {
            task.GetAwaiter().GetResult();
            Console.WriteLine($"PASS: {assertions} WVista assertions.");
            Directory.Delete(root, true);
            return 0;
        }
        catch (Exception ex) {
            Console.Error.WriteLine(ex);
            Console.Error.WriteLine($"Test data retained at {root}");
            return 1;
        }
        finally { PresentationTraceSources.DataBindingSource.Listeners.Remove(trace); }
    }

    private static async Task RunAsync()
    {
        await Task.Yield();
        try {
            await CreateFixturesAsync();
            TestSettingsAndAssociations();
            TestIcon();
            TestNavigation();
            await TestImagesAsync();
            await TestHeicAsync();
            await TestVideoAsync();
            await TestImageFolderBrowsingAsync();
            TestFolderMemory();
            await TestFolderTabsAsync();
            await TestWindowsAsync();
            await TestWindowPlacementsAsync();
            Check(bindingErrors.Count == 0, "No WPF binding errors: " + string.Join("\n", bindingErrors));
        }
        finally {
            foreach (var window in windows.ToArray()) {
                if (window.IsVisible) {
                    window.Close();
                    await WaitAsync(() => !window.IsVisible, "Test window closes", 15000);
                }
            }
        }
    }

    private static void TestIcon()
    {
        var icon = BitmapDecoder.Create(new Uri("pack://application:,,,/wvista;component/wvista.ico"),
            BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.OnLoad);
        Check(icon.Frames.Select(f => f.PixelWidth).Order().SequenceEqual(new[] { 16, 20, 24, 32, 40, 48, 64, 96, 128, 256 }),
            "Application icon includes small, taskbar and high-DPI frames");
        foreach (var frame in icon.Frames) {
            var bitmap = new FormatConvertedBitmap(frame, PixelFormats.Bgra32, null, 0);
            byte[] pixel = new byte[4];
            bitmap.CopyPixels(new Int32Rect(0, 0, 1, 1), pixel, 4, 0);
            Check(pixel[3] == 0, $"Flower-ring icon has a transparent exterior at {frame.PixelWidth}px");
        }
        var image = new FormatConvertedBitmap(icon.Frames.Single(f => f.PixelWidth == 64), PixelFormats.Bgra32, null, 0);
        Color Pixel(int x, int y)
        {
            byte[] pixel = new byte[4];
            image.CopyPixels(new Int32Rect(x, y, 1, 1), pixel, 4, 0);
            return Color.FromArgb(pixel[3], pixel[2], pixel[1], pixel[0]);
        }
        Color green = Pixel(14, 14), orange = Pixel(50, 14), red = Pixel(50, 50), blue = Pixel(14, 50);
        Check(green.G > green.R * 1.3 && green.G > green.B * 1.3 &&
            orange.R > 200 && orange.R > orange.G * 1.1 && orange.G > orange.B * 1.2 &&
            red.R > red.G * 1.5 && red.R > red.B * 1.5 &&
            blue.B > blue.R * 1.4 && blue.B > blue.G * 1.2,
            "Flower icon uses the same green, light-orange, red and blue ring as WPlayer");
        Color coralFlower = Pixel(39, 17), blueFlower = Pixel(22, 23), purpleFlower = Pixel(32, 36);
        Check(coralFlower.R > coralFlower.G * 1.1 && coralFlower.R > coralFlower.B * 1.1,
            "Upper flower has coordinated coral-red petals");
        Check(blueFlower.B > blueFlower.R * 1.1 && blueFlower.B > blueFlower.G * 1.05,
            "Left flower has coordinated blue petals");
        Check(purpleFlower.R > purpleFlower.G * 1.2 && purpleFlower.B > purpleFlower.G * 1.2,
            "Front flower has coordinated purple petals");
        Color clearedGrass = Pixel(25, 49);
        Check(clearedGrass.R < 50 && clearedGrass.G < 50 && clearedGrass.B < 50,
            "Tall grass is removed beneath the compact three-flower cluster");
    }

    private static void Check(bool condition, string message)
    {
        assertions++;
        if (!condition) throw new InvalidOperationException($"Assertion {assertions}: {message}");
    }
    private static async Task WaitAsync(Func<bool> condition, string message, int timeout = 12000)
    {
        var watch = Stopwatch.StartNew();
        while (!condition() && watch.ElapsedMilliseconds < timeout) await Task.Delay(25);
        Check(condition(), message);
    }
    private static async Task CreateFixturesAsync()
    {
        Directory.CreateDirectory(Path.Combine(root, "child folder"));
        foreach (string name in new[] { "image10.png", "image2.png", "image1.png" }) {
            using var image = new MagickImage(new MagickColor("#C04020"), 320, 180);
            image.Write(Path.Combine(root, name));
        }
        foreach (var (name, format) in new[] { ("photo.jpg", MagickFormat.Jpeg), ("photo.bmp", MagickFormat.Bmp),
            ("photo.webp", MagickFormat.WebP), ("photo.avif", MagickFormat.Avif), ("photo.tiff", MagickFormat.Tiff),
            ("photo.jxl", MagickFormat.Jxl), ("photo.hdr", MagickFormat.Hdr), ("photo.exr", MagickFormat.Exr) }) {
            using var image = new MagickImage(new MagickColor("#2080C0"), 320, 180);
            image.Write(Path.Combine(root, name), format);
        }
        using (var image = new MagickImage(new MagickColor("#80402080"), 80, 40))
            image.Write(Path.Combine(root, "alpha.png"));
        File.Copy(Path.Combine(root, "image1.png"), Path.Combine(root, "mislabeled.jpg"));
        using (var image = new MagickImage(new MagickColor("#806020"), 80, 40)) {
            image.SetProfile(ColorProfiles.AdobeRGB1998);
            var exif = new ExifProfile();
            exif.SetValue(ExifTag.Make, "WaveDSP camera");
            exif.SetValue(ExifTag.Model, "Metadata regression");
            image.SetProfile(exif);
            image.Write(Path.Combine(root, "profile.jpg"));
        }
        using (var image = new MagickImage(new MagickColor("#804020"), 80, 40)) {
            var exif = new ExifProfile();
            exif.SetValue(ExifTag.Orientation, (ushort)6);
            image.SetProfile(exif);
            image.Orientation = ImageMagick.Orientation.RightTop;
            image.Write(Path.Combine(root, "rotated.jpg"));
            image.Write(Path.Combine(root, "rotated.png"));
        }
        File.WriteAllText(Path.Combine(root, "ignore.txt"), "Not media");
        File.WriteAllText(Path.Combine(root, "broken.jpg"), "Not an image");
        File.WriteAllText(Path.Combine(root, "broken.mp4"), "Not a video");
        await Task.Run(() => {
            foreach (var (name, codec, extra) in new[] {
                ("h264.mp4", "libx264", new[] { "-preset", "ultrafast" }),
                ("hevc.mp4", "libx265", new[] { "-preset", "ultrafast", "-x265-params", "pools=1:frame-threads=1:log-level=error" }),
                ("vp8.webm", "libvpx", new[] { "-deadline", "realtime", "-cpu-used", "8" }),
                ("vp9.webm", "libvpx-vp9", new[] { "-deadline", "realtime", "-cpu-used", "8" }),
                ("av1.mp4", "libaom-av1", new[] { "-cpu-used", "8" }),
                ("legacy.wmv", "wmv2", Array.Empty<string>()),
                ("legacy.avi", "mpeg4", Array.Empty<string>()) }) {
                string file = Path.Combine(root, name);
                RunFfmpeg(["-f", "lavfi", "-i", "testsrc2=size=192x108:rate=30:duration=3",
                    "-an", "-c:v", codec, .. extra, "-threads", "1", "-pix_fmt", "yuv420p", file]);
                videos.Add(file);
            }
            RunFfmpeg(["-f", "lavfi", "-i", "testsrc2=size=192x108:rate=30:duration=3", "-an",
                "-c:v", "libx265", "-preset", "ultrafast", "-x265-params",
                "pools=1:frame-threads=1:log-level=error:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:hdr10=1:max-cll=1000,400",
                "-threads", "1", "-pix_fmt", "yuv420p10le", "-color_primaries", "bt2020", "-color_trc", "smpte2084",
                "-colorspace", "bt2020nc", Path.Combine(root, "pq-hdr.mp4")]);
            RunFfmpeg(["-f", "lavfi", "-i", "testsrc2=size=192x108:rate=30:duration=3",
                "-f", "lavfi", "-i", "sine=frequency=440:duration=3", "-c:v", "libx264", "-preset", "ultrafast",
                "-threads", "1", "-c:a", "aac", "-ac", "2", "-shortest", Path.Combine(root, "stereo.mp4")]);
            Directory.CreateDirectory(Path.Combine(root, "control video"));
            RunFfmpeg(["-f", "lavfi", "-i", "testsrc2=size=192x108:rate=30:duration=12",
                "-an", "-c:v", "libx264", "-preset", "ultrafast", "-threads", "1",
                Path.Combine(root, "control video", "controls.mp4")]);
        });
        Console.WriteLine("Created actual image, H.264, HEVC, VP8, VP9, AV1, WMV, AVI and 10-bit PQ video fixtures.");
    }

    private static void RunFfmpeg(string[] arguments)
    {
        var info = new ProcessStartInfo("ffmpeg.exe") {
            UseShellExecute = false, CreateNoWindow = true, RedirectStandardError = true, RedirectStandardOutput = true
        };
        foreach (string argument in new[] { "-hide_banner", "-loglevel", "error", "-y", "-filter_threads", "1" }.Concat(arguments))
            info.ArgumentList.Add(argument);
        using var process = Process.Start(info) ?? throw new IOException("Could not start the existing ffmpeg fixture tool.");
        Task<string> error = process.StandardError.ReadToEndAsync();
        Task<string> output = process.StandardOutput.ReadToEndAsync();
        if (!process.WaitForExit(90000)) {
            process.Kill(true);
            throw new TimeoutException("The test's ffmpeg fixture process timed out.");
        }
        if (process.ExitCode != 0) throw new IOException($"ffmpeg fixture failed: {error.GetAwaiter().GetResult()}");
        output.GetAwaiter().GetResult();
    }

    private static void TestSettingsAndAssociations()
    {
        var store = new SettingsStore(Path.Combine(root, "settings test"));
        var settings = new ViewerSettings { LastFile = Path.Combine(root, "image1.png"), Position = 1.25, InfoExpanded = true, ActualSize = true };
        store.Save(settings);
        Check(store.Load().LastFile == settings.LastFile && store.Load().InfoExpanded && store.Load().Position == 1.25, "Last view persists atomically");
        Parallel.For(0, 10, i => store.Save(new ViewerSettings { Volume = i }));
        Check(store.Load().Volume is >= 0 and <= 9, "Independent instances leave a complete settings document");
        string key = @"Software\WVista.Tests." + Guid.NewGuid().ToString("N");
        try {
            using var classes = Registry.CurrentUser.CreateSubKey(key);
            string exe = Path.Combine(AppContext.BaseDirectory, "wvista.exe");
            using (var choice = classes.CreateSubKey(@".jpg\UserChoice")) choice.SetValue("ProgId", "Another.Application");
            FileAssociations.Register(classes, exe);
            using var command = classes.OpenSubKey(@"Applications\wvista.exe\shell\open\command");
            Check(command?.GetValue("") as string == $"\"{exe}\" \"%1\"", "Open-with command quotes executable and original file");
            using var types = classes.OpenSubKey(@"Applications\wvista.exe\SupportedTypes");
            foreach (string extension in MediaFiles.ImageExtensions.Concat(MediaFiles.VideoExtensions))
                Check(types?.GetValue(extension) is string, $"Open-with supports {extension}");
            using var preserved = classes.OpenSubKey(@".jpg\UserChoice");
            Check(preserved?.GetValue("ProgId") as string == "Another.Application", "Registration preserves an actual existing UserChoice default");
        }
        finally { Registry.CurrentUser.DeleteSubKeyTree(key, false); }
    }

    private static void TestNavigation()
    {
        var order = new NavigationOrder(new Random(1));
        string[] files = ["1", "2", "3"];
        Check(order.Next(files, "3", PlaybackMode.InOrder, true) is null, "In-order stops at the end");
        Check(order.Next(files, "3", PlaybackMode.ListLoop, true) == "1", "List loop wraps");
        Check(order.Next(files, "2", PlaybackMode.SingleFile, true) is null, "Single file stops");
        Check(order.Next(files, "2", PlaybackMode.RepeatOne, true) == "2", "Repeat-one repeats the current file");
        Check(order.Previous(files, "1", PlaybackMode.InOrder) == "3", "Manual previous wraps");
        order.Reset();
        var seen = new HashSet<string>();
        string? current = null;
        for (int i = 0; i < 3; i++) { current = order.Next(files, current, PlaybackMode.Shuffle); seen.Add(current!); }
        Check(seen.Count == 3, "Shuffle visits every file in one cycle");
        Check(order.Next(files, current, PlaybackMode.Random) != current, "Random avoids an immediate repeat");
    }

    private static async Task TestImagesAsync()
    {
        var folder = await FolderBrowser.ReadAsync(root, MediaKind.Image, CancellationToken.None);
        Check(folder.Entries[0] is { Name: "..", IsParent: true }, "Parent folder is always available");
        Check(folder.Entries.Any(e => e.IsDirectory && e.Name == "child folder"), "Subfolders remain browsable");
        Check(!folder.Files.Any(f => f.EndsWith(".mp4") || f.EndsWith(".txt")), "Image mode filters videos and other files");
        var natural = folder.Files.Where(p => Path.GetFileName(p).StartsWith("image", StringComparison.Ordinal)).Select(Path.GetFileName).ToArray();
        Check(natural.SequenceEqual(new[] { "image1.png", "image2.png", "image10.png" }), "Explorer-style natural file ordering");
        var images = new ImageLoader();
        foreach (string file in new[] { "image1.png", "photo.jpg", "photo.bmp", "photo.webp", "photo.avif", "photo.tiff",
            "photo.jxl", "photo.hdr", "photo.exr", "alpha.png", "profile.jpg", "rotated.jpg", "rotated.png", "mislabeled.jpg" }) {
            var watch = Stopwatch.StartNew();
            ImageFrame image = await images.LoadAsync(Path.Combine(root, file), 512, 512, false, CancellationToken.None);
            Check(image.Bitmap.IsFrozen && image.Bitmap.PixelWidth > 0, $"Bundled decoder displays {file}");
            Check(image.Bitmap.PixelWidth <= 512 && image.Bitmap.PixelHeight <= 512, "Preview decoding is viewport bounded");
            if (file is "rotated.jpg" or "rotated.png") Check(image.Width == 40 && image.Height == 80, $"EXIF rotation preserves upright dimensions: {image.Width} x {image.Height}");
            if (file == "profile.jpg") {
                Check(image.ColorDescription.Contains("ICC"), "Embedded ICC profile is transformed to sRGB");
                using var reference = new MagickImage(Path.Combine(root, file));
                reference.TransformColorSpace(ColorProfiles.SRGB);
                reference.ColorType = ColorType.TrueColorAlpha;
                using var pixels = reference.GetPixels();
                byte[] expected = pixels.ToByteArray(PixelMapping.BGRA)!;
                byte[] actual = new byte[4];
                image.Bitmap.CopyPixels(new Int32Rect(0, 0, 1, 1), actual, 4, 0);
                // Windows ICM and LittleCMS differ slightly in near-black profile conversion.
                Check(Enumerable.Range(0, 4).All(i => Math.Abs(actual[i] - expected[i]) <= 6),
                    $"Fast ICC rendering agrees with the bundled color-managed reference pixels: expected BGRA {string.Join(',', expected.Take(4))}, actual {string.Join(',', actual)}");
            }
            if (file == "mislabeled.jpg") Check(image.Format == "Png", "Image content, not a misleading extension, selects the decoder and reported format");
            if (file is "photo.hdr" or "photo.exr") Check(image.ToneMapped, "Linear-light HDR image passes through SDR tone mapping");
            if (file == "alpha.png") {
                byte[] pixel = new byte[4];
                image.Bitmap.CopyPixels(new Int32Rect(0, 0, 1, 1), pixel, 4, 0);
                Check(pixel[3] is >= 126 and <= 129, "Transparency survives image decoding");
            }
            Console.WriteLine($"{file}: {watch.ElapsedMilliseconds} ms");
        }
        string path = Path.Combine(root, "image1.png");
        await images.LoadAsync(path, 512, 512, false, CancellationToken.None);
        int before = images.DecodeCount;
        await images.LoadAsync(path, 512, 512, false, CancellationToken.None);
        Check(images.DecodeCount == before, "Recently viewed images are reused without decoding");
        string large = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\..\..\artifacts\test-media\apple-gainmap.heic"));
        Task<ImageFrame> background = images.LoadAsync(large, 512, 512, false, CancellationToken.None);
        Check(!background.IsCompleted, "The large background image is still decoding");
        var cached = images.LoadAsync(path, 512, 512, false, CancellationToken.None);
        Check(cached.IsCompletedSuccessfully, "A cached view does not wait behind a large background decode");
        before = images.DecodeCount;
        Task<ImageFrame> foreground = images.LoadAsync(large, 512, 512, false, CancellationToken.None);
        Check(ReferenceEquals(await background, await foreground) && images.DecodeCount == before + 1,
            "Navigating to the image being prefetched reuses its completed decode instead of decoding twice");
        using var cancellation = new CancellationTokenSource();
        cancellation.Cancel();
        try { await images.LoadAsync(path, 512, 512, false, cancellation.Token); Check(false, "Cancelled image request must throw"); }
        catch (OperationCanceledException) { Check(true, "Image decoding honors cancellation"); }
        try { await images.LoadAsync(Path.Combine(root, "broken.jpg"), 512, 512, false, CancellationToken.None); Check(false, "Corrupt image must fail"); }
        catch (MagickException) { Check(true, "Corrupt image is not silently rendered as an empty success"); }
        Check(Math.Abs(SdrColor.DecodePq(1) - 10000) < 0.01 && SdrColor.DecodePq(0) == 0, "PQ transfer respects 0 and 10000 nits");
        Check(Math.Abs(SdrColor.DecodeHlg(1) - 1) < 0.0001, "HLG inverse transfer respects its peak");
        foreach (int transfer in new[] { 8, 16, 18 }) {
            double previous = -1;
            for (int i = 0; i <= 100; i++) {
                var color = SdrColor.Convert(i / 100d, i / 100d, i / 100d, new(9, transfer));
                Check(double.IsFinite(color.R) && color.R >= previous && color.R is >= 0 and <= 1, $"HDR transfer {transfer} is finite, bounded and monotonic");
                previous = color.R;
            }
        }
    }

    private static async Task TestHeicAsync()
    {
        string directory = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\..\..\artifacts\test-media"));
        var loader = new ImageLoader();
        foreach (string name in new[] { "basic.heic", "display-p3.heic", "hdr-pq.heic", "grid-12mp.heic", "apple-gainmap.heic" }) {
            string path = Path.Combine(directory, name);
            Check(File.Exists(path), $"Required HEIC regression fixture exists: {path}");
            var watch = Stopwatch.StartNew();
            ImageFrame image = await loader.LoadAsync(path, 1600, 1200, false, CancellationToken.None);
            Console.WriteLine($"{name}: {image.Width}x{image.Height}, {image.Depth}-bit, {image.ColorDescription}, {watch.ElapsedMilliseconds} ms");
            Check(image.Bitmap.PixelWidth > 0 && image.Bitmap.PixelWidth <= 1600 && image.Bitmap.PixelHeight <= 1200, "HEIC preview is decoded and viewport bounded");
            if (name == "hdr-pq.heic") {
                Check(image.ToneMapped && image.ColorDescription.Contains("PQ"), "Actual 10-bit PQ HEIC is tone-mapped, not displayed as SDR-encoded pixels");
                byte[] pixels = new byte[image.Bitmap.PixelWidth * image.Bitmap.PixelHeight * 4];
                image.Bitmap.CopyPixels(pixels, image.Bitmap.PixelWidth * 4, 0);
                var levels = new HashSet<byte>();
                for (int i = 0; i < pixels.Length; i += 404) levels.Add(pixels[i]);
                Check(levels.Count > 32 && levels.Max() > 128 && levels.Min() < 64, "Actual PQ decode produces varied, non-clipped SDR pixels, not an empty image");
            }
            if (name == "display-p3.heic") Check(image.ColorDescription.Contains("ICC"), "Actual Display P3 HEIC uses ICC-to-sRGB conversion");
            if (name == "grid-12mp.heic") Check(image.Width == 4032 && image.Height == 3024, "Tiled HEIC is assembled and cropped to its original dimensions");
            if (name == "apple-gainmap.heic") {
                string metadata = System.Text.Encoding.Latin1.GetString(File.ReadAllBytes(path));
                Check(metadata.Contains("urn:com:apple:photo:2020:aux:hdrgainmap"), "Apple reference file actually contains a second-layer HDR gain map");
                Check(!image.ToneMapped && image.Width > 1000 && image.Height > 1000, "Apple HDR HEIC uses the color-managed primary SDR rendition, not its small auxiliary map");
            }
        }
    }

    private static async Task TestVideoAsync()
    {
        await using var engine = new MpvPlayer(IntPtr.Zero, false, true);
        Console.WriteLine($"Native versions: {engine.Property("mpv-version")}; FFmpeg {engine.Property("ffmpeg-version")}; {engine.Property("mpv-configuration")}");
        var errors = new List<string>();
        engine.Error += message => { lock (errors) errors.Add(message); };
        foreach (string file in videos) {
            engine.Open(file);
            await WaitAsync(() => engine.State.Loaded && engine.State.Path == file, $"Native decoder loads {Path.GetFileName(file)}");
            await WaitAsync(() => engine.State.Position > 0.1, "Video plays automatically and its clock advances");
            Check(engine.State.Duration > 2.5, "Container duration is decoded");
            Console.WriteLine($"{Path.GetFileName(file)}: {engine.State.Description}");
        }
        engine.Open(videos[0], true, 0.5);
        await WaitAsync(() => engine.State.Loaded && engine.State.Paused && engine.State.Position >= 0.45, "Restored video opens paused at the saved position");
        await TestSubtitlesAsync(engine);
        engine.Seek(1.5, true);
        await WaitAsync(() => Math.Abs(engine.State.Position - 1.5) < 0.08, "Exact seek reaches the requested frame");
        double position = engine.State.Position;
        engine.FrameStep();
        await WaitAsync(() => engine.State.Position > position, "Forward frame stepping displays the next frame");
        engine.FrameStep(true);
        await WaitAsync(() => engine.State.Position <= position + 0.01, "Backward frame stepping displays the previous frame");
        engine.Open(Path.Combine(root, "pq-hdr.mp4"), true);
        await WaitAsync(() => engine.State.Loaded, "10-bit PQ video loads");
        await Task.Delay(250);
        Console.WriteLine($"HDR state: {engine.State}; Native gamma: {engine.Property("video-params/gamma")}");
        Check(engine.Property("video-params/gamma") is "pq" or "smpte2084", "10-bit PQ video metadata reaches the renderer");
        lock (errors) Check(errors.Count == 0, "No native video command errors: " + string.Join("\n", errors));
        engine.Open(Path.Combine(root, "stereo.mp4"), true);
        await WaitAsync(() => engine.State.Loaded && engine.Property("audio-params/channel-count") == "2", "Bundled AAC decoder preserves stereo video sound");
        engine.Open(videos[0]);
        await WaitAsync(() => engine.State.Loaded, "End-of-file fixture loads");
        engine.Seek(2.9, true);
        await WaitAsync(() => engine.State.Ended, "Keep-open videos signal end-of-file to the folder queue");
        engine.Open(Path.Combine(root, "broken.mp4"));
        await WaitAsync(() => { lock (errors) return errors.Count > 0; }, "Corrupt video reports a real native decoding failure");
    }

    private static async Task TestWindowsAsync()
    {
        Appearance.Apply(AppTheme.Dark, AccentScheme.Blue);
        var store = new SettingsStore(Path.Combine(root, "UI settings"));
        var window = new MainWindow(store, new ViewerSettings(), Path.Combine(root, "image1.png"));
        windows.Add(window);
        window.Show();
        await WaitAsync(() => window.DisplayedImage is not null, "Image launch finishes decoding");
        await TestAboutAsync(window);
        Check(window.Player is null, "An image-only window never constructs the video engine");
        await WaitAsync(() => !window.SubtitlesButton.IsEnabled && !window.SubtitleTracksButton.IsEnabled &&
            window.ActualSizeButton.IsEnabled && window.FitButton.IsEnabled,
            "Image mode enables sizing controls and disables subtitle controls");
        window.VolumeSlider.Value = 42;
        await Task.Delay(50);
        Check(window.VolumePercent.Text == "42%" && window.Settings.Volume == 42,
            "Volume percentage and saved setting follow the slider");
        Check(window.VolumeSlider.SmallChange == 1 && window.VolumeSlider.TickFrequency == 1 &&
            window.VolumeSlider.IsSnapToTickEnabled && window.VolumeSlider.Width >= 120,
            "Volume uses a wider track with precise one-percent steps");
        window.VolumeSlider.RaiseEvent(new MouseWheelEventArgs(Mouse.PrimaryDevice, 0, 120) {
            RoutedEvent = Mouse.PreviewMouseWheelEvent
        });
        Check(window.VolumeSlider.Value == 43, "Volume wheel adjusts by exactly one percent");
        window.VolumeSlider.Value = 100;
        window.VolumeSlider.RaiseEvent(new MouseWheelEventArgs(Mouse.PrimaryDevice, 0, 120) {
            RoutedEvent = Mouse.PreviewMouseWheelEvent
        });
        Check(window.VolumeSlider.Value == 100, "Volume wheel respects the maximum");
        window.VolumeSlider.Value = 0;
        window.VolumeSlider.RaiseEvent(new MouseWheelEventArgs(Mouse.PrimaryDevice, 0, -120) {
            RoutedEvent = Mouse.PreviewMouseWheelEvent
        });
        Check(window.VolumeSlider.Value == 0, "Volume wheel respects the minimum");
        window.WindowState = WindowState.Normal;
        window.Width = window.MinWidth;
        window.UpdateLayout();
        Point volumeRight = window.VolumePercent.TranslatePoint(new Point(window.VolumePercent.ActualWidth, 0), window.ControlsPanel);
        Check(volumeRight.X <= window.ControlsPanel.ActualWidth &&
            window.PlayButton.TranslatePoint(new Point(), window.ControlsPanel).X >= 0,
            "Volume percentage and playback controls remain inside the minimum-width toolbar");
        Check(Math.Abs(window.PlaybackOptions.TranslatePoint(new Point(window.PlaybackOptions.ActualWidth, 0),
            window.TransportLayout).X - window.TransportLayout.ActualWidth) < 1,
            "Volume, playback mode and fullscreen stay right-aligned at minimum width");
        window.WindowState = WindowState.Maximized;
        Check(!window.IsFullscreen && window.WindowState == WindowState.Maximized, "Image launch uses its saved main-window size instead of forcing fullscreen");
        Check(window.InfoLines.Visibility == Visibility.Collapsed && !window.MetadataExpander.IsExpanded, "File information and EXIF start folded");
        window.EnterFullscreen();
        window.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(window), 0, Key.Escape) { RoutedEvent = Keyboard.PreviewKeyDownEvent });
        Check(!window.IsFullscreen && window.FolderPanel.IsVisible && window.WindowState == WindowState.Maximized, "Escape returns to the full main-window layout");
        Click(window.InfoButton);
        Check(window.InfoLines.IsVisible && window.Settings.InfoExpanded, "Caret expands file information");
        await TestMetadataAsync(window);
        Click(window.InfoButton);
        Check(!window.InfoLines.IsVisible, "Caret folds file information again");
        window.WindowState = WindowState.Normal;
        window.Width = 900;
        window.Height = 550;
        window.FolderColumn.Width = new GridLength(480);
        await Task.Delay(100);
        window.UpdateLayout();
        Check(Grid.GetRow(window.PlaybackOptions) == 1 &&
            Math.Abs(window.PlaybackOptions.TranslatePoint(new Point(window.PlaybackOptions.ActualWidth, 0),
                window.TransportLayout).X - window.TransportLayout.ActualWidth) < 1,
            "A narrow toolbar puts options on their own right-aligned row without overlap");
        foreach (var button in Descendants(window.ControlsPanel).OfType<Button>().Where(b => b.IsVisible)) {
            Point point = button.TranslatePoint(new Point(), window.ControlsPanel);
            Check(point.X >= 0 && point.X + button.ActualWidth <= window.ControlsPanel.ActualWidth + 1,
                $"Transport button remains inside the narrowest main-window toolbar: {button.Content}");
        }
        window.FolderColumn.Width = new GridLength(245);
        window.WindowState = WindowState.Maximized;
        await Task.Delay(350);
        await window.CurrentOperation;
        window.UpdateLayout();
        Check(Math.Abs(window.PlaybackOptions.TranslatePoint(new Point(window.PlaybackOptions.ActualWidth, 0),
            window.TransportLayout).X - window.TransportLayout.ActualWidth) < 1,
            "Playback options remain right-aligned in the maximized window");
        string preview = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\..\..\artifacts\previews"));
        Directory.CreateDirectory(preview);
        var capture = new RenderTargetBitmap((int)window.ActualWidth, (int)window.ActualHeight, 96, 96, PixelFormats.Pbgra32);
        capture.Render(window);
        var encoder = new PngBitmapEncoder();
        encoder.Frames.Add(BitmapFrame.Create(capture));
        using (var stream = File.Create(Path.Combine(preview, "wvista-main.png"))) encoder.Save(stream);
        Task stale = window.OpenPathAsync(Path.Combine(root, "child folder"));
        Task latest = window.OpenPathAsync(Path.Combine(root, "image10.png"));
        try { await stale; } catch (OperationCanceledException) { }
        await latest;
        Check(window.CurrentPath?.EndsWith("image10.png") == true && window.DisplayedImage is not null,
            "Rapid folder and image requests keep the most recent file, not a stale asynchronous result");
        await window.OpenPathAsync(Path.Combine(root, "image2.png"));
        await window.OpenPathAsync(Path.Combine(root, "h264.mp4"));
        await WaitAsync(() => window.Player?.State.Loaded == true, "Real embedded video player initializes");
        await TestVideoControlsAsync(window);
        Check(!window.IsFullscreen && window.Video.IsVisible, "Video file opens in main-window mode, not fullscreen");
        Check(window.Player!.Property("target-trc") == "srgb" && window.Player.Property("target-peak") == "100", "Video output is explicitly SDR, not passthrough HDR");
        window.EnterFullscreen();
        IntPtr videoWindow = FindWindowEx(window.Video.WindowHandle, IntPtr.Zero, null, null);
        Check(videoWindow != IntPtr.Zero, "libmpv created a native rendering child window");
        PostMessage(videoWindow, 0x0200, IntPtr.Zero, new IntPtr(0x00640064));
        PostMessage(videoWindow, 0x0201, new IntPtr(1), new IntPtr(0x00640064));
        PostMessage(videoWindow, 0x0202, IntPtr.Zero, new IntPtr(0x00640064));
        await WaitAsync(() => window.FullscreenControls.IsOpen, "Click input displays native-video fullscreen controls");
        window.InfoButton.Focus();
        window.InfoButton.RaiseEvent(new KeyEventArgs(Keyboard.PrimaryDevice, PresentationSource.FromVisual(window.InfoButton), 0, Key.Escape) {
            RoutedEvent = Keyboard.PreviewKeyDownEvent
        });
        await WaitAsync(() => !window.IsFullscreen, "Native video Escape restores the main window");
        await window.OpenPathAsync(Path.Combine(root, "pq-hdr.mp4"));
        await WaitAsync(() => window.Player.State.Loaded && window.Player.State.Path?.EndsWith("pq-hdr.mp4") == true, "HDR video plays through actual D3D11 rendering");
        window.Player.Command("set", "pause", "yes");
        Check(window.Player.Property("tone-mapping") == "bt.2390", "HDR video uses the requested SDR tone mapper");
        string videoCapture = Path.Combine(preview, "wvista-hdr-video.png");
        if (File.Exists(videoCapture)) File.Delete(videoCapture);
        window.Player.Command("screenshot-to-file", videoCapture, "window");
        await WaitAsync(() => File.Exists(videoCapture) && new FileInfo(videoCapture).Length > 100, "Actual SDR video renderer can capture its displayed HDR-to-SDR output");
        Console.WriteLine("GPU renderer: " + window.Player.Property("current-vo") + "; " + window.Player.Diagnostics);
        window.FolderList.SelectedItem = window.Entries.Single(e => e.Path.EndsWith("broken.mp4"));
        await WaitAsync(() => window.PlaybackState == "Error", "Corrupt video is visibly reported in the main window");
        await Task.Delay(350);
        Check(window.PlaybackState == "Error" && window.Player.State.Path is null && !window.PositionSlider.IsEnabled,
            "Native error stops playback and polling cannot overwrite the error");
        await window.OpenPathAsync(videos[0]);
        await WaitAsync(() => window.PlaybackState == "Playing", "Opening a valid file recovers from the native decoding error");
        window.Player.Seek(2.9, true);
        await WaitAsync(() => window.CurrentPath?.EndsWith("hevc.mp4") == true && window.Player.State.Loaded,
            "In-order playback automatically advances to the next video in the folder");
        window.ModeBox.SelectedIndex = (int)PlaybackMode.RepeatOne;
        window.Player.Seek(2.9, true);
        await WaitAsync(() => window.Player.State.Position < 0.5 && window.Player.State.Loaded && !window.Player.State.Paused,
            "Repeat-one reopens the same video and resumes playback rather than inheriting the paused EOF state");
        var second = new MainWindow(new SettingsStore(Path.Combine(root, "second UI")), new ViewerSettings());
        windows.Add(second);
        second.Show();
        await WaitAsync(() => second.IsVisible && window.IsVisible, "Multiple independent WVista windows are allowed");
        Check(second.WindowState == WindowState.Maximized, "Launching the app itself starts in full main-window mode");
        await window.OpenPathAsync(Path.Combine(root, "image1.png"));
        await WaitAsync(() => window.DisplayedImage is not null, "Switching from video to image releases stale video display");
        window.Close();
        await WaitAsync(() => !window.IsVisible, "Main window shuts down its native decoder");
        var restored = new MainWindow(store, store.Load());
        windows.Add(restored);
        restored.Show();
        await WaitAsync(() => restored.DisplayedImage is not null, "App launch restores the last viewed file");
        Check(!restored.IsFullscreen && restored.WindowState == WindowState.Maximized && restored.CurrentPath?.EndsWith("image1.png") == true,
            "Last view restores in the complete main window, not fullscreen");
        string large = Path.GetFullPath(Path.Combine(AppContext.BaseDirectory, @"..\..\..\..\..\..\artifacts\test-media\apple-gainmap.heic"));
        await restored.OpenPathAsync(large);
        Click(Descendants(restored.ControlsPanel).OfType<Button>().Single(b => b.Content as string == "1:1"));
        await restored.CurrentOperation;
        Check(restored.PlaybackState == "Error" && restored.Status.Contains("24 megapixels"), "Oversized actual-size image fails explicitly without crashing");
        Click(Descendants(restored.ControlsPanel).OfType<Button>().Single(b => b.Content as string == "Fit"));
        await restored.CurrentOperation;
        Check(restored.DisplayedImage is not null && restored.PlaybackState == "Image", "Fit can recover a large image after actual-size decoding was rejected");
    }

    private static void Click(Button button) => button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
    private static IEnumerable<DependencyObject> Descendants(DependencyObject parent)
    {
        for (int i = 0; i < VisualTreeHelper.GetChildrenCount(parent); i++) {
            DependencyObject child = VisualTreeHelper.GetChild(parent, i);
            yield return child;
            foreach (var descendant in Descendants(child)) yield return descendant;
        }
    }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string? className, string? title);
    [DllImport("user32.dll")]
    private static extern bool PostMessage(IntPtr window, uint message, IntPtr wparam, IntPtr lparam);
    private sealed class BindingTrace : TraceListener
    {
        public override void Write(string? message) { }
        public override void WriteLine(string? message) { if (!string.IsNullOrEmpty(message)) bindingErrors.Add(message); }
    }
}
