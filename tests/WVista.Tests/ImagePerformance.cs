using System.Diagnostics;
using System.IO;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using WVista;

internal static partial class Program
{
    private static async Task TestImageFileAsync(string path)
    {
        var watch = Stopwatch.StartNew();
        var frame = await new ImageLoader().LoadAsync(path, 1920, 1080, false, CancellationToken.None);
        Check(frame.Bitmap.IsFrozen && frame.Bitmap.PixelWidth > 0, "Requested image renders successfully");
        Console.WriteLine($"{path}: {frame.Format}, {frame.Width}x{frame.Height}, {watch.ElapsedMilliseconds} ms");
        var details = await Task.Run(() => MediaMetadata.ReadImage(path, CancellationToken.None));
        Check(details.Count > 0, "Requested image metadata can be read");
    }

    private static async Task BenchmarkImagesAsync()
    {
        byte[] pixels = new byte[6000 * 4000 * 3];
        new Random(42).NextBytes(pixels);
        var source = BitmapSource.Create(6000, 4000, 96, 96, PixelFormats.Bgr24, null, pixels, 6000 * 3);
        foreach (var (extension, encoder) in new (string, BitmapEncoder)[] {
            ("jpg", new JpegBitmapEncoder { QualityLevel = 90 }),
            ("png", new PngBitmapEncoder()), ("bmp", new BmpBitmapEncoder()) }) {
            encoder.Frames.Add(BitmapFrame.Create(source));
            using var stream = File.Create(Path.Combine(root, "large." + extension));
            encoder.Save(stream);
        }
        foreach (string extension in new[] { "jpg", "png", "bmp" }) {
            string path = Path.Combine(root, "large." + extension);
            var elapsed = new List<double>();
            var loader = new ImageLoader();
            for (int i = 0; i < 4; i++) {
                loader.Clear();
                var watch = Stopwatch.StartNew();
                var frame = await loader.LoadAsync(path, 1920, 1080, false, CancellationToken.None);
                elapsed.Add(watch.Elapsed.TotalMilliseconds);
                Check(frame.Width == 6000 && frame.Height == 4000 &&
                    frame.Bitmap.PixelWidth <= 1920 && frame.Bitmap.PixelHeight <= 1080,
                    "Benchmark keeps source dimensions and fits the requested viewport");
            }
            elapsed.Sort();
            Console.WriteLine($"IMAGE BENCHMARK {extension}: 24 MP -> 1920x1080, median {(elapsed[1] + elapsed[2]) / 2:F1} ms; samples {string.Join(", ", elapsed.Select(t => t.ToString("F1")))} ms");
            var cached = Stopwatch.StartNew();
            await loader.LoadAsync(path, 1920, 1080, false, CancellationToken.None);
            Console.WriteLine($"IMAGE BENCHMARK {extension}: cache {cached.Elapsed.TotalMilliseconds:F2} ms");
        }
    }
}
