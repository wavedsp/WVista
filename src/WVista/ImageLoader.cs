using System.Globalization;
using System.Buffers.Binary;
using System.Diagnostics;
using System.IO;
using System.Text.RegularExpressions;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using ImageMagick;

namespace WVista;

public sealed record ImageFrame(BitmapSource Bitmap, int Width, int Height, uint Depth,
    string Format, string ColorDescription, bool ToneMapped, long FileSize);

public readonly record struct ImageColor(int Primaries, int Transfer, double PeakNits = 1000)
{
    public bool IsHdr => Transfer is 16 or 18 or 8;
    public static ImageColor Parse(string? cicp)
    {
        if (string.IsNullOrWhiteSpace(cicp)) return new(1, 13);
        int[] values = Regex.Matches(cicp, @"\d+").Select(m => int.Parse(m.Value, CultureInfo.InvariantCulture)).ToArray();
        if (values.Length < 2) throw new InvalidDataException($"Invalid image color metadata: {cicp}");
        return new(values[0], values[1]);
    }
}

public static class SdrColor
{
    private static readonly double[] pq = Enumerable.Range(0, 4097).Select(i => DecodePq(i / 4096d) / 203).ToArray();
    private static readonly double[] hlg = Enumerable.Range(0, 4097).Select(i => DecodeHlg(i / 4096d)).ToArray();

    public static double DecodePq(double value)
    {
        const double m1 = 2610d / 16384, m2 = 2523d / 32;
        const double c1 = 3424d / 4096, c2 = 2413d / 128, c3 = 2392d / 128;
        double p = Math.Pow(Math.Clamp(value, 0, 1), 1 / m2);
        return 10000 * Math.Pow(Math.Max(p - c1, 0) / (c2 - c3 * p), 1 / m1);
    }

    public static double DecodeHlg(double value) => value <= 0.5 ? value * value / 3
        : (Math.Exp((value - 0.55991073) / 0.17883277) + 0.28466892) / 12;
    public static double LinearToSrgb(double value) => value <= 0.0031308 ? 12.92 * value : 1.055 * Math.Pow(value, 1 / 2.4) - 0.055;
    private static double SrgbToLinear(double value) => value <= 0.04045 ? value / 12.92 : Math.Pow((value + 0.055) / 1.055, 2.4);
    private static double Lookup(double[] table, double value)
    {
        double index = Math.Clamp(value, 0, 1) * 4096;
        int lower = Math.Min((int)index, 4095);
        return table[lower] + (table[lower + 1] - table[lower]) * (index - lower);
    }

    public static (double R, double G, double B) Convert(double r, double g, double b, ImageColor color)
    {
        double Decode(double value) => color.Transfer switch {
            16 => Lookup(pq, value),
            18 => Lookup(hlg, value),
            8 => value,
            1 or 6 or 14 or 15 => value < 0.081 ? value / 4.5 : Math.Pow((value + 0.099) / 1.099, 1 / 0.45),
            2 or 13 => SrgbToLinear(value),
            _ => throw new NotSupportedException($"Image transfer characteristic {color.Transfer} is not supported.")
        };
        r = Decode(r); g = Decode(g); b = Decode(b);
        if (color.Transfer == 18) {
            double luminance = color.Primaries == 9 ? 0.2627 * r + 0.6780 * g + 0.0593 * b : 0.2126 * r + 0.7152 * g + 0.0722 * b;
            double factor = Math.Pow(Math.Max(luminance, 0), 0.2) * color.PeakNits / 203;
            r *= factor; g *= factor; b *= factor;
        }
        (r, g, b) = color.Primaries switch {
            1 or 2 => (r, g, b),
            9 => (1.660491 * r - 0.587641 * g - 0.072850 * b,
                -0.124550 * r + 1.132900 * g - 0.008349 * b,
                -0.018151 * r - 0.100579 * g + 1.118730 * b),
            12 => (1.224745 * r - 0.224904 * g, -0.042058 * r + 1.042081 * g,
                -0.019642 * r - 0.078655 * g + 1.098537 * b),
            _ => throw new NotSupportedException($"Image color primaries {color.Primaries} need an ICC profile.")
        };
        double y = Math.Max(0, 0.2126 * r + 0.7152 * g + 0.0722 * b);
        double mapped = y;
        if (color.IsHdr) {
            double white = Math.Max(1, color.PeakNits / 203);
            mapped = Math.Clamp(y * (1 + y / (white * white)) / (1 + y), 0, 1);
            double scale = y > 1e-12 ? mapped / y : 0;
            r *= scale; g *= scale; b *= scale;
        }
        mapped = Math.Clamp(mapped, 0, 1);
        double chroma = 1;
        static double Compress(double channel, double luminance) => channel > 1 && channel > luminance
            ? (1 - luminance) / (channel - luminance) : channel < 0 && channel < luminance ? luminance / (luminance - channel) : 1;
        chroma = Math.Min(chroma, Math.Min(Compress(r, mapped), Math.Min(Compress(g, mapped), Compress(b, mapped))));
        return (LinearToSrgb(Math.Clamp(mapped + (r - mapped) * chroma, 0, 1)),
            LinearToSrgb(Math.Clamp(mapped + (g - mapped) * chroma, 0, 1)),
            LinearToSrgb(Math.Clamp(mapped + (b - mapped) * chroma, 0, 1)));
    }
}

public sealed class ImageLoader
{
    private sealed record Cached(string Key, ImageFrame Frame, long Bytes);
    private readonly LinkedList<Cached> cache = [];
    private readonly SemaphoreSlim gate = new(1, 1);
    private readonly object cacheLock = new();
    private const long CacheBudget = 64 * 1024 * 1024;
    private long cachedBytes;
    public int DecodeCount { get; private set; }

    private static readonly Lazy<bool> nativeLimits = new(() => {
        ResourceLimits.Memory = 512UL * 1024 * 1024;
        ResourceLimits.Disk = 0;
        ResourceLimits.Width = 32768;
        ResourceLimits.Height = 32768;
        ResourceLimits.Thread = 2;
        ResourceLimits.MaxProfileSize = 16UL * 1024 * 1024;
        return true;
    });
    internal static void InitializeNative() => _ = nativeLimits.Value;

    public async Task<ImageFrame> LoadAsync(string path, int width, int height, bool actualSize, CancellationToken token)
    {
        var file = new FileInfo(path);
        string key = $"{file.FullName}|{file.Length}|{file.LastWriteTimeUtc.Ticks}|{width}|{height}|{actualSize}";
        token.ThrowIfCancellationRequested();
        if (FindCached(key) is { } cached) return cached;
        await gate.WaitAsync(token);
        try {
            if (FindCached(key) is { } ready) return ready;
            ImageFrame frame = await Task.Run(() => Decode(path, width, height, actualSize, token), token);
            token.ThrowIfCancellationRequested();
            long bytes = (long)frame.Bitmap.PixelWidth * frame.Bitmap.PixelHeight * 4;
            lock (cacheLock) {
                if (bytes <= CacheBudget) {
                    cache.AddFirst(new Cached(key, frame, bytes));
                    cachedBytes += bytes;
                    while (cache.Count > 3 || cachedBytes > CacheBudget) {
                        cachedBytes -= cache.Last!.Value.Bytes;
                        cache.RemoveLast();
                    }
                }
            }
            return frame;
        }
        finally { gate.Release(); }
    }

    private ImageFrame? FindCached(string key)
    {
        lock (cacheLock) {
            var node = cache.First;
            while (node is not null) {
                if (node.Value.Key == key) {
                    cache.Remove(node); cache.AddFirst(node);
                    return node.Value.Frame;
                }
                node = node.Next;
            }
            return null;
        }
    }

    private ImageFrame Decode(string path, int width, int height, bool actualSize, CancellationToken token)
    {
        width = Math.Clamp(width, 128, 4096);
        height = Math.Clamp(height, 128, 4096);
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        MagickFormat format = DetectFormat(stream, path);
        if (format is MagickFormat.Jpeg or MagickFormat.Png or MagickFormat.Bmp) {
            try {
                if (DecodeWic(stream, format, width, height, actualSize, token) is { } frame) {
                    DecodeCount++;
                    return frame;
                }
            }
            catch (Exception ex) when (ex is NotSupportedException or FileFormatException or
                System.Runtime.InteropServices.COMException or ArgumentException) {
                Trace.TraceInformation("WVista is using its bundled decoder for {0}: {1}", path, ex.Message);
            }
        }
        _ = nativeLimits.Value;
        var settings = new MagickReadSettings { FrameCount = 1, Format = format };
        stream.Position = 0;
        using var image = new MagickImage();
        image.Ping(stream, settings);
        int originalWidth = checked((int)image.Width), originalHeight = checked((int)image.Height);
        uint depth = image.Depth;
        if ((long)originalWidth * originalHeight > 100_000_000)
            throw new InvalidDataException("Images above 100 megapixels are not supported in this first release.");
        if (actualSize && (long)originalWidth * originalHeight > 24_000_000)
            throw new InvalidDataException("1:1 display is limited to 24 megapixels. Use Fit for this image.");
        if (!actualSize && (originalWidth > width || originalHeight > height))
            settings.SetDefine(MagickFormat.Jpeg, "size", $"{width}x{height}");
        token.ThrowIfCancellationRequested();
        stream.Position = 0;
        image.Read(stream, settings);
        DecodeCount++;
        token.ThrowIfCancellationRequested();
        if (image.Orientation is Orientation.LeftTop or Orientation.RightTop or Orientation.RightBottom or Orientation.LeftBottom)
            (originalWidth, originalHeight) = (originalHeight, originalWidth);
        image.AutoOrient();
        ImageColor color = ImageColor.Parse(image.GetAttribute("heic:cicp"));
        byte[]? cicp = image.GetProfile("cicp")?.ToByteArray();
        if (cicp is { Length: >= 2 }) color = new(cicp[0], cicp[1]);
        bool linearHdr = format is MagickFormat.Exr or MagickFormat.Hdr;
        if (linearHdr) color = new(1, 8);
        if (!actualSize) image.Resize(new MagickGeometry((uint)width, (uint)height) { Greater = true });
        string description;
        if (!color.IsHdr && image.GetColorProfile() is { } profile) {
            description = $"{(string.IsNullOrWhiteSpace(profile.Description) ? "Embedded profile" : profile.Description)} -> sRGB (ICC)";
            image.TransformColorSpace(ColorProfiles.SRGB);
            color = new(1, 13);
        }
        else description = color.IsHdr
            ? $"{(color.Transfer == 16 ? "PQ" : color.Transfer == 18 ? "HLG" : "Linear HDR")} -> sRGB / 100-nit SDR"
            : $"SDR -> sRGB | primaries {color.Primaries}, transfer {color.Transfer}";
        token.ThrowIfCancellationRequested();
        if (image.ColorSpace is ColorSpace.CMYK or ColorSpace.Gray) image.ColorSpace = ColorSpace.sRGB;
        image.ColorType = ColorType.TrueColorAlpha;
        int outputWidth = checked((int)image.Width), outputHeight = checked((int)image.Height);
        byte[] pixels;
        using (var collection = image.GetPixels()) {
            if (!color.IsHdr && color.Primaries is 1 or 2 && color.Transfer is 2 or 13) {
                pixels = collection.ToByteArray(PixelMapping.BGRA)
                    ?? throw new InvalidDataException("The image decoder returned no pixels.");
            }
            else {
                float[] values = collection.GetValues() ?? throw new InvalidDataException("The image decoder returned no HDR pixels.");
                int channels = checked((int)image.ChannelCount);
                int red = checked((int)(collection.GetChannelIndex(PixelChannel.Red) ?? throw new InvalidDataException("Missing red image channel.")));
                int green = checked((int)(collection.GetChannelIndex(PixelChannel.Green) ?? throw new InvalidDataException("Missing green image channel.")));
                int blue = checked((int)(collection.GetChannelIndex(PixelChannel.Blue) ?? throw new InvalidDataException("Missing blue image channel.")));
                int alpha = collection.GetChannelIndex(PixelChannel.Alpha) is { } alphaChannel ? checked((int)alphaChannel) : -1;
                pixels = new byte[checked(outputWidth * outputHeight * 4)];
                for (int i = 0, p = 0; i < values.Length; i += channels, p += 4) {
                    if ((p & 0xFFFF) == 0) token.ThrowIfCancellationRequested();
                    var (r, g, b) = SdrColor.Convert(values[i + red] / Quantum.Max, values[i + green] / Quantum.Max,
                        values[i + blue] / Quantum.Max, color);
                    pixels[p] = Byte(b); pixels[p + 1] = Byte(g); pixels[p + 2] = Byte(r);
                    pixels[p + 3] = alpha >= 0 ? Byte(values[i + alpha] / Quantum.Max) : (byte)255;
                }
            }
        }
        token.ThrowIfCancellationRequested();
        var bitmap = BitmapSource.Create(outputWidth, outputHeight, 96, 96, PixelFormats.Bgra32, null, pixels, outputWidth * 4);
        bitmap.Freeze();
        return new(bitmap, originalWidth, originalHeight, depth, image.Format.ToString(), description, color.IsHdr, stream.Length);
    }

    private static ImageFrame? DecodeWic(Stream stream, MagickFormat format, int width, int height, bool actualSize, CancellationToken token)
    {
        uint depth = 8;
        if (format == MagickFormat.Png && !IsStandardPng(stream, out depth)) return null;
        stream.Position = 0;
        var decoder = BitmapDecoder.Create(stream, BitmapCreateOptions.PreservePixelFormat, BitmapCacheOption.None);
        var frame = decoder.Frames[0];
        int originalWidth = frame.PixelWidth, originalHeight = frame.PixelHeight;
        if ((long)originalWidth * originalHeight > 100_000_000)
            throw new InvalidDataException("Images above 100 megapixels are not supported in this first release.");
        if (actualSize && (long)originalWidth * originalHeight > 24_000_000)
            throw new InvalidDataException("1:1 display is limited to 24 megapixels. Use Fit for this image.");
        if (frame.Format.BitsPerPixel > 32) return null;
        ushort orientation = 1;
        if (frame.Metadata is BitmapMetadata metadata &&
            metadata.GetQuery("/app1/ifd/{ushort=274}") is ushort value) orientation = value;
        var profile = frame.ColorContexts?.FirstOrDefault();
        if (orientation is >= 5 and <= 8) (width, height) = (height, width);
        double scale = actualSize ? 1 : Math.Min(1, Math.Min((double)width / originalWidth, (double)height / originalHeight));
        token.ThrowIfCancellationRequested();
        stream.Position = 0;
        var bitmap = new BitmapImage();
        bitmap.BeginInit();
        bitmap.StreamSource = stream;
        bitmap.CacheOption = BitmapCacheOption.OnLoad;
        bitmap.CreateOptions = BitmapCreateOptions.PreservePixelFormat | BitmapCreateOptions.IgnoreColorProfile;
        if (scale < 1) bitmap.DecodePixelWidth = Math.Max(1, (int)(originalWidth * scale));
        bitmap.EndInit();
        BitmapSource output = profile is null ? bitmap
            : new ColorConvertedBitmap(bitmap, profile, new ColorContext(PixelFormats.Bgra32), PixelFormats.Bgra32);
        if (output.Format != PixelFormats.Bgra32)
            output = new FormatConvertedBitmap(output, PixelFormats.Bgra32, null, 0);
        Matrix transform = orientation switch {
            2 => new(-1, 0, 0, 1, 0, 0), 3 => new(-1, 0, 0, -1, 0, 0),
            4 => new(1, 0, 0, -1, 0, 0), 5 => new(0, 1, 1, 0, 0, 0),
            6 => new(0, 1, -1, 0, 0, 0), 7 => new(0, -1, -1, 0, 0, 0),
            8 => new(0, -1, 1, 0, 0, 0), _ => Matrix.Identity
        };
        if (!transform.IsIdentity) output = new TransformedBitmap(output, new MatrixTransform(transform));
        token.ThrowIfCancellationRequested();
        int stride = checked(output.PixelWidth * 4);
        byte[] pixels = new byte[checked(stride * output.PixelHeight)];
        output.CopyPixels(pixels, stride, 0);
        token.ThrowIfCancellationRequested();
        var result = BitmapSource.Create(output.PixelWidth, output.PixelHeight, 96, 96, PixelFormats.Bgra32, null, pixels, stride);
        result.Freeze();
        if (orientation is >= 5 and <= 8) (originalWidth, originalHeight) = (originalHeight, originalWidth);
        return new(result, originalWidth, originalHeight, depth, format.ToString(),
            profile is null ? "SDR -> sRGB" : "Embedded profile -> sRGB (ICC)", false, stream.Length);
    }

    private static bool IsStandardPng(Stream stream, out uint depth)
    {
        depth = 8;
        Span<byte> header = stackalloc byte[8];
        Span<byte> info = stackalloc byte[13];
        stream.ReadExactly(header);
        if (!header.SequenceEqual(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 })) return false;
        while (stream.Position + 12 <= stream.Length) {
            stream.ReadExactly(header);
            uint length = BinaryPrimitives.ReadUInt32BigEndian(header);
            if (length > stream.Length - stream.Position - 4) return false;
            var type = header[4..];
            if (type.SequenceEqual("cICP"u8) || type.SequenceEqual("cLLI"u8) ||
                type.SequenceEqual("mDCV"u8) || type.SequenceEqual("eXIf"u8)) return false;
            if (type.SequenceEqual("IEND"u8)) return true;
            if (type.SequenceEqual("IHDR"u8)) {
                if (length != 13) return false;
                stream.ReadExactly(info);
                depth = info[8];
                if (info[8] > 8) return false;
                stream.Seek(4, SeekOrigin.Current);
            }
            else stream.Seek(length + 4L, SeekOrigin.Current);
        }
        return false;
    }

    private static byte Byte(double value) => (byte)Math.Round(Math.Clamp(double.IsFinite(value) ? value : 0, 0, 1) * 255);
    internal static MagickFormat DetectFormat(Stream stream, string path)
    {
        Span<byte> signature = stackalloc byte[32];
        int count = stream.ReadAtLeast(signature, (int)Math.Min(signature.Length, stream.Length), false);
        stream.Position = 0;
        var header = signature[..count];
        if (header.StartsWith(new byte[] { 137, 80, 78, 71, 13, 10, 26, 10 })) return MagickFormat.Png;
        if (header.StartsWith(new byte[] { 255, 216, 255 })) return MagickFormat.Jpeg;
        if (header.StartsWith("GIF87a"u8) || header.StartsWith("GIF89a"u8)) return MagickFormat.Gif;
        if (header.StartsWith("BM"u8)) return MagickFormat.Bmp;
        if (header.StartsWith("II*\0"u8) || header.StartsWith("MM\0*"u8)) return MagickFormat.Tiff;
        if (header.Length >= 12 && header[..4].SequenceEqual("RIFF"u8) && header[8..12].SequenceEqual("WEBP"u8)) return MagickFormat.WebP;
        if (header.Length >= 12 && header[4..8].SequenceEqual("ftyp"u8)) {
            if (header[8..12].SequenceEqual("avif"u8) || header[8..12].SequenceEqual("avis"u8)) return MagickFormat.Avif;
            if (header[8..12].SequenceEqual("heic"u8) || header[8..12].SequenceEqual("heix"u8) ||
                header[8..12].SequenceEqual("heif"u8) || header[8..12].SequenceEqual("mif1"u8)) return MagickFormat.Heic;
        }
        if (header.StartsWith(new byte[] { 255, 10 }) ||
            header.StartsWith(new byte[] { 0, 0, 0, 12, 74, 88, 76, 32, 13, 10, 135, 10 })) return MagickFormat.Jxl;
        if (header.StartsWith(new byte[] { 118, 47, 49, 1 })) return MagickFormat.Exr;
        if (header.StartsWith("#?RADIANCE"u8) || header.StartsWith("#?RGBE"u8)) return MagickFormat.Hdr;
        return ReadFormat(path);
    }
    private static MagickFormat ReadFormat(string path) => Path.GetExtension(path).ToLowerInvariant() switch {
        ".jpg" or ".jpeg" or ".jpe" => MagickFormat.Jpeg,
        ".heic" or ".heif" => MagickFormat.Heic,
        ".avif" => MagickFormat.Avif,
        ".png" => MagickFormat.Png,
        ".bmp" => MagickFormat.Bmp,
        ".webp" => MagickFormat.WebP,
        ".gif" => MagickFormat.Gif,
        ".tif" or ".tiff" => MagickFormat.Tiff,
        ".jxl" => MagickFormat.Jxl,
        ".hdr" => MagickFormat.Hdr,
        ".exr" => MagickFormat.Exr,
        _ => throw new NotSupportedException("This image file extension is not supported.")
    };

    public void Clear()
    {
        lock (cacheLock) { cache.Clear(); cachedBytes = 0; }
    }
}
