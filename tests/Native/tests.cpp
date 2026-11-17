/************************************************************************
 *
 *  WVista - Native Unit Tests
 *
 *  FILE:      tests.cpp
 *
 *  PURPOSE:   The platform-free and decoder behaviour of WVista, ported
 *             from the 1.x tests\WVista.Tests suite: settings persistence
 *             and the 1.x schema, folder memory and resume rules, natural
 *             ordering, playback order, the WVista / WinIPV / WinVMP
 *             product descriptors, per-product Open-with registration, every
 *             image decoder path (WIC and the lazily loaded ImageMagick,
 *             including the HEIC regression files from get-media.ps1),
 *             the SDR transfer functions, and real libmpv playback with
 *             sidecar and embedded subtitles. Fixtures are written with
 *             MagickCore and ffmpeg into a fresh folder under artifacts\
 *             whose name contains non-ASCII characters, so Unicode paths
 *             are exercised everywhere. Run by ctest (build.ps1 -Test).
 *
 *  Update:    2026.11 Native Win32 port (2.0.0)
 *
 ************************************************************************/

#include "associations.h"
#include "formatprobe.h"
#include "imageloader.h"
#include "models.h"
#include "mpvplayer.h"
#include "product.h"
#include "sdrcolor.h"
#include "util.h"
#include "version.h"

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <functional>
#include <future>
#include <mutex>
#include <set>
#include <thread>

#pragma warning(push)
#pragma warning(disable : 4100 4244 4267 4018 4201 4127 4245 4505)
#include <MagickCore/MagickCore.h>
#pragma warning(pop)

using namespace wvista;

namespace {

int assertions = 0;
int failures = 0;
std::wstring root;
std::wstring media;
std::vector<std::wstring> videos;

// ===================== Harness =======================

void Print(const std::wstring& text)
{
  std::printf("%s\n", Narrow(text).c_str());
  std::fflush(stdout);
}

void Check(bool condition, const std::wstring& message)
{
  ++assertions;
  if (condition) return;
  ++failures;
  Print(L"FAIL " + std::to_wstring(assertions) + L": " + message);
}

/*****************************************************************************
 * WaitFor
 *
 * libmpv reports through its own event thread, so playback checks poll the
 * state snapshot the way the UI timer does instead of expecting it at once.
 *
 *****************************************************************************/
void WaitFor(const std::function<bool()>& condition, const std::wstring& message, int timeoutMs = 12000)
{
  const auto start = std::chrono::steady_clock::now();
  bool met = condition();
  while (!met && std::chrono::steady_clock::now() - start < std::chrono::milliseconds(timeoutMs)) {
    Sleep(25);
    met = condition();
  }
  Check(met, message);
}

std::wstring Path(const std::wstring& name)
{
  return CombinePath(root, name);
}

void WriteText(const std::wstring& path, const std::string& utf8)
{
  std::ofstream file(path, std::ios::binary | std::ios::trunc);
  file << utf8;
}

std::string JsonPath(const std::wstring& path)
{
  std::string text;
  for (char c : Narrow(path)) {
    if (c == '\\') text += '\\';
    text += c;
  }
  return text;
}

// ===================== Fixtures =======================

/*****************************************************************************
 * TiffExif
 *
 * A minimal little-endian EXIF block ("Exif\0\0" + TIFF IFD0), the form
 * ImageMagick keeps as its "exif" profile. Enough to give fixtures an
 * orientation or a camera make without a camera.
 *
 *****************************************************************************/
std::vector<uint8_t> TiffExif(uint16_t orientation, const std::string& make, const std::string& model)
{
  struct Entry {
    uint16_t tag, type;
    std::string text;
    uint16_t value;
  };
  std::vector<Entry> entries;
  if (!make.empty()) entries.push_back({ 0x010F, 2, make + '\0', 0 });
  if (!model.empty()) entries.push_back({ 0x0110, 2, model + '\0', 0 });
  if (orientation) entries.push_back({ 0x0112, 3, {}, orientation });
  std::vector<uint8_t> tiff = { 'I', 'I', 42, 0, 8, 0, 0, 0 };
  auto put16 = [&tiff](uint32_t v) { tiff.push_back(uint8_t(v)); tiff.push_back(uint8_t(v >> 8)); };
  auto put32 = [&](uint32_t v) { put16(v & 0xFFFF); put16(v >> 16); };
  uint32_t dataOffset = 8 + 2 + uint32_t(entries.size()) * 12 + 4;
  std::vector<uint8_t> data;
  put16(uint32_t(entries.size()));
  for (const Entry& entry : entries) {
    put16(entry.tag);
    put16(entry.type);
    if (entry.type == 2) {
      put32(uint32_t(entry.text.size()));
      put32(dataOffset + uint32_t(data.size()));
      data.insert(data.end(), entry.text.begin(), entry.text.end());
    } else {
      put32(1);
      put16(entry.value);
      put16(0);
    }
  }
  put32(0);
  tiff.insert(tiff.end(), data.begin(), data.end());
  std::vector<uint8_t> exif = { 'E', 'x', 'i', 'f', 0, 0 };
  exif.insert(exif.end(), tiff.begin(), tiff.end());
  return exif;
}

struct FixtureOptions {
  std::vector<uint8_t> exif;
  std::vector<uint8_t> icc;
  OrientationType orientation = UndefinedOrientation;
};

/*****************************************************************************
 * WriteSolid
 *
 * One flat-colour image written by ImageMagick in the format the prefix
 * names, as the 1.x tests did with Magick.NET. 8-bit depth keeps PNG, JPEG,
 * BMP and TIFF fixtures on the WIC fast path they would take in practice.
 *
 *****************************************************************************/
void WriteSolid(const std::wstring& path, const char* format, uint32_t rgba, int width, int height,
  const FixtureOptions& options = {})
{
  // xc: is not among the shipped coders, so the pixels are constituted directly.
  std::vector<uint8_t> pixels(size_t(width) * height * 4);
  for (size_t i = 0; i < pixels.size(); i += 4) {
    pixels[i] = uint8_t(rgba >> 24);
    pixels[i + 1] = uint8_t(rgba >> 16);
    pixels[i + 2] = uint8_t(rgba >> 8);
    pixels[i + 3] = uint8_t(rgba);
  }
  ExceptionInfo* exception = AcquireExceptionInfo();
  ImageInfo* info = AcquireImageInfo();
  Image* image = ConstituteImage(size_t(width), size_t(height), "RGBA", CharPixel, pixels.data(), exception);
  bool written = false;
  if (image) {
    image->depth = 8;
    if ((rgba & 0xFF) == 0xFF) SetImageAlphaChannel(image, OffAlphaChannel, exception);
    if (options.orientation != UndefinedOrientation) image->orientation = options.orientation;
    for (const auto& [name, bytes] : { std::pair{ "exif", &options.exif }, std::pair{ "icc", &options.icc } }) {
      if (bytes->empty()) continue;
      StringInfo* profile = BlobToStringInfo(bytes->data(), bytes->size());
      SetImageProfile(image, name, profile, exception);
      DestroyStringInfo(profile);
    }
    const std::string target = std::string(format) + ":" + Narrow(path);
    CopyMagickString(image->filename, target.c_str(), MagickPathExtent);
    const MagickBooleanType status = WriteImage(info, image, exception);
    written = status == MagickTrue;
    DestroyImage(image);
  }
  std::string reason = exception->reason ? exception->reason : "";
  if (exception->description) reason += std::string(" ") + exception->description;
  DestroyImageInfo(info);
  DestroyExceptionInfo(exception);
  Check(written && FileExists(path), L"ImageMagick writes the fixture " + FileName(path) + L" " + Widen(reason));
}

std::wstring FindFfmpeg()
{
  wchar_t found[MAX_PATH] = {};
  const DWORD length = SearchPathW(nullptr, L"ffmpeg.exe", nullptr, MAX_PATH, found, nullptr);
  return length > 0 && length < MAX_PATH ? std::wstring(found) : std::wstring();
}

/*****************************************************************************
 * RunFfmpeg
 *
 * Video fixtures come from the ffmpeg on PATH, exactly as in 1.x; output is
 * discarded and a non-zero exit fails the calling check.
 *
 *****************************************************************************/
bool RunFfmpeg(const std::wstring& ffmpeg, const std::wstring& arguments)
{
  std::wstring command = L"\"" + ffmpeg + L"\" -hide_banner -loglevel error -y -filter_threads 1 " + arguments;
  STARTUPINFOW startup{ sizeof(startup) };
  PROCESS_INFORMATION process{};
  const BOOL started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr,
    &startup, &process);
  if (!started) return false;
  const DWORD waited = WaitForSingleObject(process.hProcess, 90000);
  DWORD code = 1;
  if (waited == WAIT_OBJECT_0) GetExitCodeProcess(process.hProcess, &code);
  else TerminateProcess(process.hProcess, 1);
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);
  return code == 0;
}

void CreateImageFixtures()
{
  CreateDirectoryW(Path(L"child folder").c_str(), nullptr);
  for (const wchar_t* name : { L"image10.png", L"image2.png", L"image1.png" }) WriteSolid(Path(name), "png", 0xC04020FF, 320, 180);
  const std::pair<const wchar_t*, const char*> formats[] = { { L"photo.jpg", "jpeg" }, { L"photo.bmp", "bmp3" },
    { L"photo.webp", "webp" }, { L"photo.avif", "avif" }, { L"photo.tiff", "tiff" }, { L"photo.jxl", "jxl" },
    { L"photo.hdr", "hdr" }, { L"photo.exr", "exr" } };
  for (const auto& [name, format] : formats) WriteSolid(Path(name), format, 0x2080C0FF, 320, 180);
  WriteSolid(Path(L"alpha.png"), "png", 0x80402080, 80, 40);
  CopyFileW(Path(L"image1.png").c_str(), Path(L"mislabeled.jpg").c_str(), FALSE);
  FixtureOptions profile;
  profile.exif = TiffExif(0, "WaveDSP camera", "Metadata regression");
  wchar_t windows[MAX_PATH] = {};
  GetWindowsDirectoryW(windows, MAX_PATH);
  profile.icc = ReadFileBytes(CombinePath(windows, L"System32\\spool\\drivers\\color\\sRGB Color Space Profile.icm"));
  WriteSolid(Path(L"profile.jpg"), "jpeg", 0x806020FF, 80, 40, profile);
  FixtureOptions rotated;
  rotated.exif = TiffExif(6, {}, {});
  rotated.orientation = RightTopOrientation;
  WriteSolid(Path(L"rotated.jpg"), "jpeg", 0x804020FF, 80, 40, rotated);
  WriteSolid(Path(L"rotated.png"), "png", 0x804020FF, 80, 40, rotated);
  WriteText(Path(L"ignore.txt"), "Not media");
  WriteText(Path(L"broken.jpg"), "Not an image");
  WriteText(Path(L"broken.mp4"), "Not a video");
}

void CreateVideoFixtures(const std::wstring& ffmpeg)
{
  const std::wstring source = L"-f lavfi -i testsrc2=size=192x108:rate=30:duration=3 ";
  const std::pair<const wchar_t*, const wchar_t*> codecs[] = {
    { L"h264.mp4", L"-c:v libx264 -preset ultrafast" },
    { L"hevc.mp4", L"-c:v libx265 -preset ultrafast -x265-params pools=1:frame-threads=1:log-level=error" },
    { L"vp9.webm", L"-c:v libvpx-vp9 -deadline realtime -cpu-used 8" },
    { L"legacy.avi", L"-c:v mpeg4" } };
  for (const auto& [name, codec] : codecs) {
    const std::wstring file = Path(name);
    const bool made = RunFfmpeg(ffmpeg, source + L"-an " + codec + L" -threads 1 -pix_fmt yuv420p \"" + file + L"\"");
    Check(made, L"ffmpeg creates the video fixture " + std::wstring(name));
    if (made) videos.push_back(file);
  }
  Check(RunFfmpeg(ffmpeg, source + L"-an -c:v libx265 -preset ultrafast -x265-params "
    L"pools=1:frame-threads=1:log-level=error:colorprim=bt2020:transfer=smpte2084:colormatrix=bt2020nc:hdr10=1:max-cll=1000,400 "
    L"-threads 1 -pix_fmt yuv420p10le -color_primaries bt2020 -color_trc smpte2084 -colorspace bt2020nc \"" + Path(L"pq-hdr.mp4") + L"\""),
    L"ffmpeg creates the 10-bit PQ fixture");
  Check(RunFfmpeg(ffmpeg, source + L"-f lavfi -i sine=frequency=440:duration=3 -c:v libx264 -preset ultrafast -threads 1 "
    L"-c:a aac -ac 2 -shortest \"" + Path(L"stereo.mp4") + L"\""), L"ffmpeg creates the stereo fixture");
}

// ===================== Settings and folders =======================

void TestSettingsAndAssociations()
{
  SettingsStore store(Path(L"settings test"));
  ViewerSettings settings;
  settings.lastFile = Path(L"image1.png");
  settings.position = 1.25;
  settings.infoExpanded = true;
  settings.sizing = ImageSizing::Fit;
  store.Save(settings);
  ViewerSettings loaded = store.Load();
  Check(loaded.lastFile == settings.lastFile && loaded.infoExpanded && loaded.sizing == ImageSizing::Fit && loaded.position == 1.25,
    L"Last view persists atomically");
  Check(ViewerSettings{}.sizing == ImageSizing::Auto, L"Images open in Auto size by default");
  Check(SettingsStore::Deserialize("{\"ActualSize\": true}", L"legacy").sizing == ImageSizing::Actual &&
    SettingsStore::Deserialize("{\"ActualSize\": false}", L"legacy").sizing == ImageSizing::Auto,
    L"An older ActualSize setting maps to 1:1 or Auto");
  std::vector<std::thread> writers;
  for (int i = 0; i < 10; ++i) {
    writers.emplace_back([&store, i] {
      ViewerSettings own;
      own.volume = i;
      try {
        store.Save(own);
      } catch (const AppError&) {
        // A Busy lock is the 1.x behaviour too; the document must still be whole.
      }
    });
  }
  for (std::thread& writer : writers) writer.join();
  loaded = store.Load();
  Check(loaded.volume >= 0 && loaded.volume <= 9, L"Independent instances leave a complete settings document");

  const std::string json = SettingsStore::Serialize(settings);
  for (const char* key : { "\"LastFile\"", "\"InfoExpanded\"", "\"SidebarWidth\"", "\"ImageTabs\"", "\"VideoTabs\"",
         "\"ImageTab\"", "\"FolderMemory\"", "\"HardwareDecoding\"", "\"Accent\"" })
    Check(json.find(key) != std::string::npos, L"settings.json keeps the 1.x property " + Widen(key));

  // A scratch "Software" root: Classes, WaveDSP\...\Capabilities and RegisteredApplications land below it.
  const std::wstring key = L"Software\\WVista.Tests." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64());
  HKEY software = nullptr;
  const LSTATUS created = RegCreateKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &software, nullptr);
  Check(created == ERROR_SUCCESS, L"Test registry root is created");
  if (created != ERROR_SUCCESS) return;
  const wchar_t other[] = L"Another.Application";
  RegSetKeyValueW(software, L"Classes\\.jpg\\UserChoice", L"ProgId", REG_SZ, other, sizeof(other));
  auto read = [software](const std::wstring& subkey, const wchar_t* value) {
    wchar_t buffer[1024] = {};
    DWORD bytes = sizeof(buffer);
    const LSTATUS status = RegGetValueW(software, subkey.c_str(), value, RRF_RT_REG_SZ, nullptr, buffer, &bytes);
    return status == ERROR_SUCCESS ? std::optional<std::wstring>(buffer) : std::nullopt;
  };
  auto exists = [software](const std::wstring& subkey, const wchar_t* value) {
    const LSTATUS status = RegGetValueW(software, subkey.c_str(), value, RRF_RT_ANY, nullptr, nullptr, nullptr);
    return status == ERROR_SUCCESS;
  };
  auto keyExists = [software](const std::wstring& subkey) {
    HKEY opened = nullptr;
    const LSTATUS status = RegOpenKeyExW(software, subkey.c_str(), 0, KEY_READ, &opened);
    if (opened) RegCloseKey(opened);
    return status == ERROR_SUCCESS;
  };
  for (const ProductId id : { ProductId::WVista, ProductId::WinIPV, ProductId::WinVMP }) {
    const Product& product = Product::For(id);
    const std::wstring name = product.name;
    const std::wstring exe = L"C:\\Program Files\\WaveDSP\\WVista\\" + std::wstring(product.executable);
    Associations::Register(software, product, exe);
    const std::wstring app = L"Classes\\Applications\\" + std::wstring(product.executable);
    Check(read(app + L"\\shell\\open\\command", nullptr) == L"\"" + exe + L"\" \"%1\"",
      name + L": Open-with command quotes executable and original file");
    Check(read(app, L"FriendlyAppName") == name, name + L": Open with shows the product name");
    for (const MediaKind kind : { MediaKind::Image, MediaKind::Video }) {
      const bool supported = product.Supports(kind);
      const std::wstring progId = product.ProgId(kind);
      Check(keyExists(L"Classes\\" + progId + L"\\shell\\open\\command") == supported,
        name + L": ProgID " + progId + (supported ? L" is registered" : L" is not registered"));
      for (const std::wstring& extension : kind == MediaKind::Image ? MediaFiles::ImageExtensions : MediaFiles::VideoExtensions) {
        const bool listed = read(app + L"\\SupportedTypes", extension.c_str()).has_value();
        const bool openWith = exists(L"Classes\\" + extension + L"\\OpenWithProgids", progId.c_str());
        const bool capability = read(L"WaveDSP\\" + name + L"\\Capabilities\\FileAssociations", extension.c_str()) ==
          std::optional<std::wstring>(progId);
        Check(listed == supported && openWith == supported && capability == supported,
          name + (supported ? L" registers " : L" does not register ") + extension);
      }
    }
    Check(read(L"RegisteredApplications", product.name) == Associations::CapabilitiesPath(product) &&
      read(L"WaveDSP\\" + name + L"\\Capabilities", L"ApplicationName") == name,
      name + L": Default Apps lists the product through its Capabilities");
  }
  Check(read(L"Classes\\.jpg\\UserChoice", L"ProgId") == other, L"Registration preserves an actual existing UserChoice default");
  Check(keyExists(L"Classes\\.jpg\\OpenWithList\\wvista.exe") && keyExists(L"Classes\\.jpg\\OpenWithList\\winipv.exe") &&
    !keyExists(L"Classes\\.jpg\\OpenWithList\\winvmp.exe") && keyExists(L"Classes\\.mkv\\OpenWithList\\winvmp.exe"),
    L"Each product appears in Open with for its own kinds only");
  RegCloseKey(software);
  RegDeleteTreeW(HKEY_CURRENT_USER, key.c_str());
  RegDeleteKeyW(HKEY_CURRENT_USER, key.c_str());
}

/*****************************************************************************
 * TestProducts
 *
 * The descriptors that turn one code base into WVista, WinIPV and WinVMP:
 * separate settings folders, the accepted kinds, refusal of the other kind
 * and the extensions offered for Open with and the Open dialog.
 *
 *****************************************************************************/
void TestProducts()
{
  const Product& vista = Product::For(ProductId::WVista);
  const Product& ipv = Product::For(ProductId::WinIPV);
  const Product& vmp = Product::For(ProductId::WinVMP);
  Check(std::wstring(vista.name) == L"WVista" && std::wstring(ipv.name) == L"WinIPV" && std::wstring(vmp.name) == L"WinVMP" &&
    std::wstring(ipv.description) == L"Image and Photo Viewer for Windows" &&
    std::wstring(vmp.description) == L"Movie and Video Player for Windows", L"Product names and descriptions");
  Check(std::wstring(vista.executable) == L"wvista.exe" && std::wstring(ipv.executable) == L"winipv.exe" &&
    std::wstring(vmp.executable) == L"winvmp.exe", L"Each product has its own executable");
  const std::wstring profile = L"C:\\Users\\Someone";
  Check(vista.SettingsDirectory(profile) == L"C:\\Users\\Someone\\.wvista" &&
    ipv.SettingsDirectory(profile) == L"C:\\Users\\Someone\\.winipv" &&
    vmp.SettingsDirectory(profile) == L"C:\\Users\\Someone\\.winvmp", L"Settings live in %USERPROFILE%\\.wvista, .winipv and .winvmp");
  const std::set<std::wstring> identities{ vista.appUserModelId, ipv.appUserModelId, vmp.appUserModelId, vista.ProgId(MediaKind::Image),
    ipv.ProgId(MediaKind::Image), vmp.ProgId(MediaKind::Video), vista.ProgId(MediaKind::Video) };
  Check(identities.size() == 7, L"AppUserModelIDs and ProgIDs are distinct per product");

  Check(vista.BothKinds() && vista.Supports(MediaKind::Image) && vista.Supports(MediaKind::Video), L"WVista shows both kinds");
  Check(!ipv.BothKinds() && ipv.Supports(MediaKind::Image) && !ipv.Supports(MediaKind::Video) && ipv.DefaultKind() == MediaKind::Image &&
    ipv.Accept(MediaKind::Video) == MediaKind::Image, L"WinIPV is image-only");
  Check(!vmp.BothKinds() && vmp.Supports(MediaKind::Video) && !vmp.Supports(MediaKind::Image) && vmp.DefaultKind() == MediaKind::Video &&
    vmp.Accept(MediaKind::Image) == MediaKind::Video, L"WinVMP is video-only");

  Check(vista.Refusal(L"C:\\a\\b.mkv").empty() && vista.Refusal(L"C:\\a\\b.jpg").empty(), L"WVista refuses neither kind");
  Check(ipv.Refusal(L"C:\\a\\b.jpg").empty() && ipv.Refusal(L"C:\\a\\B.HEIC").empty() &&
    ipv.Refusal(L"C:\\a\\b.MP4").find(L"images only") != std::wstring::npos, L"WinIPV refuses videos with a clear message");
  Check(vmp.Refusal(L"C:\\a\\b.mkv").empty() && vmp.Refusal(L"C:\\a\\b.png").find(L"videos only") != std::wstring::npos,
    L"WinVMP refuses images with a clear message");
  Check(ipv.Refusal(L"C:\\a\\folder").empty() && vmp.Refusal(L"C:\\a\\notes.txt").empty(),
    L"Folders and unknown extensions are left to the normal checks");

  auto same = [](std::vector<std::wstring> a, std::vector<std::wstring> b) {
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    return a == b;
  };
  std::vector<std::wstring> all = MediaFiles::ImageExtensions;
  all.insert(all.end(), MediaFiles::VideoExtensions.begin(), MediaFiles::VideoExtensions.end());
  Check(same(vista.Extensions(), all) && same(ipv.Extensions(), MediaFiles::ImageExtensions) &&
    same(vmp.Extensions(), MediaFiles::VideoExtensions), L"Extension lists follow the product's kinds");

  ViewerSettings settings;
  settings.kind = MediaKind::Video;
  settings.lastFile = L"C:\\v\\clip.mp4";
  settings.lastFolder = L"C:\\v";
  settings.position = 12;
  ViewerSettings forImages = settings;
  ipv.Normalize(forImages);
  Check(forImages.kind == MediaKind::Image && !forImages.lastFile && !forImages.lastFolder && forImages.position == 0,
    L"WinIPV drops a remembered video instead of resuming it");
  ViewerSettings forVideos = settings;
  vmp.Normalize(forVideos);
  Check(forVideos.kind == MediaKind::Video && forVideos.lastFile == settings.lastFile && forVideos.position == 12,
    L"WinVMP keeps a remembered video");
  Check(ipv.Title(std::wstring(L"C:\\p\\photo.jpg")) == L"photo.jpg - WinIPV" && vmp.Title(std::nullopt) == L"WinVMP",
    L"Window titles carry the product name");

  // Separate folders also mean separate save locks, and the busy message names the product.
  SettingsStore ipvStore(Path(L"products\\.winipv"), ipv.name);
  SettingsStore vmpStore(Path(L"products\\.winvmp"), vmp.name);
  ViewerSettings imageSettings;
  imageSettings.volume = 11;
  ipvStore.Save(imageSettings);
  ViewerSettings videoSettings;
  videoSettings.volume = 22;
  vmpStore.Save(videoSettings);
  Check(ipvStore.Load().volume == 11 && vmpStore.Load().volume == 22 && FileExists(Path(L"products\\.winipv\\settings.json")) &&
    FileExists(Path(L"products\\.winvmp\\settings.json")), L"WinIPV and WinVMP keep independent settings.json files");

  // Above 100% is digital amplification; it is kept, and anything beyond the limit is clamped.
  videoSettings.volume = 120;
  vmpStore.Save(videoSettings);
  const double boosted = vmpStore.Load().volume;
  videoSettings.volume = 400;
  vmpStore.Save(videoSettings);
  Check(boosted == 120 && vmpStore.Load().volume == MaxVolume && MaxVolume == 125,
    L"Volume keeps a 100-125% boost and clamps larger values");
}
void TestMediaFiles()
{
  Check(MediaFiles::GetKind(L"C:\\a\\B.JPG") == MediaKind::Image && MediaFiles::GetKind(L"x.heic") == MediaKind::Image &&
    MediaFiles::GetKind(L"x.mkv") == MediaKind::Video && !MediaFiles::GetKind(L"x.txt") && !MediaFiles::GetKind(L"noextension"),
    L"Media kind follows the extension, case-insensitively");
  Check(MediaFiles::Time(0) == L"0:00" && MediaFiles::Time(65.9) == L"1:05" && MediaFiles::Time(3725) == L"1:02:05" &&
    MediaFiles::Time(-3) == L"0:00" && MediaFiles::Time(NAN) == L"0:00", L"Playback times use m:ss and h:mm:ss");
  WindowPlacement placement{ 10, 20, 1200, 800, false };
  Check(placement.IsValid(), L"A normal window placement is valid");
  placement.width = 100;
  Check(!placement.IsValid(), L"A placement below the minimum window size is ignored");
}

void TestNavigation()
{
  int next = 0;
  NavigationOrder order([&next](int bound) { return next++ % bound; });
  const std::vector<std::wstring> files = { L"1", L"2", L"3" };
  Check(!order.Next(files, L"3", PlaybackMode::InOrder, true), L"In-order stops at the end");
  Check(order.Next(files, L"3", PlaybackMode::ListLoop, true) == L"1", L"List loop wraps");
  Check(!order.Next(files, L"2", PlaybackMode::SingleFile, true), L"Single file stops");
  Check(order.Next(files, L"2", PlaybackMode::RepeatOne, true) == L"2", L"Repeat-one repeats the current file");
  Check(order.Previous(files, L"1", PlaybackMode::InOrder) == L"3", L"Manual previous wraps");
  order.Reset();
  std::set<std::wstring> seen;
  std::optional<std::wstring> current;
  for (int i = 0; i < 3; ++i) {
    current = order.Next(files, current, PlaybackMode::Shuffle);
    if (current) seen.insert(*current);
  }
  Check(seen.size() == 3, L"Shuffle visits every file in one cycle");
  NavigationOrder random;
  bool repeated = false;
  for (int i = 0; i < 50; ++i) repeated = repeated || random.Next(files, L"2", PlaybackMode::Random) == L"2";
  Check(!repeated, L"Random avoids an immediate repeat");
}

void TestFolderBrowsing()
{
  const FolderView folder = FolderBrowser::Read(root, MediaKind::Image, nullptr);
  Check(!folder.entries.empty() && folder.entries[0].name == L".." && folder.entries[0].isParent, L"Parent folder is always available");
  Check(std::any_of(folder.entries.begin(), folder.entries.end(),
    [](const FolderEntry& e) { return e.isDirectory && e.name == L"child folder"; }), L"Subfolders remain browsable");
  Check(std::none_of(folder.files.begin(), folder.files.end(),
    [](const std::wstring& f) { return EndsWithIgnoreCase(f, L".mp4") || EndsWithIgnoreCase(f, L".txt"); }),
    L"Image mode filters videos and other files");
  std::vector<std::wstring> natural;
  for (const std::wstring& file : folder.files) {
    const std::wstring name = FileName(file);
    if (name.starts_with(L"image")) natural.push_back(name);
  }
  Check(natural == std::vector<std::wstring>{ L"image1.png", L"image2.png", L"image10.png" }, L"Explorer-style natural file ordering");
  Check(FolderBrowser::NaturalCompare(L"a2", L"A10") < 0 && FolderBrowser::NaturalCompare(L"b", L"B") != 0,
    L"Natural order is numeric-aware and total");
  const FolderView clips = FolderBrowser::Read(root, MediaKind::Video, nullptr);
  Check(std::all_of(clips.files.begin(), clips.files.end(),
    [](const std::wstring& f) { return MediaFiles::GetKind(f) == MediaKind::Video; }), L"Video mode lists only videos");
  CancelToken cancelled = NewCancelToken();
  cancelled->store(true);
  bool threw = false;
  try {
    FolderBrowser::Read(root, MediaKind::Image, cancelled);
  } catch (const Cancelled&) {
    threw = true;
  }
  Check(threw, L"Folder listing honors cancellation");
}

void TestFolderMemory()
{
  ViewerSettings settings;
  const std::wstring tabFolder = Path(L"memory tab");
  settings.imageTabs[1] = tabFolder;
  FolderTabs::Remember(settings, MediaKind::Image, CombinePath(tabFolder, L"kept.png"));
  for (size_t i = 0; i < MaxFolderMemory + 5; ++i)
    FolderTabs::Remember(settings, MediaKind::Image, CombinePath(Path(L"memory " + std::to_wstring(i)), L"a.png"));
  Check(settings.folderMemory && settings.folderMemory->size() == MaxFolderMemory, L"At most 200 folders are remembered");
  const FolderMemory* kept = FolderTabs::Recall(settings, MediaKind::Image, tabFolder);
  Check(kept && kept->file == CombinePath(tabFolder, L"kept.png"), L"A folder tab's remembered file is never evicted");
  Check(!FolderTabs::Recall(settings, MediaKind::Image, Path(L"memory 0")) &&
    FolderTabs::Recall(settings, MediaKind::Image, Path(L"memory " + std::to_wstring(MaxFolderMemory + 4))),
    L"The oldest folder memory is evicted first");
  FolderTabs::Remember(settings, MediaKind::Video, CombinePath(tabFolder, L"clip.mp4"), 4.5);
  const FolderMemory* video = FolderTabs::Recall(settings, MediaKind::Video, tabFolder);
  const FolderMemory* image = FolderTabs::Recall(settings, MediaKind::Image, tabFolder);
  Check(video && video->position == 4.5 && image && EndsWithIgnoreCase(image->file, L"kept.png"),
    L"Image and video selections of one folder are remembered separately, with the video position");
  const std::vector<std::wstring> files = { L"C:\\f\\a1.png", L"C:\\f\\a3.png", L"C:\\f\\a10.png" };
  Check(FolderTabs::ResumeTarget(files, L"C:\\f\\a3.png") == files[1] && FolderTabs::ResumeTarget(files, std::nullopt) == files[0] &&
    FolderTabs::ResumeTarget(files, L"C:\\f\\a2.png") == files[1] && FolderTabs::ResumeTarget(files, L"C:\\f\\b.png") == files[2] &&
    !FolderTabs::ResumeTarget({}, L"C:\\f\\a2.png"), L"A deleted remembered file resumes the file now sorted in its place");

  const std::wstring directory = Path(L"legacy folder settings");
  CreateDirectoryW(directory.c_str(), nullptr);
  const std::wstring legacyFile = Path(L"image1.png");
  WriteText(CombinePath(directory, L"settings.json"),
    "{\"LastFile\":\"" + JsonPath(legacyFile) + "\",\"LastFolder\":\"" + JsonPath(root) + "\",\"Kind\":0,\"Position\":0}");
  ViewerSettings legacy = SettingsStore(directory).Load();
  const FolderMemory* recalled = FolderTabs::Recall(legacy, MediaKind::Image, root);
  Check(legacy.imageTabs[0] == root && legacy.imageTab == 0 && recalled && recalled->file == legacyFile,
    L"Settings from before folder tabs make the last folder the first tab and remember its last file");
  SettingsStore store(directory);
  store.Save(settings);
  ViewerSettings saved = store.Load();
  Check(saved.imageTabs[1] == tabFolder && saved.folderMemory && saved.folderMemory->size() == MaxFolderMemory,
    L"Folder tabs and folder memory persist");
  WriteText(CombinePath(directory, L"settings.json"), "{ \"ImageTab\": 3 }");
  bool rejected = false;
  try {
    store.Load();
  } catch (const AppError& error) {
    rejected = error.Category() == AppError::Kind::InvalidData;
  }
  Check(rejected, L"An out-of-range folder tab is rejected");
}

// ===================== Images =======================

uint8_t PixelByte(const ImageFrame& frame, int index)
{
  return frame.bgra.empty() ? 0 : frame.bgra[size_t(index)];
}

/*****************************************************************************
 * TestWicOnly
 *
 * Runs before any fixture is written through MagickCore: a hand-made BMP
 * must decode on the WIC path without mapping a single ImageMagick DLL,
 * which is what keeps startup fast for ordinary photos.
 *
 *****************************************************************************/
void TestWicOnly()
{
  std::vector<uint8_t> bmp(54 + 2 * 2 * 4);
  auto put32 = [&bmp](size_t at, uint32_t v) { for (int i = 0; i < 4; ++i) bmp[at + i] = uint8_t(v >> (8 * i)); };
  bmp[0] = 'B';
  bmp[1] = 'M';
  put32(2, uint32_t(bmp.size()));
  put32(10, 54);
  put32(14, 40);
  put32(18, 2);
  put32(22, 2);
  bmp[26] = 1;
  bmp[28] = 32;
  for (size_t i = 54; i < bmp.size(); i += 4) put32(i, 0xFF2080C0);
  const std::wstring path = Path(L"wic only.bmp");
  {
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char*>(bmp.data()), std::streamsize(bmp.size()));
  }
  ImageLoader loader;
  std::shared_ptr<const ImageFrame> frame = loader.Load(path, 512, 512, false, nullptr);
  Check(frame->width == 2 && frame->format == L"Bmp", L"WIC decodes a standard bitmap");
  Check(!Magick::IsLoaded() && !GetModuleHandleW(L"CORE_RL_MagickCore_.dll"),
    L"ImageMagick stays unloaded until an image needs it");
}

void TestImages()
{
  ImageLoader images;
  for (const wchar_t* file : { L"image1.png", L"photo.jpg", L"photo.bmp", L"photo.webp", L"photo.avif", L"photo.tiff",
         L"photo.jxl", L"photo.hdr", L"photo.exr", L"alpha.png", L"profile.jpg", L"rotated.jpg", L"rotated.png", L"mislabeled.jpg" }) {
    const std::wstring name = file;
    std::shared_ptr<const ImageFrame> image;
    try {
      image = images.Load(Path(name), 512, 512, false, nullptr);
    } catch (const AppError& error) {
      Check(false, L"Bundled decoder displays " + name + L": " + error.Message());
      continue;
    }
    Check(image->pixelWidth > 0 && image->bgra.size() == size_t(image->pixelWidth) * image->pixelHeight * 4,
      L"Bundled decoder displays " + name);
    Check(image->pixelWidth <= 512 && image->pixelHeight <= 512, L"Preview decoding is viewport bounded: " + name);
    if (name == L"rotated.jpg" || name == L"rotated.png")
      Check(image->width == 40 && image->height == 80, L"EXIF rotation preserves upright dimensions: " + name);
    if (name == L"profile.jpg") {
      Check(image->colorDescription.find(L"ICC") != std::wstring::npos, L"Embedded ICC profile is transformed to sRGB");
      Check(std::abs(PixelByte(*image, 0) - 0x20) <= 6 && std::abs(PixelByte(*image, 1) - 0x60) <= 6 &&
        std::abs(PixelByte(*image, 2) - 0x80) <= 6, L"ICC-managed JPEG keeps its colour");
    }
    if (name == L"mislabeled.jpg") Check(image->format == L"Png", L"Image content, not a misleading extension, selects the decoder");
    if (name == L"photo.hdr" || name == L"photo.exr") Check(image->toneMapped, L"Linear-light HDR image passes through SDR tone mapping: " + name);
    if (name == L"alpha.png") Check(PixelByte(*image, 3) >= 126 && PixelByte(*image, 3) <= 129, L"Transparency survives image decoding");
    if (name == L"photo.avif" || name == L"photo.jxl" || name == L"photo.webp")
      Check(std::abs(PixelByte(*image, 0) - 0xC0) <= 8 && std::abs(PixelByte(*image, 2) - 0x20) <= 8,
        L"ImageMagick decodes the colour of " + name + L": BGR " + std::to_wstring(PixelByte(*image, 0)) + L"," +
        std::to_wstring(PixelByte(*image, 1)) + L"," + std::to_wstring(PixelByte(*image, 2)) + L" " + image->colorDescription);
  }
  const std::wstring path = Path(L"image1.png");
  images.Load(path, 512, 512, false, nullptr);
  int before = images.DecodeCount();
  images.Load(path, 512, 512, false, nullptr);
  Check(images.DecodeCount() == before, L"Recently viewed images are reused without decoding");

  const std::wstring large = CombinePath(media, L"apple-gainmap.heic");
  auto background = std::async(std::launch::async, [&] { return images.Load(large, 512, 512, false, nullptr); });
  Sleep(20);
  Check(background.wait_for(std::chrono::seconds(0)) != std::future_status::ready, L"The large background image is still decoding");
  Check(images.TryCached(path, 512, 512, false) != nullptr, L"A cached view does not wait behind a large background decode");
  before = images.DecodeCount();
  auto foreground = std::async(std::launch::async, [&] { return images.Load(large, 512, 512, false, nullptr); });
  const auto first = background.get();
  const auto second = foreground.get();
  Check(first == second && images.DecodeCount() == before + 1,
    L"Navigating to the image being prefetched reuses its completed decode instead of decoding twice");

  CancelToken cancelled = NewCancelToken();
  cancelled->store(true);
  bool threw = false;
  try {
    images.Load(path, 512, 512, false, cancelled);
  } catch (const Cancelled&) {
    threw = true;
  }
  Check(threw, L"Image decoding honors cancellation");
  threw = false;
  try {
    images.Load(Path(L"broken.jpg"), 512, 512, false, nullptr);
  } catch (const AppError&) {
    threw = true;
  }
  Check(threw, L"Corrupt image is not silently rendered as an empty success");

  ImageFrame stripes;
  stripes.pixelWidth = 4;
  stripes.pixelHeight = 2;
  for (int i = 0; i < 8; ++i) {
    const uint8_t v = i % 2 ? 0 : 200;
    stripes.bgra.insert(stripes.bgra.end(), { v, v, v, 255 });
  }
  const std::shared_ptr<const ImageFrame> fitted = ScaleForDisplay(stripes, 2, 1);
  Check(fitted && fitted->pixelWidth == 2 && fitted->pixelHeight == 1 && fitted->bgra.size() == 8 &&
    std::abs(PixelByte(*fitted, 0) - 100) <= 2 && PixelByte(*fitted, 3) == 255,
    L"Fit-mode resampling averages source pixels like WPF's HighQuality (Fant) scaling");

  const std::vector<MediaDetail> details = Magick::ReadMetadata(Path(L"profile.jpg"), nullptr);
  Check(std::any_of(details.begin(), details.end(), [](const MediaDetail& d) {
    return d.name.find(L"Make") != std::wstring::npos && d.value == L"WaveDSP camera"; }), L"Metadata lists the EXIF camera make");

  Check(std::abs(SdrColor::DecodePq(1) - 10000) < 0.01 && SdrColor::DecodePq(0) == 0, L"PQ transfer respects 0 and 10000 nits");
  Check(std::abs(SdrColor::DecodeHlg(1) - 1) < 0.0001, L"HLG inverse transfer respects its peak");
  for (int transfer : { 8, 16, 18 }) {
    double previous = -1;
    bool ok = true;
    for (int i = 0; i <= 100; ++i) {
      const Rgb color = SdrColor::Convert(i / 100.0, i / 100.0, i / 100.0, ImageColor{ 9, transfer });
      ok = ok && std::isfinite(color.r) && color.r >= previous && color.r >= 0 && color.r <= 1;
      previous = color.r;
    }
    Check(ok, L"HDR transfer " + std::to_wstring(transfer) + L" is finite, bounded and monotonic");
  }
}

void TestHeic()
{
  ImageLoader loader;
  for (const wchar_t* file : { L"basic.heic", L"display-p3.heic", L"hdr-pq.heic", L"grid-12mp.heic", L"apple-gainmap.heic" }) {
    const std::wstring name = file;
    const std::wstring path = CombinePath(media, name);
    Check(FileExists(path), L"Required HEIC regression fixture exists: " + path);
    std::shared_ptr<const ImageFrame> image;
    try {
      image = loader.Load(path, 1600, 1200, false, nullptr);
    } catch (const AppError& error) {
      Check(false, L"HEIC decodes: " + name + L": " + error.Message());
      continue;
    }
    Print(name + L": " + std::to_wstring(image->width) + L"x" + std::to_wstring(image->height) + L", " +
      std::to_wstring(image->depth) + L"-bit, " + image->colorDescription);
    Check(image->pixelWidth > 0 && image->pixelWidth <= 1600 && image->pixelHeight <= 1200, L"HEIC preview is decoded and viewport bounded");
    if (name == L"hdr-pq.heic") {
      Check(image->toneMapped && image->colorDescription.find(L"PQ") != std::wstring::npos,
        L"Actual 10-bit PQ HEIC is tone-mapped, not displayed as SDR-encoded pixels");
      std::set<uint8_t> levels;
      for (size_t i = 0; i < image->bgra.size(); i += 404) levels.insert(image->bgra[i]);
      Check(levels.size() > 32 && *levels.rbegin() > 128 && *levels.begin() < 64,
        L"Actual PQ decode produces varied, non-clipped SDR pixels, not an empty image");
    }
    if (name == L"display-p3.heic") Check(image->colorDescription.find(L"ICC") != std::wstring::npos, L"Display P3 HEIC uses ICC-to-sRGB conversion");
    if (name == L"grid-12mp.heic") Check(image->width == 4032 && image->height == 3024, L"Tiled HEIC is assembled and cropped to its original dimensions");
    if (name == L"apple-gainmap.heic")
      Check(!image->toneMapped && image->width > 1000 && image->height > 1000,
        L"Apple HDR HEIC uses the color-managed primary SDR rendition, not its small auxiliary map");
  }
}

// ===================== Video =======================

void TestSubtitles(MpvPlayer& engine, const std::wstring& ffmpeg)
{
  auto property = [&engine](const char* name) { return engine.Property(name).value_or(L""); };
  const std::wstring video = Path(L"subtitles space \u97f3.mp4");
  CopyFileW(videos[0].c_str(), video.c_str(), FALSE);
  const std::wstring srt = video.substr(0, video.size() - 4) + L".srt";
  WriteText(srt, "1\n00:00:00,000 --> 00:00:02,800\nWVista SRT subtitle\n");
  engine.Open(video, true, 0.5);
  WaitFor([&] { return engine.State().loaded && property("current-tracks/sub/external") == L"yes"; },
    L"Matching SRT sidecar loads automatically for a Unicode video path");
  WaitFor([&] { return property("sub-text").find(L"WVista SRT subtitle") != std::wstring::npos; },
    L"SRT cue is decoded at the current playback position");
  engine.Command({ "set", "sub-visibility", "no" });
  WaitFor([&] { return property("sub-visibility") == L"no"; }, L"Subtitles can be hidden");
  const std::wstring ass = Path(L"different name \u97f3.ass");
  WriteText(ass,
    "[Script Info]\nScriptType: v4.00+\nPlayResX: 192\nPlayResY: 108\n[V4+ Styles]\n"
    "Format: Name, Fontname, Fontsize, PrimaryColour, SecondaryColour, OutlineColour, BackColour, Bold, Italic, Underline, "
    "StrikeOut, ScaleX, ScaleY, Spacing, Angle, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV, Encoding\n"
    "Style: Default,Arial,16,&H00FFFFFF,&H000000FF,&H00000000,&H80000000,0,0,0,0,100,100,0,0,1,1,0,2,5,5,5,1\n"
    "[Events]\nFormat: Layer, Start, End, Style, Name, MarginL, MarginR, MarginV, Effect, Text\n"
    "Dialogue: 0,0:00:00.00,0:00:02.80,Default,,0,0,0,,{\\b1}WVista ASS subtitle\n");
  engine.Command({ "sub-add", Narrow(ass), "select" });
  engine.Command({ "set", "sub-visibility", "yes" });
  WaitFor([&] { return property("sub-text").find(L"WVista ASS subtitle") != std::wstring::npos; },
    L"Manually selected ASS subtitle decodes styled cues");
  const std::vector<SubtitleTrack> external = engine.ReadSubtitleTracks();
  Check(external.size() == 2 &&
    std::all_of(external.begin(), external.end(), [](const SubtitleTrack& t) { return t.external && t.id > 0; }) &&
    std::count_if(external.begin(), external.end(), [](const SubtitleTrack& t) { return t.selected; }) == 1,
    L"Track enumeration exposes both external subtitles and their selected state");
  Check(property("sub-visibility") == L"yes", L"Subtitle display can be restored");
  DeleteFileW(srt.c_str());
  CopyFileW(ass.c_str(), (video.substr(0, video.size() - 4) + L".ass").c_str(), FALSE);
  engine.Open(video, true, 0.5);
  WaitFor([&] {
    return engine.State().loaded && property("current-tracks/sub/external") == L"yes" &&
      property("sub-text").find(L"WVista ASS subtitle") != std::wstring::npos;
  }, L"Matching ASS sidecar is automatically selected and decoded");
  engine.Open(videos[0], true, 0.5);
  WaitFor([&] { return engine.State().loaded && engine.State().path == videos[0] && property("sid") == L"no"; },
    L"External subtitle selection does not leak to the next video");
  WriteText(srt, "1\n00:00:00,000 --> 00:00:02,800\nEmbedded English subtitle\n");
  const std::wstring embedded = Path(L"embedded subtitles.mkv");
  Check(RunFfmpeg(ffmpeg, L"-i \"" + videos[0] + L"\" -i \"" + srt + L"\" -i \"" + ass + L"\" -map 0:v -map 1:0 -map 2:0 -c copy "
    L"-metadata:s:s:0 language=eng -metadata:s:s:0 title=English -metadata:s:s:1 language=jpn -metadata:s:s:1 title=Japanese \"" +
    embedded + L"\""), L"ffmpeg muxes the embedded subtitle fixture");
  engine.Open(embedded, true, 0.5);
  WaitFor([&] { return engine.State().loaded && engine.State().path == embedded && engine.ReadSubtitleTracks().size() == 2; },
    L"Embedded subtitles appear in the available track list");
  const std::vector<SubtitleTrack> tracks = engine.ReadSubtitleTracks();
  Check(std::none_of(tracks.begin(), tracks.end(), [](const SubtitleTrack& t) { return t.external; }) &&
    std::any_of(tracks.begin(), tracks.end(), [](const SubtitleTrack& t) { return t.language == L"eng" && t.title == L"English"; }) &&
    std::any_of(tracks.begin(), tracks.end(), [](const SubtitleTrack& t) { return t.language == L"jpn" && t.title == L"Japanese"; }),
    L"Embedded subtitle choices preserve language and title metadata");
}

void TestVideo(const std::wstring& ffmpeg)
{
  MpvPlayer engine(nullptr, false, true);
  Print(L"libmpv " + engine.Property("mpv-version").value_or(L"?") + L"; FFmpeg " + engine.Property("ffmpeg-version").value_or(L"?"));
  std::mutex errorLock;
  std::vector<std::wstring> errors;
  engine.onError = [&](const std::wstring& message) {
    std::lock_guard lock(errorLock);
    errors.push_back(message);
  };
  for (const std::wstring& file : videos) {
    engine.Open(file);
    WaitFor([&] { VideoState s = engine.State(); return s.loaded && s.path == file; }, L"Native decoder loads " + FileName(file));
    WaitFor([&] { return engine.State().position > 0.1; }, L"Video plays automatically and its clock advances: " + FileName(file));
    Check(engine.State().duration > 2.5, L"Container duration is decoded: " + FileName(file));
  }
  engine.Open(videos[0], true, 0.5);
  WaitFor([&] { VideoState s = engine.State(); return s.loaded && s.paused && s.position >= 0.45; },
    L"Restored video opens paused at the saved position");
  TestSubtitles(engine, ffmpeg);
  engine.Open(videos[0], true, 0);
  WaitFor([&] { VideoState s = engine.State(); return s.loaded && s.path == videos[0]; }, L"Seek fixture loads");
  engine.Seek(1.5, true);
  WaitFor([&] { return std::abs(engine.State().position - 1.5) < 0.08; }, L"Exact seek reaches the requested frame");
  const double position = engine.State().position;
  engine.FrameStep();
  WaitFor([&] { return engine.State().position > position; }, L"Forward frame stepping displays the next frame");
  engine.FrameStep(true);
  WaitFor([&] { return engine.State().position <= position + 0.01; }, L"Backward frame stepping displays the previous frame");
  engine.Open(Path(L"pq-hdr.mp4"), true);
  WaitFor([&] { return engine.State().loaded && engine.Property("video-params/gamma").has_value(); }, L"10-bit PQ video loads");
  const std::wstring gamma = engine.Property("video-params/gamma").value_or(L"");
  Check(gamma == L"pq" || gamma == L"smpte2084", L"10-bit PQ video metadata reaches the renderer: " + gamma);
  {
    std::lock_guard lock(errorLock);
    Check(errors.empty(), L"No native video command errors: " + (errors.empty() ? L"" : errors.front()));
  }
  engine.Open(Path(L"stereo.mp4"), true);
  WaitFor([&] { return engine.State().loaded && engine.Property("audio-params/channel-count") == L"2"; },
    L"Bundled AAC decoder preserves stereo video sound");
  engine.Open(videos[0]);
  WaitFor([&] { VideoState s = engine.State(); return s.loaded && s.path == videos[0]; }, L"End-of-file fixture loads");
  engine.Seek(2.9, true);
  WaitFor([&] { return engine.State().ended; }, L"Keep-open videos signal end-of-file to the folder queue");
  engine.Open(Path(L"broken.mp4"));
  WaitFor([&] { std::lock_guard lock(errorLock); return !errors.empty(); }, L"Corrupt video reports a real native decoding failure");
}

void DeleteTree(const std::wstring& directory)
{
  std::wstring from = directory + L'\0';
  SHFILEOPSTRUCTW operation{};
  operation.wFunc = FO_DELETE;
  operation.pFrom = from.c_str();
  operation.fFlags = FOF_NO_UI;
  SHFileOperationW(&operation);
}

/*****************************************************************************
 * TestFormatProbe
 *
 * The probe only ever adds curated candidates to the static baseline, the
 * saved result survives settings round trips (a damaged entry reads as
 * absent), and the runtime lists gate GetKind and the Open dialog.
 *
 *****************************************************************************/
void TestFormatProbe()
{
  const auto restore = [] { MediaFiles::SetSupported(MediaFiles::ImageExtensions, MediaFiles::VideoExtensions); };
  const auto has = [](const std::vector<std::wstring>& list, const wchar_t* extension) {
    return std::find(list.begin(), list.end(), extension) != list.end();
  };
  const auto baseline = [&](const std::vector<std::wstring>& list, const std::vector<std::wstring>& expected) {
    return std::all_of(expected.begin(), expected.end(), [&](const std::wstring& e) { return has(list, ToLowerInvariant(e).c_str()); });
  };

  Check(FormatProbe::Normalize({ L" JPG", L"png", L".PNG", L"", L".", L"tif " }) == std::vector<std::wstring>{ L".jpg", L".png", L".tif" },
    L"Probe lists are lowercase, dotted, deduplicated and sorted");
  const auto merged = FormatProbe::Merge({ L".jpg" }, { L".psd", L".jfif" }, { L"PSD", L".exe", L".jpg" });
  Check(merged == std::vector<std::wstring>{ L".jpg", L".psd" }, L"Only candidates are added to the baseline");

  const auto none = FormatProbe::DetectImages({}, nullptr);
  Check(none == FormatProbe::Normalize(MediaFiles::ImageExtensions), L"Without decoders the image list is the static baseline");
  const auto wic = FormatProbe::DetectImages({ L".JFIF", L".ico", L".nef" }, [](const std::wstring& coder) { return coder == L"psd"; });
  Check(has(wic, L".jfif") && has(wic, L".psd") && !has(wic, L".ico") && !has(wic, L".nef") && baseline(wic, MediaFiles::ImageExtensions),
    L"WIC and ImageMagick coders enable only image candidates the loader handles");
  Check(FormatProbe::DetectVideos(std::nullopt) == FormatProbe::Normalize(MediaFiles::VideoExtensions),
    L"Without libmpv the video list is the static baseline");
  const auto video = FormatProbe::DetectVideos(std::vector<std::string>{ "mov", "ogg", "matroska" });
  Check(has(video, L".3gp") && has(video, L".3g2") && has(video, L".f4v") && has(video, L".ogv") && !has(video, L".flv") &&
    !has(video, L".mxf") && !has(video, L".vob") && baseline(video, MediaFiles::VideoExtensions),
    L"Video candidates follow their libavformat demuxers");

  FormatCapabilities saved{ FormatProbe::Version, L"9.9.9", { L".jpg" }, { L".mkv" } };
  Check(FormatProbe::NeedsProbe(std::nullopt, L"9.9.9"), L"A missing result is probed");
  Check(!FormatProbe::NeedsProbe(saved, L"9.9.9"), L"A current result is reused");
  Check(FormatProbe::NeedsProbe(saved, L"9.9.10"), L"An application upgrade probes again");
  saved.probeVersion = FormatProbe::Version + 1;
  Check(FormatProbe::NeedsProbe(saved, L"9.9.9"), L"A different probe version probes again");
  saved.probeVersion = FormatProbe::Version;

  SettingsStore store(Path(L"format probe"));
  ViewerSettings settings;
  settings.lastFile = Path(L"image1.png");
  store.Save(settings);
  Check(!store.Load().formatCapabilities, L"Settings written before format detection load without a result");
  saved.imageExtensions = { L".jpg", L".psd" };
  store.SaveFormatCapabilities(saved);
  ViewerSettings loaded = store.Load();
  Check(loaded.formatCapabilities && loaded.formatCapabilities->appVersion == L"9.9.9" &&
    loaded.formatCapabilities->imageExtensions == saved.imageExtensions && loaded.formatCapabilities->videoExtensions == saved.videoExtensions &&
    loaded.lastFile == settings.lastFile, L"FormatCapabilities round-trips and keeps the other settings");
  const std::string json = SettingsStore::Serialize(loaded);
  for (const char* key : { "\"FormatCapabilities\"", "\"ProbeVersion\"", "\"AppVersion\"", "\"ImageExtensions\"", "\"VideoExtensions\"" })
    Check(json.find(key) != std::string::npos, L"settings.json uses the PascalCase key " + Widen(key));
  loaded.position = 3;
  store.Save(loaded);
  Check(store.Load().formatCapabilities.has_value(), L"A normal settings save keeps FormatCapabilities");
  WriteText(Path(L"format probe\\settings.json"),
    "{\"LastFile\":\"" + JsonPath(settings.lastFile.value()) + "\",\"FormatCapabilities\":{\"ProbeVersion\":\"one\",\"ImageExtensions\":7}}");
  loaded = store.Load();
  Check(!loaded.formatCapabilities && loaded.lastFile == settings.lastFile, L"A damaged FormatCapabilities entry reads as absent");
  Check(FormatProbe::Prepare(store, loaded, Product::For(ProductId::WinIPV)) && loaded.formatCapabilities &&
    store.Load().formatCapabilities.has_value(), L"Prepare probes and saves when the result is absent");
  Check(!FormatProbe::Prepare(store, loaded, Product::For(ProductId::WinIPV)), L"Prepare reuses a saved result");

  FormatProbe::Apply(FormatCapabilities{ FormatProbe::Version, L"", { L".psd", L".exe" }, { L".flv" } });
  Check(MediaFiles::GetKind(L"C:\\a\\B.PSD") == MediaKind::Image && MediaFiles::GetKind(L"x.flv") == MediaKind::Video &&
    !MediaFiles::GetKind(L"x.exe") && MediaFiles::GetKind(L"x.jpg") == MediaKind::Image && !MediaFiles::GetKind(L"x.ogv"),
    L"Applied lists gate media kinds; the baseline is always accepted and non-candidates never are");
  const auto vmp = Product::For(ProductId::WinVMP).Extensions();
  Check(has(vmp, L".flv") && !has(vmp, L".psd"), L"The Open dialog filter follows the detected lists per product");
  restore();

  const auto started = std::chrono::steady_clock::now();
  const FormatCapabilities detected = FormatProbe::Probe(true, true);
  const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count();
  Check(baseline(detected.imageExtensions, MediaFiles::ImageExtensions) && baseline(detected.videoExtensions, MediaFiles::VideoExtensions) &&
    detected.probeVersion == FormatProbe::Version && detected.appVersion == WVISTA_VERSION_WSTRING,
    L"The machine probe keeps the static baseline");
  Check(has(detected.imageExtensions, L".jfif") && has(detected.imageExtensions, L".psd"), L"Bundled JPEG and PSD decoders are detected");
  Check(has(detected.videoExtensions, L".flv") && has(detected.videoExtensions, L".mxf") && has(detected.videoExtensions, L".ogv"),
    L"Bundled FFmpeg demuxers are detected");
  auto join = [](const std::vector<std::wstring>& list) {
    std::wstring text;
    for (const std::wstring& e : list) text += L" " + e;
    return text;
  };
  Print(L"Detected images (" + std::to_wstring(detected.imageExtensions.size()) + L"):" + join(detected.imageExtensions));
  Print(L"Detected videos (" + std::to_wstring(detected.videoExtensions.size()) + L"):" + join(detected.videoExtensions));
  Print(L"Format probe took " + std::to_wstring(elapsed) + L" ms");

  WriteSolid(Path(L"layers.psd"), "psd", 0x3070B0FF, 64, 32);
  ImageLoader images;
  try {
    const auto image = images.Load(Path(L"layers.psd"), 512, 512, false, nullptr);
    Check(image->format == L"Psd" && image->width == 64 && image->height == 32 && std::abs(PixelByte(*image, 0) - 0xB0) <= 6,
      L"A PSD candidate decodes through the loader: " + image->format);
  } catch (const AppError& error) {
    Check(false, L"A PSD candidate decodes through the loader: " + error.Message());
  }
  const auto details = Magick::ReadMetadata(Path(L"layers.psd"), nullptr);
  Check(!details.empty(), L"A PSD candidate lists metadata");
}
} // namespace

/*****************************************************************************
 * wmain
 *
 * Runs every group even after a failure so one run reports all of them;
 * the fixture folder is kept when something failed, for inspection.
 *
 *****************************************************************************/
int wmain()
{
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const std::wstring artifacts = FullPath(std::wstring(WVISTA_SOURCE_DIR) + L"\\artifacts");
  media = CombinePath(artifacts, L"test-media");
  root = CombinePath(artifacts, L"native-tests\\" + std::to_wstring(GetCurrentProcessId()) + L" \u97f3\u9891");
  SHCreateDirectoryExW(nullptr, root.c_str(), nullptr);
  Magick::SetDirectory(FullPath(std::wstring(WVISTA_NATIVE_DIR) + L"\\imagemagick"));
  MpvPlayer::SetRuntimeDirectory(FullPath(WVISTA_NATIVE_DIR));
  try {
    TestWicOnly();
    Magick::Load();
    CreateImageFixtures();
    TestSettingsAndAssociations();
    TestProducts();
    TestMediaFiles();
    TestNavigation();
    TestFolderBrowsing();
    TestFolderMemory();
    TestImages();
    TestHeic();
    TestFormatProbe();
    const std::wstring ffmpeg = FindFfmpeg();
    if (ffmpeg.empty()) {
      Print(L"SKIP: ffmpeg.exe is not on PATH; video and subtitle tests need it for fixtures.");
    } else {
      CreateVideoFixtures(ffmpeg);
      if (!videos.empty()) TestVideo(ffmpeg);
    }
  } catch (const AppError& error) {
    Check(false, L"Unexpected error: " + error.Message());
  } catch (const std::exception& error) {
    Check(false, L"Unexpected exception: " + Widen(error.what()));
  }
  if (failures) {
    Print(L"FAILED: " + std::to_wstring(failures) + L" of " + std::to_wstring(assertions) + L" assertions. Test data retained at " + root);
    return 1;
  }
  Print(L"PASS: " + std::to_wstring(assertions) + L" WVista assertions.");
  DeleteTree(root);
  return 0;
}
