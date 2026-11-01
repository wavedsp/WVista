using System.Collections;
using System.Globalization;
using System.IO;
using System.Xml;
using System.Xml.Linq;
using ImageMagick;

namespace WVista;

public sealed record MediaDetail(string Name, string Value);

internal static class MediaMetadata
{
    public static IReadOnlyList<MediaDetail> ReadImage(string path, CancellationToken token)
    {
        ImageLoader.InitializeNative();
        using var stream = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read | FileShare.Delete);
        using var image = new MagickImage();
        image.Ping(stream, new MagickReadSettings { FrameCount = 1, Format = ImageLoader.DetectFormat(stream, path) });
        token.ThrowIfCancellationRequested();
        var details = new List<MediaDetail> {
            new("Image / Format", image.Format.ToString()),
            new("Image / Stored dimensions", $"{image.Width} x {image.Height}"),
            new("Image / Bit depth", image.Depth.ToString(CultureInfo.InvariantCulture)),
            new("Image / Orientation", image.Orientation.ToString()),
            new("Image / Color space", image.ColorSpace.ToString())
        };
        if (image.GetExifProfile() is { } exif) {
            foreach (var value in exif.Values) {
                token.ThrowIfCancellationRequested();
                details.Add(new("EXIF / " + value.Tag, Format(value.GetValue())));
            }
        }
        if (image.GetIptcProfile() is { } iptc)
            foreach (var value in iptc.Values) details.Add(new("IPTC / " + value.Tag, value.Value));
        foreach (string name in image.AttributeNames.Order(StringComparer.OrdinalIgnoreCase)) {
            token.ThrowIfCancellationRequested();
            details.Add(new("Image / " + name, image.GetAttribute(name) ?? ""));
        }
        if (image.GetColorProfile() is { } profile)
            details.Add(new("ICC / Description", profile.Description ?? ""));
        if (image.GetProfile("xmp")?.ToByteArray() is { Length: > 0 } xmp) {
            using var bytes = new MemoryStream(xmp);
            using var reader = XmlReader.Create(bytes, new XmlReaderSettings { DtdProcessing = DtdProcessing.Prohibit, XmlResolver = null });
            var document = XDocument.Load(reader);
            foreach (var element in document.Descendants()) {
                token.ThrowIfCancellationRequested();
                string name = string.Join("/", element.AncestorsAndSelf().Reverse().Select(e => e.Name.LocalName));
                foreach (var attribute in element.Attributes().Where(a => !a.IsNamespaceDeclaration))
                    details.Add(new("XMP / " + name + "/@" + attribute.Name.LocalName, attribute.Value));
                if (!element.HasElements && !string.IsNullOrWhiteSpace(element.Value))
                    details.Add(new("XMP / " + name, element.Value));
            }
        }
        foreach (string name in image.ProfileNames)
            details.Add(new("Profile / " + name, $"{image.GetProfile(name)?.ToByteArray().Length ?? 0:N0} bytes"));
        return details;
    }

    private static string Format(object? value) => value switch {
        null => "",
        byte[] bytes => Convert.ToHexString(bytes),
        string text => text,
        IEnumerable values => string.Join(", ", values.Cast<object?>().Select(Format)),
        IFormattable formatted => formatted.ToString(null, CultureInfo.InvariantCulture),
        _ => value.ToString() ?? ""
    };
}
