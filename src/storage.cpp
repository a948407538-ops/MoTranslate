#include "common.hpp"
#include "json.hpp"
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <wincodec.h>
#include <wincrypt.h>
#include <wrl/client.h>
using Microsoft::WRL::ComPtr;
using Json = nlohmann::json;
namespace fs = std::filesystem;
std::string utf8(const std::wstring &s) {
  int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0,
                              nullptr, nullptr);
  std::string out(n, 0);
  if (n)
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n,
                        nullptr, nullptr);
  return out;
}
std::wstring wide(const std::string &s) {
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
  std::wstring out(n, 0);
  if (n)
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), out.data(), n);
  return out;
}
Secret protect(const std::string &plain) {
  if (plain.empty())
    return {};
  DATA_BLOB in{DWORD(plain.size()), (BYTE *)plain.data()}, out{};
  if (!CryptProtectData(&in, nullptr, nullptr, nullptr, nullptr,
                        CRYPTPROTECT_UI_FORBIDDEN, &out))
    throw std::runtime_error("无法加密密钥");
  Secret value(out.pbData, out.pbData + out.cbData);
  LocalFree(out.pbData);
  return value;
}
std::string unprotect(const Secret &key) {
  DATA_BLOB in{DWORD(key.size()), (BYTE *)key.data()}, out{};
  if (key.empty() ||
      !CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &out))
    throw std::runtime_error("请重新填写当前账户的密钥");
  std::string value((char *)out.pbData, out.cbData);
  SecureZeroMemory(out.pbData, out.cbData);
  LocalFree(out.pbData);
  return value;
}
static fs::path home() {
  wchar_t path[32768];
  DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", path, 32768);
  if (!n || n >= 32768)
    throw std::runtime_error("无法读取用户目录");
  return fs::path(path) / L"MoTranslate";
}
static Json readJson(const fs::path &p) {
  std::ifstream f(p, std::ios::binary);
  if (!f)
    return Json::object();
  auto j = Json::parse(f, nullptr, false);
  return j.is_object() ? j : Json::object();
}
static std::string encodeKey(const Secret &bytes) {
  if (bytes.empty())
    return {};
  DWORD n = 0;
  auto flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
  if (!CryptBinaryToStringA(bytes.data(), DWORD(bytes.size()), flags, nullptr,
                            &n))
    throw std::runtime_error("密钥编码失败");
  std::string str(n, 0);
  if (!CryptBinaryToStringA(bytes.data(), DWORD(bytes.size()), flags,
                            str.data(), &n))
    throw std::runtime_error("密钥编码失败");
  str.resize(n);
  return str;
}
static Secret decodeKey(const std::string &str) {
  DWORD n = 0;
  if (str.empty() || str.size() > 32768 ||
      !CryptStringToBinaryA(str.data(), DWORD(str.size()), CRYPT_STRING_BASE64,
                            nullptr, &n, nullptr, nullptr))
    return {};
  Secret data(n);
  if (!CryptStringToBinaryA(str.data(), DWORD(str.size()), CRYPT_STRING_BASE64,
                            data.data(), &n, nullptr, nullptr))
    return {};
  return data;
}
Settings loadSettings() {
  Settings cfg;
  try {
    auto dir = home();
    auto file = dir / L"native.json";
    bool separate = fs::exists(file);
    auto preferences = readJson(separate ? file : dir / L"options.json");
    auto data = separate ? preferences : readJson(dir / L"vision.json");
    if (data.value("mode", "") == "deepseek")
      cfg.key = decodeKey(data.value("protected", ""));
    auto keys = preferences["keys"];
    if (keys.is_array())
      for (size_t i = 0; i < std::min<size_t>(4, keys.size()); ++i)
        if (keys[i].is_string())
          cfg.keys[i] = wide(keys[i].get<std::string>());
  } catch (...) {
  }
  return cfg;
}
bool saveSettings(const Settings &cfg) {
  try {
    auto dir = home();
    fs::create_directories(dir);
    auto tmp = dir / L"native.json.tmp";
    auto file = dir / L"native.json";
    Json j = {{"mode", "deepseek"},
              {"protected", encodeKey(cfg.key)},
              {"keys", Json::array()}};
    for (auto &k : cfg.keys)
      j["keys"].push_back(utf8(k));
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << j.dump();
    f.close();
    if (!f)
      return false;
    return MoveFileExW(tmp.c_str(), file.c_str(),
                       MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
  } catch (...) {
    return false;
  }
}
bool copyImage(HWND owner, const Image &im) {
  if (!im.valid())
    return false;
  size_t bytes = im.pixels.size() * 4;
  HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + bytes);
  if (!mem)
    return false;
  auto header = (BITMAPINFOHEADER *)GlobalLock(mem);
  if (!header) {
    GlobalFree(mem);
    return false;
  }
  *header = {};
  header->biSize = sizeof(*header);
  header->biWidth = im.w;
  header->biHeight = im.h;
  header->biPlanes = 1;
  header->biBitCount = 32;
  header->biSizeImage = DWORD(bytes);
  auto dest = (uint32_t *)(header + 1);
  for (int y = 0; y < im.h; ++y)
    std::memcpy(dest + size_t(im.h - 1 - y) * im.w,
                im.pixels.data() + size_t(y) * im.w, size_t(im.w) * 4);
  GlobalUnlock(mem);
  bool ok = false;
  for (int n = 0; n < 6; ++n) {
    if (OpenClipboard(owner)) {
      ok = EmptyClipboard() && SetClipboardData(CF_DIB, mem);
      CloseClipboard();
      break;
    }
    Sleep(10);
  }
  if (!ok)
    GlobalFree(mem);
  return ok;
}
bool savePng(const Image &im, const std::wstring &path) {
  ComPtr<IWICImagingFactory> f;
  ComPtr<IWICStream> s;
  ComPtr<IWICBitmapEncoder> e;
  ComPtr<IWICBitmapFrameEncode> b;
  WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
  return im.valid() &&
         SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                                    CLSCTX_INPROC_SERVER,
                                    IID_PPV_ARGS(f.GetAddressOf()))) &&
         SUCCEEDED(f->CreateStream(&s)) &&
         SUCCEEDED(s->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
         SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) &&
         SUCCEEDED(e->Initialize(s.Get(), WICBitmapEncoderNoCache)) &&
         SUCCEEDED(e->CreateNewFrame(&b, nullptr)) &&
         SUCCEEDED(b->Initialize(nullptr)) &&
         SUCCEEDED(b->SetSize(im.w, im.h)) &&
         SUCCEEDED(b->SetPixelFormat(&fmt)) &&
         fmt == GUID_WICPixelFormat32bppBGRA &&
         SUCCEEDED(b->WritePixels(im.h, im.w * 4, UINT(im.pixels.size() * 4),
                                  (BYTE *)im.pixels.data())) &&
         SUCCEEDED(b->Commit()) && SUCCEEDED(e->Commit());
}
Img readFixture(const wchar_t *path) {
  ComPtr<IWICImagingFactory> f;
  ComPtr<IWICBitmapDecoder> d;
  ComPtr<IWICBitmapFrameDecode> b;
  ComPtr<IWICFormatConverter> v;
  UINT w = 0, h = 0;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr,
                              CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(f.GetAddressOf()))) ||
      FAILED(f->CreateDecoderFromFilename(path, nullptr, GENERIC_READ,
                                          WICDecodeMetadataCacheOnLoad, &d)) ||
      FAILED(d->GetFrame(0, &b)) || FAILED(b->GetSize(&w, &h)) || !w || !h ||
      uint64_t(w) * h > 32000000 || FAILED(f->CreateFormatConverter(&v)) ||
      FAILED(v->Initialize(b.Get(), GUID_WICPixelFormat32bppBGRA,
                           WICBitmapDitherTypeNone, nullptr, 0,
                           WICBitmapPaletteTypeCustom)))
    return {};
  auto im = std::make_shared<Image>(w, h);
  if (FAILED(
          v->CopyPixels(nullptr, 4 * w, 4 * w * h, (BYTE *)im->pixels.data())))
    return {};
  return im;
}
